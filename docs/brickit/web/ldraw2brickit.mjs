// LDraw -> BrickIt library converter (prototype).
// Reads LDraw .dat parts + LDCad shadow library snap metas, outputs BrickIt's __VP3D_LIB parts + binary buffer.
// Units: 1 LDU = 0.04 cm (stud pitch 20 LDU = 0.8 cm, plate 8 LDU = 0.32 cm). Axes: BrickIt (x, y, z) = (x, -y, -z) * 0.04.
import fs from "node:fs";
import path from "node:path";

const LDRAW = process.env.LDRAW || "/home/claude/dl/ldraw-parts-library/complete/ldraw";
const SHADOW = process.env.SHADOW || "/home/claude/dl/LDCadShadowLibrary";
const LDU = 0.04;
const HIRES = process.env.HIRES === "1";   // use p/48 primitives when they exist

// ---------------------------------------------------------------- file lookup
const fileCache = new Map();
function findFile(name) {
  const n = name.replace(/\\/g, "/").toLowerCase();
  const cands = [];
  if (HIRES && !n.includes("/")) cands.push("p/48/" + n);
  cands.push("parts/" + n, "p/" + n, n);
  for (const c of cands) {
    const full = path.join(LDRAW, c);
    if (fs.existsSync(full)) return { rel: c, full };
  }
  return null;
}
function readLines(full) {
  return fs.readFileSync(full, "latin1").split(/\r?\n/);
}

// ---------------------------------------------------------------- shadow snaps
function parseBrackets(s) {
  const o = {};
  for (const m of s.matchAll(/\[([^=\]]+)=([^\]]*)\]/g)) o[m[1].trim().toLowerCase()] = m[2].trim();
  return o;
}
const shadowCache = new Map();
function shadowOf(rel) {
  if (shadowCache.has(rel)) return shadowCache.get(rel);
  let rel2 = rel.replace(/^p\/48\//, "p/");
  const full = path.join(SHADOW, rel2);
  const res = { snaps: [], incl: [], clear: [] };
  if (fs.existsSync(full)) {
    for (const line of readLines(full)) {
      const m = line.match(/^\s*0\s+!LDCAD\s+(SNAP_\w+)\s*(.*)$/);
      if (!m) continue;
      const kind = m[1], a = parseBrackets(m[2]);
      if (kind === "SNAP_CLEAR") res.clear.push(a.id || "*");
      else if (kind === "SNAP_INCL") res.incl.push(a);
      else res.snaps.push({ kind, a });
    }
  }
  shadowCache.set(rel, res);
  return res;
}

// ---------------------------------------------------------------- math (3x4 matrices as [a b c d e f g h i x y z])
const IDENT = [1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0];
function mul(A, B) {   // A * B (apply B first)
  const r = new Array(12);
  for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) r[i * 3 + j] = A[i * 3] * B[j] + A[i * 3 + 1] * B[3 + j] + A[i * 3 + 2] * B[6 + j];
  for (let i = 0; i < 3; i++) r[9 + i] = A[i * 3] * B[9] + A[i * 3 + 1] * B[10] + A[i * 3 + 2] * B[11] + A[9 + i];
  return r;
}
const tp = (M, p) => [M[0] * p[0] + M[1] * p[1] + M[2] * p[2] + M[9], M[3] * p[0] + M[4] * p[1] + M[5] * p[2] + M[10], M[6] * p[0] + M[7] * p[1] + M[8] * p[2] + M[11]];
const det = (M) => M[0] * (M[4] * M[8] - M[5] * M[7]) - M[1] * (M[3] * M[8] - M[5] * M[6]) + M[2] * (M[3] * M[7] - M[4] * M[6]);
function matFrom(ori, pos) {
  const o = ori ? ori.split(/\s+/).map(Number) : [1, 0, 0, 0, 1, 0, 0, 0, 1];
  const p = pos ? pos.split(/\s+/).map(Number) : [0, 0, 0];
  return [...o, ...p];
}

// ---------------------------------------------------------------- snap expansion
function gridOffsets(g) {
  if (!g) return [[0, 0]];
  const t = g.split(/\s+/);
  let i = 0;
  const axis = () => { let c = false; if (t[i] === "C") { c = true; i++; } const n = Number(t[i++]); return { c, n }; };
  const ax = axis(), az = axis();
  const sx = Number(t[i++]), sz = Number(t[i++]);
  const offs = [];
  for (let a = 0; a < ax.n; a++) for (let b = 0; b < az.n; b++) {
    const x = (ax.c ? a - (ax.n - 1) / 2 : a) * sx, z = (az.c ? b - (az.n - 1) / 2 : b) * sz;
    offs.push([x, z]);
  }
  return offs;
}
function snapCylinders(snap, M, out, srcName) {
  const a = snap.a;
  if (snap.kind !== "SNAP_CYL") return;   // clips / fingers / generic: listed only
  const secs = (a.secs || "").split(/\s+/).filter(Boolean);
  const shapes = [], radii = [];
  let L = 0;
  for (let i = 0; i + 2 < secs.length; i += 3) {
    shapes.push(secs[i]); radii.push(Number(secs[i + 1])); L += Number(secs[i + 2]) || 0;
  }
  const local = matFrom(a.ori, a.pos);
  for (const [gx, gz] of gridOffsets(a.grid)) {
    const G = mul(local, [1, 0, 0, 0, 1, 0, 0, 0, 1, gx, 0, gz]);
    const W = mul(M, G);
    const centered = a.center === "true";
    const p0 = tp(W, [0, centered ? L / 2 : 0, 0]), p1 = tp(W, [0, centered ? -L / 2 : -L, 0]);   // LDCad cylinders run along -Y from pos
    out.push({ id: a.id || "", gender: (a.gender || "M").toUpperCase(), shapes, rmax: Math.max(...radii, 0), radii, group: a.group || "", L, p0, p1, src: srcName });
  }
}
function collectInclSnaps(refName, M, out, depth = 0) {
  if (depth > 8) return;
  const f = findFile(refName);
  const rel = f ? f.rel : "p/" + refName.toLowerCase();
  const sh = shadowOf(rel);
  for (const s of sh.snaps) snapCylinders(s, M, out, refName);
  for (const inc of sh.incl) {
    const L = matFrom(inc.ori, inc.pos);
    for (const [gx, gz] of gridOffsets(inc.grid)) collectInclSnaps(inc.ref, mul(M, mul(L, [1, 0, 0, 0, 1, 0, 0, 0, 1, gx, 0, gz])), out, depth + 1);
  }
}

// ---------------------------------------------------------------- bevelled studs
// LDraw studs have sharp edges; with BEVEL=1 the stud primitives are replaced by a lathe with a rounded top edge
// (same size and snap data). Profiles in LDraw stud space: (radius, y), base y = 0, top y = -4.
const BEVEL_STUDS = process.env.BEVEL === "1";
const BR = Number(process.env.BEVEL_R || 0.6);   // fillet radius in LDU (0.6 LDU = 0.24 mm)
function fillet(cx, cy, a0, a1, n = 4) { const o = []; for (let i = 0; i <= n; i++) { const a = a0 + ((a1 - a0) * i) / n; o.push([cx + BR * Math.cos(a), cy + BR * Math.sin(a)]); } return o; }
const STUD_PROFILES = {
  "p/stud.dat": [[6, 0], ...fillet(6 - BR, -4 + BR, 0, -Math.PI / 2), [0, -4]],
  "p/stud2.dat": [[6, 0], ...fillet(6 - BR, -4 + BR, 0, -Math.PI / 2), ...fillet(4 + BR, -4 + BR, -Math.PI / 2, -Math.PI), [4, 0]],
};
function latheStud(profile, M, seg = 24) {
  const out = [];
  const flip = det(M) < 0;
  for (let i = 0; i + 1 < profile.length; i++) {
    const [r0, y0] = profile[i], [r1, y1] = profile[i + 1];
    const n2 = [-(y1 - y0), r1 - r0];   // outward normal in (r, y)
    for (let k = 0; k < seg; k++) {
      const a0 = (2 * Math.PI * k) / seg, a1 = (2 * Math.PI * (k + 1)) / seg;
      const P = (r, y, a) => [r * Math.cos(a), y, r * Math.sin(a)];
      const q = [P(r0, y0, a0), P(r0, y0, a1), P(r1, y1, a1), P(r1, y1, a0)];
      for (const tri of [[q[0], q[1], q[2]], [q[0], q[2], q[3]]]) {
        const u = tri[1].map((x, j) => x - tri[0][j]), v = tri[2].map((x, j) => x - tri[0][j]);
        const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
        if (Math.hypot(...n) < 1e-9) continue;
        const am = (a0 + a1) / 2, want = [n2[0] * Math.cos(am), n2[1], n2[0] * Math.sin(am)];
        const ok = n[0] * want[0] + n[1] * want[1] + n[2] * want[2] > 0;
        const t = ok !== flip ? tri : [tri[0], tri[2], tri[1]];
        out.push(t.map((p) => tp(M, p)));
      }
    }
  }
  return out;
}

// ---------------------------------------------------------------- recursive load
// returns triangles in part space (LDU, LDraw axes), hard edges (type 2), snaps, primitive instances
// LDraw colours (LDConfig.ldr): code -> 0xRRGGBB, for the prints (triangles of another colour than 16)
let LDCOLORS = null;
function ldColor(code, parent) {
  if (code === 16) return parent;
  if (code === 24) return parent;
  if (code >= 0x2000000) return code & 0xffffff;   // direct colour 0x2RRGGBB
  if (!LDCOLORS) {
    LDCOLORS = new Map();
    const f = path.join(LDRAW, "LDConfig.ldr");
    if (fs.existsSync(f)) for (const l of readLines(f)) {
      const m = l.match(/!COLOUR\s+\S+\s+CODE\s+(\d+)\s+VALUE\s+#([0-9A-Fa-f]{6})/);
      if (m) LDCOLORS.set(Number(m[1]), parseInt(m[2], 16));
    }
  }
  return LDCOLORS.has(code) ? LDCOLORS.get(code) : parent;
}
function loadPart(name) {
  const tris = [], snaps = [], prims = [], lines2 = [], lines5 = [];   // lines2: the edge lines (type 2: the hard edges drawn by LDraw)
  // colour: -1 = the colour of the brick (16), else 0xRRGGBB of the print
  function walk(fname, M, invert, certifiedParent, depth, colour = -1) {
    const f = findFile(fname);
    if (!f) { console.warn("missing", fname); return; }
    const rel = f.rel;
    let lines = readLines(f.full);
    // HD: a ring that p/48 does not have (1-8ring18: the top of the round tiles 2 x 2) made here with 48 sides, as the
    // 16-sided one but finer (Wzx 03/12/2026: its 16 sides met the 48 of the rings next to it, the rim stayed a polygon)
    const ringM = HIRES && rel.startsWith("p/") && !rel.startsWith("p/48/") && /^p\/(\d+)-(\d+)ring(\d+)\.dat$/.exec(rel);
    if (ringM) {
      const frac = Number(ringM[1]) / Number(ringM[2]), r = Number(ringM[3]);
      const n = Math.max(1, Math.round(48 * frac));
      const q = (a, rr) => [rr * Math.cos(a), 0, rr * Math.sin(a)].map((v) => +v.toFixed(5)).join(" ");
      lines = ["0 BFC CERTIFY CCW"];
      for (let i = 0; i < n; i++) {
        const a0 = (2 * Math.PI * frac * i) / n, a1 = (2 * Math.PI * frac * (i + 1)) / n;
        lines.push(`4 16 ${q(a0, r + 1)} ${q(a1, r + 1)} ${q(a1, r)} ${q(a0, r)}`);
      }
    }
    // the embossed text of some parts (the tyres 70695, 15413: « 3D Text "LEGO Group ..." » subparts, Wzx 24/11/2026:
    // « enlever ce texte-là sur les pneus »): left out of the geometry; the printed patterns (stickers) stay
    if (depth > 0 && process.env.KEEP_TEXT !== "1" && /^0\s+~?.*3D Text/i.test(lines[0] || "")) return [];   // (KEEP_TEXT=1: as before)
    const sh = shadowOf(rel);
    // snaps of this file (shadow) + its includes
    const mySnaps = [];
    for (const s of sh.snaps) snapCylinders(s, M, mySnaps, fname);
    for (const inc of sh.incl) {
      const L = matFrom(inc.ori, inc.pos);
      for (const [gx, gz] of gridOffsets(inc.grid)) collectInclSnaps(inc.ref, mul(M, mul(L, [1, 0, 0, 0, 1, 0, 0, 0, 1, gx, 0, gz])), mySnaps, 0);
    }
    if (BEVEL_STUDS && STUD_PROFILES[rel]) { const lt = latheStud(STUD_PROFILES[rel], M, HIRES ? 48 : 24); for (const x of lt) x.fine = true; tris.push(...lt); return mySnaps; }
    const childSnaps = [];
    let winding = "CCW", certified = false, invertNext = false;
    for (const raw of lines) {
      const t = raw.trim().split(/\s+/);
      if (!t[0]) continue;
      if (t[0] === "0") {
        if (t[1] === "BFC") {
          const rest = t.slice(2);
          if (rest.includes("CERTIFY")) certified = true;
          if (rest.includes("NOCERTIFY")) certified = false;
          if (rest.includes("CW")) winding = "CW";
          if (rest.includes("CCW")) winding = "CCW";
          if (rest.includes("INVERTNEXT")) invertNext = true;
        }
        continue;
      }
      const cert = certifiedParent && certified;
      if (t[0] === "1") {
        const v = t.slice(2, 14).map(Number);
        const C = [v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[0], v[1], v[2]];
        const child = t.slice(14).join(" ");
        const W = mul(M, C);
        const inv = invert !== (det(C) < 0) !== invertNext;
        prims.push({ name: child.toLowerCase().replace(/\\/g, "/"), M: W });
        const before = childSnaps.length;
        const sub = walkCollect(child, W, inv, cert, depth + 1, ldColor(Number(t[1]), colour));
        childSnaps.push(...sub);
        invertNext = false;
      } else if (t[0] === "2" || t[0] === "5") {
        (t[0] === "2" ? lines2 : lines5).push([tp(M, t.slice(2, 5).map(Number)), tp(M, t.slice(5, 8).map(Number))]);
      } else if (t[0] === "3" || t[0] === "4") {
        const n = t[0] === "3" ? 3 : 4;
        const pts = [];
        for (let i = 0; i < n; i++) pts.push(tp(M, t.slice(2 + i * 3, 5 + i * 3).map(Number)));
        const quads = n === 3 ? [[0, 1, 2]] : [[0, 1, 2], [0, 2, 3]];
        const c = ldColor(Number(t[1]), colour);
        for (const q of quads) {
          const tri = q.map((i) => pts[i]);
          const rev = [tri[0], tri[2], tri[1]];
          tri.c = c; rev.c = c;
          if (rel.startsWith("p/48/")) { tri.fine = true; rev.fine = true; }   // (a 48-sided primitive: smooth already)
          if (!cert) { tris.push(tri); tris.push(rev); continue; }
          let ccw = winding === "CCW";
          if (invert) ccw = !ccw;
          tris.push(ccw ? tri : rev);
        }
        invertNext = false;
      }
    }
    // SNAP_CLEAR in this file's shadow drops inherited snaps
    let inherited = childSnaps;
    for (const c of sh.clear) inherited = c === "*" ? [] : inherited.filter((s) => s.id.toLowerCase() !== c.toLowerCase());
    return [...mySnaps, ...inherited];
  }
  function walkCollect(child, W, inv, cert, depth, colour) { return walk(child, W, inv, cert, depth, colour) || []; }
  const top = walk(name, IDENT, false, true, 0) || [];
  snaps.push(...top);
  return { tris, snaps, prims, lines2, lines5 };
}

// ---------------------------------------------------------------- the cracks of the LDraw meshes (Wzx 10/11/2026: « certains
// plans ne se ferment pas, les vertex sont superposés mais pas fusionnés »): the primitives meet with vertices that do not
// coincide (another tessellation, a hair apart, a vertex in the middle of the edge of the face next to it). Repaired in
// LDU: (1) the vertices closer than 0.02 LDU merged; (2) a vertex at the end of an open edge, within 0.3 LDU of another
// open edge, moved onto it; (3) the T-junctions split: a triangle with vertices on its edges is cut into a fan around its
// centre (flat, the same colour). REPAIR=1 (or opts.repair).
function repairTris(tris) {
  const q = (x) => Math.round(x * 50);
  const keyOf = (p) => q(p[0]) + "," + q(p[1]) + "," + q(p[2]);
  // (1) weld
  const rep = new Map();
  for (const t of tris) for (let i = 0; i < 3; i++) {
    const k = keyOf(t[i]);
    if (!rep.has(k)) rep.set(k, t[i].slice());
    t[i] = rep.get(k);
  }
  const ekey = (a, b) => { const ka = keyOf(a), kb = keyOf(b); return ka < kb ? ka + "|" + kb : kb + "|" + ka; };
  const openEdges = () => {
    const E = new Map();
    for (const t of tris) for (let i = 0; i < 3; i++) {
      const a = t[i], b = t[(i + 1) % 3], k = ekey(a, b);
      const e = E.get(k);
      if (e) e.n++; else E.set(k, { a, b, n: 1, t });
    }
    return [...E.values()].filter((e) => e.n === 1 && keyOf(e.a) !== keyOf(e.b));
  };
  const proj = (p, a, b) => {
    const d = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], L2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    if (L2 < 1e-12) return null;
    const t = ((p[0] - a[0]) * d[0] + (p[1] - a[1]) * d[1] + (p[2] - a[2]) * d[2]) / L2;
    const c = [a[0] + d[0] * t, a[1] + d[1] * t, a[2] + d[2] * t];
    return { t, c, dist: Math.hypot(p[0] - c[0], p[1] - c[1], p[2] - c[2]) };
  };
  // a grid of the edges (cells of 2 LDU)
  const grid = (edges) => {
    const G = new Map(), cell = (x) => Math.floor(x / 2);
    edges.forEach((e, i) => {
      const lo = [0, 1, 2].map((k) => cell(Math.min(e.a[k], e.b[k]) - 0.3)), hi = [0, 1, 2].map((k) => cell(Math.max(e.a[k], e.b[k]) + 0.3));
      if ((hi[0] - lo[0] + 1) * (hi[1] - lo[1] + 1) * (hi[2] - lo[2] + 1) > 4000) return;
      for (let x = lo[0]; x <= hi[0]; x++) for (let y = lo[1]; y <= hi[1]; y++) for (let z = lo[2]; z <= hi[2]; z++) {
        const k = x + "," + y + "," + z; let g = G.get(k); if (!g) G.set(k, (g = [])); g.push(i);
      }
    });
    return (p) => G.get(cell(p[0]) + "," + cell(p[1]) + "," + cell(p[2])) || [];
  };
  // (2a) a flat face whose edge is a chord of an arc finer than it (the 48-segment primitives along a face drawn for 16):
  // the sliver between the chord and the arc filled (a fan from the start of the chord), in the plane of the face
  {
    const open = openEdges(), near = grid(open);
    const ends = new Map();
    for (const e of open) { ends.set(keyOf(e.a), e.a); ends.set(keyOf(e.b), e.b); }
    const endList = [...ends.values()];
    const EG = new Map(), ec = (x) => Math.floor(x / 2);
    for (const p of endList) { const k = ec(p[0]) + "," + ec(p[1]) + "," + ec(p[2]); let g = EG.get(k); if (!g) EG.set(k, (g = [])); g.push(p); }
    for (const e of open) {
      const t = e.t, a = e.a, b = e.b;
      const u = [t[1][0] - t[0][0], t[1][1] - t[0][1], t[1][2] - t[0][2]], v = [t[2][0] - t[0][0], t[2][1] - t[0][1], t[2][2] - t[0][2]];
      const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]], nl = Math.hypot(...n);
      if (nl < 1e-9) continue;
      const N = n.map((x) => x / nl), L = Math.hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]);
      if (L < 0.2) continue;
      const lo = [0, 1, 2].map((k) => ec(Math.min(a[k], b[k]) - 1)), hi = [0, 1, 2].map((k) => ec(Math.max(a[k], b[k]) + 1));
      if ((hi[0] - lo[0] + 1) * (hi[1] - lo[1] + 1) * (hi[2] - lo[2] + 1) > 500) continue;
      const pts = [];
      for (let x = lo[0]; x <= hi[0]; x++) for (let y = lo[1]; y <= hi[1]; y++) for (let z = lo[2]; z <= hi[2]; z++)
        for (const p of EG.get(x + "," + y + "," + z) || []) {
          if (p === a || p === b) continue;
          const pl = (p[0] - a[0]) * N[0] + (p[1] - a[1]) * N[1] + (p[2] - a[2]) * N[2];
          if (Math.abs(pl) > 0.01) continue;   // (in the plane of the face)
          const r = proj(p, a, b);
          if (!r || r.t <= 0.002 || r.t >= 0.998 || r.dist < 1e-4 || r.dist > Math.max(0.05, L * 0.25)) continue;
          // outside the face: on the other side of the chord from its third vertex
          const third = t.find((q) => q !== a && q !== b) || t[0], r3 = proj(third, a, b);
          const side = (c, w) => (w[0] - c[0]) * (third[0] - r3.c[0]) + (w[1] - c[1]) * (third[1] - r3.c[1]) + (w[2] - c[2]) * (third[2] - r3.c[2]);
          if (side(r.c, p) >= 0) continue;
          pts.push({ p, t: r.t });
        }
      if (!pts.length) continue;
      pts.sort((x, y) => x.t - y.t);
      const chain = [a, ...pts.map((o) => o.p), b];
      for (let i = 1; i + 1 < chain.length; i++) {   // (wound as the face: its normal)
        const p1 = chain[i], p2 = chain[i + 1];
        const c1 = [p1[0] - a[0], p1[1] - a[1], p1[2] - a[2]], c2 = [p2[0] - a[0], p2[1] - a[1], p2[2] - a[2]];
        const cz = [c1[1] * c2[2] - c1[2] * c2[1], c1[2] * c2[0] - c1[0] * c2[2], c1[0] * c2[1] - c1[1] * c2[0]];
        const nt = cz[0] * N[0] + cz[1] * N[1] + cz[2] * N[2] >= 0 ? [a, p1, p2] : [a, p2, p1];
        nt.c = t.c;
        tris.push(nt);
      }
    }
  }
  // (2) the ends of the open edges moved onto the open edge next to them
  {
    const open = openEdges(), near = grid(open);
    const ends = new Map();
    for (const e of open) { ends.set(keyOf(e.a), e.a); ends.set(keyOf(e.b), e.b); }
    for (const [k, p] of ends) {
      let best = null;
      for (const i of near(p)) {
        const e = open[i];
        if (keyOf(e.a) === k || keyOf(e.b) === k) continue;
        const r = proj(p, e.a, e.b);
        if (!r || r.t <= 0.001 || r.t >= 0.999 || r.dist > 0.3) continue;
        if (!best || r.dist < best.dist) best = r;
      }
      if (best && best.dist > 1e-6) { p[0] = best.c[0]; p[1] = best.c[1]; p[2] = best.c[2]; }   // (the shared vertex object: every triangle follows)
    }
  }
  // (3) the T-junctions: the vertices lying inside an edge of a triangle
  const verts = [...new Map(tris.flatMap((t) => t.map((p) => [keyOf(p), p]))).values()];
  const VG = new Map(), vcell = (x) => Math.floor(x / 2);
  verts.forEach((p) => { const k = vcell(p[0]) + "," + vcell(p[1]) + "," + vcell(p[2]); let g = VG.get(k); if (!g) VG.set(k, (g = [])); g.push(p); });
  const onEdge = (a, b) => {
    const lo = [0, 1, 2].map((k) => vcell(Math.min(a[k], b[k]) - 0.01)), hi = [0, 1, 2].map((k) => vcell(Math.max(a[k], b[k]) + 0.01));
    if ((hi[0] - lo[0] + 1) * (hi[1] - lo[1] + 1) * (hi[2] - lo[2] + 1) > 2000) return [];
    const out = [];
    for (let x = lo[0]; x <= hi[0]; x++) for (let y = lo[1]; y <= hi[1]; y++) for (let z = lo[2]; z <= hi[2]; z++)
      for (const p of VG.get(x + "," + y + "," + z) || []) {
        if (p === a || p === b) continue;
        const r = proj(p, a, b);
        if (r && r.t > 1e-4 && r.t < 1 - 1e-4 && r.dist < 0.01) out.push({ p, t: r.t });
      }
    return out.sort((u, v) => u.t - v.t).map((o) => o.p);
  };
  const out = [];
  let split = 0;
  for (const t of tris) {
    const ins = [onEdge(t[0], t[1]), onEdge(t[1], t[2]), onEdge(t[2], t[0])];
    if (!ins[0].length && !ins[1].length && !ins[2].length) { out.push(t); continue; }
    split++;
    const poly = [t[0], ...ins[0], t[1], ...ins[1], t[2], ...ins[2]];
    const c = [(t[0][0] + t[1][0] + t[2][0]) / 3, (t[0][1] + t[1][1] + t[2][1]) / 3, (t[0][2] + t[1][2] + t[2][2]) / 3];
    for (let i = 0; i < poly.length; i++) {
      const nt = [c, poly[i], poly[(i + 1) % poly.length]];
      nt.c = t.c;
      out.push(nt);
    }
  }
  return { tris: out, split };
}

// ---------------------------------------------------------------- HD: the curved surfaces refined (Wzx 26/11/2026)
// « certaines pièces ne passent pas en HD, notamment celles qui sont en courbe »: the HD library took the p/48
// primitives where they exist, but the curves modelled in the part itself (the arch of a mudguard, a curved slope, a
// tyre tread, the 16-sided primitives that have no 48 version) kept their coarse facets. Every triangle on a smooth
// surface is now refined as a curved point-normal triangle (PN triangle, Vlachos 2001): its corners stay where they are,
// its edges become cubic curves tangent to the surface (from the smoothed normals), its inside follows; each triangle cut
// in L x L. Watertight: an edge shared by two triangles gets one curve (its end normals averaged over the two). Kept
// straight: the hard edges (LDraw type 2 lines, a dihedral over the crease), the open edges (a crack, a T-junction).
// L from the curvature of the part: its largest smooth angle between two faces over 8 degrees (1 to 3). The faces of
// the p/48 primitives and of the bevelled studs (48 sides in HD) are smooth already: left as they are.
// Which edges are smooth (LDraw semantics): a conditional line (type 5) marks a smooth edge, an edge line (type 2) a
// hard one; an edge without a line is smooth under the crease angle. The parts modelled with coarse facets (35 to 45
// degrees, the arch of a mudguard: Wzx 26/11/2026) draw conditional lines on them: smooth, though over 35 degrees.
const SMOOTH_MAX = 70;   // (a conditional line on a sharper edge: hard all the same)
function edgeKeyL(p, q) { const a = p.map((x) => Math.round(x * 50)).join(","), b = q.map((x) => Math.round(x * 50)).join(","); return a < b ? a + "|" + b : b + "|" + a; }
function pnRefine(tris, lines2, lines5, crease = 35, refine = true) {
  const key = (p) => p.map((x) => Math.round(x * 50)).join(",");   // (0.02 LDU)
  const ek = (a, b) => (a < b ? a + "|" + b : b + "|" + a);
  const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  const hard = new Set(), soft = new Set();
  for (const [a, c] of lines2) hard.add(edgeKeyL(a, c));
  for (const [a, c] of lines5) soft.add(edgeKeyL(a, c));
  const cosT = Math.cos((crease * Math.PI) / 180), cosS = Math.cos((SMOOTH_MAX * Math.PI) / 180);
  const col = (t) => (t.c === undefined ? -1 : t.c);
  const mk = (list) => {
    const faces = [];
    for (const t of list) {
      const u = [t[1][0] - t[0][0], t[1][1] - t[0][1], t[1][2] - t[0][2]], v = [t[2][0] - t[0][0], t[2][1] - t[0][1], t[2][2] - t[0][2]];
      const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
      const l = Math.hypot(...n);
      faces.push(l < 1e-9 ? null : { t, n: n.map((x) => x / l), area: l / 2, k: t.map(key) });
    }
    const edges = new Map(), incident = new Map();
    faces.forEach((f, i) => {
      if (!f) return;
      for (let c = 0; c < 3; c++) {
        if (!incident.has(f.k[c])) incident.set(f.k[c], []);
        incident.get(f.k[c]).push([i, c]);
        const e = ek(f.k[c], f.k[(c + 1) % 3]);
        if (!edges.has(e)) edges.set(e, []);
        edges.get(e).push(i);
      }
    });
    return { faces, edges, incident };
  };
  const smoothEdge = (e, fa, fb) => {
    if (col(fa.t) !== col(fb.t)) return false;
    if (hard.has(e)) return false;
    const d = dot(fa.n, fb.n);
    if (soft.has(e)) return d > cosS;
    return d >= cosT;
  };
  // the normal of each corner: the faces around the vertex joined to this one through smooth edges (a fan: no smoothing
  // across a hard edge, even a slight one; across a conditional line even a coarse one)
  const corners = (M) => {
    const { faces, edges, incident } = M;
    const parent = new Map();
    const find = (x) => { while (parent.get(x) !== x) { parent.set(x, parent.get(parent.get(x))); x = parent.get(x); } return x; };
    const id = (fi, c) => fi * 3 + c;
    for (const [, list] of incident) for (const [fi, c] of list) parent.set(id(fi, c), id(fi, c));
    for (const [e, l] of edges) {
      if (l.length !== 2) continue;
      const fa = faces[l[0]], fb = faces[l[1]];
      if (!smoothEdge(e, fa, fb)) continue;
      const [k0, k1] = e.split("|");
      for (const kk of [k0, k1]) {
        const ca = fa.k.indexOf(kk), cb = fb.k.indexOf(kk);
        const ra = find(id(l[0], ca)), rb = find(id(l[1], cb));
        if (ra !== rb) parent.set(ra, rb);
      }
    }
    const sum = new Map();
    faces.forEach((f, fi) => { if (f) for (let c = 0; c < 3; c++) { const r = find(id(fi, c)); const s0 = sum.get(r) || [0, 0, 0]; for (let i = 0; i < 3; i++) s0[i] += f.n[i] * f.area; sum.set(r, s0); } });
    const out = [];
    faces.forEach((f, fi) => {
      if (!f) { out.push(null); return; }
      out.push([0, 1, 2].map((c) => { const v = sum.get(find(id(fi, c))); const l = Math.hypot(...v) || 1; return v.map((x) => x / l); }));
    });
    return out;
  };
  let M = mk(tris);
  let cn = corners(M);
  if (refine) {
    // the curved edges (smooth, not flat, between two faces that are not fine already) and the level
    const curved = new Map();
    let maxAng = 0;
    for (const [e, l] of M.edges) {
      if (l.length !== 2) continue;
      const fa = M.faces[l[0]], fb = M.faces[l[1]];
      if (fa.t.fine || fb.t.fine || !smoothEdge(e, fa, fb)) continue;
      const d = dot(fa.n, fb.n);
      if (d > 0.99996) continue;   // (flat: under half a degree)
      const [k0, k1] = e.split("|");
      const ns = [k0, k1].map((kk) => {
        const na = cn[l[0]][fa.k.indexOf(kk)], nb = cn[l[1]][fb.k.indexOf(kk)];
        const v = [na[0] + nb[0], na[1] + nb[1], na[2] + nb[2]], ll = Math.hypot(...v) || 1;
        return v.map((x) => x / ll);
      });
      curved.set(e, { k0, n0: ns[0], n1: ns[1] });
      const P0 = fa.t[fa.k.indexOf(k0)], P1 = fa.t[fa.k.indexOf(k1)];
      if (Math.hypot(P1[0] - P0[0], P1[1] - P0[1], P1[2] - P0[2]) > 1.5) maxAng = Math.max(maxAng, (Math.acos(Math.min(1, d)) * 180) / Math.PI);
    }
    // The hard edges that follow a curve (the ridge of a chamfer along the arch of a mudguard, the rim of a curved
    // slope): a chain of hard edges turning a little at each vertex. Each one becomes the Catmull-Rom curve through the
    // chain (its control points from its neighbours), the same for the two faces along it: the outline is round, not
    // a polygon. A corner (a turn over 35 degrees, a vertex with three hard edges or more) ends the curve there.
    const hardAt = new Map();   // vertex key -> [the hard edges there: other end key, its point]
    const ptOf = new Map();
    for (const [e, l] of M.edges) {
      if (l.length !== 2) continue;
      const fa = M.faces[l[0]], fb = M.faces[l[1]];
      if (fa.t.fine || fb.t.fine || smoothEdge(e, fa, fb)) continue;
      if (dot(fa.n, fb.n) > 0.99996) continue;
      const [k0, k1] = e.split("|");
      ptOf.set(k0, fa.t[fa.k.indexOf(k0)]); ptOf.set(k1, fa.t[fa.k.indexOf(k1)]);
      for (const [x, y] of [[k0, k1], [k1, k0]]) { if (!hardAt.has(x)) hardAt.set(x, []); hardAt.get(x).push(y); }
    }
    const sub = (a, c) => [a[0] - c[0], a[1] - c[1], a[2] - c[2]];
    const nrm = (v) => { const l = Math.hypot(...v) || 1; return v.map((x) => x / l); };
    // the tangent of the chain at vertex k, going towards kn (null: no smooth continuation, a corner or an end)
    // (a vertex where more hard edges meet, the rim of a round tile cut in quarters with an edge across it: the chain goes
    // on through the edge that continues it best, if it is the only one within 35 degrees; Wzx 03/12/2026: the rim of the
    // round tiles stayed a polygon in HD, its round edge with it)
    const tangentAt = (k, kn) => {
      const list = hardAt.get(k);
      if (!list || list.length < 2) return null;
      const P = ptOf.get(k), Pn = ptOf.get(kn);
      const d1 = nrm(sub(Pn, P));
      let best = null, second = 1e9;
      for (const kp of list) {
        if (kp === kn) continue;
        const d0 = nrm(sub(P, ptOf.get(kp)));
        const turn = (Math.acos(Math.max(-1, Math.min(1, dot(d0, d1)))) * 180) / Math.PI;
        if (!best || turn < best.turn) { if (best) second = Math.min(second, best.turn); best = { kp, turn }; }
        else second = Math.min(second, turn);
      }
      if (!best || best.turn < 1 || best.turn > 35 || second < 50) return null;
      const Pp = ptOf.get(best.kp);
      return { T: [(Pn[0] - Pp[0]) / 2, (Pn[1] - Pp[1]) / 2, (Pn[2] - Pp[2]) / 2], turn: best.turn };
    };
    for (const [k0, list] of hardAt) for (const k1 of list) {
      if (k0 > k1) continue;
      const t0 = tangentAt(k0, k1), t1 = tangentAt(k1, k0);
      if (!t0 && !t1) continue;
      const P0 = ptOf.get(k0), P1 = ptOf.get(k1), D = sub(P1, P0);
      const T0 = t0 ? t0.T : D, T1 = t1 ? [-t1.T[0], -t1.T[1], -t1.T[2]] : D;   // (t1 points back along the chain)
      const c0 = [0, 1, 2].map((i) => P0[i] + T0[i] / 3), c1 = [0, 1, 2].map((i) => P1[i] - T1[i] / 3);
      curved.set(k0 + "|" + k1, { k0, cp: [c0, c1] });
      if (Math.hypot(...D) > 1.5) maxAng = Math.max(maxAng, t0 ? t0.turn : 0, t1 ? t1.turn : 0);
    }
    const L = Math.max(1, Math.min(4, Math.ceil(maxAng / 9)));
    if (L > 1 && curved.size) {
      const out = [];
      const lin = (a, c, w) => [0, 1, 2].map((i) => a[i] + (c[i] - a[i]) * w);
      for (const f of M.faces) {
        if (!f) continue;
        const t = f.t, k = f.k, P = t;
        let any = false;
        const E = [];
        for (let c = 0; c < 3; c++) {
          const e = ek(k[c], k[(c + 1) % 3]), cv = curved.get(e);
          const P0 = t[c], P1 = t[(c + 1) % 3];
          if (!cv) { E.push([lin(P0, P1, 1 / 3), lin(P0, P1, 2 / 3)]); continue; }
          any = true;
          if (cv.cp) { E.push(cv.k0 === k[c] ? [cv.cp[0], cv.cp[1]] : [cv.cp[1], cv.cp[0]]); continue; }   // (a curved hard edge)
          const N0 = cv.k0 === k[c] ? cv.n0 : cv.n1, N1 = cv.k0 === k[c] ? cv.n1 : cv.n0;
          const w01 = dot([P1[0] - P0[0], P1[1] - P0[1], P1[2] - P0[2]], N0), w10 = dot([P0[0] - P1[0], P0[1] - P1[1], P0[2] - P1[2]], N1);
          E.push([[0, 1, 2].map((i) => (2 * P0[i] + P1[i] - w01 * N0[i]) / 3), [0, 1, 2].map((i) => (2 * P1[i] + P0[i] - w10 * N1[i]) / 3)]);
        }
        if (!any) { out.push(t); continue; }
        const [b210, b120] = E[0], [b021, b012] = E[1], [b102, b201] = E[2];
        const Ee = [0, 1, 2].map((i) => (b210[i] + b120[i] + b021[i] + b012[i] + b102[i] + b201[i]) / 6);
        const V = [0, 1, 2].map((i) => (P[0][i] + P[1][i] + P[2][i]) / 3);
        const b111 = [0, 1, 2].map((i) => Ee[i] + (Ee[i] - V[i]) / 2);
        const at = (u, v) => {
          const w = 1 - u - v;
          return [0, 1, 2].map((i) => P[0][i] * u * u * u + P[1][i] * v * v * v + P[2][i] * w * w * w + 3 * (b210[i] * u * u * v + b120[i] * u * v * v + b201[i] * u * u * w + b021[i] * v * v * w + b102[i] * u * w * w + b012[i] * v * w * w) + 6 * b111[i] * u * v * w);
        };
        const G = [];
        for (let i = 0; i <= L; i++) { G.push([]); for (let j = 0; j <= L - i; j++) { const u = 1 - (i + j) / L, v = j / L; G[i].push(i === 0 && j === 0 ? P[0] : i === 0 && j === L ? P[1] : i === L ? P[2] : at(u, v)); } }
        // the pieces of a hard or conditional edge stay so (their keys added)
        for (let c = 0; c < 3; c++) {
          const e = ek(k[c], k[(c + 1) % 3]);
          const set = hard.has(e) ? hard : soft.has(e) ? soft : null;
          if (!set) continue;
          const pts = [];
          for (let s2 = 0; s2 <= L; s2++) pts.push(c === 0 ? G[0][s2] : c === 1 ? G[s2][L - s2] : G[L - s2][0]);
          for (let s2 = 0; s2 < L; s2++) set.add(ek(key(pts[s2]), key(pts[s2 + 1])));
        }
        for (let i = 0; i < L; i++) for (let j = 0; j < L - i; j++) {
          const a2 = G[i][j], b2 = G[i][j + 1], c2 = G[i + 1][j];
          const t1 = [a2, b2, c2]; t1.c = t.c; out.push(t1);
          if (j < L - i - 1) { const d2 = G[i + 1][j + 1]; const t2 = [b2, d2, c2]; t2.c = t.c; out.push(t2); }
        }
      }
      M = mk(out);
      cn = corners(M);
    }
  }
  const res = [];
  M.faces.forEach((f, i) => { if (f) { f.t.cn = cn[i]; res.push(f.t); } });
  return res;
}

// ---------------------------------------------------------------- geometry: to BrickIt space, weld, crease normals
const toB = (p) => [p[0] * LDU, -p[1] * LDU, -p[2] * LDU];
function buildMesh(trisL, crease = 35) {
  const tris = trisL.map((t) => { const b = t.map(toB); b.c = t.c === undefined ? -1 : t.c; b.cn = t.cn ? t.cn.map((n) => [n[0], -n[1], -n[2]]) : null; return b; });
  // drop degenerate
  const faces = [];
  for (const t of tris) {
    const [a, b, c] = t;
    const u = [b[0] - a[0], b[1] - a[1], b[2] - a[2]], v = [c[0] - a[0], c[1] - a[1], c[2] - a[2]];
    const n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]];
    const l = Math.hypot(...n);
    if (l < 1e-10) continue;
    faces.push({ t, n: n.map((x) => x / l), area: l / 2, c: t.c });
  }
  // bbox -> origin at min corner
  const mn = [1e9, 1e9, 1e9], mx = [-1e9, -1e9, -1e9];
  for (const f of faces) for (const p of f.t) for (let i = 0; i < 3; i++) { mn[i] = Math.min(mn[i], p[i]); mx[i] = Math.max(mx[i], p[i]); }
  // position welding
  const key = (p) => p.map((x) => Math.round(x * 2000)).join(",");
  const incident = new Map();
  faces.forEach((f, fi) => f.t.forEach((p) => { const k = key(p); if (!incident.has(k)) incident.set(k, []); incident.get(k).push(fi); }));
  const cosT = Math.cos((crease * Math.PI) / 180);
  const verts = [], idx = [], vmap = new Map(), vcol = [];
  let printed = false;
  for (let fi = 0; fi < faces.length; fi++) {
    const f = faces[fi];
    for (const p of f.t) {
      const k = key(p);
      const nn = [0, 0, 0];
      if (f.t.cn) { const cc = f.t.cn[f.t.indexOf(p)]; nn[0] = cc[0]; nn[1] = cc[1]; nn[2] = cc[2]; }
      else for (const gj of incident.get(k)) {
        const g = faces[gj];
        const d = g.n[0] * f.n[0] + g.n[1] * f.n[1] + g.n[2] * f.n[2];
        if (d >= cosT) for (let i = 0; i < 3; i++) nn[i] += g.n[i] * g.area;
      }
      const l = Math.hypot(...nn) || 1;
      const n = nn.map((x) => x / l);
      const P = [p[0] - mn[0], p[1] - mn[1], p[2] - mn[2]];
      const vk = k + "|" + n.map((x) => Math.round(x * 500)).join(",") + "|" + f.c;   // (a print: its own vertices)
      let vi = vmap.get(vk);
      if (vi === undefined) { vi = verts.length / 6; verts.push(...P, ...n); vcol.push(f.c); vmap.set(vk, vi); if (f.c >= 0) printed = true; }
      idx.push(vi);
    }
  }
  return { verts, idx, mn, mx, faces, vcol: printed ? vcol : null };
}

// ---------------------------------------------------------------- the shapes of the mesh (the Voxel Editor of the
// native app, BrickVoxelEditor.inl, the same rules): rings of vertices (the ends of the cylinders), the studs (two rings
// r 0.24 one above the other, 0.16 apart), round axles / holes (r 0.16) and pins / pin holes (r 0.24) along their axis.
// Used when the LDCad shadow library knows nothing of the part (Wzx 10/11/2026: « mets à jour les algos de détection »)
function meshRings(verts) {
  const n = verts.length / 6, out = [];
  if (n < 8 || n > 400000) return out;
  const P = (i, k) => verts[i * 6 + k], N = (i, k) => verts[i * 6 + 3 + k];
  for (let ax = 0; ax < 3; ax++) {
    const a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
    const planes = new Map();
    for (let i = 0; i < n; i++) { const k = Math.round(P(i, ax) / 0.004); let g = planes.get(k); if (!g) planes.set(k, (g = [])); g.push(i); }
    for (const [key, ids] of planes) {
      if (ids.length < 8) continue;
      const cell = (x) => Math.floor(x / 0.12);
      const grid = new Map();
      for (const i of ids) { const k = cell(P(i, a1)) + "," + cell(P(i, a2)); let g = grid.get(k); if (!g) grid.set(k, (g = [])); g.push(i); }
      const lab = new Set();
      for (const i0 of ids) {
        if (lab.has(i0)) continue;
        const st = [i0], cl = [];
        lab.add(i0);
        while (st.length && cl.length < 4000) {
          const i = st.pop();
          cl.push(i);
          const cu = cell(P(i, a1)), cv = cell(P(i, a2));
          for (let du = -1; du <= 1; du++) for (let dv = -1; dv <= 1; dv++) {
            const g = grid.get(cu + du + "," + (cv + dv));
            if (!g) continue;
            for (const j of g) {
              if (lab.has(j)) continue;
              const d1 = P(j, a1) - P(i, a1), d2 = P(j, a2) - P(i, a2);
              if (d1 * d1 + d2 * d2 < 0.0144) { lab.add(j); st.push(j); }
            }
          }
        }
        if (cl.length < 8) continue;
        // the centre: a circle fitted on the points (Kasa: a part of a circle too)
        let mu = 0, mv = 0;
        for (const i of cl) { mu += P(i, a1); mv += P(i, a2); }
        mu /= cl.length; mv /= cl.length;
        const S = [[0, 0, 0, 0], [0, 0, 0, 0], [0, 0, 0, 0]];
        for (const i of cl) {
          const x = P(i, a1) - mu, y = P(i, a2) - mv, z = -(x * x + y * y), r3 = [x, y, 1];
          for (let a = 0; a < 3; a++) { for (let b = 0; b < 3; b++) S[a][b] += r3[a] * r3[b]; S[a][3] += r3[a] * z; }
        }
        let ok = true;
        for (let c = 0; c < 3 && ok; c++) {
          let piv = c;
          for (let r = c + 1; r < 3; r++) if (Math.abs(S[r][c]) > Math.abs(S[piv][c])) piv = r;
          [S[c], S[piv]] = [S[piv], S[c]];
          if (Math.abs(S[c][c]) < 1e-12) { ok = false; break; }
          for (let r = 0; r < 3; r++) if (r !== c) { const f = S[r][c] / S[c][c]; for (let k = 0; k < 4; k++) S[r][k] -= f * S[c][k]; }
        }
        if (!ok) continue;
        const cu = mu - S[0][3] / S[0][0] * 0.5, cv = mv - S[1][3] / S[1][1] * 0.5;
        let rm = 0, outw = 0;
        for (const i of cl) {
          const du = P(i, a1) - cu, dv = P(i, a2) - cv;
          rm += Math.hypot(du, dv);
          outw += N(i, a1) * du + N(i, a2) * dv;
        }
        rm /= cl.length;
        if (rm < 0.1 || rm > 0.3) continue;
        let dev = 0;
        for (const i of cl) dev = Math.max(dev, Math.abs(Math.hypot(P(i, a1) - cu, P(i, a2) - cv) - rm));
        if (dev > 0.008) continue;
        out.push({ axis: ax, at: key * 0.004, u: cu, v: cv, r: rm, outward: outw > 0 });
      }
    }
  }
  return out;
}
function meshShapes(verts) {
  const rings = meshRings(verts), res = [];
  const pt = (ax, at, u, v) => { const r = [0, 0, 0]; r[ax] = at; r[(ax + 1) % 3] = u; r[(ax + 2) % 3] = v; return r.map(r4); };
  for (const a of rings) {   // studs
    if (a.axis !== 1 || !a.outward || Math.abs(a.r - 0.24) > 0.025) continue;
    for (const b of rings)
      if (b.axis === 1 && b.outward && Math.abs(b.r - a.r) < 0.02 && Math.abs(b.u - a.u) < 0.01 && Math.abs(b.v - a.v) < 0.01 && Math.abs(a.at - b.at - 0.16) < 0.02)
        res.push({ p: pt(1, b.at, a.u, a.v), type: "stud" });
  }
  const found = [];
  for (const a of rings) {
    const r8 = Math.abs(a.r - 0.16) < 0.025, r12 = Math.abs(a.r - 0.24) < 0.025;
    if (!r8 && !r12) continue;
    if (r12 && a.axis === 1 && a.outward) continue;
    let l = found.find((q) => q.axis === a.axis && q.r8 === r8 && q.outward === a.outward && Math.abs(q.u - a.u) < 0.01 && Math.abs(q.v - a.v) < 0.01);
    if (!l) found.push((l = { axis: a.axis, u: a.u, v: a.v, r: a.r, r8, outward: a.outward, at: [] }));
    l.at.push(a.at);
  }
  const nv = verts.length / 6;
  for (const l of found) {
    l.at.sort((x, y) => x - y);
    const segs = [];
    if (l.outward) {   // the extent of the cylinder: the vertices at its radius around the line
      const a1 = (l.axis + 1) % 3, a2 = (l.axis + 2) % 3;
      let lo = 1e9, hi = -1e9;
      for (let i = 0; i < nv; i++) {
        if (Math.abs(Math.hypot(verts[i * 6 + a1] - l.u, verts[i * 6 + a2] - l.v) - l.r) > 0.012) continue;
        lo = Math.min(lo, verts[i * 6 + l.axis]); hi = Math.max(hi, verts[i * 6 + l.axis]);
      }
      if (hi - lo >= 0.2) segs.push([lo, hi]);
    } else {
      let s0 = 0;
      for (let i = 1; i <= l.at.length; i++)
        if (i === l.at.length || l.at[i] - l.at[i - 1] > 0.25) { if (i - s0 >= 2) segs.push([l.at[s0], l.at[i - 1]]); s0 = i; }
    }
    const type = l.r8 ? (l.outward ? "axle" : "axlehole") : (l.outward ? "pin" : "pinhole");
    for (let [lo, hi] of segs) {
      if (hi - lo < 0.2) lo = hi = (lo + hi) / 2;
      else { lo += 0.2; hi -= 0.2; if (hi < lo) lo = hi = (lo + hi) / 2; }
      const nst = hi - lo < 0.01 ? 0 : Math.max(1, Math.round((hi - lo) / 0.4));
      for (let k = 0; k <= nst; k++) res.push({ p: pt(l.axis, nst ? lo + (hi - lo) * k / nst : lo, l.u, l.v), type });
    }
  }
  return res;
}

// ---------------------------------------------------------------- connection voxels
const r4 = (x) => Math.round(x * 10000) / 10000;
function buildVoxels(part, mesh, opts) {
  const { snaps, prims } = part;
  const off = mesh.mn;
  const B = (p) => { const q = toB(p); return [r4(q[0] - off[0]), r4(q[1] - off[1]), r4(q[2] - off[2])]; };
  const vox = [], studs = [], types = [];
  const add = (p, type) => { if (!vox.some((v) => Math.hypot(v[0] - p[0], v[1] - p[1], v[2] - p[2]) < 0.02)) { vox.push(p); types.push(type); } };
  // the old BrickIt (Maya library) when LDCad knows nothing: its voxels, typed by their height (bottom: anti-stud, top:
  // stud, between: pin hole), if its size is the size of the part
  if (!snaps.length && opts.old && opts.old.vox.length) {
    const size = [mesh.mx[0] - mesh.mn[0], mesh.mx[1] - mesh.mn[1], mesh.mx[2] - mesh.mn[2]];
    const fits = !opts.old.max || opts.old.max.every((v, k) => Math.abs(v - size[k]) < 0.06);
    if (fits) {
      const top = Math.max(...opts.old.vox.map((v) => v[1]));
      for (const v of opts.old.vox) {
        const p = [r4(v[0]), r4(v[1]), r4(v[2])];
        const t = p[1] < 0.02 ? "antistud" : p[1] > top - 0.02 ? "stud" : "pinhole";
        if (t === "stud") studs.push(p);
        add(p, t);
      }
      return { vox, studs, types, source: "old" };
    }
  }
  for (const s of snaps) {
    const d = [s.p1[0] - s.p0[0], s.p1[1] - s.p0[1], s.p1[2] - s.p0[2]];
    const len = Math.hypot(...d) || 1;
    const vertical = Math.abs(d[1] / len) > 0.99;
    const axle = s.shapes.includes("A");
    if (vertical && !axle && s.L <= 8 && s.rmax >= 5.5 && s.rmax <= 6.5) {
      const p = B(s.p0);
      if (s.gender === "M") { studs.push(p); add(p, "stud"); }
      else add(p, "antistud");
      continue;
    }
    if (vertical && !axle && s.rmax <= 4.5 && s.L <= 8) continue;   // small tubes under 1xN: covered by footprint rule
    // a Technic pin hole: the collar of a pin (radius 8) at an end of the cylinder (connhole, beamhole: R 8 2 R 6 16 R 8 2)
    const collar = !axle && s.gender === "F" && s.radii && s.radii.length >= 2 && (Math.abs(s.radii[0] - 8) < 0.5 || Math.abs(s.radii[s.radii.length - 1] - 8) < 0.5);
    // (a beam lying flat had its holes taken for deep anti-studs: Wzx 13/11/2026)
    if (vertical && !axle && !collar && s.gender === "F" && s.L >= 16 && s.rmax <= 8 && Math.abs(s.p0[1] - part.maxY) < 1) {
      add(B(s.p0), "antistud"); continue;   // deep anti-stud (round bricks)
    }
    // a square cylinder of a group (S: the slide of a crane arm, of a mast): not a pin nor a hole (pins all along the beams 32524,
    // 41239: Wzx 13/11/2026)
    if (s.group && s.shapes.length && s.shapes.every((sh) => sh === "S")) continue;   // (a group: it only fits its own kind; the square slide of an actuator stays)
    // a stud or an anti-stud on a side (brackets, bricks with studs on the side, SNOT): a stud, not a pin (Wzx 14/11/2026:
    // « les équerres sont mal interprétées, pas de voxel bleu mais un jaune »); one voxel at its base
    if (!vertical && !axle && !collar && s.L <= 8 && s.rmax >= 5.5 && s.rmax <= 6.5) { add(B(s.p0), s.gender === "M" ? "stud" : "antistud"); continue; }
    if (!vertical && !axle && s.gender === "F" && s.rmax <= 4.5) continue;   // a hole of radius 4 on a side (the inside of a hollow stud): a bar holder, not a pin hole (pins: radius 6)
    // holes, pins, axles: sample along the axis every half stud
    const type = axle ? (s.gender === "M" ? "axle" : "axlehole") : (s.gender === "M" ? "pin" : "pinhole");
    if (opts.system && vertical && !collar && (type === "pinhole" || type === "pin")) continue;   // pin hole inside the 2x2 tubes: real but confusing in a stud builder
    const n = Math.max(1, Math.round(len / 10));
    for (let i = 0; i <= n; i++) {
      const t = i / n;
      add(B([s.p0[0] + d[0] * t, s.p0[1] + d[1] * t, s.p0[2] + d[2] * t]), type);
    }
  }
  // fallback studs from primitive names when the shadow library knows nothing
  if (!studs.length) {
    for (const pr of prims) {
      if (/^(stud|stud2|stud2a|studa|stud10|stud15|stud17a|stud18a)\.dat$/.test(pr.name)) {
        const p = B([pr.M[9], pr.M[10], pr.M[11]]);
        studs.push(p); add(p, "stud");
      }
    }
  }
  // LDCad knows nothing: the shapes of the mesh (studs, round axles and holes, pins and pin holes along their axis)
  if (!snaps.length) for (const sh of meshShapes(mesh.verts)) { if (sh.type === "stud") studs.push(sh.p); add(sh.p, sh.type); }
  // footprint rule for System parts: anti-stud at every occupied 20 LDU cell on the bottom face
  if (opts.system) {
    const bottomY = 0;
    const cellsX = Math.round((mesh.mx[0] - mesh.mn[0]) / 0.8), cellsZ = Math.round((mesh.mx[2] - mesh.mn[2]) / 0.8);
    // a cell is occupied when a flat face of the bottom (horizontal, at the lowest height) covers part of it: not any
    // vertex at any height (a lying axle, a cylinder had anti-studs under it: Wzx 10/11/2026)
    const flat = [];
    for (const f of mesh.faces) {
      if (Math.abs(f.n[1]) < 0.95 || !f.t.every((p) => p[1] - mesh.mn[1] < 0.02)) continue;
      flat.push(f.t.map((p) => [p[0] - mesh.mn[0], p[2] - mesh.mn[2]]));
    }
    const inTri = (x, z, t) => {
      const d = (a, b) => (x - b[0]) * (a[1] - b[1]) - (a[0] - b[0]) * (z - b[1]);
      const d1 = d(t[0], t[1]), d2 = d(t[1], t[2]), d3 = d(t[2], t[0]);
      return !((d1 < -1e-9 || d2 < -1e-9 || d3 < -1e-9) && (d1 > 1e-9 || d2 > 1e-9 || d3 > 1e-9));
    };
    const covered = (cx, cz) => {
      for (const t of flat) {
        if (t.some((p) => Math.abs(p[0] - cx) < 0.39 && Math.abs(p[1] - cz) < 0.39)) return true;
        for (let a = -4; a <= 4; a++) for (let b = -4; b <= 4; b++) if (inTri(cx + a * 0.0975, cz + b * 0.0975, t)) return true;
      }
      return false;
    };
    for (let i = 0; i < cellsX; i++) for (let k = 0; k < cellsZ; k++) {
      const cx = 0.4 + i * 0.8, cz = 0.4 + k * 0.8;
      const occ = covered(cx, cz);
      const already = vox.some((v, j) => types[j] === "antistud" && Math.abs(v[0] - cx) < 0.05 && Math.abs(v[2] - cz) < 0.05);   // raised anti-stud from LDCad
      // (the bottom of a vertical Technic hole: a pin goes there, not a stud; a beam lying flat had an anti-stud under
      // each hole: Wzx 13/11/2026)
      const hole = vox.some((v, j) => types[j] === "pinhole" && v[1] < 0.05 && Math.abs(v[0] - cx) < 0.05 && Math.abs(v[2] - cz) < 0.05);
      if (occ && !already && !hole) add([r4(cx), bottomY, r4(cz)], "antistud");
    }
  }
  if (opts.system) {   // System parts: anti-studs only on the stud grid
    const onGrid = (x) => Math.abs(((x - 0.4) / 0.8) - Math.round((x - 0.4) / 0.8)) < 0.03;
    for (let i = vox.length - 1; i >= 0; i--) if (types[i] === "antistud" && !(onGrid(vox[i][0]) && onGrid(vox[i][2]))) { vox.splice(i, 1); types.splice(i, 1); }
  }
  return { vox, studs, types, source: snaps.length ? "shadow" : vox.length ? "auto" : "fail" };
}

// ---------------------------------------------------------------- main
export function convertPart(id, opts = {}) {
  const part = loadPart(id + ".dat");
  let maxY = -1e9; for (const t of part.tris) for (const p of t) maxY = Math.max(maxY, p[1]);
  part.maxY = maxY;
  if (opts.repair || process.env.REPAIR === "1") part.tris = repairTris(part.tris).tris;   // (the cracks closed)
  if (HIRES && process.env.NO_PN !== "1") part.tris = pnRefine(part.tris, part.lines2, part.lines5, opts.crease ?? 35, opts.refine !== false);   // (HD: smooth by the LDraw lines, the curved surfaces refined)
  const mesh = buildMesh(part.tris, opts.crease ?? 35);
  const { vox, studs, types, source } = buildVoxels(part, mesh, opts);
  const size = [mesh.mx[0] - mesh.mn[0], mesh.mx[1] - mesh.mn[1], mesh.mx[2] - mesh.mn[2]];
  const topY = studs.length ? Math.max(...studs.map((s) => s[1])) : r4(size[1]);
  const columns = studs.map((s) => [s[0], s[2]]);
  const grabPoints = (columns.length ? columns : vox.map((v) => [v[0], v[2]]));
  const center = [size[0] / 2, size[2] / 2];
  let grab = grabPoints[0] || center, best = 1e9;
  for (const g of grabPoints) { const d = Math.hypot(g[0] - center[0], g[1] - center[1]); if (d < best) { best = d; grab = g; } }
  return {
    mesh, vox, types, studs,
    meta: {
      heightPlates: Math.max(1, Math.round((studs.length ? topY : size[1]) / 0.32)),
      hasStuds: studs.length > 0, topY: r4(topY), grab, columns, grabPoints, voxels: vox,
      connectorTypes: types, ldraw: id + ".dat",
      snapCount: part.snaps.length,
      connSource: source,   // where the connectors come from: shadow (LDCad), old (the old BrickIt), auto (rules), fail (none)
    },
  };
}

if (process.argv[1] && process.argv[1].endsWith("ldraw2brickit.mjs") && process.argv[2]) {
  const r = convertPart(process.argv[2], { system: process.argv[3] !== "technic" });
  console.log(JSON.stringify({ verts: r.mesh.verts.length / 6, tris: r.mesh.idx.length / 3, ...r.meta }, null, 0).slice(0, 2000));
}
