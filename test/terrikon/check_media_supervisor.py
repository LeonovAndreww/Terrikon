#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Real launcher and harmless local tool/descendant lifecycle on Linux."""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time

launcher = Path(sys.argv[1]).resolve()
mode = "--internal-terrikon-media-helper"

def dead(pid):
    try:
        state = Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()[0]
        return state == "Z"
    except (FileNotFoundError, ProcessLookupError):
        # The process can be reaped after opening /proc/PID/stat but
        # before reading it; Linux then returns ESRCH instead of ENOENT.
        return True

def wait_dead(pid):
    deadline = time.monotonic() + 2
    while not dead(pid) and time.monotonic() < deadline:
        time.sleep(.02)
    assert dead(pid), f"tool descendant {pid} still running"

with tempfile.TemporaryDirectory() as folder:
    folder = Path(folder)
    # Copy the real launcher into an isolated package layout.
    player = folder / "terrikon"
    shutil.copy2(launcher, player)
    tools = folder / "tools"
    tools.mkdir()
    tool = tools / "ffmpeg"
    tool.write_text(f"""#!{sys.executable}
import json, os, signal, subprocess, sys, time
if sys.argv[1] == 'echo':
    print(json.dumps([sys.argv[2:], sys.stdin.read()]), flush=True)
    sys.exit(7)
child = subprocess.Popen([sys.executable, '-c',
    'import time; time.sleep(60)'])
print(child.pid, flush=True)
if sys.argv[1] == 'return':
    sys.exit(3)
signal.signal(signal.SIGTERM, signal.SIG_IGN)
time.sleep(60)
""")
    tool.chmod(0o700)
    environment = os.environ.copy()
    paths = [str(launcher.parent.parent / "lib"), str(launcher.parent.parent / "src")]
    environment["LD_LIBRARY_PATH"] = os.pathsep.join(paths + [environment.get("LD_LIBRARY_PATH", "")])
    environment["HOME"] = str(folder)
    environment["XDG_DATA_HOME"] = str(folder / "data")

    def start(program, args):
        return subprocess.Popen([str(player), mode, str(os.getpid()), str(program), *args],
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, text=True, env=environment,
                                start_new_session=True)

    args = ["quote\" and space", "slash\\", "", "C:\\fixture\\path"]
    p = start(tool, ["echo", *args])
    stdout, stderr = p.communicate("dummy input\n", timeout=3)
    assert p.returncode == 7, (p.returncode, stderr)
    assert json.loads(stdout) == [args, "dummy input\n"]

    # Without an explicit XDG override the default user tool directory
    # is HOME/.local/share/terrikon/tools (and not a truncated pathname).
    profile_tool = folder / ".local/share/terrikon/tools/ffmpeg"
    profile_tool.parent.mkdir(parents=True)
    shutil.copy2(tool, profile_tool)
    old_data = environment.pop("XDG_DATA_HOME")
    p = start(profile_tool, ["echo", "profile"])
    stdout, stderr = p.communicate("dummy input\n", timeout=3)
    assert p.returncode == 7 and json.loads(stdout) == [["profile"], "dummy input\n"], stderr
    environment["XDG_DATA_HOME"] = old_data

    # Even a correctly named copy outside the allowed roots cannot run.
    wrong = folder / "other" / "ffmpeg"
    wrong.parent.mkdir()
    shutil.copy2(tool, wrong)
    p = start(wrong, ["echo"])
    stdout, _ = p.communicate(timeout=3)
    assert p.returncode == 125 and not stdout

    # A descendant is killed when its immediate tool returns, without
    # changing the tool's status or waiting for its long sleep.
    p = start(tool, ["return"])
    descendant = int(p.stdout.readline())
    assert p.wait(timeout=3) == 3
    wait_dead(descendant)

    # Cancellation doesn't depend on the tool honoring TERM.
    p = start(tool, ["block"])
    descendant = int(p.stdout.readline())
    start_time = time.monotonic()
    p.terminate()
    p.wait(timeout=2)
    assert time.monotonic() - start_time < 2
    wait_dead(descendant)

    # An abruptly closed parent, too, terminates the isolated tool group.
    script = """import os, subprocess, sys
p = subprocess.Popen([sys.argv[1], sys.argv[2], str(os.getpid()), sys.argv[3], 'block'],
                     stdout=subprocess.PIPE, start_new_session=True, text=True)
print(p.pid, p.stdout.readline().strip(), flush=True)
os._exit(0)
"""
    intermediate = subprocess.run([sys.executable, "-c", script, str(player), mode, str(tool)],
                                  env=environment, capture_output=True, text=True, timeout=3, check=True)
    supervisor, descendant = map(int, intermediate.stdout.split())
    wait_dead(supervisor)
    wait_dead(descendant)

print("PASS native supervisor: argv/stdin, status, restricted paths, descendants, cancel and parent exit")
