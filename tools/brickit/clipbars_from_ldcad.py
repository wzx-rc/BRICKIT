"""BrickIt - the bars and the clips of the LDCad shadow library, for the parts of the full library.

Found by the build driver (Wzx 29/11/2026, BrickAutoBuild.cpp): a bar had nothing to hold it, a clip nothing to take
a bar; the conversion of the library typed a bar (a male cylinder of radius 4) as a Technic pin and dropped the clips
and bar holders (the female cylinders of radius 4). This script reads them for every part and writes
assets/brickit/clipbars.json: {part: [[kind, axis, x, y, z, length], ...]} in the frame of the BrickIt part (cm, the
LDraw part turned 180 degrees around X, origin at its minimum corner: info.ldrawOrigin of the full index).
kind 1: a bar (male), 0: a clip or a bar hole (female); axis 0 x, 1 y, 2 z; (x, y, z) the middle.
The library (Library.cpp applyClipBars) puts voxels along them: CONN_BAR on the bars, CONN_BARHOLE in the clips.

As LDCad does, the snaps of a part are those of its shadow file and of the shadow files of every file its geometry uses
(the LDraw sub-files: the hollow stud stud2.dat holds a bar hole, Wzx 30/11/2026: « pareil pour clip et barre », the
second pass), plus SNAP_INCL. A cylinder of several sections keeps its sections of radius 4 (a round plate with an open
stud: radius 6 then 4).

usage: python clipbars_from_ldcad.py <LDCadShadowLibrary dir> <LDraw dir> <full library index.json> <out clipbars.json>
"""
import functools
import json
import os
import re
import sys

LDU = 0.04
SHADOW = LDRAW = ""


def attrs(line):
    return dict(re.findall(r"\[(\w+)=([^\]]*)\]", line))


def mat_mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def mat_vec(a, v):
    return [sum(a[i][k] * v[k] for k in range(3)) for i in range(3)]


def ori_of(at):
    if "ori" not in at:
        return [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
    n = [float(x) for x in at["ori"].split()]
    return [n[0:3], n[3:6], n[6:9]]


def pos_of(at):
    return [float(x) for x in at["pos"].split()] if "pos" in at else [0.0, 0.0, 0.0]


def grid_offsets(g):
    try:
        return _grid_offsets(g)
    except (ValueError, IndexError):   # (a grid this reader does not know: its first position only)
        return [(0.0, 0.0)]


def _grid_offsets(g):
    if not g:
        return [(0.0, 0.0)]
    t = g.split()
    i = 0
    def axis():
        nonlocal i
        c = False
        if t[i] == "C":
            c = True
            i += 1
        n = int(float(t[i]))
        i += 1
        return c, n
    (cx, nx), (cz, nz) = axis(), axis()
    sx, sz = float(t[i]), float(t[i + 1])
    out = []
    for a in range(nx):
        for b in range(nz):
            out.append(((a - (nx - 1) / 2 if cx else a) * sx, (b - (nz - 1) / 2 if cz else b) * sz))
    return out


def find(base, name):
    name = name.replace("\\", "/").lower()
    for sub in ("parts", "parts/s", "p", "p/48", "p/8"):
        p = os.path.join(base, sub, name)
        if os.path.isfile(p):
            return p
    return None


@functools.lru_cache(None)
def shadow_cyls(name, depth=0):
    """the bar sections of a shadow file in its own frame: ((x, y, z) middle, direction, length, male)"""
    out = []
    path = find(SHADOW, name)
    if not path or depth > 6:
        return tuple(out)
    I = [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if "!LDCAD" not in line or line.lstrip().startswith("0 //"):
                continue
            at = attrs(line)
            if "SNAP_CYL" in line or "SNAP_CLP" in line:
                if "SNAP_CYL" in line:
                    secs = at.get("secs", "").split()
                    shapes, radii, lens = secs[0::3], [float(x) for x in secs[1::3]], [float(x) for x in secs[2::3]]
                    if not shapes or "A" in shapes:
                        continue
                    male = at.get("gender", "M").upper().startswith("M")
                    total = sum(lens)
                    # the sections of radius 4 (a bar, a bar hole), from the start of the cylinder
                    parts, s0 = [], 0.0
                    for sh, r, ln in zip(shapes, radii, lens):
                        if sh == "R" and 3.5 <= r <= 4.5:
                            parts.append((s0, s0 + ln))
                        s0 += ln
                    if not parts:
                        continue
                    if male and len(parts) != len(shapes):   # (a male with other sections: a pin, a stud; not a bar)
                        continue
                    centered = at.get("center", "false").lower() == "true"
                    segs = [((a + b) / 2 - (total / 2 if centered else 0), b - a) for a, b in parts]
                else:   # a clip: around a bar of radius 4
                    male = False
                    ln = float(at.get("length", "8"))
                    centered = at.get("center", "false").lower() == "true"
                    segs = [(0.0 if centered else ln / 2, ln)]
                o = ori_of(at)
                d = mat_vec(o, [0, -1, 0])   # (LDCad cylinders run along -Y from their position)
                for gx, gz in grid_offsets(at.get("grid", "")):
                    p0 = [pos_of(at)[i] + v for i, v in enumerate(mat_vec(o, [gx, 0, gz]))]
                    for mid, ln in segs:
                        out.append((tuple(p0[i] + d[i] * mid for i in range(3)), tuple(d), ln, male))
            elif "SNAP_INCL" in line and "ref" in at:
                o = ori_of(at)
                for gx, gz in grid_offsets(at.get("grid", "")):
                    p0 = [pos_of(at)[i] + v for i, v in enumerate(mat_vec(o, [gx, 0, gz]))]
                    for c, d, ln, male in shadow_cyls(at["ref"].lower(), depth + 1):
                        out.append((tuple(p0[i] + v for i, v in enumerate(mat_vec(o, c))), tuple(mat_vec(o, d)), ln, male))
    return tuple(out)


@functools.lru_cache(None)
def subfiles(name):
    """the type-1 references of an LDraw file: (matrix, position, file)"""
    out = []
    path = find(LDRAW, name)
    if not path:
        return tuple(out)
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            s = line.split()
            if len(s) >= 15 and s[0] == "1":
                v = [float(x) for x in s[2:14]]
                out.append(((tuple(v[3:6]), tuple(v[6:9]), tuple(v[9:12])), tuple(v[0:3]), " ".join(s[14:]).lower()))
    return tuple(out)


@functools.lru_cache(None)
def part_cyls(name, depth=0):
    """the bar sections of an LDraw file and of all it uses, in its frame"""
    out = list(shadow_cyls(name))
    if depth < 8:
        for m, t, ref in subfiles(name):
            M = [list(m[0]), list(m[1]), list(m[2])]
            for c, d, ln, male in part_cyls(ref, depth + 1):
                out.append((tuple(t[i] + v for i, v in enumerate(mat_vec(M, c))), tuple(mat_vec(M, d)), ln, male))
    return tuple(out)


def main():
    global SHADOW, LDRAW
    SHADOW, LDRAW, index_path, out_path = sys.argv[1:5]
    with open(index_path, encoding="utf-8") as f:
        index = json.load(f)
    origin = {}
    for p in index["parts"]:
        o = (p.get("info") or {}).get("ldrawOrigin")
        if o:
            origin[p["name"]] = o
    table = {}
    skipped = bars = holes = 0
    for name in sorted(origin):
        rows = []
        for p, d, length, male in part_cyls(name + ".dat"):
            ax = max(range(3), key=lambda i: abs(d[i]))
            if abs(abs(d[ax]) - 1) > 1e-3:   # (an axis on a slant: not handled by the voxels)
                skipped += 1
                continue
            o = origin[name]
            c = [o[0] + p[0] * LDU, o[1] - p[1] * LDU, o[2] - p[2] * LDU]
            row = [1 if male else 0, ax] + [round(v, 4) for v in c] + [round(length * LDU, 4)]
            if row not in rows:
                rows.append(row)
                bars += male
                holes += not male
        if rows:
            table[name] = rows
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("{\n" + ",\n".join('  "%s": %s' % (k, json.dumps(v)) for k, v in table.items()) + "\n}\n")
    print("%d parts: %d bars, %d clips / bar holes, %d slanted left out" % (len(table), bars, holes, skipped))


if __name__ == "__main__":
    sys.setrecursionlimit(10000)
    main()
