# dots.py <frames.raw> [label]: counts small isolated dots (at most 6x6 pixels) that are 40 over the median of
# the nine frames around them and were not lit the frame before; lines and larger shapes are left out.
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
        out.append(px)
    return out
dots, prev = 0, np.zeros((288, 512), bool)
for i in range(4, len(g) - 4):
    mask = (g[i] - np.median(g[i - 4:i + 5], axis=0)) > 40
    for px in components(mask):
        ys = [p[0] for p in px]; xs = [p[1] for p in px]
        if max(ys) - min(ys) < 6 and max(xs) - min(xs) < 6 and not any(prev[y, x] for y, x in px):
            dots += 1
    prev = mask
print("%s: %d dots in %d frames (%.1f per 100 frames)" % (sys.argv[2] if len(sys.argv) > 2 else sys.argv[1], dots, len(g) - 8, dots * 100 / (len(g) - 8)))
