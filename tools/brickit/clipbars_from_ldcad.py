"""BrickIt - the bars and the clips of the LDCad shadow library, for the parts of the full library.

Found by the build driver (Wzx 29/11/2026, BrickAutoBuild.cpp): a bar had nothing to hold it, a clip nothing to take
a bar; the conversion of the library typed a bar (a male cylinder of radius 4) as a Technic pin and dropped the clips
and bar holders (the female cylinders of radius 4). This script reads them for every part (and the sub-files included
with SNAP_INCL) and writes assets/brickit/clipbars.json: {part: [[kind, axis, x, y, z, length], ...]} in the frame of
the BrickIt part (cm, the LDraw part turned 180 degrees around X, origin at its minimum corner: info.ldrawOrigin of the
full index). kind 1: a bar (male), 0: a clip or a bar holder (female); axis 0 x, 1 y, 2 z; (x, y, z) the middle.
The library (Library.cpp applyClipBars) puts voxels along them: CONN_BAR on the bars, CONN_BARHOLE in the clips.

usage: python clipbars_from_ldcad.py <LDCadShadowLibrary dir> <full library index.json> <out clipbars.json>
"""
import json
import os
import re
import sys

LDU = 0.04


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


def cylinders(lib, name, ori, pos, depth=0):
    """the bars and the bar holes of a shadow file: (middle, axis direction, length, male) in LDraw units of the part"""
    out = []
    if depth > 6:
        return out
    path = None
    for sub in ("parts", os.path.join("parts", "s"), "p"):
        p = os.path.join(lib, sub, name)
        if os.path.isfile(p):
            path = p
            break
    if not path:
        return out
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if "!LDCAD" not in line:
                continue
            at = attrs(line)
            if "SNAP_CYL" in line or "SNAP_CLP" in line:
                if "SNAP_CYL" in line:
                    secs = at.get("secs", "").split()
                    shapes = secs[0::3]
                    radii = [float(x) for x in secs[1::3]]
                    lens = [float(x) for x in secs[2::3]]
                    # a bar: round all along, radius 4 (no axle, no pin collar); a bar hole: the same, female
                    if not shapes or any(s != "R" for s in shapes) or max(radii) > 4.5 or min(radii) < 3.5:
                        continue
                    length = sum(lens)
                    male = at.get("gender", "M").upper().startswith("M")
                    centered = at.get("center", "false").lower() == "true"
                else:   # a clip: around a bar of radius 4
                    length = float(at.get("length", "8"))
                    male = False
                    centered = at.get("center", "false").lower() == "true"
                o0 = mat_mul(ori, ori_of(at))
                for gx, gz in grid_offsets(at.get("grid", "")):
                    lp = pos_of(at)
                    lp = [lp[i] + v for i, v in enumerate(mat_vec(ori_of(at), [gx, 0, gz]))]
                    p = [pos[i] + v for i, v in enumerate(mat_vec(ori, lp))]
                    d = mat_vec(o0, [0, 1, 0])
                    if not centered:   # (LDCad cylinders run along -Y from their position)
                        p = [p[i] - d[i] * length * 0.5 for i in range(3)]
                    out.append((p, d, length, male))
            elif "SNAP_INCL" in line and "ref" in at:
                o = mat_mul(ori, ori_of(at))
                for gx, gz in grid_offsets(at.get("grid", "")):
                    lp = pos_of(at)
                    lp = [lp[i] + v for i, v in enumerate(mat_vec(ori_of(at), [gx, 0, gz]))]
                    p = [pos[i] + v for i, v in enumerate(mat_vec(ori, lp))]
                    out += cylinders(lib, at["ref"], o, p, depth + 1)
    return out


def main():
    lib, index_path, out_path = sys.argv[1], sys.argv[2], sys.argv[3]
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
        cs = cylinders(lib, name + ".dat", [[1, 0, 0], [0, 1, 0], [0, 0, 1]], [0, 0, 0])
        rows = []
        for p, d, length, male in cs:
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
    main()
