#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Build unit-rate edits in an FFmpeg MP4 with a trailing moov.
Chunk offsets stay unchanged because media data precedes moov.
"""
import struct
import sys
from pathlib import Path


def boxes(data):
    i = 0
    while i < len(data):
        size, kind = struct.unpack_from(">I4s", data, i)
        assert size >= 8 and i + size <= len(data)
        yield kind, data[i + 8:i + size]
        i += size


def box(kind, data):
    return struct.pack(">I4s", 8 + len(data), kind) + data


def patch32(data, offset, value):
    return data[:offset] + struct.pack(">I", value) + data[offset + 4:]


def track(data, edits):
    edts = next(d for k, d in boxes(data) if k == b"edts")
    elst = next(d for k, d in boxes(edts) if k == b"elst")
    assert elst[0] == 0
    base = struct.unpack_from(">i", elst, 12)[0]
    mdia = next(d for k, d in boxes(data) if k == b"mdia")
    mdhd = next(d for k, d in boxes(mdia) if k == b"mdhd")
    assert mdhd[0] == 0
    scale = struct.unpack_from(">I", mdhd, 12)[0]
    duration = sum(n for n, _ in edits)
    new_list = box(b"elst", b"\0" * 4 + struct.pack(">I", len(edits))
                   + b"".join(struct.pack(">IiHH", n,
                                          base + int(s * scale) if s >= 0 else -1,
                                          1, 0) for n, s in edits))
    return b"".join(box(k, patch32(d, 20, duration) if k == b"tkhd"
                        else new_list if k == b"edts" else d)
                    for k, d in boxes(data))


def make(src, dst, edits):
    original = list(boxes(Path(src).read_bytes()))
    assert original[-1][0] == b"moov"
    duration = sum(n for n, _ in edits)
    moov = b"".join(box(k, patch32(d, 16, duration) if k == b"mvhd"
                        else track(d, edits) if k == b"trak" else d)
                    for k, d in boxes(original[-1][1]))
    Path(dst).write_bytes(b"".join(box(k, d) for k, d in original[:-1])
                          + box(b"moov", moov))


if __name__ == "__main__":
    source, prefix = sys.argv[1:]
    make(source, prefix + "-gap.mp4", [(2000, 0), (1000, -1), (2000, 4)])
    make(source, prefix + "-skip.mp4", [(2000, 0), (2000, 4)])
    make(source, prefix + "-repeat.mp4", [(2000, 4), (2000, 0)])
    make(source, prefix + "-leading.mp4", [(1000, -1), (2000, 4), (2000, 0)])
    make(source, prefix + "-cut.mp4", [(1500, 0), (1500, 4.5)])
    make(source, prefix + "-repeatcut.mp4", [(1500, 4.5), (1500, 0)])
    make(source, prefix + "-firstcut.mp4", [(1500, .5), (1500, 4.5)])
    make(source, prefix + "-leadingcut.mp4", [(1500, 1.9), (1500, 3.9)])
    make(source, prefix + "-gapcut.mp4", [(1500, 0), (1000, -1), (1500, 4.5)])
