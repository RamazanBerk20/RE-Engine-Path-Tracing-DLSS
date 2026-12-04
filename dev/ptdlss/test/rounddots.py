# rounddots.py <frames.raw> [label]: counts round, isolated dots that light up for a moment (path tracing samples Ray
# Reconstruction holds), and leaves out bright edges that flicker or creep across pixels, which every mode has.
# A dot: pixels 40 over the median of the nine frames around them, at most 8x8, not stretched along a line
# (principal axes within 2:1), peak at least 60 over the median, not lit the frame before.
import sys, numpy as np
from collections import deque
g = np.fromfile(sys.argv[1], np.uint8).reshape(-1, 288, 512, 4)[..., :3].astype(np.float32).mean(axis=3)
def components(mask):
    seen = np.zeros_like(mask); out = []
    for y, x in zip(*np.nonzero(mask)):
        if seen[y, x]: continue
        q = deque([(y, x)]); seen[y, x] = True; px = []
        while q:
            cy, cx = q.popleft(); px.append((cy, cx))
            for dy in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    ny, nx = cy + dy, cx + dx
                    if 0 <= ny < mask.shape[0] and 0 <= nx < mask.shape[1] and mask[ny, nx] and not seen[ny, nx]:
                        seen[ny, nx] = True; q.append((ny, nx))
        out.append(np.array(px))
    return out
dots, prev = 0, np.zeros((288, 512), bool)
for i in range(4, len(g) - 4):
    diff = g[i] - np.median(g[i - 4:i + 5], axis=0)
    mask = diff > 40
    for px in components(mask):
        ys, xs = px[:, 0], px[:, 1]
        if np.ptp(ys) >= 8 or np.ptp(xs) >= 8 or len(px) < 2 or prev[ys, xs].any() or diff[ys, xs].max() < 60:
            continue
        cov = np.cov(np.stack([ys, xs]).astype(float)) if len(px) > 2 else np.eye(2)
        ev = np.sort(np.linalg.eigvalsh(cov + 1e-3 * np.eye(2)))
        if ev[1] / ev[0] <= 4.0:  # axes within 2:1
            dots += 1
    prev = mask
print("%s: %d round dots in %d frames (%.1f per 100 frames)" % (sys.argv[2] if len(sys.argv) > 2 else sys.argv[1], dots, len(g) - 8, dots * 100 / (len(g) - 8)))
