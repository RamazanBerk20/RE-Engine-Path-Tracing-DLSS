#!/usr/bin/env python3
"""Test helper: lets the game load a loose-file mod without a mod manager, and undoes it exactly.

    test_archives.py on  <game folder> <mod folder>   make copy-on-write copies of the archives in which the
                                                       mod's files are switched off, and swap them in
    test_archives.py off <game folder>                 swap the untouched originals back, delete the copies

The originals are only renamed, never written to."""
import os
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from repak import path_hashes  # noqa: E402


def archives(game):
    found = [os.path.join(game, "re_chunk_000.pak")]
    dlc = os.path.join(game, "dlc")
    if os.path.isdir(dlc):
        found += [os.path.join(dlc, n) for n in sorted(os.listdir(dlc)) if n.endswith(".pak")]
    return found


def on(game, mod):
    wanted = set()
    root = os.path.join(mod, "natives")
    for folder, _, names in os.walk(root):
        for name in names:
            wanted.add(path_hashes("natives/" + os.path.relpath(os.path.join(folder, name), root).replace(os.sep, "/")))
    for pak in archives(game):
        assert not os.path.exists(pak + ".original"), "already on"
        copy = pak + ".modtest"
        subprocess.run(["cp", "--reflink=always", pak, copy], check=True)
        switched = 0
        with open(copy, "r+b") as f:
            magic, major, minor, feature, count, _ = struct.unpack("<4sBBHII", f.read(16))
            table = bytearray(f.read(count * 48))
            for i in range(count):
                if struct.unpack_from("<II", table, i * 48) in wanted:
                    # A file the game can no longer find in the archive is looked for as a loose file.
                    struct.pack_into("<II", table, i * 48, 0x0D15AB1E, i)
                    switched += 1
            f.seek(16)
            f.write(table)
        os.rename(pak, pak + ".original")
        os.rename(copy, pak)
        print(f"{os.path.basename(pak)}: {switched} entries switched off in the copy")


def off(game):
    for pak in archives(game):
        if os.path.exists(pak + ".original"):
            os.remove(pak)
            os.rename(pak + ".original", pak)
            print(f"{os.path.basename(pak)}: original back in place")


if __name__ == "__main__":
    on(sys.argv[2], sys.argv[3]) if sys.argv[1] == "on" else off(sys.argv[2])
