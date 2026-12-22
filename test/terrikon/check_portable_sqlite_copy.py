#!/usr/bin/env python3
"""Check crash recovery on copies of local, synthetic databases.

Pass the built portable-profile-test.exe on Windows to test the importer.
Without that argument, check only SQLite's recovery of the snapshot layout.
"""
import argparse
import os
from pathlib import Path
import shutil
import sqlite3
import subprocess
import sys
import tempfile

WORKER = """
import os
import sqlite3
import sys
from pathlib import Path

mode = sys.argv[1]
db = sqlite3.connect('ml.db')
db.execute('PRAGMA page_size=512')
db.execute('PRAGMA journal_mode=' + mode)
db.execute('PRAGMA synchronous=FULL')
db.execute('PRAGMA wal_autocheckpoint=0')
db.execute('PRAGMA cache_size=5')
db.execute('CREATE TABLE watch (position INTEGER, padding BLOB)')
db.executemany('INSERT INTO watch VALUES (42, zeroblob(1024))', [()] * 180)
db.commit()
if mode == 'WAL':
    db.execute('UPDATE watch SET position=73')
    db.commit()
else:
    # Dirty pages must reach the main file before the simulated abrupt exit.
    base = Path('ml.db').read_bytes()
    db.execute('UPDATE watch SET position=99, padding=randomblob(1024)')
    assert Path('ml.db').read_bytes() != base
os._exit(0)
"""


def verify(mode, fixture):
    with tempfile.TemporaryDirectory() as dirname:
        root = Path(dirname)
        source = root / "portable" / "ml"
        source.mkdir(parents=True)
        profile = root / "portable" / "terrikon"
        profile.mkdir()
        (profile / "vlc-qt-interface.ini").write_text("[General]\n", encoding="utf8")
        subprocess.run([sys.executable, "-c", WORKER, mode], cwd=source, check=True)
        before = {entry.name: entry.read_bytes() for entry in source.iterdir()}
        journal = "ml.db-wal" if mode == "WAL" else "ml.db-journal"
        assert before[journal]
        target = profile / "ml"
        if fixture:
            subprocess.run([str(fixture), "--import-only"], check=True, cwd=root)
        else:
            target.mkdir()
            for name in ("ml.db", journal):
                shutil.copyfile(source / name, target / name)
        assert (target / journal).read_bytes() == before[journal]
        assert not (target / "ml.db-shm").exists()
        connection = sqlite3.connect(target / "ml.db")
        try:
            assert connection.execute("PRAGMA integrity_check").fetchone() == ("ok",)
            expected = 73 if mode == "WAL" else 42
            assert connection.execute("SELECT DISTINCT position FROM watch").fetchall() == [(expected,)]
        finally:
            connection.close()
        assert {path.name: path.read_bytes() for path in source.iterdir()} == before


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fixture", type=Path, nargs="?")
    args = parser.parse_args()
    fixture = args.fixture.resolve() if args.fixture else None
    for mode in ("WAL", "DELETE"):
        verify(mode, fixture)
    print("SQLite recovery on copied WAL and rollback snapshots passed",
          "(native importer)" if fixture else "(snapshot layout only)")
