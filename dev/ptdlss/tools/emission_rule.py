# emission_rule.py <file.ll>...: prototype of the mod's path tracing shader patch (the mod does the same in C++).
# Finds where a bounce hit adds its surface's emission to the path (twice, in the engine) and turns it into 0.
# %e0..%e2 are phis that are 0.0 on their first edge (no emissive material). Two shapes:
#   A (RE7, RE2, RE3): %a = fmul fast float %e0, %t0   x3 in a row, each product used twice or more -> %e = 0
#   B (RE4):           %d = fmul fast float %e0, 2.000000e+00 then %a = fmul fast float %d, %t0, x3 -> the 2.0 = 0
# A tracer has exactly one A site or exactly three B sites. RE Village's tracer adds the emission once (no match).
# Lights reach every point through the tracer's own light sampling; an emissive mesh hit by a bounce ray (a
# bulb's glass) was counted on top of its light, twice, and is the source of the white dots.
import re, sys

FMUL = re.compile(r"^  (%\w+) = fmul fast float (%\w+), (%\w+)$")


DOUBLE = re.compile(r"^  (%\w+) = fmul fast float (%\w+), 2\.000000e\+00$")


def patch(lines):
    text = "\n".join(lines)
    first_zero = set(re.findall(r"^  (%\w+) = phi float \[ 0\.000000e\+00, %\w+ \], \[ %\w+, %\w+ \]$", text, re.M))
    uses = lambda name: len(re.findall(re.escape(name) + r"(?=[,\s)\]]|$)", text)) - 1
    a = [i for i in range(len(lines) - 2)
         if all((m := FMUL.match(lines[i + k])) and m.group(2) in first_zero and uses(m.group(1)) >= 2 for k in range(3))]
    b = [i for i in range(len(lines) - 1)
         if (m := DOUBLE.match(lines[i])) and m.group(2) in first_zero and (n := FMUL.match(lines[i + 1])) and n.group(2) == m.group(1)]
    if len(a) == 1 and not b:
        for i in range(a[0], a[0] + 3):
            m = FMUL.match(lines[i])
            lines[i] = "  %s = fmul fast float 0.000000e+00, %s" % (m.group(1), m.group(3))
        return [a[0]]
    if not a and len(b) == 3:
        for i in b:
            m = DOUBLE.match(lines[i])
            lines[i] = "  %s = fmul fast float %s, 0.000000e+00" % (m.group(1), m.group(2))
        return b
    return []


if __name__ == "__main__":
    for path in sys.argv[1:]:
        lines = open(path, encoding="latin-1").read().split("\n")
        text = "\n".join(lines)
        sites = patch(lines)
        spp = re.findall(r"icmp eq i32 %\w+, (\d+)\n  br i1 %\w+, label %\w+, label %\w+\n\n; <label>:\w+ +; preds = %\w+\n  %\w+ = fmul fast float %\w+, (5\.000000e-01|2\.500000e-01)", text)
        threads = re.search(r"NumThreads=\((\d+,\d+,\d+)\)", text)
        names = [n for n in ("RTLightParameterSRV", "Result", "Scramble", "CubemapSRV") if n in text]
        print("%s sites %d threads %s spp %s has %s" % (path.split("/")[-1], len(sites), threads.group(1) if threads else "?", spp[:1], ",".join(names)))
        if len(sys.argv) == 2 or "--write" in sys.argv:
            pass
