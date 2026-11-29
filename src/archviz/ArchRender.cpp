// ArchViz - the Render step: the cameras saved with the building (a list with their thumbnails, the lens in mm, two-
// point perspective), the image of a view rendered to a file (size, PNG / JPEG, samples or a time budget, Ray tracing
// or RT DLSS), a progress bar with Cancel, and a queue of renders run one after the other.
#include "ArchApp.h"
#include "ArchUi.h"
#include "Image.h"
#include "Platform.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#ifdef _WIN32
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>
#endif

namespace archviz {

using namespace vp3d;

namespace {

void uiTitle(const char* t, const char* sub, ImFont* bold) {
    if (bold) ImGui::PushFont(bold, 0.0f);
    ImGui::TextUnformatted(t);
    if (bold) ImGui::PopFont();
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk2), "%s", sub);
    ImGui::Spacing();
}
void uiSection(const char* t) { ImGui::Spacing(); ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk3), "%s", t); }

const int kLongSide[] = {1920, 2560, 3840, 5120};
const char* kSizeNames[] = {"HD", "QHD", "4K", "5K"};
const float kAspect[] = {16.0f / 9.0f, 3.0f / 2.0f, 4.0f / 3.0f, 1.0f, 4.0f / 5.0f};
const char* kAspectNames[] = {"16:9", "3:2", "4:3", "1:1", "4:5"};
const int kSpp[] = {256, 1024, 4096};
const char* kSppNames[] = {"Draft 256", "Good 1024", "Final 4096"};

// the lens: focal length (mm, full frame 36 x 24) <-> vertical field of view
float fovOfMm(float mm) { return 2.0f * std::atan(12.0f / std::max(4.0f, mm)); }
float mmOfFov(float fov) { return 12.0f / std::tan(std::max(0.05f, fov) * 0.5f); }

bool writeFile(const std::wstring& path, const std::vector<uint8_t>& data) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
    const bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

#ifdef _WIN32
// JPEG through WIC (quality 0.92), as the PNG of Image.cpp
bool encodeJpg(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, std::vector<uint8_t>& out) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> f;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    ComPtr<IStream> mem;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &mem))) return false;
    ComPtr<IWICBitmapEncoder> enc;
    f->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc);
    if (!enc || FAILED(enc->Initialize(mem.Get(), WICBitmapEncoderNoCache))) return false;
    ComPtr<IWICBitmapFrameEncode> fr;
    ComPtr<IPropertyBag2> props;
    enc->CreateNewFrame(&fr, &props);
    if (props) {
        PROPBAG2 opt = {};
        opt.pstrName = (LPOLESTR)L"ImageQuality";
        VARIANT v = {};
        v.vt = VT_R4;
        v.fltVal = 0.92f;
        props->Write(1, &opt, &v);
    }
    fr->Initialize(props.Get());
    fr->SetSize(w, h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    fr->SetPixelFormat(&fmt);
    std::vector<uint8_t> px((size_t)w * h * 3);
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i) { px[i * 3] = rgba[i * 4 + 2]; px[i * 3 + 1] = rgba[i * 4 + 1]; px[i * 3 + 2] = rgba[i * 4]; }
    fr->WritePixels(h, w * 3, (UINT)px.size(), px.data());
    fr->Commit();
    enc->Commit();
    STATSTG st = {};
    mem->Stat(&st, STATFLAG_NONAME);
    out.resize((size_t)st.cbSize.QuadPart);
    LARGE_INTEGER zero = {};
    mem->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG got = 0;
    mem->Read(out.data(), (ULONG)out.size(), &got);
    return got == out.size() && !out.empty();
}
#else
bool encodeJpg(const std::vector<uint8_t>&, uint32_t, uint32_t, std::vector<uint8_t>&) { return false; }
#endif

std::wstring rendersDir() {
    const std::wstring d = brickit::plat::dataDir() + L"/ArchViz/renders";
    brickit::plat::makeDir(d);
    return d;
}

} // namespace

Camera ArchApp::twoPointCamera(const Camera& c, float& v0, float& v1, float& taller) {
    // the eye stays, the camera turns level; the band the tilted view looked at is cut out of a taller image
    const float p = std::clamp(c.pitch, -0.6f, 0.6f);
    const float T = std::tan(c.fovY * 0.5f);
    const float s = std::clamp(-std::tan(p) / T, -1.0f, 1.0f);   // shift of the centre, in half images (up +)
    Camera o = c;
    const float3 eye = c.eye();
    o.pitch = 0;
    o.target = eye - float3(std::sin(c.yaw), 0, std::cos(c.yaw)) * c.distance;
    taller = 1.0f + std::fabs(s);
    o.fovY = 2.0f * std::atan(T * taller);
    const float yc = s / taller;   // the centre of the band (ndc, up), its half height 1 / taller
    v0 = 0.5f - 0.5f * (yc + 1.0f / taller);
    v1 = 0.5f - 0.5f * (yc - 1.0f / taller);
    return o;
}

void ArchApp::renderSize(int& w, int& h) const {
    const int L = kLongSide[std::clamp(m_renderSize, 0, 3)];
    const float a = kAspect[std::clamp(m_renderAspect, 0, 4)];
    if (a >= 1) { w = L; h = (int)std::lround(L / a); }
    else { h = L; w = (int)std::lround(L * a); }
    w &= ~1; h &= ~1;
}

ArchApp::RenderJob ArchApp::jobFromSettings(int view) const {
    RenderJob j;
    j.view = view;
    if (view >= 0 && view < (int)m_b.views.size()) {
        const Building::View& v = m_b.views[view];
        j.cam = m_scene.camera;
        j.cam.target = v.target; j.cam.yaw = v.yaw; j.cam.pitch = v.pitch; j.cam.distance = v.distance; j.cam.fovY = v.fovY;
        j.twoPoint = v.twoPoint; j.ceiling = v.ceiling; j.level = v.level;
        j.label = v.name;
        j.ev = v.ev;
    } else {
        j.cam = m_scene.camera;
        j.twoPoint = m_twoPoint; j.ceiling = m_ceiling; j.level = m_level;
        j.label = "Current view";
        j.ev = m_ev;
    }
    renderSize(j.w, j.h);
    j.spp = kSpp[std::clamp(m_renderSpp, 0, 2)];
    j.minutes = m_renderMinutes;
    j.mode = m_opt.ipad ? 0 : m_renderMode;   // (iPad: the HQ of the Lit renderer)
    j.jpg = m_renderJpg;
    return j;
}

void ArchApp::goToView(int i) {
    if (i < 0 || i >= (int)m_b.views.size()) return;
    const Building::View& v = m_b.views[i];
    Camera& c = m_scene.camera;
    c.target = v.target; c.yaw = v.yaw; c.pitch = v.pitch; c.distance = v.distance; c.fovY = v.fovY;
    m_twoPoint = v.twoPoint;
    if (v.ev >= 0 && m_autoExposure) m_ev = v.ev;
    if (v.level != m_level && v.level < (int)m_b.levels.size()) { m_level = v.level; m_sceneDirty = true; }
    if (v.ceiling != m_ceiling) { m_ceiling = v.ceiling; m_sceneDirty = true; }
    if (!m_viewThumb.count(v.id)) { m_thumbPending = v.id; m_thumbWait = 40; }   // (its thumbnail once it has converged)
}

// ---- the panel of the step
void ArchApp::renderPanel(float k, ImFont* bold) {
    uiTitle("Render", "Save views, render them to image files", bold);
    uiSection("CAMERAS");
    int del = -1;
    for (int i = 0; i < (int)m_b.views.size(); ++i) {
        Building::View& v = m_b.views[i];
        ImGui::PushID(v.id);
        const ImVec2 ts(112 * k, 63 * k);
        const auto it = m_viewThumb.find(v.id);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("go", ts)) goToView(i);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (it != m_viewThumb.end() && it->second) dl->AddImageRounded(it->second, p, ImVec2(p.x + ts.x, p.y + ts.y), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 6 * k);
        else {
            dl->AddRectFilled(p, ImVec2(p.x + ts.x, p.y + ts.y), kHollow, 6 * k);
            const ImVec2 c(p.x + ts.x * 0.5f, p.y + ts.y * 0.5f);   // a small camera
            dl->AddRect(ImVec2(c.x - 12 * k, c.y - 8 * k), ImVec2(c.x + 8 * k, c.y + 8 * k), kInk3, 2 * k, 0, 1.5f * k);
            dl->AddTriangleFilled(ImVec2(c.x + 8 * k, c.y), ImVec2(c.x + 15 * k, c.y - 6 * k), ImVec2(c.x + 15 * k, c.y + 6 * k), kInk3);
        }
        if (ImGui::IsItemHovered()) dl->AddRect(p, ImVec2(p.x + ts.x, p.y + ts.y), kAccent, 6 * k, 0, 2 * k);
        ImGui::SameLine();
        ImGui::BeginGroup();
        char nb[64];
        snprintf(nb, sizeof nb, "%s", v.name.c_str());
        ImGui::SetNextItemWidth(130 * k);
        if (ImGui::InputText("##vn", nb, sizeof nb, ImGuiInputTextFlags_EnterReturnsTrue)) { pushUndo(); v.name = nb; touched(); }
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk3), "%.0f mm%s", mmOfFov(v.fovY), v.twoPoint ? ", 2-point" : "");
        if (ImGui::SmallButton("Update")) {   // to the camera as it is now
            pushUndo();
            const Camera& c = m_scene.camera;
            v.target = c.target; v.yaw = c.yaw; v.pitch = c.pitch; v.distance = c.distance; v.fovY = c.fovY;
            v.twoPoint = m_twoPoint; v.ceiling = m_ceiling; v.level = m_level; v.ev = m_ev;
            m_thumbPending = v.id; m_thumbWait = 2;
            touched();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Queue")) m_queue.push_back(jobFromSettings(i));
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) del = i;
        ImGui::EndGroup();
        ImGui::PopID();
    }
    if (del >= 0) {
        pushUndo();
        const auto t = m_viewThumb.find(m_b.views[del].id);
        if (t != m_viewThumb.end()) { if (t->second) m_g->releaseTexture(t->second); m_viewThumb.erase(t); }
        m_b.views.erase(m_b.views.begin() + del);
        touched();
    }
    if (ImGui::Button("+ Save this view")) {
        pushUndo();
        Building::View v;
        int id = 0;
        for (const Building::View& o : m_b.views) id = std::max(id, o.id);
        v.id = id + 1;
        v.name = "View " + std::to_string(m_b.views.size() + 1);
        const Camera& c = m_scene.camera;
        v.target = c.target; v.yaw = c.yaw; v.pitch = c.pitch; v.distance = c.distance; v.fovY = c.fovY;
        v.twoPoint = m_twoPoint; v.ceiling = m_ceiling; v.level = m_level; v.ev = m_ev;
        m_b.views.push_back(v);
        m_thumbPending = v.id; m_thumbWait = 2;
        touched();
    }
    uiSection("LENS");
    {
        float mm = mmOfFov(m_scene.camera.fovY);
        ImGui::SetNextItemWidth(200 * k);
        if (ImGui::SliderFloat("##mm", &mm, 12.0f, 85.0f, "%.0f mm focal length")) m_scene.camera.fovY = fovOfMm(mm);
        static const char* lens[] = {"16", "24", "35", "50"};
        static const float lv[] = {16, 24, 35, 50};
        int cur = -1;
        for (int i = 0; i < 4; ++i) if (std::fabs(mm - lv[i]) < 0.5f) cur = i;
        if (segButtons("lens", lens, 4, cur, k, bold)) m_scene.camera.fovY = fovOfMm(lv[cur]);
        ImGui::Checkbox("Two-point perspective (verticals straight)", &m_twoPoint);
    }
    uiSection("IMAGE");
    segButtons("rsize", kSizeNames, 4, m_renderSize, k, bold);
    segButtons("raspect", kAspectNames, 5, m_renderAspect, k, bold);
    int w = 0, h = 0;
    renderSize(w, h);
    {
        static const char* fm[] = {"PNG", "JPEG"};
        int f = m_renderJpg ? 1 : 0;
        if (segButtons("rfmt", fm, 2, f, k, bold)) m_renderJpg = f == 1;
        ImGui::SameLine();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk2), "%d x %d", w, h);
    }
    if (m_opt.ipad) {   // (iPad: HQ, no ray tracing; the images go to Files)
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk2), "HQ render. Images in Files > ArchViz > renders.");
    } else {
    uiSection("QUALITY");
    segButtons("rspp", kSppNames, 3, m_renderSpp, k, bold);
    {
        static const char* md[] = {"RT DLSS (denoised)", "Ray tracing"};
        int m = m_renderMode == 2 ? 0 : 1;
        if (segButtons("rmode", md, 2, m, k, bold)) m_renderMode = m == 0 ? 2 : 1;
        ImGui::SetNextItemWidth(200 * k);
        ImGui::SliderFloat("##rmin", &m_renderMinutes, 0.0f, 30.0f, m_renderMinutes < 0.05f ? "No time limit" : "At most %.1f min");
    }
    }
    ImGui::Spacing();
    const bool busy = m_job >= 0;
    if (busy) ImGui::BeginDisabled();
    if (ImGui::Button("Render this view")) {
        m_queue.push_back(jobFromSettings(-1));
        if (m_job < 0) startNextJob();
    }
    ImGui::SameLine();
    if (ImGui::Button("Queue it")) m_queue.push_back(jobFromSettings(-1));
    if (busy) ImGui::EndDisabled();
    // the queue
    int waiting = 0;
    for (const RenderJob& j : m_queue) waiting += j.state == 0;
    if (!m_queue.empty()) {
        uiSection("QUEUE");
        for (int i = 0; i < (int)m_queue.size(); ++i) {
            const RenderJob& j = m_queue[i];
            static const char* st[] = {"waiting", "rendering", "done", "failed", "cancelled"};
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(j.state == 2 ? kOk : j.state == 1 ? kAccent : kInk2), "%d. %s  %dx%d  %s", i + 1, j.label.c_str(), j.w, j.h, st[std::clamp(j.state, 0, 4)]);
        }
        if (waiting && m_job < 0 && ImGui::Button("Render the queue")) startNextJob();
        if (m_job < 0) { ImGui::SameLine(); if (ImGui::Button("Clear")) m_queue.clear(); }
    }
    if (!m_lastRender.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk3), "Last: %s", m_lastRender.c_str());
    }
#ifdef _WIN32
    if (ImGui::Button("Open the renders folder")) ShellExecuteW(nullptr, L"open", rendersDir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#endif
}

void ArchApp::startNextJob() {
    m_job = -1;
    for (int i = 0; i < (int)m_queue.size(); ++i) if (m_queue[i].state == 0) { m_job = i; break; }
    if (m_job < 0) return;
    RenderJob& j = m_queue[m_job];
    j.state = 1;
    m_jobPrevCam = m_scene.camera;
    m_jobPrevQuality = m_quality; m_jobPrevLevel = m_level; m_jobPrevCeiling = m_ceiling;
    m_quality = j.mode;
    if (j.level != m_level && j.level < (int)m_b.levels.size()) { m_level = j.level; m_sceneDirty = true; }
    if (j.ceiling != m_ceiling) { m_ceiling = j.ceiling; m_sceneDirty = true; }
    m_jobStart = ImGui::GetTime();
    m_jobFrames = 0;
    m_aeSettled = false;
    if (j.ev >= 0) m_ev = j.ev;   // (the exposure its view had: a short way to settle)
    m_r->resetAccumulation();
}

void ArchApp::finishJob(bool ok) {
    if (m_job < 0) return;
    RenderJob& j = m_queue[m_job];
    if (ok) {
        std::vector<uint8_t> img, crop;
        uint32_t w = 0, h = 0;
        ok = m_r->readViewport(img, w, h) && w > 0 && h > 0;   // (an engine that keeps its targets to the window: smaller)
        if (ok) {   // two-point: the band of the view out of the taller image
            uint32_t y0 = 0, rows = h;
            if (j.twoPoint) {
                float v0, v1, taller;
                twoPointCamera(j.cam, v0, v1, taller);
                y0 = std::min(h - 1, (uint32_t)std::lround(v0 * h));
                rows = std::max(1u, std::min(h - y0, (uint32_t)std::lround((v1 - v0) * h)));
            }
            crop.assign(img.begin() + (size_t)y0 * w * 4, img.begin() + (size_t)(y0 + rows) * w * 4);
            for (size_t i = 3; i < crop.size(); i += 4) crop[i] = 255;
            std::vector<uint8_t> file;
            ok = j.jpg ? encodeJpg(crop, w, rows, file) : brickit::encodePng(crop, w, rows, file);
            if (ok) {
                char stamp[32];
                const std::time_t t = std::time(nullptr);
                std::tm tm = {};
#ifdef _WIN32
                localtime_s(&tm, &t);
#else
                localtime_r(&t, &tm);
#endif
                std::strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", &tm);
                std::string nm;
                for (char c : j.label) nm += (std::isalnum((unsigned char)c) ? c : '_');
                j.file = rendersDir() + L"/" + brickit::plat::fromUtf8(nm + "_" + stamp + "_" + std::to_string(w) + "x" + std::to_string(rows) + (j.jpg ? ".jpg" : ".png"));
                ok = writeFile(j.file, file);
                if (ok) m_lastRender = brickit::plat::toUtf8(j.file.substr(j.file.find_last_of(L"/\\") + 1));
            }
        }
        j.state = ok ? 2 : 3;
        if (ok) toast("Saved " + m_lastRender);
        else toast("The render could not be saved");
    } else j.state = 4;
    m_scene.camera = m_jobPrevCam;
    m_quality = m_jobPrevQuality;
    if (m_level != m_jobPrevLevel || m_ceiling != m_jobPrevCeiling) { m_level = m_jobPrevLevel; m_ceiling = m_jobPrevCeiling; m_sceneDirty = true; }
    m_r->resetAccumulation();
    const bool cancelled = !ok && j.state == 4;
    m_job = -1;
    if (!cancelled) startNextJob();   // (the rest of the queue)
}

// ---- each frame: the end of the job (samples or time), the thumbnail of a view
void ArchApp::renderStep() {
    if (m_job >= 0) {
        const RenderJob& j = m_queue[m_job];
        const double el = ImGui::GetTime() - m_jobStart;
        const bool timeUp = j.minutes > 0.01f && el > j.minutes * 60.0;
        const bool exposed = !m_autoExposure || m_aeSettled || el > 30.0;   // (the auto exposure of its view settled)
        if (++m_jobFrames > 4 && exposed && ((int)m_r->sampleCount() >= j.spp || timeUp)) finishJob(true);   // (its first frames: the count of the view before)
    } else if (m_thumbPending && --m_thumbWait <= 0) {
        std::vector<uint8_t> img;
        uint32_t w = 0, h = 0;
        if (m_r->readViewport(img, w, h) && w > 16 && h > 16) {   // 16:9 out of its middle, 192 x 108
            const int tw = 192, th = 108;
            float cw = (float)w, ch = cw * 9.0f / 16.0f;
            if (ch > h) { ch = (float)h; cw = ch * 16.0f / 9.0f; }
            const float x0 = (w - cw) * 0.5f, y0 = (h - ch) * 0.5f;
            std::vector<uint8_t> t((size_t)tw * th * 4);
            for (int y = 0; y < th; ++y)
                for (int x = 0; x < tw; ++x) {
                    int acc[3] = {0, 0, 0};
                    for (int s = 0; s < 4; ++s) {   // 2 x 2 samples
                        const int sx = std::clamp((int)(x0 + (x + 0.25f + 0.5f * (s & 1)) * cw / tw), 0, (int)w - 1);
                        const int sy = std::clamp((int)(y0 + (y + 0.25f + 0.5f * (s >> 1)) * ch / th), 0, (int)h - 1);
                        for (int c = 0; c < 3; ++c) acc[c] += img[((size_t)sy * w + sx) * 4 + c];
                    }
                    for (int c = 0; c < 3; ++c) t[((size_t)y * tw + x) * 4 + c] = (uint8_t)(acc[c] / 4);
                    t[((size_t)y * tw + x) * 4 + 3] = 255;
                }
            auto it = m_viewThumb.find(m_thumbPending);
            if (it != m_viewThumb.end() && it->second) m_g->releaseTexture(it->second);
            m_viewThumb[m_thumbPending] = m_g->createTexture(t.data(), tw, th);
        }
        m_thumbPending = 0;
    }
}

// ---- the progress of a render, over the view
void ArchApp::renderOverlay() {
    if (m_job < 0) return;
    const RenderJob& j = m_queue[m_job];
    const float k = m_ui;
    const ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings;
    ImGui::SetNextWindowPos(ImVec2((m_r3.x + m_r3.z) * 0.5f, m_r3.y + 90 * k), 0, ImVec2(0.5f, 0));
    ImGui::Begin("##renderjob", nullptr, fl);
    const double el = ImGui::GetTime() - m_jobStart;
    const int spp = (int)m_r->sampleCount();
    float frac = std::min(1.0f, spp / (float)std::max(1, j.spp));
    if (j.minutes > 0.01f) frac = std::max(frac, (float)std::min(1.0, el / (j.minutes * 60.0)));
    int waiting = 0;
    for (const RenderJob& q : m_queue) waiting += q.state == 0;
    ImGui::Text("Rendering %s  %d x %d%s", j.label.c_str(), j.w, j.h, waiting ? "" : "");
    char ov[64];
    snprintf(ov, sizeof ov, "%d / %d samples", spp, j.spp);
    ImGui::ProgressBar(frac, ImVec2(320 * k, 0), ov);
    const double left = frac > 0.02f ? el / frac - el : -1;
    if (left >= 0) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk2), "%d:%02d elapsed, about %d:%02d left%s", (int)el / 60, (int)el % 60, (int)left / 60, (int)left % 60, waiting ? "  (more in the queue)" : "");
    else ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kInk2), "%d:%02d elapsed", (int)el / 60, (int)el % 60);
    if (ImGui::Button("Cancel")) finishJob(false);
    ImGui::SameLine();
    if (ImGui::Button("Stop and save")) finishJob(true);
    ImGui::End();
}

} // namespace archviz
