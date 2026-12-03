"""Helpers for RE Engine archives (.pak, 'KPKA' version 4, unencrypted table) and textures (.tex)."""
import os
import struct
import subprocess
import zlib


def murmur3_32(data: bytes, seed: int = 0xFFFFFFFF) -> int:
    c1, c2, h, n = 0xCC9E2D51, 0x1B873593, seed, len(data)
    for i in range(0, n - n % 4, 4):
        k = struct.unpack_from("<I", data, i)[0]
        k = (k * c1) & 0xFFFFFFFF
        k = ((k << 15) | (k >> 17)) & 0xFFFFFFFF
        k = (k * c2) & 0xFFFFFFFF
        h ^= k
        h = ((h << 13) | (h >> 19)) & 0xFFFFFFFF
        h = (h * 5 + 0xE6546B64) & 0xFFFFFFFF
    k, t = 0, n % 4
    tail = data[n - t:]
    if t == 3:
        k ^= tail[2] << 16
    if t >= 2:
        k ^= tail[1] << 8
    if t >= 1:
        k ^= tail[0]
        k = (k * c1) & 0xFFFFFFFF
        k = ((k << 15) | (k >> 17)) & 0xFFFFFFFF
        k = (k * c2) & 0xFFFFFFFF
        h ^= k
    h ^= n
    h ^= h >> 16
    h = (h * 0x85EBCA6B) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * 0xC2B2AE35) & 0xFFFFFFFF
    h ^= h >> 16
    return h


def path_hashes(path: str) -> tuple[int, int]:
    """The two hashes an archive stores for a file path such as natives/STM/props/textures/x.tex.35."""
    return murmur3_32(path.lower().encode("utf-16-le")), murmur3_32(path.upper().encode("utf-16-le"))


class Pak:
    def __init__(self, path: str):
        self.path = path
        with open(path, "rb") as f:
            magic, major, minor, feature, count, _ = struct.unpack("<4sBBHII", f.read(16))
            assert magic == b"KPKA" and major == 4 and feature == 0, "unsupported archive"
            table = f.read(count * 48)
        self.entries = {}
        for i in range(count):
            lower, upper, offset, stored, size, attributes, _ = struct.unpack_from("<IIQQQQQ", table, i * 48)
            self.entries[(lower, upper)] = (offset, stored, size, attributes & 0xF)

    def find(self, path: str):
        return self.entries.get(path_hashes(path))

    def read(self, entry, limit: int | None = None) -> bytes:
        offset, stored, size, compression = entry
        with open(self.path, "rb") as f:
            f.seek(offset)
            data = f.read(stored)
        if compression == 1:
            data = zlib.decompress(data, -15)
        elif compression == 2:
            data = subprocess.run(["zstd", "-d", "-c", "-q"], input=data, capture_output=True, check=True).stdout
        return data if limit is None else data[:limit]
