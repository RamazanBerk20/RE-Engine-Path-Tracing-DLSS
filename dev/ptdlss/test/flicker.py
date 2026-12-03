#!/usr/bin/env python3
"""flicker.py <frames.raw> [out.png]: how much a still-camera recording flickers.

With the camera standing still, a pixel that jumps back and forth from frame to frame is flicker; one that
drifts slowly (swaying plants, the breathing player) is not. Per 8x8 block: the mean frame-to-frame change
minus the change over a longer stretch divided by its length. Prints the share of flickering blocks and the
mean strength; out.png is a map (bright = flickers) next to the first frame."""
import subprocess
import sys

import numpy as np

W, H, B = 512, 288, 8
raw = np.memmap(sys.argv[1], dtype=np.uint8, mode="r")
frames = raw[: len(raw) // (W * H * 4) * (W * H * 4)].reshape(-1, H, W, 4)
gray = np.clip(frames[..., :3].astype(np.float32).mean(axis=3) / 255.0 * 6.0, 0.0, 1.0) ** (1 / 2.2) * 255.0
n = len(gray)
fast = np.abs(np.diff(gray, axis=0)).mean(axis=0)                 # change from one frame to the next
slow = np.abs(gray[8:] - gray[:-8]).mean(axis=0) / 8.0            # drift per frame over 8 frames
flicker = np.clip(fast - 2.0 * slow, 0, None).reshape(H // B, B, W // B, B).mean(axis=(1, 3))
print(f"{n} frames: {100 * (flicker > 1.0).mean():.1f}% of the picture flickers, mean strength {flicker.mean():.3f}, worst {flicker.max():.1f}")
if len(sys.argv) > 2:
    first = np.clip(frames[0][..., :3].astype(np.float32) / 255.0 * 6.0, 0, 1) ** (1 / 2.2) * 255.0
    heat = np.repeat(np.repeat(np.clip(flicker * 40, 0, 255), B, axis=0), B, axis=1)
    sheet = np.concatenate([first, np.stack([heat] * 3, axis=2)], axis=1).astype(np.uint8)
    subprocess.run(["magick", "-size", f"{sheet.shape[1]}x{sheet.shape[0]}", "-depth", "8", "rgb:-", sys.argv[2]], input=sheet.tobytes())
