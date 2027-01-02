#!/usr/bin/env python3
"""Linux counterpart of tk.psm1's Send-TkUi: talk to a running Terrikon's
automation port (TERRIKON_AUTOMATION=<port>, default 4213).

  tk.py help
  tk.py eval 'someExpression'
  tk.py player
  tk.py grab /tmp/x.png      # the 'grab' command (see the note below)
  tk.py shot /tmp/x.png [scale]   # the whole X display (DISPLAY, default :99)
                                  # through xwd+ImageMagick, not the app

On Linux 'grab' of the main window answers "nothing to grab" (QQuickWindow::
grabWindow gives a null image); 'shot' is the way to see it there.

Each argument-line is one command; several commands can be given with
--cmd. The raw JSON line is printed for each. As a module: send(cmd).
"""
import argparse, socket, sys, json, os, re

def send(cmd, port=4213, host="127.0.0.1", timeout=15.0, *,
         allow_disconnect_after_send=False):
    token = os.environ.get("TERRIKON_AUTOMATION_TOKEN", "")
    if re.fullmatch(r"[a-fA-F0-9]{32,128}", token) is None:
        raise ValueError("Set TERRIKON_AUTOMATION_TOKEN to the token used to start Terrikon")
    if host != "127.0.0.1":
        raise ValueError("Automation is only supported on loopback")
    if "\n" in cmd or "\r" in cmd:
        raise ValueError("The command must be a single line")
    with socket.create_connection((host, port), timeout=timeout) as s, s.makefile("rb") as reply:
        s.sendall(b"auth " + token.encode("ascii") + b"\n")
        answer = reply.readline(4096)
        if not answer:
            raise OSError("Automation closed the connection before authentication")
        if not json.loads(answer).get("ok"):
            raise OSError("Automation authentication failed")
        s.sendall(cmd.encode() + b"\n")
        try:
            return reply.readline(4 * 1024 * 1024).decode(errors="replace").rstrip("\n")
        except OSError:
            if not allow_disconnect_after_send:
                raise
            # A quit command can terminate the server before it replies.
            # Connection, authentication and write failures still propagate.
            return ""

def shot(args):
    import os, subprocess
    if not args:
        print("tk.py: shot PATH [scale-percent, 50 = half size]", file=sys.stderr); return 2
    disp = os.environ.get("DISPLAY", ":99")
    scale = args[1].rstrip("%") if len(args) > 1 else "100"
    try:
        if float(scale) <= 0:
            raise ValueError
    except ValueError:
        print("tk.py: scale is a percent, e.g. 50", file=sys.stderr); return 2
    x = subprocess.run(["xwd", "-root", "-display", disp, "-silent"], capture_output=True)
    if x.returncode:
        print("tk.py: xwd failed", file=sys.stderr); return 2
    c = subprocess.run(["convert", "xwd:-", "-resize", scale + "%", args[0]], input=x.stdout)
    print(json.dumps({"saved": args[0]}) if c.returncode == 0 else "convert failed")
    return c.returncode

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", type=int, default=4213)
    ap.add_argument("--timeout", type=float, default=15.0)
    ap.add_argument("--cmd", action="append", default=[], help="extra command line (repeatable)")
    ap.add_argument("words", nargs="*", help="command and arguments, joined by spaces")
    a = ap.parse_args()
    if a.words[:1] == ["shot"]:
        return shot(a.words[1:])
    cmds = a.cmd + ([" ".join(a.words)] if a.words else [])
    if not cmds:
        ap.error("no command")
    rc = 0
    for c in cmds:
        try:
            out = send(c, a.port, timeout=a.timeout)
        except (OSError, ValueError) as e:
            print(f"tk.py: {e}", file=sys.stderr); return 2
        print(out)
        try:
            j = json.loads(out)
            if isinstance(j, dict) and j.get("ok") is False:
                rc = 1
        except ValueError:
            pass
    return rc

if __name__ == "__main__":
    sys.exit(main())
