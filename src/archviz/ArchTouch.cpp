// ArchViz on iPad: the fingers and the Pencil turned into the input the shared code already reads (Dear ImGui's mouse,
// wheel and buttons), so every tool of the PC works unchanged under a finger.
//   - on a panel: the finger is the mouse (buttons, sliders, the library);
//   - in a view, a drawing tool (room, wall, window, door, stairs, pool, lights, an object in hand): the finger draws;
//   - in a view with Select / Move / Rotate: on something that moves (a wall, an opening and its handles, an object,
//     a stair, a light, a pool, a manipulator) the finger grabs it; on the floor or the sky it turns the view (3D) or
//     slides the plan; a tap selects (or clears the selection);
//   - two fingers: pinch = zoom towards the fingers, slide = pan (3D and plan); a tap with two fingers = undo, three = redo;
//   - the Pencil: always the mouse, at once (precise drawing).
// A finger is decided a frame after it lands (the frame that saw the point tells what is under it) and after a short
// hold or move for the tools, so a second finger arriving at once starts the navigation instead of a click.
#include "ArchApp.h"
#include "ArchUi.h"
#include <algorithm>
#include <cmath>

namespace archviz {

namespace {
enum TouchState { kTIdle = 0, kTPending, kTMouse, kTOrbit, kTNav, kTRest };
float dist(ImVec2 a, ImVec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
}

void ArchApp::resize(uint32_t w, uint32_t h) {
    if (!m_r || !m_r->ready() || w == 0 || h == 0 || (w == m_r->width() && h == m_r->height())) return;
    m_r->resize(w, h);
    m_g->onResize();
}

void ArchApp::saveSession() {
    save(m_savePath);
    savePrefs();
}

bool ArchApp::touchSelectish() const {
    return m_step == 3 || (m_tool == kSelect || m_tool == kMoveTool || m_tool == kRotateTool);
}

// Would a press here grab something (as the Select tool sees it)? The hover of the last frame, at the finger.
// 0: nothing (the finger turns the view), 1: grabbed at once, 2: grabbed after a short still hold (a wall that is not
// selected in the 3D view: inside a room the walls fill the screen, a quick swipe on one still turns the view).
int ArchApp::touchProbe() {
    if (m_leafHover.leaf >= 0 || m_gzHover.kind >= 0) return 1;
    for (const Pill& p : m_pillsPrev) if (inRect(m_mouse, p.rect)) return 1;
    if (m_step == 0 && m_tool == kSelect && inRect(m_mouse, m_r3)) {   // (the walls in the 3D view, ArchWall3D.cpp)
        if (m_selKind == 1 && m_selWall >= 0 && m_selWall < (int)m_b.walls.size()) {
            const Wall& W = m_b.walls[m_selWall];
            for (int e = 0; e < 2; ++e) {
                ImVec2 sp;
                if (project(m_b.nodes[e ? W.b : W.a].p, 0.0f, sp) && dist(sp, m_mouse) < 22 * m_ui) return 1;
            }
        }
        const int w = wallAtRay(m_mouse);
        if (w >= 0) return (m_selKind == 1 || m_selKind == 2) && m_selWall == w ? 1 : 2;
    }
    if (m_hoverView == 0) return m_step == 1 && inRect(m_mouse, m_r3) && itemAtRay(m_mouse) >= 0 ? 1 : 0;
    const int k = m_selKind, w = m_selWall, o = m_selOp, r = m_selRoom, it = m_selItem, st = m_selStair, fx = m_selFixture, pl = m_selPool;
    const bool dirty = m_selDirty;
    pickSelect(m_raw);
    const int hit = m_selKind;
    m_selKind = k; m_selWall = w; m_selOp = o; m_selRoom = r; m_selItem = it; m_selStair = st; m_selFixture = fx; m_selPool = pl;
    m_selDirty = dirty;
    return hit != 0 && hit != 3 ? 1 : 0;   // (a room is selected by a tap, not dragged: a drag on it turns the view)
}

void ArchApp::touchBegan(uint64_t id, float x, float y, bool pencil) {
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 p(x, y);
    m_tp.push_back({id, p, p, ImGui::GetTime(), pencil});
    const int n = (int)m_tp.size();
    m_tMaxFingers = std::max(m_tMaxFingers, n);
    if (n == 1) {
        m_tFrames = 0;
        m_tStart = ImGui::GetTime();
        m_tMaxFingers = 1;
        m_tMaxMove = 0;
        io.AddMouseSourceEvent(pencil ? ImGuiMouseSource_Pen : ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(x, y);
        if (pencil) { io.AddMouseButtonEvent(ImGuiMouseButton_Left, true); m_tState = kTMouse; }
        else m_tState = kTPending;
        return;
    }
    if (n == 2 && (m_tState == kTPending || m_tState == kTOrbit)) {
        if (m_tState == kTOrbit) io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        const ImVec2 c((m_tp[0].p.x + m_tp[1].p.x) * 0.5f, (m_tp[0].p.y + m_tp[1].p.y) * 0.5f);
        m_tPinch = std::max(1.0f, dist(m_tp[0].p, m_tp[1].p));
        io.AddMousePosEvent(c.x, c.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Middle, true);   // (the middle drag pans the view or the plan)
        m_tState = kTNav;
        return;
    }
    if (n >= 3 && m_tState == kTNav) {
        io.AddMouseButtonEvent(ImGuiMouseButton_Middle, false);
        m_tState = kTRest;
    }
}

void ArchApp::touchMoved(uint64_t id, float x, float y) {
    ImGuiIO& io = ImGui::GetIO();
    int i = 0;
    while (i < (int)m_tp.size() && m_tp[i].id != id) ++i;
    if (i == (int)m_tp.size()) return;
    m_tp[i].p = ImVec2(x, y);
    m_tMaxMove = std::max(m_tMaxMove, dist(m_tp[i].p, m_tp[i].p0));
    if ((m_tState == kTMouse || m_tState == kTOrbit) && i == 0) io.AddMousePosEvent(x, y);
    if (m_tState == kTNav && m_tp.size() >= 2) {
        const ImVec2 c((m_tp[0].p.x + m_tp[1].p.x) * 0.5f, (m_tp[0].p.y + m_tp[1].p.y) * 0.5f);
        io.AddMousePosEvent(c.x, c.y);
        const float d = std::max(1.0f, dist(m_tp[0].p, m_tp[1].p));
        // the wheel of the PC: the 3D view goes by x0.88 a notch, the plan by x1.15 (the pinch keeps the fingers' ratio)
        const bool plan = inRect(c, m_rp);
        const float w = std::log(d / m_tPinch) / std::log(plan ? 1.15f : 1.0f / 0.88f);
        if (std::fabs(w) > 0.02f) { io.AddMouseWheelEvent(0, w); m_tPinch = d; }
    }
}

void ArchApp::touchEnded(uint64_t id, float x, float y, bool cancelled) {
    ImGuiIO& io = ImGui::GetIO();
    int i = 0;
    while (i < (int)m_tp.size() && m_tp[i].id != id) ++i;
    if (i == (int)m_tp.size()) return;
    m_tp[i].p = ImVec2(x, y);
    m_tMaxMove = std::max(m_tMaxMove, dist(m_tp[i].p, m_tp[i].p0));
    const bool primary = i == 0;
    const ImVec2 p0 = m_tp[i].p0;
    m_tp.erase(m_tp.begin() + i);
    switch (m_tState) {
    case kTPending:   // a tap: a click where the finger landed
        if (!cancelled) {
            io.AddMousePosEvent(p0.x, p0.y);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        }
        m_tState = m_tp.empty() ? kTIdle : kTRest;
        break;
    case kTMouse:
        if (primary) {
            if (cancelled) io.AddKeyEvent(ImGuiKey_Escape, true), io.AddKeyEvent(ImGuiKey_Escape, false);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            m_tState = m_tp.empty() ? kTIdle : kTRest;
        }
        break;
    case kTOrbit:
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, false);
        m_tState = m_tp.empty() ? kTIdle : kTRest;
        break;
    case kTNav:
        io.AddMouseButtonEvent(ImGuiMouseButton_Middle, false);
        m_tState = m_tp.empty() ? kTIdle : kTRest;
        break;
    default: break;
    }
    if (m_tp.empty()) {
        // a quick tap of two / three fingers that did not move: undo / redo
        if (!cancelled && m_tMaxFingers >= 2 && m_tMaxMove < 14 * m_ui && ImGui::GetTime() - m_tStart < 0.4) {
            if (m_tMaxFingers == 2) { undo(); toast("Undo"); }
            else { redo(); toast("Redo"); }
        }
        m_tState = kTIdle;
        m_tMaxFingers = 0;
    }
}

// Before each frame: the decision for a finger that landed alone (it needed the frame that saw what is under it).
void ArchApp::touchFrame() {
    if (m_tState != kTPending || m_tp.size() != 1) return;
    if (++m_tFrames < 2) return;
    ImGuiIO& io = ImGui::GetIO();
    const TouchPt& t = m_tp[0];
    const bool moved = m_tMaxMove > 9 * m_ui, held = ImGui::GetTime() - m_tStart > 0.14;
    auto toMouse = [&]() {
        io.AddMousePosEvent(t.p0.x, t.p0.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        if (dist(t.p, t.p0) > 0.5f) io.AddMousePosEvent(t.p.x, t.p.y);
        m_tState = kTMouse;
    };
    if (m_uiHover) { toMouse(); return; }
    const int grab = touchSelectish() ? touchProbe() : 1;
    if (grab == 1) { if (moved || held) toMouse(); return; }
    if (grab == 2 && !moved) { if (ImGui::GetTime() - m_tStart > 0.3) toMouse(); return; }
    if (moved) {   // the floor or the sky: the view turns (3D), the plan slides
        io.AddMousePosEvent(t.p0.x, t.p0.y);
        io.AddMouseButtonEvent(ImGuiMouseButton_Right, true);
        io.AddMousePosEvent(t.p.x, t.p.y);
        m_tState = kTOrbit;
    }
}

// The buttons the keyboard gives on the PC: Done (the end of a chain of walls), Delete (the selection).
void ArchApp::drawTouchExtras() {
    if (!m_opt.ipad) return;
    const bool canDelete = m_selKind == 1 || m_selKind == 2 || m_selKind == 4 || m_selKind == 5 || m_selKind == 6 || m_selKind == 7;
    if (!m_drawing && !canDelete && m_tool != kPlace) return;
    const float k = m_ui;
    const ImVec2 ds = ImGui::GetIO().DisplaySize;
    // above the right end of the tools (the hint of the bottom left may sit above their left end)
    const float x = m_toolsRect.z > m_toolsRect.x ? m_toolsRect.z : ds.x * 0.5f;
    const float y = m_toolsRect.w > m_toolsRect.y ? m_toolsRect.y - 8 * k : ds.y - 100 * k;
    ImGui::SetNextWindowPos(ImVec2(x, y), 0, ImVec2(1, 1));
    ImGui::Begin("##touchextras", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                 ImGuiWindowFlags_NoFocusOnAppearing);
    const ImVec2 bs(96 * k, 34 * k);
    bool first = true;
    if (m_drawing) {
        if (ImGui::Button("Done", bs)) m_drawing = false;
        first = false;
    }
    if (m_tool == kPlace) {
        if (!first) ImGui::SameLine();
        if (ImGui::Button("Cancel", bs)) { m_tool = m_furnishTool; m_libDragPlace = false; }
        first = false;
    }
    if (canDelete && !m_drawing) {
        if (!first) ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.80f, 0.18f, 0.16f, 1));
        if (ImGui::Button("Delete", bs)) deleteSelection();
        ImGui::PopStyleColor();
    }
    ImGui::End();
}

// Linux tests of the gestures (--touch-test orbit | pinch | pan | undo | tap): fingers played at set frames.
void ArchApp::touchTestStep() {
    if (m_opt.touchTest.empty()) return;
    const ImVec2 c((m_r3.x + m_r3.z) * 0.5f, (m_r3.y + m_r3.w) * 0.5f);
    const int f = m_frame - 12;   // (after the script of frame 2)
    if (f < 0 || f > 40) return;
    const std::string& t = m_opt.touchTest;
    if (t == "orbit") {
        if (f == 0) touchBegan(1, c.x, c.y, false);
        else if (f < 30) touchMoved(1, c.x + f * 14.0f, c.y - f * 3.0f);
        else if (f == 30) touchEnded(1, c.x + 30 * 14.0f, c.y - 90, false);
    } else if (t == "pinch" || t == "pan") {
        const float s = t == "pinch" ? 1.0f : 0.0f, dx = t == "pan" ? 1.0f : 0.0f;
        if (f == 0) { touchBegan(1, c.x - 60, c.y, false); touchBegan(2, c.x + 60, c.y, false); }
        else if (f < 30) { touchMoved(1, c.x - 60 - f * 8 * s + f * 10 * dx, c.y); touchMoved(2, c.x + 60 + f * 8 * s + f * 10 * dx, c.y); }
        else if (f == 30) { touchEnded(1, 0, 0, false); touchEnded(2, 0, 0, false); }
    } else if (t == "undo" || t == "redo") {
        if (f == 0) { touchBegan(1, c.x - 40, c.y, false); touchBegan(2, c.x + 40, c.y, false); if (t == "redo") touchBegan(3, c.x, c.y + 40, false); }
        else if (f == 3) { touchEnded(1, c.x - 40, c.y, false); touchEnded(2, c.x + 40, c.y, false); if (t == "redo") touchEnded(3, c.x, c.y + 40, false); }
    } else if (t == "wall") {   // a finger held on a wall (the first one alive), then slid: the wall follows
        static ImVec2 w0;
        if (f == 0) {
            for (int i = 0; i < (int)m_b.walls.size(); ++i)
                if (m_b.walls[i].alive && project((m_b.nodes[m_b.walls[i].a].p + m_b.nodes[m_b.walls[i].b].p) * 0.5f, 1.2f, w0)) break;
            touchBegan(1, w0.x, w0.y, false);
        } else if (f > 24 && f < 40) touchMoved(1, w0.x + (f - 24) * 12.0f, w0.y + (f - 24) * 4.0f);
        else if (f == 40) touchEnded(1, w0.x + 16 * 12.0f, w0.y + 64, false);
    } else if (t == "tap") {
        if (f == 0) touchBegan(1, c.x, c.y, false);
        else if (f == 2) touchEnded(1, c.x, c.y, false);
    }
}

} // namespace archviz
