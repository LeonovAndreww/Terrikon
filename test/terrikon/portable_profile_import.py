#!/usr/bin/env python3
"""Exercise the packaged migration command with a local SQLite profile."""
import hashlib
from pathlib import Path
import sqlite3
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
IMPORT = ROOT / "extras/package/win32/import-portable-profile.py"


def data_hash(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class PortableProfileImport(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.app = Path(self.tmp.name)
        (self.app / "terrikon.exe").touch()
        self.old = self.app / "portable"
        self.db = self.old / "ml/ml.db"
        self.db.parent.mkdir(parents=True)
        with sqlite3.connect(self.db) as connection:
            connection.execute("CREATE TABLE progress (name text, position float)")
            connection.execute("INSERT INTO progress VALUES ('My own clip', 0.75)")
        connection.close()
        (self.old / "vlcrc").write_text("volume=84\n")
        (self.old / "unknown-vlc-file").write_text("Leave this alone")
        self.private = self.old / "terrikon"
        self.private.mkdir()
        (self.private / "vlc-qt-interface.ini").write_text("existing Qt settings")

    def transfer(self, *flags):
        return subprocess.run([sys.executable, str(IMPORT), str(self.app), *flags],
                              capture_output=True, text=True)

    def test_confirmation_and_no_overwrite(self):
        before = {p: data_hash(p) for p in (self.db, self.old / "vlcrc", self.old / "unknown-vlc-file")}
        self.assertNotEqual(self.transfer().returncode, 0)
        self.assertFalse((self.private / "ml").exists())
        good = self.transfer("--confirmed-terrikon")
        self.assertEqual(good.returncode, 0, good.stderr)
        self.assertEqual(before, {p: data_hash(p) for p in before})
        self.assertFalse((self.private / "unknown-vlc-file").exists())
        self.assertEqual((self.private / "vlc-qt-interface.ini").read_text(), "existing Qt settings")
        with sqlite3.connect(self.private / "ml/ml.db") as connection:
            self.assertEqual(connection.execute("SELECT * FROM progress").fetchall(),
                             [("My own clip", 0.75)])
        connection.close()
        (self.private / "vlcrc").write_text("new volume")
        self.assertNotEqual(self.transfer("--confirmed-terrikon").returncode, 0)
        self.assertEqual((self.private / "vlcrc").read_text(), "new volume")

    def test_dirty_db_and_links_not_imported(self):
        journal = self.db.with_name("ml.db-wal")
        journal.write_text("database not yet checkpointed")
        self.assertNotEqual(self.transfer("--confirmed-terrikon").returncode, 0)
        self.assertFalse((self.private / "ml").exists())
        self.assertEqual(journal.read_text(), "database not yet checkpointed")
        journal.unlink()
        path = self.db.parent / "unrelated-link"
        try:
            path.symlink_to(self.old / "unknown-vlc-file")
        except (OSError, NotImplementedError):
            self.skipTest("Creating a symlink is not available")
        self.assertNotEqual(self.transfer("--confirmed-terrikon").returncode, 0)
        self.assertFalse((self.private / "ml").exists())


if __name__ == "__main__":
    unittest.main()
