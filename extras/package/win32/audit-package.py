#!/usr/bin/env python3
"""Offline PE import and thread-local-storage inventory for a built package."""

import argparse
from collections import Counter, defaultdict
from functools import lru_cache
import hashlib
import json
from pathlib import Path
import sys

try:
    import pefile
except ImportError:
    sys.exit("Install pefile in the Python environment used for the audit.")


MACHINES = {0x14c: "x86", 0x8664: "amd64", 0xaa64: "arm64"}
DIRS = ("EXPORT", "IMPORT", "DELAY_IMPORT", "TLS")


def text(value):
    return value.decode("ascii", errors="backslashreplace")


def pe_files(root):
    for path in sorted(root.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as stream:
            if stream.read(2) == b"MZ":
                yield path


def read_image(path, sections=DIRS):
    indexes = [pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_" + name] for name in sections]
    with pefile.PE(str(path), fast_load=True) as image:
        image.parse_data_directories(directories=indexes)
        machine = MACHINES.get(image.FILE_HEADER.Machine, hex(image.FILE_HEADER.Machine))
        imports = []
        warnings = []
        for kind, table in (("load", "IMPORT"), ("delay", "DELAY_IMPORT")):
            for dep in getattr(image, "DIRECTORY_ENTRY_" + table, []):
                imports.append((kind, text(dep.dll).lower(), [
                    text(proc.name) if proc.name is not None else proc.ordinal
                    for proc in dep.imports
                ]))
        for name, idx in zip(sections, indexes):
            if (idx < len(image.OPTIONAL_HEADER.DATA_DIRECTORY)
                and image.OPTIONAL_HEADER.DATA_DIRECTORY[idx].VirtualAddress
                and not hasattr(image, "DIRECTORY_ENTRY_" + name)):
                warnings.append("unreadable " + name.lower() + " directory")

        exports = {}
        for proc in getattr(getattr(image, "DIRECTORY_ENTRY_EXPORT", None), "symbols", []):
            forward = text(proc.forwarder) if proc.forwarder else None
            exports[proc.ordinal] = forward
            if proc.name:
                exports[text(proc.name)] = forward

        tls = getattr(image, "DIRECTORY_ENTRY_TLS", None)
        callbacks = None
        if tls:
            va = tls.struct.AddressOfCallBacks
            callbacks = 0
            if va:
                rva = va - image.OPTIONAL_HEADER.ImageBase
                width = 8 if image.OPTIONAL_HEADER.Magic == 0x20b else 4
                for _ in range(256):
                    data = image.get_data(rva, width) if rva >= 0 else b""
                    if not data or len(data) != width:
                        warnings.append("unreadable TLS callback table")
                        callbacks = None
                        break
                    if not int.from_bytes(data, "little"):
                        break
                    callbacks += 1
                    rva += width
                else:
                    warnings.append("TLS callback table exceeds inspection limit")
                    callbacks = None

        return machine, imports, exports, tls is not None, callbacks, warnings


@lru_cache(maxsize=None)
def exports_from(path):
    machine, _, exports, _, _, warnings = read_image(path, ("EXPORT",))
    if warnings:
        raise ValueError("; ".join(warnings))
    return machine, exports


def system_images(directory):
    if directory is None:
        return {}
    return {path.name.lower(): path for path in directory.iterdir()
            if path.suffix.lower() == ".dll" and path.is_file()}


def resolve(dll, symbol, importer, machine, package, bundled, system, baseline,
            trail=()):
    key = (dll, symbol)
    if key in trail:
        return "review", "forwarded export cycle"
    if len(trail) == 32:
        return "review", "forwarded export chain exceeds inspection limit"
    if not dll or "/" in dll or "\\" in dll:
        return "error", "invalid PE library name"

    candidates = [p for p in bundled.get(dll, []) if p.parent in {package, importer.parent}]
    if len(candidates) > 1 or (candidates and dll in system):
        return "review", "multiple packaged or system providers"
    if candidates:
        path, provider = candidates[0], "bundled"
    elif dll in system:
        path, provider = system[dll], "system snapshot"
    elif dll.startswith(("api-ms-", "ext-ms-")):
        return "review", "API-set mapping not established by directory inventory"
    elif dll in bundled:
        return "review", "bundled outside the executable/importer directory"
    elif not baseline:
        return "unverified", "no OS snapshot for this architecture"
    else:
        return "error", "DLL not found in package or OS snapshot"

    try:
        provider_machine, exports = exports_from(path)
    except (OSError, ValueError, pefile.PEFormatError) as exc:
        return "error", "cannot inspect provider: " + str(exc)
    if provider_machine != machine:
        return "error", f"{provider} architecture is {provider_machine}"
    if symbol not in exports:
        return "error", f"symbol absent from {provider} exports"
    forward = exports[symbol]
    if forward:
        module, separator, value = forward.rpartition(".")
        if not separator or not value:
            return "review", "unrecognized export forwarder"
        if not module.lower().endswith(".dll"):
            module += ".dll"
        if value.startswith("#") and value[1:].isdigit():
            value = int(value[1:])
        status, detail = resolve(module.lower(), value, path if provider == "bundled" else importer,
                                 machine, package, bundled, system, baseline, trail + (key,))
        return status, f"forward {forward}: {detail}"
    return "ok", provider


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            sha.update(block)
    return sha.hexdigest()


def audit(package, paths, installers, system, wow64, expected, profile):
    bundled = defaultdict(list)
    for path in paths:
        bundled[path.name.lower()].append(path)
    images, counts = [], Counter()

    def issue(row, status, detail):
        row["findings"].append({"status": status, "detail": detail})
        counts[status] += 1

    for path in paths + installers:
        installer = path in installers
        row = {
            "file": path.name if installer else path.relative_to(package).as_posix(),
            "installer_stub": installer, "sha256": digest(path), "findings": [], "imports": [],
        }
        images.append(row)
        try:
            machine, imports, _, has_tls, callbacks, warnings = read_image(path)
        except (OSError, ValueError, pefile.PEFormatError) as exc:
            issue(row, "error", str(exc))
            continue
        row.update(machine=machine, pe_thread_local_storage=has_tls, tls_callbacks=callbacks)
        if machine != expected and not (installer and machine == "x86"):
            issue(row, "error", f"machine is {machine}, expected {expected}")
        for warning in warnings:
            issue(row, "error", warning)
        # NSIS often uses an x86 launcher around a 64-bit payload.
        os_dlls = wow64 if machine == "x86" and expected != "x86" else system
        for kind, dll, symbols in imports:
            records = []
            row["imports"].append({"kind": kind, "dll": dll, "symbols": records})
            for symbol in symbols:
                severity, detail = resolve(dll, symbol, path, machine, package, bundled,
                                           os_dlls or {}, os_dlls is not None)
                if kind == "delay" and severity == "error":
                    severity = "review"
                records.append({"symbol": symbol, "status": severity, "detail": detail})
                counts[severity] += 1
    if not paths:
        counts["error"] += 1
    return {"profile": profile, "expected_machine": expected, "artifact_count": len(images),
            "package_pe_count": len(paths), "uses_os_snapshot": system is not None,
            "uses_wow64_snapshot": wow64 is not None, "counts": dict(counts), "images": images,
            "limits": ["Static image metadata only; no binaries executed or fetched.",
                       "Installer payload, runtime DLL search and dynamic loads not resolved.",
                       "API-set mappings may need independent verification.",
                       "PE TLS means thread-local storage. It does not verify HTTPS or thread teardown."]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path, help="unpacked, final package directory")
    parser.add_argument("--profile", choices=("normal", "legacy"), required=True)
    parser.add_argument("--machine", choices=tuple(MACHINES.values()), default="amd64")
    parser.add_argument("--system-dir", type=Path, help="local System32 snapshot from the target OS")
    parser.add_argument("--wow64-dir", type=Path, help="local SysWOW64 snapshot for x86 installer stubs")
    parser.add_argument("--installer", type=Path, action="append", default=[],
                        help="inspect this local setup executable's outer PE, not its payload")
    parser.add_argument("--json", type=Path, help="also save per-image and per-symbol JSON")
    args = parser.parse_args()
    for path in (args.package, args.system_dir, args.wow64_dir):
        if path is not None and not path.is_dir():
            parser.error(f"not a directory: {path}")
    for path in args.installer:
        if not path.is_file() or path.is_symlink():
            parser.error(f"not a local installer file: {path}")
    package = args.package.resolve()
    installers = [path.resolve() for path in args.installer]
    paths = [path for path in pe_files(package) if path not in installers]
    report = audit(package, paths, installers,
                   system_images(args.system_dir) if args.system_dir else None,
                   system_images(args.wow64_dir) if args.wow64_dir else None,
                   args.machine, args.profile)
    if args.json:
        args.json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"{args.profile}: {report['artifact_count']} PE file(s); {report['counts']}")
    if not paths:
        print("No unpacked package PE files found.")
    for entry in report["images"]:
        for finding in entry["findings"]:
            print(f"{finding['status']}: {entry['file']}: {finding['detail']}")
        for dep in entry["imports"]:
            errors = [proc for proc in dep["symbols"] if proc["status"] == "error"]
            if errors:
                proc = errors[0]
                print(f"error: {entry['file']}: {dep['dll']}!{proc['symbol']}: "
                      f"{proc['detail']} ({len(errors)} unresolved)")
    print("Review and unverified imports are not native compatibility passes.")
    return int(bool(report["counts"].get("error")))


if __name__ == "__main__":
    sys.exit(main())
