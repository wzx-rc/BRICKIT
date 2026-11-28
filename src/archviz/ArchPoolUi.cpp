// ArchViz - the pools in the plan (the water hatched, the coping, the terrace dashed, the side of the water feature,
// the depth) and their inspector.
#include "ArchApp.h"
#include "ArchPool.h"
#include "ArchUi.h"
#include <algorithm>
#include <cmath>

namespace archviz {

using namespace vp3d;

void ArchApp::drawPoolPlan(ImDrawList* dl, const Pool& p, bool sel, bool ghost) {
    float2 lo, hi, ol, oh;
    poolRects(p, lo, hi, ol, oh);
    const ImU32 ink = sel ? kAccent : IM_COL32(60, 110, 140, 230);
    const ImVec2 a = planToScreen(float2(lo.x, hi.y)), b = planToScreen(float2(hi.x, lo.y));   // (screen y down)
    // terrace (dashed) and coping
    if (!ghost) {
        const float t = std::max(0.0f, p.terrace);
        const ImVec2 ta = planToScreen(float2(ol.x, oh.y)), tb = planToScreen(float2(oh.x, ol.y));
        const ImVec2 ca = planToScreen(float2(ol.x + t, oh.y - t)), cb = planToScreen(float2(oh.x - t, ol.y + t));
        if (t > 0.05f) {
            dl->AddRectFilled(ta, tb, IM_COL32(236, 228, 214, 160));
            const ImVec2 q[4] = {ta, ImVec2(tb.x, ta.y), tb, ImVec2(ta.x, tb.y)};
            for (int i = 0; i < 4; ++i) {
                const ImVec2 u = q[i], v = q[(i + 1) % 4];
                const float l = std::hypot(v.x - u.x, v.y - u.y), d = 6 * m_ui;
                for (float s = 0; s < l; s += 2 * d) {
                    const float e = std::min(l, s + d);
                    dl->AddLine(ImVec2(u.x + (v.x - u.x) * s / l, u.y + (v.y - u.y) * s / l), ImVec2(u.x + (v.x - u.x) * e / l, u.y + (v.y - u.y) * e / l), alpha(ink, 0.5f), 1.0f * m_ui);
                }
            }
        }
        dl->AddRectFilled(ca, cb, IM_COL32(222, 214, 198, 255));
        dl->AddRect(ca, cb, alpha(ink, 0.8f), 0, 0, 1.0f * m_ui);
    }
    // the water: pale blue, hatched
    dl->AddRectFilled(a, b, IM_COL32(170, 214, 232, ghost ? 140 : 255));
    dl->PushClipRect(ImVec2(std::min(a.x, b.x), std::min(a.y, b.y)), ImVec2(std::max(a.x, b.x), std::max(a.y, b.y)), true);
    const float w = std::fabs(b.x - a.x), h = std::fabs(b.y - a.y), step = 9 * m_ui;
    for (float s = -h; s < w; s += step) dl->AddLine(ImVec2(a.x + s, b.y), ImVec2(a.x + s + h, a.y), IM_COL32(90, 150, 185, 90), 1.0f * m_ui);
    dl->PopClipRect();
    dl->AddRect(a, b, ink, 0, 0, (sel ? 2.0f : 1.4f) * m_ui);
    // the water feature: a thick line on its side
    if (p.feature != kPoolNoFeature && !ghost) {
        float2 e0, e1;
        switch (p.featureSide & 3) {
        case 0: e0 = lo; e1 = float2(hi.x, lo.y); break;
        case 1: e0 = float2(hi.x, lo.y); e1 = hi; break;
        case 2: e0 = float2(lo.x, hi.y); e1 = hi; break;
        default: e0 = lo; e1 = float2(lo.x, hi.y); break;
        }
        const float2 m = (e0 + e1) * 0.5f, d = norm2(e1 - e0) * (p.feature == kPoolWaterWall ? std::min(p.featureWidth * 0.5f + 0.25f, std::sqrt(len2(e1 - e0)) * 0.5f) : std::sqrt(len2(e1 - e0)) * 0.5f);
        dl->AddLine(planToScreen(m - d), planToScreen(m + d), IM_COL32(70, 80, 95, 255), 5.0f * m_ui);
    }
    // its size and depth
    char t[64];
    snprintf(t, sizeof t, "%.2f x %.2f", hi.x - lo.x, hi.y - lo.y);
    const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    ImVec2 ts = ImGui::CalcTextSize(t);
    dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y), IM_COL32(30, 70, 95, 255), t);
    if (!ghost) {
        snprintf(t, sizeof t, "depth %.2f", p.depth);
        ts = ImGui::CalcTextSize(t);
        dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y + 1), IM_COL32(30, 70, 95, 200), t);
    }
}

void ArchApp::poolInspector(float k, ImFont* bold) {
    Pool p = m_b.pools[m_selPool];
    if (bold) ImGui::PushFont(bold, 0.0f);
    ImGui::TextUnformatted("Pool");
    if (bold) ImGui::PopFont();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk2), "Drag it to move it, Delete removes it");
    ImGui::Spacing();
    auto section = [&](const char* s) { ImGui::Spacing(); ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk3), "%s", s); };
    bool ch = false;
    section("SIZE");
    float L = std::fabs(p.b.x - p.a.x), Wd = std::fabs(p.b.y - p.a.y);
    if (fieldM("Length (x)", &L, k, 1.0f, 50.0f)) { p.b.x = std::min(p.a.x, p.b.x) + L; p.a.x = std::min(p.a.x, p.b.x); ch = true; }
    if (fieldM("Width (y)", &Wd, k, 1.0f, 30.0f)) { p.b.y = std::min(p.a.y, p.b.y) + Wd; p.a.y = std::min(p.a.y, p.b.y); ch = true; }
    ch |= fieldM("Depth", &p.depth, k, 0.3f, 4.0f);
    {
        static const char* dp[] = {"0.40 m", "1.20 m", "1.50 m", "2.00 m"};
        static const float dv[] = {0.4f, 1.2f, 1.5f, 2.0f};
        int cur = -1;
        for (int i = 0; i < 4; ++i) if (std::fabs(p.depth - dv[i]) < 0.005f) cur = i;
        if (segButtons("pdepth", dp, 4, cur, k, bold)) { p.depth = dv[cur]; ch = true; }
    }
    section("STONE");
    {
        static const char* sn[] = {"Travertine", "Basalt", "Sandstone"};
        int s = std::clamp(p.stone, 0, kPoolStoneCount - 1);
        if (segButtons("pstone", sn, kPoolStoneCount, s, k, bold) && s != p.stone) { p.stone = s; ch = true; }
        ch |= fieldM("Coping", &p.coping, k, 0.15f, 1.0f);
        ch |= fieldM("Terrace", &p.terrace, k, 0.0f, 8.0f);
        static const char* ln[] = {"Light stone lining", "Mosaic lining"};
        int l = p.lining ? 1 : 0;
        if (segButtons("plining", ln, 2, l, k, bold) && l != p.lining) { p.lining = l; ch = true; }
    }
    section("WATER FEATURE");
    {
        static const char* fn[] = {"None", "Water wall", "Overflow edge"};
        int f = std::clamp(p.feature, 0, kPoolFeatureCount - 1);
        if (segButtons("pfeat", fn, kPoolFeatureCount, f, k, bold) && f != p.feature) { p.feature = f; ch = true; }
        if (p.feature != kPoolNoFeature) {
            static const char* sd[] = {"South", "East", "North", "West"};
            int s = p.featureSide & 3;
            if (segButtons("pside", sd, 4, s, k, bold) && s != p.featureSide) { p.featureSide = s; ch = true; }
        }
        if (p.feature == kPoolWaterWall) ch |= fieldM("Sheet width", &p.featureWidth, k, 0.3f, 6.0f);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk3), p.feature == kPoolWaterWall ? "A stone wall on the coping pours a\nsheet of water into the pool." :
                                                                 p.feature == kPoolOverflow ? "The water runs over the edge into\na gutter behind it." : "Still water.");
    }
    if (ch) { if (finishEdit()) pushUndo(); m_b.pools[m_selPool] = p; edited(); }
}

} // namespace archviz
