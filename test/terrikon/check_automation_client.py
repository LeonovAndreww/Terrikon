"""Test the local automation client against a synthetic server."""

import os
from unittest.mock import patch
import threading
import socket
import unittest

import tk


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


if __name__ == "__main__":
    unittest.main()
