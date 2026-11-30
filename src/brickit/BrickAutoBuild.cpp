// BrickIt - the build driver (--build-plan model.ldr): a model rebuilt as a user builds it (Wzx 29/11/2026: « simule un
// utilisateur humain et placement par snap, l'idée est de détecter les soucis, brique error etc. et d'avoir un modèle
// clean »). The plan (the LDraw file of the model, read by parseLDraw) only says which part comes next, its colour and
// where it must end, as the page of the instructions does. The driver then does what a user does, through the inputs of
// the app (ImGui key and mouse events injected before each frame, the same paths as a real keyboard and mouse):
//   - the colour picked and the part taken from the library (spawn: the card clicked), at the middle of the view;
//   - the part turned in hand with R (a quarter turn around the vertical) and T / Shift+T (a quarter turn towards the
//     viewer), the shortest sequence of key presses to its orientation;
//   - the camera turned towards the place (as the user orbits until he sees the stud), the mouse moved over the free
//     connector of the model where the part goes: the snap of the app (computeTarget) chooses the place;
//   - when the ghost does not fall right (the part held by a voxel that does not go there), C changes the grab voxel,
//     as the user does, and the mouse aims again; another connector of the place, another view, are tried;
//   - a click drops it; the brick is then compared with the plan.
// A part the snap cannot place (no connector holds it yet, a turn not by quarters, refused as inside another brick, the
// pose it ends in is not the plan's) is written in the report with the reason, and set by hand (as the gizmo would) so
// the build goes on. The report: build_report.txt; the scene: <model>.brick; the model as a preset (--build-preset).
#include "BrickApp.h"
#include "Platform.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace brickit {

namespace {

bool sameRot(const float4& a, const float4& b) {
    return std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w) > 0.9995f;
}
bool samePos(const float3& a, const float3& b) { return length(a - b) < 0.01f; }

bool compatible(uint8_t a, uint8_t b) {   // (as Build.cpp snapCompatible)
    switch (a) {
    case CONN_STUD: return b == CONN_ANTISTUD;
    case CONN_ANTISTUD: return b == CONN_STUD;
    case CONN_PIN: return b == CONN_PINHOLE;
    case CONN_PINHOLE: return b == CONN_PIN || b == CONN_AXLE;
    case CONN_AXLE: return b == CONN_AXLEHOLE || b == CONN_PINHOLE;
    case CONN_AXLEHOLE: return b == CONN_AXLE;
    case CONN_RIM: return b == CONN_TYRE;
    case CONN_TYRE: return b == CONN_RIM;
    case CONN_BAR: return b == CONN_BARHOLE;
    case CONN_BARHOLE: return b == CONN_BAR;
    }
    return false;
}

const char* connName(int t) {
    static const char* n[] = {"stud", "antistud", "pin", "pinhole", "axle", "axlehole", "rim", "tyre", "bar", "barhole"};
    return t >= 0 && t < 10 ? n[t] : "?";
}

std::string fmt3(const float3& v) {
    char b[64];
    snprintf(b, sizeof(b), "(%.2f %.2f %.2f)", v.x, v.y, v.z);
    return b;
}

}  // namespace

// ---------------------------------------------------------------- the inputs, injected before ImGui's frame
void BrickApp::autoBuildInput() {
    ImGuiIO& io = ImGui::GetIO();
    std::vector<AbEvent> keep;
    for (const AbEvent& e : m_ab.ev) {
        if (e.frame > m_frame) { keep.push_back(e); continue; }
        if (e.kind == 0) io.AddMousePosEvent(e.x, e.y);
        else if (e.kind == 1) io.AddMouseButtonEvent(0, e.down);
        else {
            if (e.key < 0) { io.AddKeyEvent(ImGuiMod_Shift, e.down); io.AddKeyEvent(ImGuiKey_LeftShift, e.down); }
            else io.AddKeyEvent((ImGuiKey)e.key, e.down);
        }
    }
    m_ab.ev.swap(keep);
}

void BrickApp::abKey(int frame, int key, bool shift) {
    if (shift) m_ab.ev.push_back({frame, 2, 0, 0, -1, true});
    m_ab.ev.push_back({frame, 2, 0, 0, key, true});
    m_ab.ev.push_back({frame + 1, 2, 0, 0, key, false});
    if (shift) m_ab.ev.push_back({frame + 1, 2, 0, 0, -1, false});
    ++m_ab.keysSent;
}

void BrickApp::abMouse(int frame, float x, float y) { m_ab.ev.push_back({frame, 0, x, y, 0, false}); }

void BrickApp::abClick(int frame) {
    m_ab.ev.push_back({frame, 1, 0, 0, 0, true});
    m_ab.ev.push_back({frame + 1, 1, 0, 0, 0, false});
}

void BrickApp::abIssue(const std::string& kind, const std::string& text) {
    ++m_ab.issues[kind];
    m_ab.log += "    ! " + kind + ": " + text + "\n";
}

// the voxels of the part in its planned pose that land on a free connector of the model (the snap targets of that pose)
bool BrickApp::abConnections(const Brick& planned, std::vector<AbConn>& out, int ignoreBrick) {
    out.clear();
    Held H;
    H.brick = ignoreBrick;
    m_build.buildCache(H);
    const Part& p = m_lib.parts[planned.part];
    for (size_t k = 0; k < p.voxels.size(); ++k) {
        const float3 w = qRot(planned.rot, p.voxels[k]) + planned.pos;
        for (size_t i = 0; i < H.vox.size(); ++i)
            if (length(H.vox[i] - w) < 0.02f && compatible(p.conn[k], H.conn[i])) out.push_back({(int)k, H.vox[i], H.conn[i]});
    }
    return !out.empty();
}

// ---------------------------------------------------------------- the next part of the plan
void BrickApp::abNext() {
    AutoBuild& A = m_ab;
    // the parts set aside first (something may hold them now), then the plan in order
    int pick = -1;
    for (size_t d = 0; d < A.deferred.size() && pick < 0; ++d) {
        Brick b = A.plan.bricks[A.deferred[d]];
        b.pos += A.T;
        std::vector<AbConn> c;
        if (abConnections(b, c, -1)) { pick = A.deferred[d]; A.deferred.erase(A.deferred.begin() + d); }
    }
    while (pick < 0 && !A.todo.empty()) {
        const int i = A.todo.front();
        A.todo.erase(A.todo.begin());
        if (m_opt.buildUpTo > 0 && A.plan.bricks[i].step >= m_opt.buildUpTo) continue;
        if (!A.haveT) { pick = i; break; }
        Brick b = A.plan.bricks[i];
        b.pos += A.T;
        std::vector<AbConn> c;
        if (abConnections(b, c, -1)) { pick = i; break; }
        // a part held by nothing yet: set aside until its neighbours are there (as the user takes the next part first)
        A.deferred.push_back(i);
    }
    if (pick < 0 && !A.deferred.empty()) {   // only parts held by nothing are left: the first one placed by hand
        pick = A.deferred.front();
        A.deferred.erase(A.deferred.begin());
    }
    if (pick < 0) { abFinish(); return; }
    const Brick& pb = A.plan.bricks[pick];
    if (pb.step != A.lastStep) {
        A.lastStep = pb.step;
        char t[64];
        snprintf(t, sizeof(t), "step %d\n", pb.step + 1);
        A.log += t;
    }
    A.cur = pick;
    A.tpos = pb.pos + A.T;
    A.trot = pb.rot;
    A.tries = A.keysSent = A.cPresses = A.arrows = A.views = 0;
    A.trace.clear();
    A.ci = 0;
    A.vi = 0;
    A.cDone = false;
    // the colour, then the part from the library, in hand at the middle of the view
    m_color = pb.color;
    const ImVec2 c((m_stage.x + m_stage.z) * 0.5f, (m_stage.y + m_stage.w) * 0.5f);
    spawn(pb.part, c.x, c.y);
    if (!m_holding) {
        abIssue("spawn", m_lib.parts[pb.part].name + ": the library did not give the part");
        A.scenes[pick] = -1;
        ++A.failed;
        A.phase = 0;
        return;
    }
    A.phase = 1;   // turn it
    A.wait = 2;
}

// ---------------------------------------------------------------- aiming: camera, C, mouse
// One attempt per call: returns true when an attempt was sent (the result is read two frames later).
bool BrickApp::abAim() {
    AutoBuild& A = m_ab;
    const Part& p = m_lib.parts[m_bricks[m_held.brick].part];
    // the views around the place, the open side first (where the part comes from: the middle of its planned box)
    const Box pb = m_build.aabbOf(m_bricks[m_held.brick].part, A.trot, A.tpos);
    while (A.ci < A.conns.size()) {
        const AbConn& c = A.conns[A.ci];
        static const float kYaw[8] = {0, 45, 90, 135, 180, 225, 270, 315};
        static const float kPitchDeg[6] = {55, 20, -20, -55, 85, -85};
        struct V { float yaw, pitch, score; };
        std::vector<V> views;
        float3 out = (pb.mn + pb.mx) * 0.5f - c.s;
        out = length(out) > 1e-4f ? normalize(out) : float3(0, 1, 0);
        for (float pi : kPitchDeg)
            for (float yi : kYaw) {
                vp3d::Camera cam = m_scene.camera;
                cam.yaw = radians(yi);
                cam.pitch = radians(pi);
                cam.target = c.s;
                const float3 e = normalize(cam.eye() - c.s);
                // a stud: seen from where the part comes; a pin, an axle, a hole, a tyre: from the side (seen end-on, the mouse
                // falls on the end of the pin and the snap takes its last voxel: the wheel half a stud too far out)
                const bool axial = c.type != CONN_STUD && c.type != CONN_ANTISTUD;
                views.push_back({yi, pi, axial ? 0.3f * dot(e, out) - std::fabs(dot(e, out)) : dot(e, out)});
                if (std::fabs(pi) > 80) break;   // (straight up / down: one yaw)
            }
        std::sort(views.begin(), views.end(), [](const V& a, const V& b) { return a.score > b.score; });
        const int nv = std::min<int>(10, (int)views.size());
        if (A.vi < nv) {
            const V& v = views[A.vi++];
            m_scene.camera.target = c.s;
            m_scene.camera.yaw = radians(v.yaw);
            m_scene.camera.pitch = radians(v.pitch);
            m_scene.camera.distance = 14.0f;
            m_scene.camera.ortho = false;
            float sx, sy;
            if (!view().project(c.s, sx, sy)) continue;
            abMouse(m_frame + 1, sx + 3, sy + 2);   // (a small move first: the app follows the mouse when it moves)
            abMouse(m_frame + 2, sx, sy);
            ++A.tries;
            ++A.views;
            return true;
        }
        // all views of that connector tried: next connector (its grab set first when the snap took the place but held
        // the part by another voxel: C, as many times as needed)
        if (!A.cDone) {
            A.cDone = true;
            Brick& hb = m_bricks[m_held.brick];
            // first the arrows (the part a stud along the view, its grab on the connector of the same kind): as many presses
            // as studs to go; C (one connector after the other) only when the arrows cannot get there
            {
                int gi = 0;
                float gd = 1e30f;
                for (size_t i = 0; i < p.voxels.size(); ++i) { if (p.conn[i] != p.conn[c.k]) continue; const float d = length(p.voxels[i] - m_held.grab); if (d < gd) { gd = d; gi = (int)i; } }   // (the pivot of the snap for that target: the connector of that kind nearest to the grab)
                const float3 w = qRot(m_held.rot, p.voxels[c.k] - p.voxels[gi]);   // the part must move by -w
                const float mxf = -w.x / kPitch, mzf = -w.z / kPitch;
                const int mx = (int)std::lround(mxf), mz = (int)std::lround(mzf);
                if (gi != c.k && p.conn[gi] == p.conn[c.k] && std::fabs(w.y) < 0.02f && std::fabs(mxf - mx) < 0.05f && std::fabs(mzf - mz) < 0.05f) {
                    float3 r, u, f;
                    m_scene.camera.basis(r, u, f);
                    const float3 fw(f.x, 0, f.z);
                    const bool rx = std::fabs(r.x) >= std::fabs(r.z);
                    const int rs = rx ? (r.x >= 0 ? 1 : -1) : (r.z >= 0 ? 1 : -1);
                    const int fs = rx ? (fw.z >= 0 ? 1 : -1) : (fw.x >= 0 ? 1 : -1);
                    const int ax = rx ? mx * rs : mz * rs, az = rx ? mz * fs : mx * fs;
                    int n = 0;
                    for (int k = 0; k < std::abs(ax); ++k) abKey(m_frame + 1 + 2 * n++, ax > 0 ? ImGuiKey_RightArrow : ImGuiKey_LeftArrow);
                    for (int k = 0; k < std::abs(az); ++k) abKey(m_frame + 1 + 2 * n++, az > 0 ? ImGuiKey_UpArrow : ImGuiKey_DownArrow);
                    A.arrows += n;
                    A.vi = 0;
                    A.wait = 2 * n + 1;
                    return true;
                }
            }
            const int N = (int)p.voxels.size();
            const int g = hb.grab;
            int presses = ((c.k - g) % N + N) % N;
            if (g < 0) presses = c.k + 1;
            if (presses > 0) {
                for (int n = 0; n < presses; ++n) abKey(m_frame + 1 + 2 * n, ImGuiKey_C);
                A.cPresses += presses;
                A.vi = 0;
                A.wait = 2 * presses + 1;
                return true;
            }
        }
        ++A.ci;
        A.vi = 0;
        A.cDone = false;
    }
    return false;
}

// ---------------------------------------------------------------- each frame
void BrickApp::autoBuildFrame() {
    if (!m_abOn) return;
    AutoBuild& A = m_ab;
    if (m_frame == 6 && A.plan.bricks.empty() && A.todo.empty()) {   // the plan read, the scene emptied
        if (!parseLDraw(m_opt.buildPlan, A.plan) || A.plan.bricks.empty()) {
            A.log = "plan not read\n";
            abFinish();
            return;
        }
        standOnFloor(A.plan.bricks);
        std::vector<int> idx(A.plan.bricks.size());
        for (size_t i = 0; i < idx.size(); ++i) idx[i] = (int)i;
        std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return A.plan.bricks[a].step < A.plan.bricks[b].step; });
        A.todo = idx;
        A.scenes.assign(A.plan.bricks.size(), -1);
        char t[256];
        snprintf(t, sizeof(t), "plan: %d parts, %d steps, %d missing from the library, %d mirrored\n", (int)A.plan.bricks.size(), A.plan.steps, A.plan.missing, A.plan.mirrored);
        A.log += t;
        for (auto& [n, k] : A.plan.missingNames) { A.log += "  missing " + n + " x" + std::to_string(k) + "\n"; A.issues["missing part"] += k; }
        if (m_opt.buildCheck) {   // --build-check: the connections of the plan only (each part on the parts before it), at once
            std::string out;
            int floating = 0;
            for (size_t n = 0; n < idx.size(); ++n) {
                const Brick& pb = A.plan.bricks[idx[n]];
                if (m_opt.buildUpTo > 0 && pb.step >= m_opt.buildUpTo) break;
                m_bricks.clear();
                for (size_t q = 0; q < n; ++q) m_bricks.push_back(A.plan.bricks[idx[q]]);
                std::vector<AbConn> c;
                abConnections(pb, c, -1);
                // near misses: a compatible free voxel within 0.3 cm of a voxel of the part
                std::string nearS;
                if (c.empty() && n > 0) {
                    ++floating;
                    Held H;
                    H.brick = -1;
                    m_build.buildCache(H);
                    const Part& p = m_lib.parts[pb.part];
                    int shown = 0;
                    for (size_t k = 0; k < p.voxels.size() && shown < 4; ++k) {
                        const float3 w = qRot(pb.rot, p.voxels[k]) + pb.pos;
                        for (size_t i = 0; i < H.vox.size() && shown < 4; ++i) {
                            const float d = length(H.vox[i] - w);
                            if (d < 0.3f) { nearS += " " + std::string(connName(p.conn[k])) + (compatible(p.conn[k], H.conn[i]) ? "~" : "/" + std::string(connName(H.conn[i])) + "~") + fmt3(H.vox[i] - w); ++shown; }
                        }
                    }
                    if (!shown && !p.voxels.empty()) {   // nothing near: the voxel of the part and the nearest free voxel of the model
                        const float3 w = qRot(pb.rot, p.voxels[0]) + pb.pos;
                        float bd = 1e9f;
                        size_t bi = 0;
                        for (size_t i = 0; i < H.vox.size(); ++i) if (length(H.vox[i] - w) < bd) { bd = length(H.vox[i] - w); bi = i; }
                        if (bd < 1e8f) nearS += " (its " + std::string(connName(p.conn[0])) + " at " + fmt3(w) + ", nearest free " + connName(H.conn[bi]) + " at " + fmt3(H.vox[bi]) + ")";
                        {
                        }
                    }
                }
                char t[400];
                std::string types;
                for (const AbConn& x : c) { types += connName(x.type); types += ' '; if (types.size() > 60) break; }
                snprintf(t, sizeof(t), "#%d s%d %s %s: %s%s\n", (int)idx[n] + 1, pb.step + 1, m_lib.parts[pb.part].name.c_str(), m_lib.palette[pb.color].name.c_str(),
                         c.empty() ? (n ? "FLOATING" : "first") : (std::to_string(c.size()) + " conn " + types).c_str(), nearS.c_str());
                out += t;
            }
            char t[128];
            snprintf(t, sizeof(t), "%d held by nothing\n", floating);
            A.log += t + out;
            m_bricks.clear();
            abFinish();
            return;
        }
        newScene();
        m_build.gridSnap = true;
        m_build.safety = true;
        A.t0 = ImGui::GetTime();
        A.phase = 0;
        A.wait = 4;
        return;
    }
    if (A.plan.bricks.empty()) return;
    if (A.wait > 0) { --A.wait; return; }
    if (!A.ev.empty()) return;   // (inputs still to come)
    switch (A.phase) {
    case 0:
        abNext();
        return;
    case 1: {   // turn it in hand: R (around Y, +90), T (towards the viewer: around the right axis of the view, -90), Shift+T (+90)
        if (sameRot(snapQuat(A.trot), A.trot) == false) abIssue("free angle", m_lib.parts[A.plan.bricks[A.cur].part].name + ": its turn is not a quarter turn, the snap keeps quarter turns");
        float3 r, u, f;
        m_scene.camera.basis(r, u, f);
        const float3 ax = std::fabs(r.x) > std::fabs(r.z) ? float3(r.x > 0 ? 1.0f : -1.0f, 0, 0) : float3(0, 0, r.z > 0 ? 1.0f : -1.0f);
        const float4 want = snapQuat(A.trot);
        struct Node { float4 q; int prev, move; };
        std::vector<Node> nodes{{snapQuat(m_held.rot), -1, -1}};
        int found = sameRot(nodes[0].q, want) ? 0 : -1;
        for (size_t i = 0; i < nodes.size() && found < 0 && nodes.size() < 200; ++i)
            for (int m = 0; m < 3 && found < 0; ++m) {
                const float4 step = m == 0 ? qAxisAngle(float3(0, 1, 0), kPi * 0.5f) : qAxisAngle(ax, (m == 1 ? -1 : 1) * kPi * 0.5f);
                const float4 q = snapQuat(qMul(step, nodes[i].q));
                bool seen = false;
                for (const Node& n : nodes) seen = seen || sameRot(n.q, q);
                if (seen) continue;
                nodes.push_back({q, (int)i, m});
                if (sameRot(q, want)) found = (int)nodes.size() - 1;
            }
        std::vector<int> moves;
        for (int n = found; n > 0; n = nodes[n].prev) moves.push_back(nodes[n].move);
        std::reverse(moves.begin(), moves.end());
        for (size_t k = 0; k < moves.size(); ++k) abKey(m_frame + 1 + 2 * (int)k, moves[k] == 0 ? ImGuiKey_R : ImGuiKey_T, moves[k] == 2);
        A.phase = 2;
        A.wait = 2;
        return;
    }
    case 2: {   // turned: check, then the connectors of the place
        if (!sameRot(m_held.rot, snapQuat(A.trot))) abIssue("turn", m_lib.parts[A.plan.bricks[A.cur].part].name + ": the keys did not give the orientation of the plan");
        if (!A.haveT) {   // the first part: on the floor, at the middle of the view (the plan follows from where it lands)
            m_scene.camera.target = float3(0.4f, 0, 0.4f);
            m_scene.camera.yaw = radians(30.0f);
            m_scene.camera.pitch = radians(50.0f);
            m_scene.camera.distance = 40.0f;
            const ImVec2 c((m_stage.x + m_stage.z) * 0.5f, (m_stage.y + m_stage.w) * 0.5f);
            abMouse(m_frame + 1, c.x + 4, c.y + 3);
            abMouse(m_frame + 2, c.x, c.y);
            A.phase = 4;
            A.wait = 2;
            return;
        }
        abConnections([&] { Brick b = m_bricks[m_held.brick]; b.pos = A.tpos; b.rot = A.trot; return b; }(), A.conns, m_held.brick);
        // the connectors the app would take with the grab it has first (no C needed), the others after
        A.phase = 3;
        A.wait = 0;
        if (A.conns.empty()) {
            abIssue("no connector", m_lib.parts[A.plan.bricks[A.cur].part].name + " at " + fmt3(A.tpos) + ": nothing of the model holds it there (floating, or held by clips / bars the snap does not know)");
            A.phase = 5;   // by hand
        }
        return;
    }
    case 3: {   // an attempt was made: is the ghost where the plan wants it?
        if (A.tries > 0 && m_holding && samePos(m_held.target, A.tpos) && sameRot(m_held.rot, A.trot) && !m_held.blocked) {
            abClick(m_frame + 1);
            A.phase = 6;
            A.wait = 3;
            return;
        }
        // the snap took the connector aimed but held the part by another voxel (the ghost a stud or more aside): the grab
        // is changed at once (arrows, else C), as the user does when he sees the ghost off
        if (A.tries > 0 && !A.cDone && A.ci < A.conns.size() && samePos(m_held.snapVoxel, A.conns[A.ci].s)) A.vi = 1000;
        if (A.tries > 0) {   // (the trace of the attempts: written to the report only when the part fails)
            float3 hp;
            const int hb = pickBrick(m_holdPos.x, m_holdPos.y, &hp, m_held.brick);
            char t[300];
            snprintf(t, sizeof(t), "      try %d: view yaw %.0f pitch %.0f, mouse (%.0f %.0f), over %s %s, snapped on %s\n", A.tries, degrees(m_scene.camera.yaw), degrees(m_scene.camera.pitch),
                     m_holdPos.x, m_holdPos.y, hb >= 0 ? m_lib.parts[m_bricks[hb].part].name.c_str() : "nothing", hb >= 0 ? fmt3(hp).c_str() : "", fmt3(m_held.snapVoxel).c_str());
            A.trace += t;
        }
        if (A.tries > 60 || !abAim()) {
            A.log += A.trace;
            char t[400];
            snprintf(t, sizeof(t), " at %s: %d connectors tried, %d views, the snap never gave the pose (last ghost %s, snapped on %s, wanted %s%s)", fmt3(A.tpos).c_str(), (int)A.conns.size(), A.views,
                     fmt3(m_held.target).c_str(), fmt3(m_held.snapVoxel).c_str(), A.conns.empty() ? "-" : fmt3(A.conns[0].s).c_str(), m_held.blocked ? ", refused: inside another brick" : "");
            abIssue(m_held.blocked ? "blocked" : "snap", m_lib.parts[A.plan.bricks[A.cur].part].name + t);
            {   // what the mouse is over (the last view)
                float3 hp;
                const int hb = pickBrick(m_holdPos.x, m_holdPos.y, &hp, m_held.brick);
                A.log += "      (under the mouse: " + (hb >= 0 ? m_lib.parts[m_bricks[hb].part].name + " at " + fmt3(hp) : std::string("nothing")) + ")\n";
            }
            A.phase = 5;
            return;
        }
        A.wait = std::max(A.wait, 2);
        return;
    }
    case 4: {   // the first part, on the floor: dropped where the snap put it; the plan is moved there
        A.T = m_held.target - A.plan.bricks[A.cur].pos;
        A.haveT = true;
        A.tpos = m_held.target;
        abClick(m_frame + 1);
        A.phase = 6;
        A.wait = 3;
        return;
    }
    case 5: {   // by hand: the pose of the plan set (as with the gizmo), then dropped
        const int b = m_held.brick;
        m_held.target = A.tpos;
        m_held.rot = A.trot;
        m_held.blocked = false;
        m_bricks[b].pos = A.tpos;
        m_bricks[b].rot = A.trot;
        m_bricks[b].free = !sameRot(snapQuat(A.trot), A.trot);
        dropHeld();
        ++A.failed;
        A.phase = 7;
        A.wait = 2;
        return;
    }
    case 6:
    case 7: {   // dropped: compare with the plan
        if (m_holding) { A.wait = 1; return; }
        const int b = (int)m_bricks.size() - 1;
        // the model lifted by the app (a part snapped under it): the plan follows
        if (A.ref >= 0 && A.ref < b) { const float3 d = m_bricks[A.ref].pos - A.refPos; if (length(d) > 1e-4f) { A.T += d; A.tpos += d; A.log += "    (the model was lifted onto the floor by " + fmt3(d) + ")\n"; } }
        if (A.ref < 0) A.ref = b;
        A.refPos = m_bricks[A.ref].pos;
        A.scenes[A.cur] = b;
        const Brick& pb = A.plan.bricks[A.cur];
        const bool good = samePos(m_bricks[b].pos, A.tpos) && sameRot(m_bricks[b].rot, A.trot);
        char t[256];
        snprintf(t, sizeof(t), "  %-14s %-18s %s  tries %d, keys %d (arrows %d, C %d)%s\n", m_lib.parts[pb.part].name.c_str(), m_lib.palette[pb.color].name.c_str(),
                 A.phase == 7 ? "BY HAND" : good ? "ok" : "WRONG", A.tries, A.keysSent, A.arrows, A.cPresses, A.cPresses > 4 ? "  <- many C presses" : "");
        A.log += t;
        if (A.phase == 6) {
            if (good) { ++A.ok; if (A.tries > 1 || A.cPresses) ++A.okRetry; }
            else {
                ++A.mismatched;
                abIssue("wrong pose", m_lib.parts[pb.part].name + " ended at " + fmt3(m_bricks[b].pos) + " instead of " + fmt3(A.tpos));
            }
        }
        A.phase = 0;
        A.wait = 1;
        return;
    }
    }
}

void BrickApp::abFinish() {
    AutoBuild& A = m_ab;
    const std::wstring dir = !m_opt.buildOut.empty() ? m_opt.buildOut : m_opt.buildPlan.substr(0, m_opt.buildPlan.find_last_of(L"\\/"));
    std::string head;
    char t[512];
    snprintf(t, sizeof(t), "BrickIt build driver: %d parts placed by the snap (%d after another try), %d by hand, %d in a wrong pose, %.0f s\n",
             A.ok, A.okRetry, A.failed, A.mismatched, ImGui::GetTime() - A.t0);
    head = t;
    for (auto& [k, n] : A.issues) { snprintf(t, sizeof(t), "  %-14s %d\n", k.c_str(), n); head += t; }
    FILE* f = nullptr;
    if (_wfopen_s(&f, (dir + L"\\build_report.txt").c_str(), L"wb") == 0 && f) {
        fwrite(head.data(), 1, head.size(), f);
        fwrite("\n", 1, 1, f);
        fwrite(A.log.data(), 1, A.log.size(), f);
        fclose(f);
    }
    if (!m_bricks.empty() && !m_opt.buildCheck) {
        std::wstring name = m_opt.buildPlan.substr(m_opt.buildPlan.find_last_of(L"\\/") + 1);
        name = name.substr(0, name.find_last_of(L'.'));
        // (the view of the scene: the whole model, three-quarters from the front, not the last close-up of the driver)
        m_scene.camera.yaw = radians(-40.0f);
        m_scene.camera.pitch = radians(22.0f);
        frameAll();
        saveScene(dir + L"\\" + name + L".brick");
        if (!m_opt.buildPreset.empty()) {   // the whole model in one group, saved as a preset (Scene › Presets)
            m_selected = 0;
            m_multi.clear();
            for (int i = 1; i < (int)m_bricks.size(); ++i) m_multi.push_back(i);
            m_groupCtx.clear();
            groupSelected();
            const int g = (int)m_build.groups.size() - 1;
            m_build.groups[g].name = m_opt.buildPreset;
            savePreset(g, groupMembers(g));
        }
    }
    m_abOn = false;
    m_running = false;
}

}  // namespace brickit
