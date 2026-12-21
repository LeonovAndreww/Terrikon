#!/usr/bin/env python3
"""Test one locally built package against a loopback HTTPS fixture only."""

import argparse
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from io import BytesIO
import os
from pathlib import Path
import ssl
import subprocess
import sys
from tempfile import TemporaryDirectory
from threading import Thread
from urllib.request import ProxyHandler, HTTPSHandler, build_opener
import wave


def openssl(exe, *args, cwd=None):
    reply = subprocess.run([exe, *map(str, args)], stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, text=True, timeout=20, cwd=cwd)
    if reply.returncode:
        raise RuntimeError("OpenSSL could not create the loopback fixture: " + reply.stderr[-600:])


def create_root(exe, directory, name):
    key, cert = directory / f"{name}.key", directory / f"{name}.pem"
    openssl(exe, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-sha256", "-days", "2",
            "-subj", f"/CN=Terrikon loopback {name}", "-addext",
            "basicConstraints=critical,CA:TRUE,pathlen:0", "-addext",
            "keyUsage=critical,keyCertSign,cRLSign", "-keyout", key, "-out", cert)
    return cert, key


def fixtures(exe, directory):
    trusted = directory / "trusted"
    trusted.mkdir()
    known = create_root(exe, directory, "known")
    unknown = create_root(exe, directory, "unknown")
    (trusted / "ca.pem").write_bytes(known[0].read_bytes())
    key, request = directory / "server.key", directory / "server.csr"
    openssl(exe, "req", "-new", "-newkey", "rsa:2048", "-nodes", "-sha256",
            "-subj", "/CN=localhost", "-keyout", key, "-out", request)
    extensions = directory / "server.ini"
    extensions.write_text("basicConstraints=critical,CA:FALSE\n"
                          "keyUsage=critical,digitalSignature,keyEncipherment\n"
                          "extendedKeyUsage=serverAuth\nsubjectAltName=DNS:localhost\n",
                          encoding="ascii")
    for index, (name, root, host, failure) in enumerate([
            ("trusted", known, "localhost", None),
            ("wrong-host", known, "127.0.0.1", "name"),
            ("unknown-issuer", unknown, "localhost", "issuer"),
            ("expired", known, "localhost", "expired"),
    ], 1):
        cert = directory / f"{name}.pem"
        if failure == "expired":
            # x509 -days -1 is rejected by current OpenSSL. ca supports
            # explicit dates, so the fixture does not depend on the clock.
            state = directory / "ca-state"
            state.mkdir()
            (state / "index.txt").touch()
            (state / "serial").write_text("1000\n", encoding="ascii")
            config = state / "ca.cnf"
            config.write_text("[ca]\ndefault_ca=fixture\n"
                              "[fixture]\ndatabase=./ca-state/index.txt\n"
                              "serial=./ca-state/serial\nnew_certs_dir=./ca-state\n"
                              "default_md=sha256\npolicy=subject\n"
                              "[subject]\ncommonName=supplied\n", encoding="ascii")
            openssl(exe, "ca", "-batch", "-notext", "-config", config, "-in", request,
                    "-cert", root[0], "-keyfile", root[1], "-extfile", extensions,
                    "-startdate", "20200101000000Z", "-enddate", "20200102000000Z",
                    "-out", cert, cwd=directory)
        else:
            openssl(exe, "x509", "-req", "-in", request, "-CA", root[0], "-CAkey", root[1],
                    "-set_serial", index, "-days", "1", "-sha256", "-extfile", extensions,
                    "-out", cert)
        yield name, trusted, cert, key, host, failure


def sample():
    stream = BytesIO()
    with wave.open(stream, "wb") as audio:
        audio.setnchannels(1)
        audio.setsampwidth(2)
        audio.setframerate(8000)
        audio.writeframes(b"\0" * 8000)
    return stream.getvalue()


@contextmanager
def endpoint(cert, key):
    payload = sample()
    gets = []

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_HEAD(self):
            if self.path != "/test.wav":
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", "audio/wav")
            self.send_header("Content-Length", str(len(payload)))
            self.end_headers()

        def do_GET(self):
            if self.path == "/test.wav":
                gets.append(True)
            self.do_HEAD()
            if self.path == "/test.wav":
                try:
                    self.wfile.write(payload)
                except OSError:
                    pass

    # Accept the TCP connection before performing the handshake in a request
    # thread; an idle client must not block server shutdown.
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.minimum_version = ssl.TLSVersion.TLSv1_2
    context.load_cert_chain(str(cert), str(key))

    class Server(ThreadingHTTPServer):
        daemon_threads = True

        def process_request_thread(self, request, address):
            try:
                with context.wrap_socket(request, server_side=True) as client:
                    super().process_request_thread(client, address)
            except (OSError, ssl.SSLError):
                request.close()

    with Server(("127.0.0.1", 0), Handler) as server:
        worker = Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            yield server.server_port, gets
        finally:
            server.shutdown()
            worker.join()


def check_fixture(url, trusted, failure):
    context = ssl.create_default_context(cafile=str(trusted / "ca.pem"))
    client = build_opener(ProxyHandler({}), HTTPSHandler(context=context))
    try:
        with client.open(url, timeout=5) as response:
            if response.read() != sample():
                raise RuntimeError("loopback media payload differed from the fixture")
    except OSError as exc:
        reason = getattr(exc, "reason", None)
        if failure is None or not isinstance(reason, ssl.SSLCertVerificationError):
            raise
        expected = {"name": "IP address mismatch", "issuer": "issuer",
                    "expired": "expired"}[failure]
        if expected.lower() not in str(reason).lower():
            raise


def check_package(exe, directory, url, trusted, name):
    log = directory / f"{name}.log"
    env = {key: value for key, value in os.environ.items()
           if key.lower() not in {"http_proxy", "https_proxy", "all_proxy", "vlc_plugin_path"}}
    env["LANG"] = "C"
    command = [str(exe), "--ignore-config", "--no-media-library",
               "--no-metadata-network-access", "--no-auto-preparse", "--intf=dummy",
               "--play-and-exit", "--no-video", "--no-audio", "--verbose=2",
               "--file-logging", f"--logfile={log}", f"--gnutls-dir-trust={trusted}", url]
    if os.name == "nt":
        command[1:1] = ["--no-crashdump", "--no-one-instance"]
    result = subprocess.run(command, cwd=exe.parent, env=env, timeout=20,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    file_log = log.read_bytes() if log.exists() else b""
    return result.returncode, (file_log + result.stdout).decode(errors="replace")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--exe", type=Path, help="local Terrikon executable (test each native package separately)")
    mode.add_argument("--fixture-only", action="store_true", help="self-check via Python, not Terrikon")
    parser.add_argument("--openssl", default="openssl", help="local OpenSSL executable (1.1.1 or 3.x)")
    parser.add_argument("--logs", type=Path, help="also save local Terrikon output for each case")
    args = parser.parse_args()
    if args.exe and not args.exe.is_file():
        parser.error("--exe requires a local Terrikon executable")
    if args.logs:
        args.logs.mkdir(parents=True, exist_ok=True)
    if Path(args.openssl).is_file():
        args.openssl = str(Path(args.openssl).resolve())
    with TemporaryDirectory(prefix="terrikon-tls-") as tmp:
        directory = Path(tmp)
        for name, trusted, cert, key, host, failure in fixtures(args.openssl, directory):
            with endpoint(cert, key) as (port, gets):
                url = f"https://{host}:{port}/test.wav"
                if args.fixture_only:
                    check_fixture(url, trusted, failure)
                    log = ""
                else:
                    code, log = check_package(args.exe.resolve(), directory, url, trusted, name)
                    if args.logs:
                        (args.logs / f"{name}.log").write_text(log, encoding="utf-8")
                    if "using gnutls v" not in log.lower():
                        raise RuntimeError(f"{name}: GnuTLS client selection not demonstrated")
                    if code != 0 and failure is None:
                        raise RuntimeError(f"{name}: Terrikon exited {code}")
                    if failure and "certificate verification failure" not in log.lower():
                        raise RuntimeError(f"{name}: certificate rejection not demonstrated")
                if bool(gets) != (failure is None):
                    raise RuntimeError(f"{name}: unexpected HTTP GET count: {len(gets)}")
                print(f"{name}: {'rejected before HTTP' if failure else 'HTTPS body requested'}")
    if args.fixture_only:
        print("Fixture self-test only; no package tested.")
    else:
        print("Loopback GnuTLS checks only; OS chain completion and Qt Schannel not exercised.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
