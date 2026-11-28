#include "ArchPool.h"
#include "ArchMesh.h"
#include <algorithm>
#include <cmath>

namespace archviz {

using namespace vp3d;

namespace {

const float kCopingTop = 0.05f;    // above the ground
const float kOverhang = 0.03f;     // of the coping over the water
const float kWaterLevel = -0.08f;  // under the ground (coping top - 13 cm)
const float kWeir = 0.20f, kGutter = 0.30f, kGutterFloor = -0.36f, kGutterWater = -0.29f;

void quad(MeshData& m, float3 a, float3 b, float3 c, float3 d, float3 n) {
    if (dot(cross(b - a, c - a), n) < 0) std::swap(b, d);
    m.addQuad(a, b, c, d, n);
}

float3 W(float2 p, float h) { return world(p, h); }
float3 dirW(float2 d) { return world(d, 0) - world(float2(0, 0), 0); }

// a box in a frame of the plan: c + t * [a0, a1] + o * [o0, o1], z0..z1 (t, o unit and perpendicular)
void fbox(MeshData& m, float2 c, float2 t, float2 o, float a0, float a1, float o0, float o1, float z0, float z1, bool bottom = true) {
    auto P = [&](float a, float b, float z) { return W(c + t * a + o * b, z); };
    const float3 T = dirW(t), O = dirW(o), Y(0, 1, 0);
    quad(m, P(a0, o0, z1), P(a1, o0, z1), P(a1, o1, z1), P(a0, o1, z1), Y);
    if (bottom) quad(m, P(a0, o0, z0), P(a1, o0, z0), P(a1, o1, z0), P(a0, o1, z0), -Y);
    quad(m, P(a0, o0, z0), P(a1, o0, z0), P(a1, o0, z1), P(a0, o0, z1), -O);
    quad(m, P(a0, o1, z0), P(a1, o1, z0), P(a1, o1, z1), P(a0, o1, z1), O);
    quad(m, P(a0, o0, z0), P(a0, o1, z0), P(a0, o1, z1), P(a0, o0, z1), -T);
    quad(m, P(a1, o0, z0), P(a1, o1, z0), P(a1, o1, z1), P(a1, o0, z1), T);
}
// an axis aligned box of the plan
void pbox(MeshData& m, float2 lo, float2 hi, float z0, float z1, bool bottom = true) {
    fbox(m, float2(0, 0), float2(1, 0), float2(0, 1), lo.x, hi.x, lo.y, hi.y, z0, z1, bottom);
}

// texture coordinates of a box-like mesh: projected along its normal (metres / one repeat)
void uvBox(MeshData& m, float metres, uint32_t from = 0) {
    const float k = 1.0f / metres;
    for (size_t i = from; i < m.vertices.size(); ++i) {
        Vertex& v = m.vertices[i];
        const float3 n = v.nrm, p = v.pos;
        if (std::fabs(n.y) > 0.6f) v.uv = float2(p.x * k, p.z * k);
        else if (std::fabs(n.x) > std::fabs(n.z)) v.uv = float2(p.z * k, -p.y * k);
        else v.uv = float2(p.x * k, -p.y * k);
    }
}

// a sum of a few waves of 0.4 to 3.5 m (the grid is 6 cm): the light on the water and through it moves with them
struct Wave { float kx, ky, ph, a; };
const Wave kWaves[] = {{1.7f, 2.3f, 0.3f, 0.30f}, {-3.1f, 1.3f, 1.7f, 0.22f}, {5.3f, -4.1f, 2.1f, 0.16f},
                       {-7.9f, -6.2f, 0.7f, 0.12f}, {11.3f, 4.7f, 2.9f, 0.10f}, {-4.4f, 13.1f, 5.1f, 0.08f}};
float ripple(float x, float y, float amp) {
    float h = 0;
    for (const Wave& w : kWaves) h += w.a * std::sin(w.kx * x + w.ky * y + w.ph);
    return amp * h;
}
float2 rippleGrad(float x, float y, float amp) {
    float2 g(0, 0);
    for (const Wave& w : kWaves) { const float c = w.a * std::cos(w.kx * x + w.ky * y + w.ph); g = g + float2(w.kx * c, w.ky * c); }
    return g * amp;
}

// the water: a grid (about 8 cm) over lo..hi at z, rippled
void waterGrid(MeshData& m, float2 lo, float2 hi, float z, float amp) {
    const int nx = std::clamp((int)((hi.x - lo.x) / 0.06f), 2, 240), ny = std::clamp((int)((hi.y - lo.y) / 0.06f), 2, 240);
    const uint32_t base = (uint32_t)m.vertices.size();
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i) {
            const float x = lo.x + (hi.x - lo.x) * i / nx, y = lo.y + (hi.y - lo.y) * j / ny;
            // calm against the walls (the ripples fade over 20 cm)
            const float edge = std::min(std::min(x - lo.x, hi.x - x), std::min(y - lo.y, hi.y - y));
            const float a = amp * std::clamp(edge / 0.2f, 0.25f, 1.0f);
            const float2 g = rippleGrad(x, y, a);
            m.vertices.push_back({W(float2(x, y), z + ripple(x, y, a)), normalize(float3(-g.x, 1.0f, g.y)), float2(x, y)});
        }
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const uint32_t a = base + j * (nx + 1) + i, b = a + 1, c = a + nx + 1, d = c + 1;
            // (plan CCW -> world: wound for +Y)
            const float3 pa = m.vertices[a].pos, pb = m.vertices[b].pos, pc = m.vertices[d].pos;
            if (dot(cross(pb - pa, pc - pa), float3(0, 1, 0)) >= 0) { m.addTri(a, b, d); m.addTri(a, d, c); }
            else { m.addTri(a, d, b); m.addTri(a, c, d); }
        }
}

void sideFrame(float2 lo, float2 hi, int side, float2& c, float2& t, float2& o, float& half) {
    switch (side & 3) {
    case 0: c = float2((lo.x + hi.x) * 0.5f, lo.y); o = float2(0, -1); half = (hi.x - lo.x) * 0.5f; break;
    case 1: c = float2(hi.x, (lo.y + hi.y) * 0.5f); o = float2(1, 0); half = (hi.y - lo.y) * 0.5f; break;
    case 2: c = float2((lo.x + hi.x) * 0.5f, hi.y); o = float2(0, 1); half = (hi.x - lo.x) * 0.5f; break;
    default: c = float2(lo.x, (lo.y + hi.y) * 0.5f); o = float2(-1, 0); half = (hi.y - lo.y) * 0.5f; break;
    }
    t = float2(-o.y, o.x);
}

} // namespace

const char* poolStoneName(int s) {
    static const char* n[] = {"Travertine", "Basalt", "Sandstone"};
    return n[std::clamp(s, 0, kPoolStoneCount - 1)];
}

void poolRects(const Pool& p, float2& lo, float2& hi, float2& outerLo, float2& outerHi) {
    lo = float2(std::min(p.a.x, p.b.x), std::min(p.a.y, p.b.y));
    hi = float2(std::max(p.a.x, p.b.x), std::max(p.a.y, p.b.y));
    float2 rl = lo, rh = hi;   // the hole: the water, and the weir and the gutter of an overflow
    if (p.feature == kPoolOverflow) {
        const float e = kWeir + kGutter;
        switch (p.featureSide & 3) { case 0: rl.y -= e; break; case 1: rh.x += e; break; case 2: rh.y += e; break; default: rl.x -= e; break; }
    }
    const float m = p.coping + std::max(0.0f, p.terrace);
    outerLo = rl - float2(m, m);
    outerHi = rh + float2(m, m);
}

int poolAt(const Building& B, float2 q, int level) {
    for (int i = (int)B.pools.size() - 1; i >= 0; --i) {
        const Pool& p = B.pools[i];
        if (!p.alive || p.level != level) continue;
        float2 lo, hi, ol, oh;
        poolRects(p, lo, hi, ol, oh);
        const float m = std::max(0.0f, p.terrace);   // (the coping and the water; the terrace leaves the rooms pickable)
        if (q.x >= ol.x + m && q.x <= oh.x - m && q.y >= ol.y + m && q.y <= oh.y - m) return i;
    }
    return -1;
}

void buildPool(const Building& B, const Pool& p, PoolGeom& g) {
    float2 lo, hi, ol, oh;
    poolRects(p, lo, hi, ol, oh);
    const float e = B.levels[std::clamp(p.level, 0, (int)B.levels.size() - 1)].elevation;
    const float depth = std::clamp(p.depth, 0.3f, 4.0f), c = std::clamp(p.coping, 0.15f, 1.0f);
    const bool overflow = p.feature == kPoolOverflow, wall = p.feature == kPoolWaterWall;
    const int side = p.featureSide & 3;
    // the hole (water + weir + gutter)
    float2 rl = lo, rh = hi;
    if (overflow) {
        const float x = kWeir + kGutter;
        switch (side) { case 0: rl.y -= x; break; case 1: rh.x += x; break; case 2: rh.y += x; break; default: rl.x -= x; break; }
    }
    g.hole = {rl, float2(rh.x, rl.y), rh, float2(rl.x, rh.y)};
    // the coping: four bevelled stones around the hole, over the water by a few centimetres
    const float zc = e + kCopingTop;
    pbox(g.coping, float2(rl.x - c, rl.y - c), float2(rh.x + c, rl.y + kOverhang), e, zc);
    pbox(g.coping, float2(rl.x - c, rh.y - kOverhang), float2(rh.x + c, rh.y + c), e, zc);
    pbox(g.coping, float2(rl.x - c, rl.y + kOverhang), float2(rl.x + kOverhang, rh.y - kOverhang), e, zc);
    pbox(g.coping, float2(rh.x - kOverhang, rl.y + kOverhang), float2(rh.x + c, rh.y - kOverhang), e, zc);
    uvBox(g.coping, 1.2f);
    // the terrace: slabs around the coping
    if (p.terrace > 0.05f) {
        const float t = p.terrace, zt = e + 0.015f;
        const float2 a(rl.x - c, rl.y - c), b(rh.x + c, rh.y + c);
        pbox(g.terrace, float2(a.x - t, a.y - t), float2(b.x + t, a.y), e, zt, false);
        pbox(g.terrace, float2(a.x - t, b.y), float2(b.x + t, b.y + t), e, zt, false);
        pbox(g.terrace, float2(a.x - t, a.y), float2(a.x, b.y), e, zt, false);
        pbox(g.terrace, float2(b.x, a.y), float2(b.x + t, b.y), e, zt, false);
        uvBox(g.terrace, 1.2f);
    }
    // the lining: the walls of the hole looking in, its floor
    {
        const float z0 = e - depth, z1 = e;
        const float3 Y(0, 1, 0);
        const float2 A = rl, Bq(rh.x, rl.y), C = rh, D(rl.x, rh.y);
        quad(g.shell, W(A, z0), W(Bq, z0), W(Bq, z1), W(A, z1), dirW(float2(0, 1)));
        quad(g.shell, W(D, z0), W(C, z0), W(C, z1), W(D, z1), dirW(float2(0, -1)));
        quad(g.shell, W(A, z0), W(D, z0), W(D, z1), W(A, z1), dirW(float2(1, 0)));
        quad(g.shell, W(Bq, z0), W(C, z0), W(C, z1), W(Bq, z1), dirW(float2(-1, 0)));
        quad(g.shell, W(A, z0), W(Bq, z0), W(C, z0), W(D, z0), Y);
        uvBox(g.shell, p.lining == 1 ? 0.10f : 1.2f);
    }
    float2 fc, ft, fo;
    float half;
    sideFrame(lo, hi, side, fc, ft, fo, half);
    const float zw = overflow ? e - 0.004f : e + kWaterLevel;
    waterGrid(g.water, lo, hi, zw, 0.012f);
    if (overflow) {
        // the weir (its top at the ground, the water just over it), the gutter behind it: its floor, its water
        fbox(g.stone, fc, ft, fo, -half, half, 0.0f, kWeir, e - depth, e);
        fbox(g.stone, fc, ft, fo, -half, half, kWeir, kWeir + kGutter, e - depth, e + kGutterFloor, false);
        const float2 gl = fc + ft * -half + fo * kWeir, gh = fc + ft * half + fo * (kWeir + kGutter);
        waterGrid(g.water, float2(std::min(gl.x, gh.x), std::min(gl.y, gh.y)), float2(std::max(gl.x, gh.x), std::max(gl.y, gh.y)), e + kGutterWater, 0.003f);
        // the film over the weir and down its back
        const float prof[][2] = {{-0.02f, zw - e}, {0.06f, 0.003f}, {0.15f, 0.004f}, {0.195f, 0.0f}, {0.205f, -0.02f}, {0.206f, -0.10f}, {0.206f, -0.20f}, {0.207f, kGutterWater + 0.004f}};
        const int np = 8, ns = std::clamp((int)(half * 2 / 0.1f), 4, 200);
        const uint32_t base = (uint32_t)g.sheet.vertices.size();
        for (int s = 0; s <= ns; ++s) {
            const float a = -half + 2 * half * s / ns;
            for (int k = 0; k < np; ++k) {
                const float w = 0.002f * std::sin(a * 23.0f + k * 1.3f);
                const float2 q = fc + ft * a + fo * (prof[k][0] + (k >= 4 ? w : 0.0f));
                const int k0 = std::max(0, k - 1), k1 = std::min(np - 1, k + 1);
                const float du = prof[k1][0] - prof[k0][0], dz = prof[k1][1] - prof[k0][1];
                const float3 n = normalize(dirW(fo) * (-dz) + float3(0, 1, 0) * du);
                g.sheet.vertices.push_back({W(q, e + prof[k][1] + (k < 4 ? w : 0.0f)), n, float2(a, (float)k)});
            }
        }
        for (int s = 0; s < ns; ++s)
            for (int k = 0; k + 1 < np; ++k) {
                const uint32_t a = base + s * np + k, b = a + 1, cc = a + np, d = cc + 1;
                g.sheet.addTri(a, b, d);
                g.sheet.addTri(a, d, cc);
            }
        uvBox(g.stone, 1.2f);
    }
    if (wall) {
        // the wall on the coping of its side, its face flush with the pool; the lip of the slot over the water
        const float fw = std::clamp(p.featureWidth, 0.3f, half * 2 - 0.2f);
        const float wl = std::min(half * 2 + 2 * c, fw + 0.5f) * 0.5f, wt = std::min(0.32f, c + 0.05f), H = 1.05f;
        const float zs = zc + 0.78f;   // the slot
        fbox(g.stone, fc, ft, fo, -wl, wl, 0.0f, wt, zc - 0.001f, zc + H);
        fbox(g.stone, fc, ft, fo, -fw * 0.5f - 0.02f, fw * 0.5f + 0.02f, -0.11f, 0.0f, zs - 0.035f, zs);   // the lip
        fbox(g.stone, fc, ft, fo, -wl - 0.02f, wl + 0.02f, -0.02f, wt + 0.02f, zc + H, zc + H + 0.05f);    // its cap
        uvBox(g.stone, 1.2f);
        // the sheet: thrown at 0.75 m/s from the lip, a parabola down to the water, rippled across
        const float v0 = 0.75f, gr = 9.81f, h0 = zs + 0.006f - zw;
        const float tEnd = std::sqrt(2.0f * h0 / gr);
        const int nt = 28, na = std::clamp((int)(fw / 0.04f), 6, 80);
        const uint32_t base = (uint32_t)g.sheet.vertices.size();
        for (int i = 0; i <= nt; ++i) {
            const float tt = tEnd * i / nt;
            const float d = -0.11f - v0 * tt, z = zs + 0.006f - 0.5f * gr * tt * tt;
            // direction of the fall at tt: (-v0 along o, -g t down); the sheet's normal: across it, up-in
            const float2 dirPlan = fo * -v0;
            const float3 tan = normalize(dirW(dirPlan) + float3(0, -gr * tt, 0));
            const float3 nrm = normalize(cross(dirW(ft), tan));
            for (int j = 0; j <= na; ++j) {
                const float a = -fw * 0.5f + fw * j / na;
                const float fall = tt / tEnd;   // streaks that grow as it falls
                const float w = (0.002f + 0.006f * fall) * std::sin(a * 41.0f + std::sin(a * 9.0f) * 2.0f) + 0.003f * fall * std::sin(a * 113.0f + tt * 60.0f);
                const float edgeIn = std::min(1.0f, (fw * 0.5f - std::fabs(a)) / 0.05f);   // (thinner sides: it narrows a little)
                const float a2 = a * (1.0f - 0.04f * tt / tEnd) * (0.98f + 0.02f * edgeIn);
                const float3 pnt = W(fc + ft * a2 + fo * d, z) + nrm * w;
                g.sheet.vertices.push_back({pnt, nrm, float2(a, tt)});
            }
        }
        for (int i = 0; i < nt; ++i)
            for (int j = 0; j < na; ++j) {
                const uint32_t a = base + i * (na + 1) + j, b = a + 1, cc = a + na + 1, d = cc + 1;
                g.sheet.addTri(a, b, d);
                g.sheet.addTri(a, d, cc);
            }
        // where it falls: a churned patch, bumpy in the middle and sinking under the water at its edges (no outline)
        const float dEnd = -0.11f - v0 * tEnd;
        const float2 fcen = fc + fo * dEnd;
        const float ra = fw * 0.5f + 0.10f, rb = 0.20f;
        const int nu = std::clamp((int)(ra * 2 / 0.03f), 8, 120), nv = 14;
        auto fh = [&](float u, float v) {   // u, v in -1..1
            const float env = (1.0f - u * u * u * u) * (1.0f - v * v);
            const float x = u * ra, y = v * rb;
            const float bump = 0.5f + 0.25f * std::sin(x * 41.0f + y * 17.0f) + 0.15f * std::sin(x * 97.0f - y * 53.0f + 1.3f) + 0.1f * std::sin(y * 89.0f + x * 7.0f);
            return env * (0.005f + 0.012f * bump) - 0.003f;
        };
        const uint32_t fb = (uint32_t)g.foam.vertices.size();
        for (int j = 0; j <= nv; ++j)
            for (int i = 0; i <= nu; ++i) {
                const float u = -1.0f + 2.0f * i / nu, v = -1.0f + 2.0f * j / nv, e = 0.01f;
                const float h = fh(u, v);
                const float dx = (fh(u + e, v) - fh(u - e, v)) / (2 * e * ra), dy = (fh(u, v + e) - fh(u, v - e)) / (2 * e * rb);
                const float3 n = normalize(float3(0, 1, 0) - dirW(ft) * dx - dirW(fo) * dy);
                g.foam.vertices.push_back({W(fcen + ft * (u * ra) + fo * (v * rb), zw + h), n, float2(u, v)});
            }
        for (int j = 0; j < nv; ++j)
            for (int i = 0; i < nu; ++i) {
                const uint32_t a = fb + j * (nu + 1) + i, b = a + 1, cc = a + nu + 1, d = cc + 1;
                g.foam.addTri(a, b, d);
                g.foam.addTri(a, d, cc);
            }
        for (size_t i = 0; i + 2 < g.foam.indices.size(); i += 3) {   // (wound for +Y)
            const float3 a = g.foam.vertices[g.foam.indices[i]].pos, b = g.foam.vertices[g.foam.indices[i + 1]].pos, cc = g.foam.vertices[g.foam.indices[i + 2]].pos;
            if (dot(cross(b - a, cc - a), float3(0, 1, 0)) < 0) std::swap(g.foam.indices[i + 1], g.foam.indices[i + 2]);
        }
    }
}

} // namespace archviz
