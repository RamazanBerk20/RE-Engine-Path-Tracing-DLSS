#!/usr/bin/env python3
"""pops.py <frames.raw> [out.png]: finds objects popping in or out in a recording made with
PathTracingDLSS_RecordFrames (512x288 RGBA8 frames, one after the other).

A pop is a step: one small area changes a lot from one frame to the next, while it was calm just before and is
calm again just after, and it stays changed. Things that really move (animals, the player, the camera) change
over many frames in a row and are not counted. Prints the number of pops and the worst ones; with out.png it
also saves, for the worst ones, the frame before, the frame after and the difference."""
import subprocess
import sys

import numpy as np

W, H, B = 512, 288, 8
STEP, CALM = 2.0, 2.0  # how big a step counts, and how many times calmer its surroundings in time must be
raw = np.fromfile(sys.argv[1], dtype=np.uint8)
frames = raw[: len(raw) // (W * H * 4) * (W * H * 4)].reshape(-1, H, W, 4)[..., :3].astype(np.float32)
# The recording is the scene before the game's display mapping, so it is dark: brighten it the same way for all.
frames = np.clip(frames / 255.0 * 6.0, 0.0, 1.0) ** (1 / 2.2) * 255.0
n = len(frames)
gray = frames.mean(axis=3)


def block_diff(a, b):
    return np.abs(a - b).reshape(H // B, B, W // B, B).mean(axis=(1, 3))


d = np.stack([block_diff(gray[i], gray[i - 1]) for i in range(1, n)])  # d[i-1]: frame i-1 -> i
events = []
for i in range(2, len(d) - 3):
    calm = np.maximum(np.maximum(d[i - 1], d[i - 2]), np.maximum(d[i + 1], d[i + 2]))
    stays = block_diff(gray[i + 3], gray[i])  # index i is "frame i -> i+1": compare well after with before
    step = d[i] - CALM * calm
    # A camera cut or bump changes the whole picture: skip frames where much of it steps at once.
    if (d[i] > 8).mean() > 0.2:
        continue
    y, x = np.unravel_index(step.argmax(), step.shape)
    hits = (step > STEP) & (stays > 0.6 * d[i])
    if hits.any():
        events.append((float(step[y, x]), i + 1, int(x) * B, int(y) * B, int(hits.sum())))

events.sort(reverse=True)
print(f"{n} frames, {len(events)} frames with a pop, {sum(e[4] for e in events)} popped blocks in total")
for score, i, x, y, count in events[:10]:
    print(f"  frame {i}: step {score:.1f} at x={x} y={y} ({count} blocks)")

if len(sys.argv) > 2 and events:
    rows = []
    for score, i, x, y, count in events[:6]:
        diff = np.clip(np.abs(frames[i] - frames[i - 1]) * 4, 0, 255)
        row = np.concatenate([frames[i - 1], frames[i], diff], axis=1)
        for k in range(3):  # mark the block
            x0, y0 = x + k * W, y
            row[max(y0 - 2, 0):y0 + B + 2, max(x0 - 2, 0):x0 + B + 2][[0, -1], :] = (255, 0, 0)
            row[max(y0 - 2, 0):y0 + B + 2, max(x0 - 2, 0):x0 + B + 2][:, [0, -1]] = (255, 0, 0)
        rows.append(row)
    sheet = np.concatenate(rows, axis=0).astype(np.uint8)
    subprocess.run(["magick", "-size", f"{sheet.shape[1]}x{sheet.shape[0]}", "-depth", "8", "rgb:-", sys.argv[2]], input=sheet.tobytes())
