# spots.py <frames.raw> [label]: counts spots that light up for a moment (path tracing fireflies spread by bloom)
# in a recording from PathTracingDLSS_RecordFrames. Needs a still camera: anything that moves counts too.
import sys, numpy as np
d = np.fromfile(sys.argv[1], np.uint8).reshape(-1, 288, 512, 4)[..., :3].astype(np.float32).mean(axis=3)
events, peaks, previous = 0, [], set()
for i in range(4, len(d) - 4):
    # 8x8 blocks well above the median of the nine frames around them; a block lit in the last frame is the same spot
    blocks = (d[i] - np.median(d[i - 4:i + 5], axis=0)).reshape(36, 8, 64, 8).max(axis=(1, 3))
    lit = set(map(tuple, np.argwhere(blocks > 20)))
    if lit - previous:
        events += 1
        peaks.append(round(float(blocks.max())))
    previous = lit
print("%s: %d frames, %d spot events, frame brightness %.1f, brightest %s" % (sys.argv[2] if len(sys.argv) > 2 else sys.argv[1], len(d), events, d.mean(), sorted(peaks)[-5:]))
