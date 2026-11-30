"""BrickIt - where a tyre sits on its wheel, read from the wheel + tyre assemblies of LDraw (the files cNN that hold one
wheel and one tyre: 66727c01 = 66727 + 18977 ...).

Wzx 30/11/2026 (« lance une passe de vérification pour le même souci sur toutes les jantes »): the snap put the centre
of a tyre on the centre of the box of its wheel; 22 of the 112 assemblies of LDraw are off that way (up to 0.36 cm: a
hub that sticks out on one side moves the centre of the box). The rim of a wheel is now the centre of its tyre in the
assemblies of LDraw; a wheel that has none keeps the centre of its box.

writes assets/brickit/rims.json: {wheel: [[x, y, z], ...]} (a wheel that takes several tyres at different places, as
3482: one rim per place, the tyre takes the one nearest to the mouse) in the frame of the BrickIt part (cm, the LDraw part turned 180
degrees around X, origin at its minimum corner: info.ldrawOrigin of the full index), and prints the check: for every
assembly, the tyre on the rim of its wheel as the library will put it.

usage: python rims_from_ldraw.py <LDraw dir> <full library index.json> <out rims.json>
"""
import functools
import glob
import json
import os
import sys

LDU = 0.04
LDRAW = ""


def find(name):
    name = name.replace("\\", "/").lower()
    for sub in ("parts", "parts/s", "p", "p/48", "p/8"):
        p = os.path.join(LDRAW, sub, name)
        if os.path.isfile(p):
            return p
    return None


@functools.lru_cache(None)
def title(name):
    p = find(name)
    if not p:
        return ""
    with open(p, encoding="utf-8", errors="replace") as f:
        return f.readline()[2:].strip().lstrip("~_|=")


def kind(name):
    t = title(name)
    if t.startswith(("Tyre", "Tire")):
        return "tyre"
    if t.startswith("Wheel") and not any(w in t for w in ("Arch", "Cover", "Holder", "Bearing", "Hub")):
        return "wheel"
    return None


@functools.lru_cache(None)
def bbox(name, depth=0):
    p = find(name)
    lo, hi = [1e30] * 3, [-1e30] * 3
    if not p or depth > 12:
        return lo, hi
    with open(p, encoding="utf-8", errors="replace") as f:
        for line in f:
            s = line.split()
            if not s:
                continue
            if s[0] == "1" and len(s) >= 15:
                v = [float(x) for x in s[2:14]]
                a, b = bbox(" ".join(s[14:]).lower(), depth + 1)
                if a[0] > b[0]:
                    continue
                for cx in (a[0], b[0]):
                    for cy in (a[1], b[1]):
                        for cz in (a[2], b[2]):
                            q = [v[0] + v[3] * cx + v[4] * cy + v[5] * cz, v[1] + v[6] * cx + v[7] * cy + v[8] * cz, v[2] + v[9] * cx + v[10] * cy + v[11] * cz]
                            for i in range(3):
                                lo[i], hi[i] = min(lo[i], q[i]), max(hi[i], q[i])
            elif s[0] in ("3", "4"):
                n = int(s[0])
                v = [float(x) for x in s[2:2 + 3 * n]]
                for k in range(n):
                    for i in range(3):
                        lo[i], hi[i] = min(lo[i], v[k * 3 + i]), max(hi[i], v[k * 3 + i])
    return lo, hi


def centre(name):
    lo, hi = bbox(name)
    return [(a + b) / 2 for a, b in zip(lo, hi)]


def main():
    global LDRAW
    LDRAW, index_path, out_path = sys.argv[1:4]
    with open(index_path, encoding="utf-8") as f:
        index = json.load(f)
    origin = {p["name"]: p["info"]["ldrawOrigin"] for p in index["parts"] if (p.get("info") or {}).get("ldrawOrigin")}
    rims, seen = {}, []
    for f in sorted(glob.glob(os.path.join(LDRAW, "parts", "*.dat"))):
        refs = []
        with open(f, encoding="utf-8", errors="replace") as fh:
            for line in fh:
                s = line.split()
                if len(s) >= 15 and s[0] == "1":
                    refs.append(([float(x) for x in s[2:14]], " ".join(s[14:]).lower()))
        if len(refs) < 2:
            continue
        ws = [r for r in refs if kind(r[1]) == "wheel"]
        ts = [r for r in refs if kind(r[1]) == "tyre"]
        if len(ws) != 1 or len(ts) != 1:
            continue
        (wm, wn), (tm, tn) = ws[0], ts[0]
        tc = centre(tn)
        # the centre of the tyre in the assembly, then in the frame of the wheel (its matrix is a rotation)
        p = [tm[0] + tm[3] * tc[0] + tm[4] * tc[1] + tm[5] * tc[2], tm[1] + tm[6] * tc[0] + tm[7] * tc[1] + tm[8] * tc[2], tm[2] + tm[9] * tc[0] + tm[10] * tc[1] + tm[11] * tc[2]]
        d = [p[0] - wm[0], p[1] - wm[1], p[2] - wm[2]]
        loc = [wm[3] * d[0] + wm[6] * d[1] + wm[9] * d[2], wm[4] * d[0] + wm[7] * d[1] + wm[10] * d[2], wm[5] * d[0] + wm[8] * d[1] + wm[11] * d[2]]
        w = wn[:-4]
        seen.append((os.path.basename(f)[:-4], w, tn[:-4], loc))
        if w in origin:   # (a wheel that takes several tyres at different places: one rim per place)
            o = origin[w]
            q = [round(o[0] + loc[0] * LDU, 4), round(o[1] - loc[1] * LDU, 4), round(o[2] - loc[2] * LDU, 4)]
            lst = rims.setdefault(w, [])
            if all(sum((a - b) ** 2 for a, b in zip(q, r)) ** 0.5 > 0.5 * LDU for r in lst):
                lst.append(q)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("{\n" + ",\n".join('  "%s": %s' % (k, json.dumps(v)) for k, v in sorted(rims.items())) + "\n}\n")
    # the check: each assembly as the library will put it (the tyre centre on the rim of its wheel)
    ok, off = 0, []
    for asm, w, t, loc in seen:
        if w not in rims:
            continue
        o = origin[w]
        e = 1e9
        for r in rims[w]:
            rl = [(r[0] - o[0]) / LDU, -(r[1] - o[1]) / LDU, -(r[2] - o[2]) / LDU]
            e = min(e, sum((a - b) ** 2 for a, b in zip(rl, loc)) ** 0.5)
        if e <= 0.5:
            ok += 1
        else:
            off.append("%s: %s + %s %.1f LDU off" % (asm, w, t, e))
    print("%d wheels with their rims from LDraw; %d assemblies checked: %d right, %d off" % (len(rims), ok + len(off), ok, len(off)))
    for l in off:
        print("  " + l)


if __name__ == "__main__":
    main()
