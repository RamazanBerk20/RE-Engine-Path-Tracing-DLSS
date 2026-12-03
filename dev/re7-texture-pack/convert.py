#!/usr/bin/env python3
"""Converts a texture pack made for an old RE Engine build (texture header version 10) into what the current
Resident Evil 7 build reads (header version 35).

    convert.py <game folder> <pack's natives/STM folder> <output mod folder> [--only <text>]

What is wrong with such a pack: its files are named .tex.35 but still have the version 10 header inside, and
there is one file per texture. The current game expects the version 35 header, and for most textures two
files: the full image under natives/STM/streaming/ and a quarter-size copy under natives/STM/, marked as a
pair by a flag in the header. Given the old files the game waits forever on a black screen at boot.

The image data is not touched: only headers are rebuilt and the smaller copy is cut from the mip levels the
pack already contains. Flags and colour space are taken from the game's own version of each texture, read
from the game's archive (the archive is only read).

Self-check: `convert.py --self-test` converts a tiny made-up texture and checks the result.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from repak import Pak  # noqa: E402

OLD_HEADER, NEW_HEADER = 0x20, 0x28
BC7_UNORM, BC7_UNORM_SRGB = 98, 99


def parse_old(data: bytes):
    """Width, height, format and the mip levels (pitch, bytes) of a version 10 texture with one image."""
    magic, version, width, height, depth, mips, images, fmt = struct.unpack_from("<4sIHHHBBI", data, 0)
    if magic != b"TEX\x00" or version != 10 or images != 1 or depth != 1 or mips == 0:
        raise ValueError(f"not a single-image version 10 texture (version {version}, images {images}, depth {depth})")
    levels = []
    for i in range(mips):
        offset, pitch, size = struct.unpack_from("<QII", data, OLD_HEADER + i * 16)
        if offset + size > len(data):
            raise ValueError("mip level outside the file")
        levels.append((pitch, data[offset:offset + size]))
    return width, height, fmt, levels


def build_new(width: int, height: int, fmt: int, flags: bytes, levels) -> bytes:
    """A version 35 texture with one image. `flags` are the four bytes at 0x1C."""
    header = struct.pack("<4sIHHHBBIiI", b"TEX\x00", 35, width, height, 1, 1, len(levels) * 16, fmt, -1, 0) + flags + bytes(8)
    assert len(header) == NEW_HEADER
    offset = NEW_HEADER + len(levels) * 16
    table = b""
    for pitch, level in levels:
        table += struct.pack("<QII", offset, pitch, len(level))
        offset += len(level)
    return header + table + b"".join(level for _, level in levels)


def convert(data: bytes, original_streaming_header: bytes | None):
    """(full texture, quarter-size partner or None). Without a streaming original the texture stands alone."""
    width, height, fmt, levels = parse_old(data)
    flags = bytes([0x80, 0x05, 0, 0])  # what the game's colour textures carry

    if original_streaming_header is not None:
        flags = bytes(original_streaming_header[0x1C:0x20])
        original_format = struct.unpack_from("<I", original_streaming_header, 0x10)[0]
        # Same compressed data either way; the game decides whether it is read as sRGB.
        if {fmt, original_format} == {BC7_UNORM, BC7_UNORM_SRGB}:
            fmt = original_format

    full = build_new(width, height, fmt, flags, levels)

    if original_streaming_header is None or len(levels) <= 2 or width % 4 or height % 4:
        return full, None

    # The partner is two mip levels smaller and has the lowest flag bit set: "the rest is in streaming/".
    partner = build_new(width // 4, height // 4, fmt, bytes([flags[0] | 0x01]) + flags[1:], levels[2:])
    return full, partner


def self_test():
    levels = [(16, bytes([1]) * 256), (8, bytes([2]) * 64), (4, bytes([3]) * 16), (4, bytes([4]) * 16)]
    old = struct.pack("<4sIHHHBBIiII", b"TEX\x00", 10, 16, 16, 1, 4, 1, BC7_UNORM, -1, 0, 0)
    offset = OLD_HEADER + 4 * 16
    for pitch, level in levels:
        old += struct.pack("<QII", offset, pitch, len(level))
        offset += len(level)
    old += b"".join(level for _, level in levels)
    original = bytearray(0x28)
    struct.pack_into("<I", original, 0x10, BC7_UNORM_SRGB)
    original[0x1C:0x20] = bytes([0x80, 0x05, 0, 0])
    full, partner = convert(old, bytes(original))
    assert struct.unpack_from("<4sIHH", full) == (b"TEX\x00", 35, 16, 16) and full[0x0E] == 1 and full[0x0F] == 0x40
    assert struct.unpack_from("<I", full, 0x10)[0] == BC7_UNORM_SRGB and full[0x1C] == 0x80
    assert struct.unpack_from("<QII", full, NEW_HEADER) == (NEW_HEADER + 0x40, 16, 256) and full.endswith(bytes([4]) * 16)
    assert len(full) == len(old) + 8
    assert struct.unpack_from("<HH", partner, 8) == (4, 4) and partner[0x0F] == 0x20 and partner[0x1C] == 0x81
    assert partner[NEW_HEADER + 0x20:] == bytes([3]) * 16 + bytes([4]) * 16
    assert convert(old, None)[1] is None
    print("self-test passed")


def main():
    if "--self-test" in sys.argv:
        return self_test()
    game, source, output = sys.argv[1:4]
    only = sys.argv[sys.argv.index("--only") + 1] if "--only" in sys.argv else None
    # The main archive and the downloadable chapters' archives.
    paks = [Pak(os.path.join(game, "re_chunk_000.pak"))]
    dlc = os.path.join(game, "dlc")
    paks += [Pak(os.path.join(dlc, name)) for name in sorted(os.listdir(dlc)) if name.endswith(".pak")] if os.path.isdir(dlc) else []

    def original_streaming_header(relative):
        for pak in paks:
            if entry := pak.find("natives/STM/streaming/" + relative):
                return pak.read(entry, 0x28)
        return None

    pairs = alone = skipped = 0
    for folder, _, names in os.walk(source):
        for name in sorted(names):
            relative = os.path.relpath(os.path.join(folder, name), source).replace(os.sep, "/")
            if not name.endswith(".tex.35") or relative.startswith("streaming/") or (only and only not in name):
                continue
            with open(os.path.join(folder, name), "rb") as f:
                data = f.read()
            try:
                full, partner = convert(data, original_streaming_header(relative))
            except ValueError as error:
                print(f"skipped {relative}: {error}")
                skipped += 1
                continue
            targets = {("streaming/" if partner else "") + relative: full}
            if partner:
                targets[relative] = partner
                pairs += 1
            else:
                alone += 1
            for target, content in targets.items():
                path = os.path.join(output, "natives", "STM", target)
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with open(path, "wb") as f:
                    f.write(content)
    print(f"{pairs} textures written as a streaming pair, {alone} as a single file, {skipped} skipped")


if __name__ == "__main__":
    main()
