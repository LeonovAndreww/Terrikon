#!/usr/bin/env python3
"""Copy a confirmed old Terrikon portable profile without changing its source."""
import argparse
from pathlib import Path
import os
import shutil
import stat
import sys
import tempfile

REPARSE_POINT = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
SIDECARS = {"ml.db-wal", "ml.db-shm", "ml.db-journal"}


def metadata(path):
    info = path.lstat()
    if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & REPARSE_POINT:
        raise ValueError(f"Linked profile entry: {path.name}")
    return info


def directory(path):
    if not stat.S_ISDIR(metadata(path).st_mode):
        raise ValueError(f"Not a directory: {path.name}")


def exists(path):
    return os.path.lexists(path)


def snapshot(source):
    """Only the core configuration and media-library files need migration."""
    entries = {}
    config = source / "vlcrc"
    if exists(config):
        entries[Path("vlcrc")] = metadata(config)
    library = source / "ml"
    if exists(library):
        directory(library)
        if not exists(library / "ml.db"):
            raise ValueError("No media-library database in the old ml directory")
        for name in SIDECARS:
            sidecar = library / name
            if exists(sidecar):
                info = metadata(sidecar)
                if not stat.S_ISREG(info.st_mode) or (name != "ml.db-shm" and info.st_size):
                    raise ValueError("Old database is not closed and checkpointed")

        def scan(parent):
            for child in parent.iterdir():
                if parent == library and child.name in SIDECARS:
                    continue
                info = metadata(child)
                entries[child.relative_to(source)] = info
                if stat.S_ISDIR(info.st_mode):
                    scan(child)

        entries[Path("ml")] = metadata(library)
        scan(library)

    if not entries:
        raise ValueError("No old vlcrc or medialibrary database to import")
    if any(not (stat.S_ISREG(info.st_mode) or stat.S_ISDIR(info.st_mode))
           for info in entries.values()):
        raise ValueError("The old profile contains special files")
    for name in ("vlcrc", "ml/ml.db"):
        info = entries.get(Path(name))
        if info is not None and not stat.S_ISREG(info.st_mode):
            raise ValueError(f"Not a file: {name}")
    return entries


def stamp(info):
    return info.st_dev, info.st_ino, info.st_mode, info.st_size, info.st_mtime_ns


def import_profile(app, source):
    directory(app)
    if not stat.S_ISREG(metadata(app / "terrikon.exe").st_mode):
        raise ValueError("Select the Terrikon portable application directory")
    directory(source)
    outer = app / "portable"
    if not exists(outer):
        outer.mkdir()
    directory(outer)
    target = outer / "terrikon"
    if source.resolve() == target.resolve():
        raise ValueError("The source is already a private Terrikon profile")

    # Never import over an existing core configuration or a live/new library.
    if exists(target):
        directory(target)
    if any(exists(target / part) for part in ("vlcrc", "ml")):
        raise ValueError("The new Terrikon profile already contains configuration or a library")

    files = snapshot(source)
    with tempfile.TemporaryDirectory(prefix=".terrikon-import-", dir=outer) as temp:
        stage = Path(temp)
        for name, info in files.items():
            dest = stage / name
            if stat.S_ISDIR(info.st_mode):
                dest.mkdir()
                continue
            with (source / name).open("rb") as original, dest.open("xb") as copied:
                if stamp(os.fstat(original.fileno())) != stamp(info):
                    raise ValueError("The old profile changed during the import")
                shutil.copyfileobj(original, copied)

        # Reject updated files and a newly created SQLite journal.
        if {name: stamp(info) for name, info in files.items()} != {
                name: stamp(info) for name, info in snapshot(source).items()}:
            raise ValueError("The old profile changed during the import")

        target.mkdir(exist_ok=True)
        directory(target)
        published = []
        try:
            for part in ("vlcrc", "ml"):
                item = stage / part
                if not item.exists():
                    continue
                dest = target / part
                if exists(dest):
                    raise ValueError("The new profile changed during the import")
                info = item.stat()
                # On Windows rename fails if the target already exists.
                item.rename(dest)
                published.append((item, dest, info))
        except (OSError, ValueError):
            for item, dest, info in reversed(published):
                if exists(dest) and os.path.samestat(info, dest.lstat()):
                    dest.rename(item)
            raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path, help="folder containing the new terrikon.exe")
    parser.add_argument("--source", type=Path, help="confirmed old portable folder (default: APP/portable)")
    parser.add_argument("--confirmed-terrikon", action="store_true",
                        help="confirm that the old profile belongs to you and was used by Terrikon")
    args = parser.parse_args()
    if not args.confirmed_terrikon:
        parser.error("confirm the old profile belongs to Terrikon before copying it")
    try:
        import_profile(args.app, args.source or args.app / "portable")
    except (OSError, ValueError) as error:
        print(f"Portable profile not imported: {error}", file=sys.stderr)
        return 1
    print("Old Terrikon settings and media library copied; original files kept.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
