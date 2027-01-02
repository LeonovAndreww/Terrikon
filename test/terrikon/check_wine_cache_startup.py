#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Start both player presets under Wine after rebuilding the Win64 plugin cache.

Run on Linux with Wine, ImageMagick and an X11 display:
    xvfb-run -a python3 test/terrikon/check_wine_cache_startup.py PACKAGE_DIR OUTPUT_DIR [--legacy]
"""
import argparse
import json
import os
from pathlib import Path
import resource
import secrets
import shutil
import socket
import subprocess
from tempfile import TemporaryDirectory
import time

from tk import send


def raise_descriptor_limit():
    # The server and loader both inherit this limit when the prefix is created.
    # A full plugin scan can exhaust the Linux worker's default of 1024.
    soft, hard = resource.getrlimit(resource.RLIMIT_NOFILE)
    target = 8192 if hard == resource.RLIM_INFINITY else min(8192, hard)
    if soft != resource.RLIM_INFINITY and soft < target:
        resource.setrlimit(resource.RLIMIT_NOFILE, (target, hard))
    return resource.getrlimit(resource.RLIMIT_NOFILE)[0]


def preset_ready(result, preset):
    # JSON.stringify represents undefined array values as null. Two missing
    # graphics API values must not count as evidence of the expected backend.
    return (isinstance(result, list) and len(result) == 4
            and result[0] is True and result[1] == preset
            and type(result[2]) is int and result[2] > 0
            and type(result[3]) is int and result[2] == result[3])


def quit_player(player, port, preset, logfile):
    if player.poll() is not None:
        raise RuntimeError(f"{preset} exited before the quit request. See {logfile}")
    # EOF after an authenticated request is normal, but failure to connect,
    # authenticate or submit that request is not a successful shutdown test.
    reply = send("eval MainCtx.askToQuit()", port=port, timeout=5,
                 allow_disconnect_after_send=True)
    if reply and "error" in json.loads(reply):
        raise RuntimeError(f"{preset} refused the quit request. See {logfile}")
    status = player.wait(timeout=40)
    if status:
        raise RuntimeError(f"{preset} exited {status}. See {logfile}")


def check_preset(app, output, env, api, preset):
    portable = app / "portable"
    if portable.exists():
        shutil.rmtree(portable)
    portable.mkdir()
    cache = app / "plugins" / "plugins.dat"
    cache.unlink(missing_ok=True)

    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    token = secrets.token_hex(32)
    os.environ["TERRIKON_AUTOMATION_TOKEN"] = token
    player_env = dict(env, TERRIKON_AUTOMATION=str(port), TERRIKON_AUTOMATION_TOKEN=token,
                      WINEDEBUG="-all,+seh,+loaddll")
    logfile = output / f"{preset}.log"
    with logfile.open("w") as log, subprocess.Popen(
        ["wine", "./terrikon.exe", "--aout=dummy", "--no-one-instance",
         "--no-qt-privacy-ask", "--no-media-library", "--no-qt-updates-notif",
         "--qt-compositor=win7", "--reset-plugins-cache", "--verbose=1",
         f"--qt-player-surface-preset={preset}"],
        cwd=app, env=player_env, stdout=log, stderr=subprocess.STDOUT,
    ) as player:
        try:
            deadline = time.monotonic() + 210
            while time.monotonic() < deadline:
                if player.poll() is not None:
                    raise RuntimeError(f"{preset} exited {player.returncode} before opening. See {logfile}")
                try:
                    state = json.loads(send(
                        "eval JSON.stringify([MainCtx.intfMainWindow.visible,"
                        " MainCtx.playerSurfacePreset,"
                        f" GraphicsInfo.api, GraphicsInfo.{api}])",
                        port=port, timeout=3,
                    )).get("value")
                    result = json.loads(state) if state else None
                except (OSError, ValueError):
                    result = None
                if preset_ready(result, preset):
                    break
                time.sleep(0.5)
            else:
                raise RuntimeError(f"Timed out waiting for {preset} on {api}. See {logfile}")

            if not cache.is_file() or not cache.stat().st_size:
                raise RuntimeError(f"{preset} did not rebuild the plugin cache. See {logfile}")
            # The window can be visible before Wine presents its first frame.
            time.sleep(2)
            screenshot = output / f"{preset}.png"
            qt_shot = Path(env["WINEPREFIX"]) / "drive_c" / f"{preset}.png"
            try:
                send(f"grab C:/{preset}.png", port=port, timeout=15)
            except (OSError, ValueError):
                pass
            if qt_shot.is_file():
                shutil.move(qt_shot, screenshot)
            else:
                subprocess.run(["import", "-window", "root", str(screenshot)], check=True, timeout=30)
            quit_player(player, port, preset, logfile)
        finally:
            if player.poll() is None:
                player.kill()
    print(f"PASS {preset} on {api}, cache rebuilt, exit 0", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("package_dir", type=Path)
    parser.add_argument("output_dir", type=Path)
    parser.add_argument("--legacy", action="store_true", help="Use Wine's Windows 7 mode and Qt Quick Software")
    args = parser.parse_args()
    if not (args.package_dir / "terrikon.exe").is_file() or not (args.package_dir / "plugins").is_dir():
        parser.error("PACKAGE_DIR must be an extracted Win64 portable package")
    if args.output_dir.resolve().is_relative_to(args.package_dir.resolve()):
        parser.error("OUTPUT_DIR must be outside PACKAGE_DIR")
    args.output_dir.mkdir(parents=True)
    print(f"Wine descriptor limit: {raise_descriptor_limit()}", flush=True)

    api = "Software" if args.legacy else "Direct3D11"
    version = "win7" if args.legacy else "win10"
    with TemporaryDirectory(prefix="terrikon-wine-cache-") as temp:
        scratch = Path(temp)
        app = scratch / "player"
        shutil.copytree(args.package_dir, app)
        env = dict(os.environ, WINEARCH="win64", WINEPREFIX=str(scratch / "prefix"),
                   WINEDEBUG="-all", WINEDLLOVERRIDES="winemenubuilder.exe,mscoree,mshtml=",
                   QT_QPA_PLATFORM="windows", LIBGL_ALWAYS_SOFTWARE="1")
        env.pop("QT_QUICK_BACKEND", None)
        env.pop("QSG_RHI_BACKEND", None)
        env["QT_QUICK_BACKEND" if args.legacy else "QSG_RHI_BACKEND"] = "software" if args.legacy else "d3d11"
        try:
            with (args.output_dir / "wineboot.log").open("w") as log:
                subprocess.run(["wineboot", "-i"], env=env, stdout=log, stderr=subprocess.STDOUT,
                               timeout=300, check=True)
                subprocess.run(["wineserver", "-w"], env=env, timeout=90, check=True)
                subprocess.run(["wineserver", "-p120"], env=env, timeout=30, check=True)
                subprocess.run(["wine", "reg", "add", r"HKCU\Software\Wine", "/v", "Version",
                                "/t", "REG_SZ", "/d", version, "/f"],
                               env=env, stdout=log, stderr=subprocess.STDOUT, timeout=30, check=True)
                subprocess.run(["wine", "cmd", "/c", "ver"], env=env, stdout=log,
                               stderr=subprocess.STDOUT, timeout=30, check=True)
            # Wine 9 lacks WcsCreateIccProfile, which Qt uses to read this
            # monitor profile. Use the sRGB fallback in the test prefix.
            color = scratch / "prefix/drive_c/windows/system32/spool/drivers/color"
            (color / "srgb color space profile.icm").unlink(missing_ok=True)
            for preset in ("classic", "layered"):
                check_preset(app, args.output_dir, env, api, preset)
        finally:
            subprocess.run(["wineserver", "-k"], env=env, timeout=30)
            subprocess.run(["wineserver", "-w"], env=env, timeout=30)


if __name__ == "__main__":
    main()
