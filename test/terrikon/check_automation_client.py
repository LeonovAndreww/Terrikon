"""Test the local automation client against a synthetic server."""

import os
from unittest.mock import patch
import threading
import socket
import subprocess
import sys
import unittest

import tk
from check_wine_cache_startup import preset_ready, quit_player


class AutomationClientTest(unittest.TestCase):
    def test_authenticates_before_sending_command(self):
        token = "ac82" * 8
        with socket.socket() as server, patch.dict(os.environ, TERRIKON_AUTOMATION_TOKEN=token):
            server.bind(("127.0.0.1", 0))
            server.listen()
            lines = []

            def handle():
                conn, _ = server.accept()
                with conn, conn.makefile("rb") as request:
                    lines.append(request.readline())
                    conn.sendall(b'{"ok":true}\n')
                    lines.append(request.readline())
                    conn.sendall(b'{"value":1}\n')

            worker = threading.Thread(target=handle, daemon=True)
            worker.start()
            self.assertEqual(tk.send("player", server.getsockname()[1], timeout=2), '{"value":1}')
            worker.join(2)
            self.assertEqual(lines, [f"auth {token}\n".encode(), b"player\n"])

    def test_refuses_missing_token_before_opening_socket(self):
        with patch.dict(os.environ, TERRIKON_AUTOMATION_TOKEN=""), self.assertRaises(ValueError):
            tk.send("player")


class WineQuitTest(unittest.TestCase):
    def test_requires_a_known_graphics_api(self):
        self.assertTrue(preset_ready([True, "classic", 4, 4], "classic"))
        for state in ([True, "classic", None, None],
                      [True, "classic", 0, 0],
                      [True, "classic", 1, 4],
                      [True, "classic", 4],
                      [False, "classic", 4, 4],
                      [True, "layered", 4, 4]):
            self.assertFalse(preset_ready(state, "classic"))

    def test_already_exited_is_not_a_clean_quit(self):
        with subprocess.Popen([sys.executable, "-c", "pass"]) as player:
            self.assertEqual(player.wait(timeout=2), 0)
            with self.assertRaisesRegex(RuntimeError, "before the quit request"):
                quit_player(player, 1, "classic", "test.log")

    def test_disconnect_after_quit_is_allowed(self):
        token = "ac82" * 8
        with socket.socket() as server, patch.dict(os.environ, TERRIKON_AUTOMATION_TOKEN=token):
            server.bind(("127.0.0.1", 0))
            server.listen()
            lines = []
            with subprocess.Popen([sys.executable, "-c", "input()"],
                                  stdin=subprocess.PIPE, text=True) as player:
                def handle():
                    conn, _ = server.accept()
                    with conn, conn.makefile("rb") as request:
                        lines.append(request.readline())
                        conn.sendall(b'{"ok":true}\n')
                        lines.append(request.readline())
                    player.stdin.write("\n")
                    player.stdin.flush()

                worker = threading.Thread(target=handle, daemon=True)
                worker.start()
                try:
                    quit_player(player, server.getsockname()[1], "classic", "test.log")
                    worker.join(2)
                    self.assertEqual(lines, [f"auth {token}\n".encode(),
                                             b"eval MainCtx.askToQuit()\n"])
                finally:
                    if player.poll() is None:
                        player.kill()

    def test_disconnect_before_authentication_is_not_allowed(self):
        token = "ac82" * 8
        with socket.socket() as server, patch.dict(os.environ, TERRIKON_AUTOMATION_TOKEN=token):
            server.bind(("127.0.0.1", 0))
            server.listen()

            def handle():
                conn, _ = server.accept()
                with conn, conn.makefile("rb") as request:
                    request.readline()

            worker = threading.Thread(target=handle, daemon=True)
            worker.start()
            with self.assertRaises(OSError):
                tk.send("eval MainCtx.askToQuit()", server.getsockname()[1],
                        timeout=2, allow_disconnect_after_send=True)
            worker.join(2)


if __name__ == "__main__":
    unittest.main()
