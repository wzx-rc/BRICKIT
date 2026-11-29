// ArchViz - the walls moved in the 3D view: the wall under a screen point (the ray against each wall's mitred outline
// extruded to its height: any face, the top too), its tint while hovered, its drag along its normal (snapped to the
// grid step and to the lines of the parallel walls, the offset in a pill), an opening slid along its wall, and the
// two ends of the selected wall as round handles moved on the floor. Begin / move / end take screen points: the mouse
// (toolInput) and the fingers call the same functions.
#include "ArchApp.h"
#include "ArchUi.h"
#include <algorithm>
#include <cmath>

namespace archviz {

using namespace vp3d;

int ArchApp::wallAtRay(ImVec2 s, float2* hit, float* hitH) const {
    const float w = m_r3.z - m_r3.x, h = m_r3.w - m_r3.y;
    if (w <= 0 || h <= 0) return -1;
    float3 o, d;
    m_scene.camera.ray((s.x - m_r3.x) / w * 2 - 1, 1 - (s.y - m_r3.y) / h * 2, w / h, o, d);
    // plan: origin and direction (world z = -y), height along the ray
    const float2 op(o.x, -o.z), dp(d.x, -d.z);
    const float elev = m_b.levels[m_level].elevation;
    int best = -1;
    float bt = 1e30f;
    for (int i = 0; i < (int)m_b.walls.size() && i < (int)m_b.geom.size(); ++i) {
        const Wall& W = m_b.walls[i];
        if (!W.alive || m_b.nodes[W.a].level != m_level) continue;
        const WallGeom& g = m_b.geom[i];
        std::vector<float2> poly = {g.aR, g.bR, g.bL, g.aL};
        if (polyArea(poly) < 0) std::reverse(poly.begin(), poly.end());
        // the ray clipped by the slab of heights, then by each edge of the convex outline
        float t0 = 0.0f, t1 = 1e30f;
        const float z0 = elev, z1 = elev + W.height;
        if (std::fabs(d.y) < 1e-6f) { if (o.y < z0 || o.y > z1) continue; }
        else {
            float a = (z0 - o.y) / d.y, b = (z1 - o.y) / d.y;
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a); t1 = std::min(t1, b);
        }
        bool ok = t0 <= t1;
        for (size_t k = 0; ok && k < poly.size(); ++k) {
            const float2 p = poly[k], q = poly[(k + 1) % poly.size()];
            const float2 nIn = perp(q - p);   // inward (counter-clockwise)
            const float num = dot2(op - p, nIn), den = dot2(dp, nIn);
            if (std::fabs(den) < 1e-9f) { if (num < 0) ok = false; continue; }
            const float t = -num / den;
            if (den > 0) t0 = std::max(t0, t); else t1 = std::min(t1, t);
            ok = t0 <= t1;
        }
        if (ok && t0 < bt) {
            bt = t0; best = i;
            if (hit) *hit = op + dp * t0;
            if (hitH) *hitH = std::clamp(o.y + d.y * t0 - elev, 0.0f, W.height);
        }
    }
    return best;
}

void ArchApp::wallHover3D(ImVec2 s) {
    const int w = m_w3.mode ? m_hoverWall3D : wallAtRay(s);
    if (w != m_hoverWall3D) { m_hoverWall3D = w; m_selDirty = true; }
}

bool ArchApp::wallDragBegin(ImVec2 s) {
    m_w3 = Wall3DDrag();
    // the ends of the selected wall first (their handles are over it)
    if (m_selKind == 1 && m_selWall >= 0 && m_selWall < (int)m_b.walls.size()) {
        const Wall& W = m_b.walls[m_selWall];
        for (int e = 0; e < 2; ++e) {
            const int nd = e ? W.b : W.a;
            ImVec2 sp;
            if (project(m_b.nodes[nd].p, 0.0f, sp) && std::hypot(sp.x - s.x, sp.y - s.y) < 14 * m_ui) {
                pushUndo();
                m_w3.mode = 2; m_w3.node = nd; m_w3.wall = m_selWall; m_w3.press = s;
                return true;
            }
        }
    }
    float2 hit;
    float h = 0;
    const int w = wallAtRay(s, &hit, &h);
    if (w < 0) return false;
    const WallGeom& g = m_b.geom[w];
    const float along = dot2(hit - g.a, g.u);
    int op = -1;
    const Wall& W = m_b.walls[w];
    for (int i = 0; i < (int)W.ops.size(); ++i)
        if (std::fabs(along - W.ops[i].pos) <= W.ops[i].width * 0.5f && h >= W.ops[i].sill - 0.05f && h <= W.ops[i].sill + W.ops[i].height + 0.05f) op = i;
    m_selKind = op >= 0 ? 2 : 1; m_selWall = w; m_selOp = op; m_selRoom = m_selItem = -1;
    m_selDirty = true;
    pushUndo();
    m_w3.mode = op >= 0 ? 3 : 1; m_w3.wall = w; m_w3.op = op; m_w3.h = h; m_w3.press = s;
    m_w3.ref = op >= 0 ? along : dot2(hit - g.a, g.n);
    return true;
}

void ArchApp::wallDragMove(ImVec2 s, bool free) {
    if (!m_w3.mode || m_undo.empty()) return;
    if (!m_w3.moved && std::hypot(s.x - m_w3.press.x, s.y - m_w3.press.y) < 5 * m_ui) return;
    const float elev = m_b.levels[m_level].elevation;
    float2 p;
    if (!rayToPlan(s, p, elev + (m_w3.mode == 2 ? 0.0f : m_w3.h))) return;
    m_w3.moved = true;
    m_w3.last = s;
    m_b.fromJson(m_undo.back());   // from the state at the press: no drift
    auto grid = [&](float v) { return (!free && m_snapGrid && m_gridStep > 0) ? std::round(v / m_gridStep) * m_gridStep : v; };
    if (m_w3.mode == 1) {
        const WallGeom g = m_b.geom[m_w3.wall];
        float d = grid(dot2(p - g.a, g.n) - m_w3.ref);
        // the lines of the parallel walls of the level: their axis, or face against face
        m_w3.alignWall = -1;
        if (!free && m_snapAlign) {
            const float t = m_b.walls[m_w3.wall].thickness * 0.5f, raw = dot2(p - g.a, g.n) - m_w3.ref;
            float bestErr = 0.06f;
            for (int i = 0; i < (int)m_b.walls.size(); ++i) {
                if (i == m_w3.wall || !m_b.walls[i].alive || m_b.nodes[m_b.walls[i].a].level != m_level) continue;
                const WallGeom& o = m_b.geom[i];
                if (std::fabs(dot2(o.u, g.u)) < 0.999f) continue;
                const float c = dot2(o.a - g.a, g.n), t2 = m_b.walls[i].thickness * 0.5f;
                for (const float cand : {c, c - (t + t2), c + (t + t2), c - t2 + t, c + t2 - t})
                    if (std::fabs(cand - raw) < bestErr) { bestErr = std::fabs(cand - raw); d = cand; m_w3.alignWall = i; }
            }
        }
        m_w3.offset = d;
        m_b.moveWall(m_w3.wall, d);
    } else if (m_w3.mode == 3) {
        const WallGeom g = m_b.geom[m_w3.wall];
        Opening& o = m_b.walls[m_w3.wall].ops[m_w3.op];
        const float d = grid(dot2(p - g.a, g.u) - m_w3.ref);
        o.pos += d;
        m_b.clampOpening(m_w3.wall, o);
        m_w3.offset = d;
    } else {   // an end: on the floor, snapped as in the plan (grid, alignments)
        const float2 q = free ? p : snap(p, false, p);
        m_w3.offset = len2(q - m_b.nodes[m_w3.node].p);
        m_b.nodes[m_w3.node].p = q;
    }
    m_b.update();
    m_sceneDirty = true;
    m_lastMove = ImGui::GetTime();
}

void ArchApp::wallDragEnd(bool cancel) {
    if (!m_w3.mode) return;
    if (!m_w3.moved) m_undo.pop_back();   // (a click: the selection alone)
    else if (cancel) { m_b.fromJson(m_undo.back()); m_undo.pop_back(); edited(); }
    else edited();
    m_w3 = Wall3DDrag();
}

void ArchApp::drawWall3DOverlay(ImDrawList* dl) {
    const float elev = m_b.levels[m_level].elevation;
    // the ends of the selected wall: round handles on the floor line
    if (m_selKind == 1 && m_selWall >= 0 && m_selWall < (int)m_b.walls.size() && m_b.walls[m_selWall].alive) {
        const Wall& W = m_b.walls[m_selWall];
        for (const int nd : {W.a, W.b}) {
            ImVec2 sp;
            if (!project(m_b.nodes[nd].p, 0.0f, sp)) continue;
            const bool on = m_w3.mode == 2 && m_w3.node == nd;
            dl->AddCircleFilled(ImVec2(sp.x, sp.y + 1.5f * m_ui), 9 * m_ui, IM_COL32(20, 30, 50, 60), 24);
            dl->AddCircleFilled(sp, 8 * m_ui, on ? kAccent : kWhite, 24);
            dl->AddCircle(sp, 8 * m_ui, kAccent, 24, 2.0f * m_ui);
        }
    }
    if (!m_w3.mode || !m_w3.moved) return;
    // the wall it lines up with: its axis on the floor
    if (m_w3.alignWall >= 0 && m_w3.alignWall < (int)m_b.geom.size()) {
        const WallGeom& o = m_b.geom[m_w3.alignWall];
        ImVec2 a, b;
        if (project(o.a - o.u * 1.0f, 0.0f, a) && project(o.b + o.u * 1.0f, 0.0f, b)) dl->AddLine(a, b, IM_COL32(240, 138, 28, 220), 1.5f * m_ui);
    }
    // the move in a pill beside the point
    const ImVec2 m = m_w3.last;
    char t[48];
    if (m_w3.mode == 2) {
        const Wall& W = m_b.walls[m_w3.wall];
        snprintf(t, sizeof t, "Length %.2f m", len2(m_b.nodes[W.b].p - m_b.nodes[W.a].p));
    } else snprintf(t, sizeof t, "%.2f m%s", std::fabs(m_w3.offset), m_w3.alignWall >= 0 ? "  aligned" : "");
    const ImVec2 ts = ImGui::CalcTextSize(t);
    const ImVec2 p0(m.x + 18 * m_ui, m.y - 34 * m_ui), p1(p0.x + ts.x + 16 * m_ui, p0.y + ts.y + 8 * m_ui);
    dl->AddRectFilled(ImVec2(p0.x, p0.y + 2 * m_ui), ImVec2(p1.x, p1.y + 2 * m_ui), IM_COL32(20, 30, 50, 50), 10 * m_ui);
    dl->AddRectFilled(p0, p1, kAccent, 10 * m_ui);
    dl->AddText(ImVec2(p0.x + 8 * m_ui, p0.y + 4 * m_ui), kWhite, t);
    (void)elev;
}

} // namespace archviz
