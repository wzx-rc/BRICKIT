#include "BrickApp.h"
#include "CrashLog.h"
#include "Stage.h"
#include "Image.h"
#include "Platform.h"
#include <chrono>
#include "app/Content.h"
#include "MeshLod.h"
#include "app/Theme.h"
#include "vp3d/AssetImport.h"
#include "vp3d/shaders/Shared.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>

namespace brickit {

namespace th = app::th;
static bool fileExists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool BrickApp::savePng(const std::wstring& path, std::vector<uint8_t> rgba, uint32_t w, uint32_t h) {
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
    std::vector<uint8_t> png;
    if (!encodePng(rgba, w, h, png)) return false;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
    const bool ok = fwrite(png.data(), 1, png.size(), f) == png.size();
    fclose(f);
    return ok;
}

// --------------------------------------------------------------------------- init / loop

bool BrickApp::initCommon(const Options& opt, std::unique_ptr<GfxRenderer> renderer, std::unique_ptr<GfxGui> gui,
                          const std::wstring& exeDir, float dpi) {
    m_opt = opt;
    if (opt.shotPath.empty()) crashInit(plat::reportsDir(), versionString());   // (a crash, a freeze: a report; not the captures)
    m_renderer = std::move(renderer);
    m_gui = std::move(gui);
    ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;   // (the arrows moved the focus of ImGui: the pages of the manual scrolled from anywhere)
    m_exeDir = exeDir;
    m_dpi = dpi;
    m_ipad = opt.ipad;
    QueryPerformanceFrequency(&m_qpf);
    std::string err;
    m_ui = uiBase();   // fonts and layout at the UI scale (100 % / 150 % tests)
    th::loadThemes(m_exeDir + L"\\assets\\themes");
    th::loadSettings(m_exeDir + L"\\brickit_settings.ini");
    th::apply(m_ui);
    if (opt.shotPath.empty()) {   // .loading of the web while the library and the thumbnails load
        showWindow();
        for (int f = 0; f < 2; ++f) {
            m_gui->newFrame();
            ImDrawList* dl = ImGui::GetBackgroundDrawList();
            const ImVec2 ds = ImGui::GetIO().DisplaySize;
            dl->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(0x13, 0x14, 0x17, 255));
            const char* t = "Loading the BrickIt library…";
            const float px = 14 * m_ui * 1.22f;
            const ImVec2 sz = ImGui::GetFont()->CalcTextSizeA(px, 1e9f, 0, t);
            dl->AddText(ImGui::GetFont(), px, ImVec2((ds.x - sz.x) * 0.5f, (ds.y - sz.y) * 0.5f), IM_COL32(0x9a, 0x9c, 0xa4, 255), t);
            m_gui->render(false);
            m_renderer->present(true);
        }
    }

    if (!m_lib.load(m_exeDir + L"\\assets\\brickit", &err)) {
        plat::errorBox("BrickIt - library", err);
        return false;
    }
    loadConnLabels();   // (the connector labels set by hand, mode DEV)
    loadVoxEdits();     // (the voxels placed by hand, Voxel Editor)
    crashSetState([this]() {   // what a crash report says of the app
        char b[1600];
        const Part* vp = m_vePart >= 0 && m_vePart < (int)m_lib.parts.size() ? &m_lib.parts[m_vePart] : nullptr;
        snprintf(b, sizeof(b), "Frame %d · bricks %d · selection %d · in hand %d\nInterface %s · popup %d · library dock %d %s · HD %d · DEV %d\n"
                 "Voxel Editor: %s · thumbnail (DEV) %d · mechanics %d · paint %d\nRender: %s · quality %d · soft GI %d\nLast message: %s\n"
                 "BrickIt textures: %d (1024 slots) · thumbnails loaded %d · ImGui textures %d · font atlas %dx%d\nGPU device: 0x%08lX (0 = OK; 887A0005 removed, 887A0006 hung, 887A0007 reset, 887A0020 driver error, 8007000E out of memory)\nWindow: %ux%u · UI scale %.2f\n",
                 m_frame, (int)m_bricks.size(), m_selected, m_holding ? 1 : 0, m_studioUi ? "Studio" : "Classic", m_popup, m_libDock, m_libClassic ? "Classic" : "Studio",
                 m_highPoly ? 1 : 0, m_dev ? 1 : 0, vp ? vp->name.c_str() : "closed", m_teditPart, m_mechOn ? 1 : 0, m_paintMode ? 1 : 0,
                 m_rs.raster ? "raster" : "path tracing", m_quality, m_softGI ? 1 : 0, m_toast.c_str(),
                 m_gui ? m_gui->liveTextures() : -1, (int)m_lazyThumbs.size(), ImGui::GetCurrentContext() ? ImGui::GetPlatformIO().Textures.Size : -1,
                 ImGui::GetCurrentContext() && ImGui::GetIO().Fonts->TexData ? ImGui::GetIO().Fonts->TexData->Width : 0,
                 ImGui::GetCurrentContext() && ImGui::GetIO().Fonts->TexData ? ImGui::GetIO().Fonts->TexData->Height : 0,
                 (unsigned long)(m_renderer ? m_renderer->deviceRemoved() : 0), m_renderer ? m_renderer->width() : 0u, m_renderer ? m_renderer->height() : 0u, m_ui);
        return std::string(b);
    });
    if (m_opt.highPoly >= 0) m_highPoly = m_opt.highPoly != 0;
    if (m_highPoly) { m_highPoly = false; setHighPoly(true); }   // (Préférences: HD)
    m_rs.raster = !opt.pathTrace;
    m_rtDlss = opt.ptDlss;
    m_rs.denoise = true;
    m_rs.exposure = m_opt.exposure;   // bright "product shot" look
    m_rs.vignette = 0.06f;
    // path tracing: the denoiser stays useful longer (its strength fades as 1/sqrt(samples)), the sparkles of the
    // glossy coat in the studio lights are clamped and the caustics through the rough bounces filtered
    m_rs.denoiseEdgeLuma = 4.0f;
    m_rs.denoisePasses = 4;
    m_rs.fireflyClamp = 8.0f;
    m_rs.filterGlossy = 0.15f;
    m_rs.bevelScale = 1.0f;
    if (opt.bevelUser >= 0) { m_bevelUser = opt.bevelUser; m_rs.bevelScale = opt.bevelUser / 0.5f; }   // --bevel-radius r (captures)
    m_rs.tonemapper = m_opt.tonemapper;   // ACES by default
    m_rs.idPass = false;   // selection: coverage outline only
    m_rs.selectionStyle = 2;   // thin white line at 45 % and a light fill
    m_rs.traceStride = opt.stride > 0 ? opt.stride : (opt.shotPath.empty() ? 4 : 1);   // interactive: a quarter of the pixels per frame
    m_rs.maxBounces = 4;   // plastic and a light floor: 4 bounces look the same as 6, a third cheaper
    if (opt.bounces >= 0) m_rs.maxBounces = opt.bounces;
    if (opt.denoise >= 0) m_rs.denoise = opt.denoise != 0;
    if (opt.bevelSpp >= 0) { m_rs.bevel = opt.bevelSpp > 0; m_rs.bevelSamples = std::max(1, opt.bevelSpp); }
    m_lib.loadAll(&err);   // every Technic pack (about 10 MB): the library shows them all, the thumbnails need them
    if (!opt.thumbSampleDir.empty()) { thumbSample(); return false; }   // the new thumbnails of a few parts, then exit
    if (!opt.hqThumbs.empty()) { buildHqThumbs(); return false; }   // the HD thumbnails of one category, then exit
    if (!opt.fullThumbs.empty()) {   // the thumbnails of the full library, then exit
        const int n = buildFullThumbs();
        FILE* lf = nullptr;
        if (_wfopen_s(&lf, (opt.fullThumbs + L".txt").c_str(), L"w") == 0 && lf) { fprintf(lf, "%d thumbnails\n", n); fclose(lf); }
        return false;
    }
    buildThumbs();
    loadFullThumbIndex();
    loadThumbOverrides();
    loadHudIcons();
    loadBac();
    buildNav();
    if (opt.shotPath.empty()) loadPrefs();   // captures stay reproducible
    if (m_ipad) m_showVox = false;   // iPad: the voxels hidden at the start (the developer mode is back, Wzx 14/11/2026)
    else if (opt.useDefaults) { std::string dt; if (readDefaultPrefs(dt)) applyPrefs(dt); }   // (--use-defaults: a capture with the default settings)
    if (m_uiScaleUser != 1.0f) { m_ui *= m_uiScaleUser; th::apply(m_ui); }   // settings: UI scale over the screen scale
    if (opt.dev) m_dev = true;
    devLoadAll();   // DEV replacements kept next to the exe
    if (opt.manual) m_pManual.visible = true;
    if (opt.manualDock >= 0) { m_manDock = opt.manualDock; m_pManual.floating = false; }
    if (opt.manualW > 0) { m_manW = opt.manualW * m_ui; m_manH = opt.manualH * m_ui; }
    if (opt.settings) { m_popup = 5; m_popupAt = ImVec2(1e6f, 34 * m_ui); }
    if (opt.settingsTab >= 0) m_setSec = std::clamp(opt.settingsTab, 0, 8);
    if (opt.libCards >= 0) m_stCardMode = std::clamp(opt.libCards, 0, 1);
    if (!opt.stFam.empty()) { m_stFam = opt.stFam; m_stSub = -1; }
    if (opt.stSub >= -1) m_stSub = opt.stSub;
    if (opt.libDock >= 0) m_libDock = opt.libDock;
    if (opt.libClassic >= 0) m_libClassic = opt.libClassic != 0;
    if (opt.stPaint) { m_paintMode = true; m_paintTool = true; }
    if (opt.stGroups) m_pGroups.visible = true;
    if (opt.colorsMin) m_pColors.collapsed = true;
    if (opt.sideFold >= 0) { m_sideLFold = (opt.sideFold & 1) != 0; m_sideRFold = (opt.sideFold & 2) != 0; }
    if (opt.cardScale > 0) m_stCardScale = opt.cardScale;
    if (opt.stPopup > 0) { m_popup = opt.stPopup; m_popupAt = ImVec2(10 * m_ui, 52 * m_ui); }
    if (opt.theme == 1 || opt.theme == 2) m_uiThemePref = opt.theme;   // (captures: the mode shown in Réglages › Thème)
    if (!opt.skin.empty() && theme::indexOf(opt.skin) >= 0) m_themeId = opt.skin;
    if (opt.skinTint >= 0) m_themeLooks[m_themeId].tint = opt.skinTint;
    if (opt.skinAccent >= 0) m_themeLooks[m_themeId].accent = opt.skinAccent;
    if (!opt.shotPath.empty() && opt.ux.empty()) m_ux = m_themeId == "creme" ? 2 : m_themeId == "classic" ? 1 : 0;   // (captures: --skin alone, as before)
    if (opt.ipadCreme || !opt.ipadOpen.empty()) m_ux = 2;
    if (!opt.ux.empty()) m_ux = opt.ux == "kit" || opt.ux == "creme" ? 2 : opt.ux == "black" || opt.ux == "classic" ? 1 : 0;
    loadThemeFonts();   // (the iPad too: its Studio interface takes the themes)
    if (opt.quality >= 0) { m_quality = opt.quality; m_rs.msaaSamples = m_quality ? 4 : 1; }
    if (opt.aa >= 0) m_rs.aaQuality = std::clamp(opt.aa, 0, 2);
    if (opt.shadows >= 0) m_rs.shadowQuality = std::clamp(opt.shadows, 0, 4);
    if (opt.rc) setRC(true);
    if (opt.hdriRot >= 0) m_hdriRotDeg = opt.hdriRot;
    if (opt.hdriInt >= 0) m_hdriInt = opt.hdriInt;
    if (opt.gridColor >= 0) { m_gridRgb = float3(((opt.gridColor >> 16) & 255) / 255.0f, ((opt.gridColor >> 8) & 255) / 255.0f, (opt.gridColor & 255) / 255.0f); if (m_gridAlpha <= 0) m_gridAlpha = 0.6f; }
    if (opt.gridAlpha >= 0) m_gridAlpha = opt.gridAlpha;
    if (opt.softGI >= 0) m_softGI = opt.softGI != 0;
    if (opt.giStrength >= 0) m_softGIStrength = opt.giStrength;
    if (!opt.mouseTest.empty()) m_gui->beforeNewFrame = [this] { mouseTestInput(); };
    if (!opt.buildPlan.empty()) { m_abOn = true; m_gui->beforeNewFrame = [this] { autoBuildInput(); }; }   // (BrickAutoBuild.cpp)
    if (opt.floatTray) { m_pTray.floating = true; m_pTray.x = opt.floatX; m_pTray.y = opt.floatY; }
    if (opt.optsRight) m_optsRight = true;
    devApplyAll();
    m_color = colorIndex(14);   // yellow, as the web (state.colorId: 14)
    m_focusDim = opt.focusDim;
    setupStage();
    applyLook();
    const bool test = opt.mechDemo || opt.demo || opt.grid || opt.bench > 0;
    bool keepCamera = false;
    if (!opt.openPath.empty()) { openScene(opt.openPath); keepCamera = true; }
    else if (!opt.writeHouse.empty()) buildHouse();
    else if (opt.excavator) { buildExcavatorDemo(); keepCamera = false; }
    else if (opt.mechDemo) buildMechDemo();
    else if (opt.demo) buildDemo();
    else if (opt.grid) buildPartGrid();
    else if (opt.bench > 0) buildBench(opt.bench);
    else if (restoreAutosave()) keepCamera = true;   // the scene of the last session (vp3d-builder-scene)
    else { sampleScene(); keepCamera = true; }
    rebuildScene();
    writeStartLog();
    cloudInit();   // (the session of the cloud; nothing sent by the tests and captures: userSession)
    if (opt.cornell) {   // the very scene of WZX Engine (app::buildCornellBox, its main view, the settings of App::loadScene)
        m_scene = Scene();
        app::buildCornellBox(m_scene);
        m_scene.env.ambient = float3(0.16f, 0.15f, 0.13f);
        m_scene.camera = app::defaultViews(m_scene, true)[0].cam;
        m_bricks.clear();
        m_firstBrickObject = (int)m_scene.objects.size();
        m_ghostObject = -1;
        m_rimLight = -1;
        m_partMesh.assign(m_partMesh.size(), -1);
        m_rs.exposure = 1.0f;
        m_rs.vignette = 0.10f;
        m_cornell = true;
        keepCamera = true;
    }
    if (test || !keepCamera) frameAll();
    m_scene.camera.distance *= opt.zoom;
    if (opt.yaw > -999) m_scene.camera.yaw = radians(opt.yaw);
    if (opt.pitch > -999) m_scene.camera.pitch = radians(opt.pitch);
    m_scene.camera.focusDistance = m_scene.camera.distance;
    if (opt.libCategory >= 0 && opt.libCategory < (int)m_nav.size()) {   // --cat: 0 recents, 1 favourites, families, Technic sub-families
        const NavItem& n = m_nav[opt.libCategory];
        if (n.kind == 3) { m_fam = "Technic"; m_cat = "Technic"; m_sub = n.key; }
        else m_fam = n.key;
    }
    if (opt.mode >= 0) m_mode = opt.mode;
    if (opt.pivotEdit) m_pivotEdit = true;
    if (opt.selectBrick >= 0 && opt.selectBrick < (int)m_bricks.size()) select(opt.selectBrick);
    if (opt.duplicate) duplicateSelected();   // scripted test of Ctrl+D
    for (int k = 0; k < std::abs(opt.freeRot); ++k) turnSelectedFree(opt.freeRot > 0 ? 1 : -1);
    if (opt.touchHud >= 0) m_touchHud = opt.touchHud != 0;
    if (m_ipad) {   // the iPad version: no DOF reticle, no tray of bricks, no DEV mode (Maya), the raster view as it is
        m_focusReticle = false;
        m_bacOpen = false;
        setRC(false);
        m_rs.raster = true;
    }
    if (opt.colorArc) m_arcOpen = true;
    if (opt.mech) {
        mechEnter();
        if (opt.motor != 0 && !m_mm.cmds.empty()) {   // scripted test: the first motor turned by --motor degrees, in steps
            const int steps = 24;
            for (int s = 1; s <= steps; ++s) {
                m_mm.cmds[0].value = radians(opt.motor) * s / steps;
                m_mech.solve(m_mm);
            }
            mechApplyPose();
        }
        FILE* f = nullptr;   // diagnostic of the mechanism (bodies, joints, gears, commands) next to the exe
        if (_wfopen_s(&f, (m_exeDir + L"\\mech_diag.txt").c_str(), L"w") == 0 && f) {
            fprintf(f, "bodies=%d roots=%zu joints=%zu gears=%zu meshes=%zu cmds=%zu\n", m_mm.bodyCount, m_mm.roots.size(), m_mm.tree.size(), m_mm.gears.size(), m_mm.meshes.size(), m_mm.cmds.size());
            for (int b = 0; b < m_mm.bodyCount; ++b) {
                bool root = false;
                for (int r : m_mm.roots) root |= r == b;
                fprintf(f, "body %d%s:", b, root ? " (root)" : "");
                for (size_t i = 0; i < m_bricks.size(); ++i)
                    if (m_mm.brickBody[i] == b) fprintf(f, " #%zu %s", i, m_lib.parts[m_bricks[i].part].name.c_str());
                fprintf(f, "\n");
            }
            for (const MechTreeJ& t : m_mm.tree) fprintf(f, "joint q%d: parent body %d -> child body %d, axis (%.2f %.2f %.2f) at (%.2f %.2f %.2f)\n", t.qi, t.parent, t.child, t.j.u.x, t.j.u.y, t.j.u.z, t.j.p.x, t.j.p.y, t.j.p.z);
            for (const MechGearW& g : m_mm.gears) fprintf(f, "gear %d teeth on body %d (brick #%d) centre (%.2f %.2f %.2f)\n", g.teeth, g.body, g.brick, g.c.x, g.c.y, g.c.z);
            for (auto& ms : m_mm.meshes) fprintf(f, "mesh: gear %d (%d t) <-> gear %d (%d t)\n", ms.first, m_mm.gears[ms.first].teeth, ms.second, m_mm.gears[ms.second].teeth);
            for (const MechCmd& c : m_mm.cmds) {
                fprintf(f, "cmd %s q%d ratios:", c.name.c_str(), c.qi);
                for (auto& r : c.ratio) fprintf(f, " q%d x %.4f", r.first, r.second);
                fprintf(f, "\n");
            }
            for (const std::string& w : m_mm.warnings) fprintf(f, "warning: %s\n", w.c_str());
            fclose(f);
        }
    }

    if (opt.mechTests) { runMechTests(); return false; }
    if (!opt.partsTest.empty()) { partsTest(opt.partsTest); return false; }   // (quits: the results are in mech_tests.txt)
    return true;
}


#ifndef _WIN32
void BrickApp::showWindow() {}   // (iPad: the view is on screen from the start)
#endif

void BrickApp::resize(uint32_t width, uint32_t height) {
    if (!m_renderer || !m_renderer->ready() || width == 0 || height == 0) return;
    if (width == m_renderer->width() && height == m_renderer->height()) return;
    m_renderer->resize(width, height);
    m_gui->onResize();
}

void BrickApp::shutdownCommon() {
    m_renderer->waitIdle();
    if (userSession()) { savePrefs(); autosave(); }
    m_gui->shutdown();
    m_renderer->shutdown();
}

// --------------------------------------------------------------------------- scene

void BrickApp::setupStage() {
    m_scene = Scene();
    m_scene.name = "BrickIt";
    m_scene.unitsPerMeter = 100.0f;   // cm
    m_scene.gridScale = 0.8f;         // one stud
    m_partMesh.assign(m_lib.parts.size(), -1);

    addGround(m_scene, m_opt.groundSize, !m_opt.cleanGround, !m_opt.noGround);
    m_cycloObj = addCyclo(m_scene);   // (the studio stage, hidden until it is on)
    m_fpTex = -1;
    m_firstBrickObject = (int)m_scene.objects.size();
    m_rimLight = addRimLight(m_scene);
    m_firstUserLight = (int)m_scene.lights.size();   // (the user's area lights after it, BrickLights.cpp)

    // one material per palette colour (Stage.cpp, shared with the iPad build)
    m_colorMaterial.clear();
    m_tintMaterial.clear();
    m_colorMaterial = addPaletteMaterials(m_scene, m_lib, m_opt.sss);
    m_colorMaterialOrig.clear();
    for (int ci : m_colorMaterial) m_colorMaterialOrig.push_back(m_scene.materials[ci]);
    m_colorMaterialFactory = m_colorMaterialOrig;
    // focus mode: the same materials at 50 % for the bricks that are not the focus
    m_dimMaterial.clear();
    for (int ci : m_colorMaterial) {
        Material d = m_scene.materials[ci];
        d.name += " (dim)";
        d.baseColor = d.baseColor * 0.5f;
        d.specular *= 0.5f;
        d.coat *= 0.5f;
        m_dimMaterial.push_back(m_scene.addMaterial(d));
    }
    m_rubberMaterial = addRubberMaterials(m_scene, m_lib, m_opt.sss);
    m_rubberOrig.clear();
    m_rubberFactory.clear();
    m_rubberDim.clear();
    for (int ci : m_rubberMaterial) {
        m_rubberOrig.push_back(m_scene.materials[ci]);
        m_rubberFactory.push_back(m_scene.materials[ci]);
        Material d = m_scene.materials[ci];
        d.name += " (dim)";
        d.baseColor = d.baseColor * 0.5f;
        d.specular *= 0.5f;
        m_rubberDim.push_back(m_scene.addMaterial(d));
    }
    m_partRubber.assign(m_lib.parts.size(), -1);
    if (!m_opt.matEdit.empty()) {
        int id = 0;
        MatEdit e;
        const int n = sscanf_s(m_opt.matEdit.c_str(), "%d,%f,%f,%f,%f,%f,%f,%f,%f", &id, &e.srgb.x, &e.srgb.y, &e.srgb.z, &e.metal, &e.trans, &e.rough, &e.sss, &e.sssScale);
        if (n >= 7) m_matEdits[id] = e;
    }
    if (m_opt.matRubber) { m_matRubber = true; m_color = 0; }   // (captures: the Material panel on the rubber of the black tyres)
    if (!m_lights.empty()) syncLights();
    if (!m_matEdits.empty()) applyMatEdits();   // (the Material panel's edits, from the preferences)
    if (m_opt.giLookdev) setLookdev(true);
    {
        Material gm;   // ghostMat of the web: 0xffe08a, emissive 0x6b5a1a
        gm.name = "Ghost";
        gm.baseColor = float3(1.0f, 0.75f, 0.25f);
        gm.emission = float3(0.15f, 0.10f, 0.01f);
        gm.emissionStrength = 1.0f;
        m_ghostMaterial = m_scene.addMaterial(gm);
        Material gr;   // blocked: 0xff6b6b, emissive 0x5a1010
        gr.name = "Ghost blocked";
        gr.baseColor = float3(1.0f, 0.15f, 0.15f);
        gr.emission = float3(0.10f, 0.005f, 0.005f);
        gr.emissionStrength = 1.0f;
        m_ghostBlockedMaterial = m_scene.addMaterial(gr);
    }
    {
        Material bl;
        bl.name = "Blocked";
        bl.baseColor = float3(0.9f, 0.12f, 0.1f);
        bl.roughness = 0.5f;
        m_blockedMaterial = m_scene.addMaterial(bl);
    }

    // HDRI of Réglages > Lumière (the studio of the web at the first start: assets/hdri, kept out of git), else the
    // procedural sky
    buildHdriList();
    if (m_hdriPath == L"*") m_hdriPath = m_exeDir + L"\\assets\\hdri\\studio_small_09_2k.hdr";
    if (!m_opt.hdri.empty()) {   // --hdri: a name of the list ("ciel": the procedural sky) or a path
        std::wstring want = m_opt.hdri;
        for (auto& c : want) c = (wchar_t)towlower(c);
        if (want == L"ciel") m_hdriPath = L"";
        else if (fileExists(m_opt.hdri)) m_hdriPath = m_opt.hdri;
        else for (const std::wstring& p : m_hdriPaths) { std::wstring l = p; for (auto& c : l) c = (wchar_t)towlower(c); if (!p.empty() && l.find(want) != std::wstring::npos) { m_hdriPath = p; break; } }
    }
    setHdri(m_hdriPath);
    m_scene.env.hdriIntensity = 1.0f;
    m_scene.env.visibleToCamera = false;
    m_scene.env.top = float3(0.82f, 0.83f, 0.86f);   // background behind the bricks (the HDRI only lights)
    m_scene.env.horizon = float3(0.90f, 0.90f, 0.91f);
    m_scene.env.bottom = float3(0.6f, 0.6f, 0.62f);

    Camera& cam = m_scene.camera;
    cam.yaw = radians(38.0f);     // the camera of the web: fov 32, yaw 38, pitch 32
    cam.pitch = radians(32.0f);
    cam.fovY = radians(32.0f);
    cam.distance = 40.0f;
}

// Real time: the stage of the web builder (background and fog 0x111214, ground 0x0e0f11 with the stud grid, warm key
// light 3.4 from (-28, 34, 30) with shadows, environment at 0.55, ACES exposure 1), in every mode: the bright studio of
// the path tracing (captures 03b) was replaced by this dark stage at Wzx's request (03/11/2026).
// Radiance Cascades: the Split RC mode of WZX Engine (App::setRenderMode(4)): DDGI volume + raster view of the probes,
// probes computed by the Split Radiance Cascades (giMethod 1), rebuilt every frame, no temporal blend.
void BrickApp::setRC(bool on) {
    m_rcMode = on;
    m_rs.ddgi = on;
    m_rs.ddgiRaster = false;
    m_rs.ddgiRasterView = on;
    m_rs.giMethod = on ? 1 : 0;
    m_rs.rcSplit = on;
    m_rs.rcScreen = false;
    m_rs.rcHysteresis = 0.0f;
    if (on) { m_rs.raster = false; m_rs.historyFixes = true; m_rs.denoise = false; }
}

// --------------------------------------------------------------------------- Réglages > Lumière

// GI reference house (Wzx): plain bricks only, one light grey; a floor of plates, four walls one stud thick (running
// bond of 1 x 2 / 1 x 4), a door and two windows (light coming in, soft shadow inside), a roof of plates with an
// overhang, a step in front. Saved as a BrickIt scene (--write-house file), opened with Dossier > Ouvrir.
void BrickApp::buildHouse() {
    m_bricks.clear();
    int grey = 0;
    for (size_t c = 0; c < m_lib.palette.size(); ++c) if (m_lib.palette[c].name == "Light Bluish Grey" || m_lib.palette[c].name == "Light Bluish Gray") { grey = (int)c; break; }
    const float4 q0(0, 0, 0, 1), q90 = qAxisAngle(float3(0, 1, 0), kPi * 0.5f);
    // a part with its box min at (x, y, z) (studs from the origin, y in cm), its long side along X (q0 asked) or Z
    // (q90 asked), whatever the orientation of the LDraw file
    auto put = [&](const char* name, const float4& want, float sx, float y, float sz) {
        const int pi = m_lib.find(name);
        if (pi < 0) return;
        m_lib.get(name);
        const Box bq = m_build.aabbOf(pi, q0, float3(0));
        const bool longX = (bq.mx.x - bq.mn.x) >= (bq.mx.z - bq.mn.z);
        const bool wantX = want.y == 0.0f;
        const float4 rot = longX == wantX ? q0 : q90;
        const Box b0 = m_build.aabbOf(pi, rot, float3(0));
        Brick b;
        b.part = pi;
        b.color = grey;
        b.rot = rot;
        b.pos = float3(sx * kPitch, y, sz * kPitch) - b0.mn;
        m_bricks.push_back(b);
    };
    const int W = 16, D = 12;          // outside of the walls, studs
    const float plate = 0.32f, brick = 0.96f;
    // floor: 2 x 4 plates over (W + 2) x (D + 2) studs, from (-1, -1)
    for (int x = -1; x < W + 1; x += 2)
        for (int z = -1; z < D + 1; z += 4) put(z + 4 <= D + 1 ? "3020" : "3022", q90, (float)x, 0.0f, (float)z);
    const float y0 = plate;
    const int rows = 8;
    // a wall row along x (z fixed) or along z (x fixed), from a to b (studs, b excluded), skipping the openings
    auto rowX = [&](int z, int a, int b, float y, int shift, const std::vector<std::pair<int, int>>& holes) {
        int x = a + shift;
        if (shift) put("3005", q0, (float)a, y, (float)z);   // (a 1 x 1 at the start: running bond)
        while (x < b) {
            bool hole = false;
            for (auto& h : holes) hole |= x >= h.first && x < h.second;
            if (hole) { ++x; continue; }
            int len = 4;
            for (auto& h : holes) if (x < h.first) len = std::min(len, h.first - x);
            len = std::min(len, b - x);
            const char* part = len >= 4 ? "3010" : (len >= 2 ? "3004" : "3005");
            const int l = len >= 4 ? 4 : (len >= 2 ? 2 : 1);
            put(part, q0, (float)x, y, (float)z);
            x += l;
        }
    };
    auto rowZ = [&](int x, int a, int b, float y, int shift, const std::vector<std::pair<int, int>>& holes) {
        int z = a + shift;
        if (shift) put("3005", q90, (float)x, y, (float)a);
        while (z < b) {
            bool hole = false;
            for (auto& h : holes) hole |= z >= h.first && z < h.second;
            if (hole) { ++z; continue; }
            int len = 4;
            for (auto& h : holes) if (z < h.first) len = std::min(len, h.first - z);
            len = std::min(len, b - z);
            const char* part = len >= 4 ? "3010" : (len >= 2 ? "3004" : "3005");
            const int l = len >= 4 ? 4 : (len >= 2 ? 2 : 1);
            put(part, q90, (float)x, y, (float)z);
            z += l;
        }
    };
    for (int r = 0; r < rows; ++r) {
        const float y = y0 + r * brick;
        const int s = r & 1;
        // front (z = 0): a door of 3 studs, rows 0..4
        std::vector<std::pair<int, int>> door, win, none;
        if (r < 5) door.push_back({7, 10});
        if (r >= 2 && r < 5) win.push_back({4, 7});
        rowX(0, 0, W, y, s, door);
        rowX(D - 1, 0, W, y, s, win);   // back: a window
        std::vector<std::pair<int, int>> sideWin;
        if (r >= 2 && r < 5) sideWin.push_back({4, 7});
        rowZ(0, 1, D - 1, y, s, none);
        rowZ(W - 1, 1, D - 1, y, s, sideWin);   // right side: a window
    }
    // roof: plates over (W + 2) x (D + 2) studs (one stud of overhang), two layers
    const float yr = y0 + rows * brick;
    for (int layer = 0; layer < 2; ++layer)
        for (int x = -1; x < W + 1; x += 2)
            for (int z = -1; z < D + 1; z += 4) put(z + 4 <= D + 1 ? "3020" : "3022", q90, (float)x, yr + layer * plate, (float)z);
    // a step in front of the door
    put("3010", q0, 6.0f, plate, -1.0f);
    put("3010", q0, 6.0f, plate, -2.0f);
    rebuildScene();
    frameAll();
    const std::string text = m_build.toJson(m_scene.camera);
    FILE* f = nullptr;
    if (_wfopen_s(&f, m_opt.writeHouse.c_str(), L"wb") == 0 && f) { fwrite(text.data(), 1, text.size(), f); fclose(f); }
}

// GI look development (--gi-lookdev, Réglages › Lumière › Lookdev GI): every colour the same light grey, rough, no
// specular and no coat, a light SSS (the lighting alone, in HQ, RC and PT); off: the palette materials back. The
// dimmed copies (focus mode) follow.
static const float kBgLin = 0.03f, kBgFloorK = 1.2f;   // the background, linear: the dark floor as it shows in the distance (measured)
static const float kPtExposure = 1.0f, kPtHdri = 0.5f;   // (path tracing / raster HQ, measured 23/11/2026, with an HDRI file)
// The procedural sky (Wzx 24/11/2026, clay comparison: « le HQ est plus lumineux, le fake GI plus doux »): the HQ lights
// the bricks with the whole sky, its sun smeared into the ambient (no sun extracted from the image), so its shadows are
// filled; the path tracer at x0.5 was a third darker in the shadows (model 0.55 against 0.72, shadows 0.15 against 0.42,
// measured on the tractor). x1.8 brings the model and its shadows to the HQ (0.72 / 0.37); the floor, which then gets
// too much sky, keeps its HQ brightness with its albedo lowered.
static const float kPtHdriSky = 1.8f, kPtFloorSky = 0.5f;   // (kPtFloorSky: the floor's albedo and sheen under that sky: it bounces onto the sides of the bricks)
// Second measure (colour, the same tractor): the whole image x1.8 also multiplies the sun drawn in the procedural sky, so
// the faces in the sun were 3 x too bright (turquoise 107 / 191 / 194 against 18 / 151 / 154 in the HQ) while the
// shadows only reached the HQ. Under the procedural sky the path tracer now lights with the sky as a gradient (the
// colours of the procedural sky, x kPtGradSky, no image, no second sun) and the scene sun alone (x kPtSunSky).
// Measured on the tractor (24/11/2026, colour): model 0.43 against 0.45 in the HQ, shadows and floor at the HQ's level.
static const float kPtGradSky = 4.0f, kPtSunSky = 1.2f, kPtGroundSky = 1.0f;   // (second pass, clay, two views, bloom on: model 0.79 / 0.77 against 0.80 / 0.72 in the HQ)
// Third pass (Wzx 24/11/2026: « le grading global semble plus bleu que le HQ, sur le render clay c'est visible »): the
// zenith of the gradient (0.18, 0.32, 0.72) lit the clay blue (model b/g 1.078, r/g 0.974 against 1.027 and 1.000 in
// the HQ, whose ambient holds the warm sun of the sky image). The sky keeps part of its blue (kPtSkySat, towards its
// grey at the same luminance: the shadows stay cool as in the HQ) and the sun is warmed (kPtSunR, kPtSunB). Measured on
// the clay tractor: model r/g 1.000, b/g 1.035. The far floor (the background and the sheen of the floor at grazing
// angles: 38 against 23 in the HQ) is lowered (kPtBgSky, kPtFloorSpecSky).
static const float kPtSkySat = 0.6f, kPtSunR = 1.10f, kPtSunB = 0.84f, kPtBgSky = 0.7f, kPtFloorSpecSky = 0.4f;
static const float kPtGlassDepth = 0.2f;   // (the glass absorbed by its thickness: the palette colour at 2 mm, a pane of a cab)
static const float kPtSun = 1.2f, kPtSky = 1.0f;   // (the sun of the path tracer against the HQ one)
static const float kPtCoat = 1.0f, kPtCoatRough = 0.02f;   // (the varnish of the ABS in path tracing)
// (Wzx 25/11/2026: « en RT la transparence est toute floue, ça ne va pas du tout »: clear glass again, no milky share)
static const float kPtGlassTrans = 1.0f, kPtGlassRough = 0.0f;   // (the trans-clear parts: 15 % of a milky diffuse, towards the translucent plastic the HQ shows)
void BrickApp::setLookdev(bool on) {
    m_giLookdev = on;
    for (size_t i = 0; i < m_colorMaterial.size() && i < m_colorMaterialOrig.size(); ++i) {
        Material m = m_colorMaterialOrig[i];
        if (on && m.transmission > 0.5f) {   // the transparent parts stay glass (neutral, the same roughness and IOR)
            m.baseColor = float3(srgbToLinear(0.92f), srgbToLinear(0.93f), srgbToLinear(0.94f));
            m.flags &= ~4u;   // (no print colour)
        } else if (on) {
            m.flags &= ~4u;   // one grey: the prints too (MAT_FLAG_VCOLOR off)
            m.baseColor = float3(srgbToLinear(0.78f), srgbToLinear(0.79f), srgbToLinear(0.80f));
            m.roughness = 0.9f;
            m.specular = 0.0f;
            m.coat = 0.0f;
            m.metallic = 0.0f;
            m.transmission = 0.0f;
            m.subsurface = 0.12f;
            m.sssRadius = float3(0.06f, 0.06f, 0.06f);
            if (m_opt.clayAlbedo >= 0) { m.baseColor = float3(m_opt.clayAlbedo); m.subsurface = 0.0f; m.roughness = 1.0f; }
        } else if (m_studioShader && m.transmission < 0.5f && m.metallic < 0.5f) {   // the studio plastic (BrickStudio.cpp)
            const MatEdit* e = i < m_lib.palette.size() ? editOf(m_lib.palette[i].id) : nullptr;
            studioPlastic(m, e);
        } else if (m_ptLook && m.transmission > 0.5f) {   // the glass of the path tracer (Wzx 24/11/2026: « le verre est moins joli en raytraced »)
            m.roughness = m_opt.ptGlassRough >= 0 ? m_opt.ptGlassRough : kPtGlassRough;
            m.transmission = m_opt.ptGlassTrans >= 0 ? m_opt.ptGlassTrans : kPtGlassTrans;
        } else if (m_ptLook && m.transmission < 0.5f && m.metallic < 0.5f) {
            // the path tracer (Wzx 23/11/2026: « pas le dynamisme et l'impact lumineux du HQ »): the ABS of a real brick, a
            // clear and sharp varnish over the colour, so that the light and the room show in the faces as in the HQ
            {   // the light under the surface (the new random walk: the colour of the brick, soft): the strength of
                // Réglages › Lumière › SSS, as the HQ; a colour set in the Material panel keeps its own value
                const MatEdit* e = i < m_lib.palette.size() ? editOf(m_lib.palette[i].id) : nullptr;
                if (!e || e->sss < 0)
                    m.subsurface = std::clamp(m.subsurface * (m_opt.ptSssAll >= 0 ? m_opt.ptSssAll : (m_opt.hqSSS >= 0 ? m_opt.hqSSS : m_hqSSSStrength)), 0.0f, 0.85f);
            }
            m.coat = m_opt.ptCoat >= 0 ? m_opt.ptCoat : kPtCoat;
            m.coatRoughness = m_opt.ptCoatRough >= 0 ? m_opt.ptCoatRough : kPtCoatRough;
            if (const MatEdit* ed = i < m_lib.palette.size() ? editOf(m_lib.palette[i].id) : nullptr) {
                // a colour edited in the Material panel (Wzx 25/11/2026: « j'ai l'impression que roughness ne fonctionne
                // pas »: the sharp varnish hid it): its Roughness is the one of the varnish too, its Specular the strength
                // of the varnish (0.5, a plastic: the full varnish)
                m.coatRoughness = std::max(m.coatRoughness, ed->rough * ed->rough);
                m.coat *= std::clamp(ed->spec * 2.0f, 0.0f, 1.0f);
            }
            if (m_opt.ptRough >= 0) m.roughness = m_opt.ptRough;
            if (m_opt.ptSpec >= 0) m.specular = m_opt.ptSpec;
        }
        m.baseColor = gamut(m.baseColor);
        m_scene.materials[m_colorMaterial[i]] = m;
        if (i < m_dimMaterial.size()) {
            Material d = m;
            d.name += " (dim)";
            d.baseColor = d.baseColor * 0.5f;
            d.specular *= 0.5f;
            d.coat *= 0.5f;
            m_scene.materials[m_dimMaterial[i]] = d;
        }
    }
    for (size_t i = 0; i < m_rubberMaterial.size() && i < m_rubberOrig.size(); ++i) {   // the rubber: the lookdev grey too,
        Material m = m_rubberOrig[i];                                                     // never the varnish of the path tracer
        if (on) {
            m.flags &= ~4u;
            m.baseColor = float3(srgbToLinear(0.78f), srgbToLinear(0.79f), srgbToLinear(0.80f));
            m.roughness = 0.9f;
            m.specular = 0.0f;
            m.subsurface = 0.12f;
            m.sssRadius = float3(0.06f, 0.06f, 0.06f);
        }
        m.baseColor = gamut(m.baseColor);
        m_scene.materials[m_rubberMaterial[i]] = m;
        if (i < m_rubberDim.size()) {
            Material d = m;
            d.name += " (dim)";
            d.baseColor = d.baseColor * 0.5f;
            d.specular *= 0.5f;
            m_scene.materials[m_rubberDim[i]] = d;
        }
    }
    ++m_scene.objectsVersion;   // (the materials are uploaded again, the accumulations restart)
    m_renderer->resetAccumulation();
}

void BrickApp::openOfficialHouse() {   // Dossier › Ouvrir la maison officielle (31153)
    const std::wstring path = m_exeDir + L"\\..\\..\\docs\\brickit\\tests\\maison_officielle_31153.v3d.json";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) { toast("Official house not found (docs\\brickit\\tests)"); return; }
    openScene(path);
}

void BrickApp::openTestHouse() {
    const std::wstring dir = m_exeDir;   // build\bin
    const std::wstring path = dir + L"\\..\\..\\docs\\brickit\\tests\\maison_gi.v3d.json";
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) { toast("Test house not found (docs\\brickit\\tests\\maison_gi.v3d.json)"); return; }
    openScene(path);
}

void BrickApp::buildHdriList() {
    m_hdriPaths = {L""};   // the procedural sky
    WIN32_FIND_DATAW fd;
    for (const wchar_t* ext : {L"*.hdr", L"*.exr"}) {
        HANDLE h = FindFirstFileW((m_exeDir + L"\\assets\\hdri\\" + ext).c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) m_hdriPaths.push_back(m_exeDir + L"\\assets\\hdri\\" + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    for (const std::wstring& c : m_hdriCustom)
        if (std::find(m_hdriPaths.begin(), m_hdriPaths.end(), c) == m_hdriPaths.end() && fileExists(c)) m_hdriPaths.push_back(c);
}

// Loaded once (cached): switching back is instant. The renderer rebuilds the importance table of the path tracer,
// the SH and the mips of the raster view when the image changes (Renderer::uploadEnvironment).
// the sun where the HDRI has its sun, turned with it (the lookup of the shaders: u = atan2(d.x, -d.z) / 2pi + 0.5 - rotation / 2pi);
// an HDRI without a clear sun (a soft studio): the sun of before, turned with the rotation. Elevation kept 18 to 70°
float3 BrickApp::hdriSunDir() const {
    const float rot = radians(m_hdriRotDeg);
    if (m_hdriSun) {
        const float phi = m_hdriSunAz + rot, el = std::clamp(m_hdriSunEl, radians(18.0f), radians(70.0f));
        return normalize(float3(std::sin(phi) * std::cos(el), std::sin(el), -std::cos(phi) * std::cos(el)));
    }
    const float3 d = normalize(float3(-28, 34, 30));
    const float phi0 = std::atan2(d.x, -d.z) + rot, h = std::sqrt(d.x * d.x + d.z * d.z);
    return normalize(float3(std::sin(phi0) * h, d.y, -std::cos(phi0) * h));
}

void BrickApp::setHdri(const std::wstring& path) {
    const auto t0 = std::chrono::steady_clock::now();
    vp3d::EnvImagePtr img;
    auto it = m_hdriCache.find(path);
    if (it != m_hdriCache.end()) img = it->second;
    else {
        auto e = std::make_shared<EnvImage>();
        std::string err;
        if (path.empty() || m_opt.noHdri || !fileExists(path) || !loadEnvImage(path, *e, &err)) {
            if (!path.empty()) m_status = "Unreadable HDRI, procedural sky: " + err;
            makeProceduralSky(*e);
        }
        img = e;
        m_hdriCache[path] = img;
    }
    m_hdriPath = path;
    {   // its sun: the brightest spot (the mean of the texels over half the peak, around the peak), if it stands out
        float peak = 0;
        double mean = 0;
        uint32_t px = 0, py = 0;
        for (uint32_t y = 0; y < img->height; ++y)
            for (uint32_t x = 0; x < img->width; ++x) {
                const float3 c = img->texel(x, y);
                const float l = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
                mean += l;
                if (l > peak) { peak = l; px = x; py = y; }
            }
        mean /= std::max(1.0, (double)img->width * img->height);
        m_hdriSun = img->width > 0 && peak > 12.0f * (float)mean;
        m_hdriSunAz = ((px + 0.5f) / std::max(1u, img->width) - 0.5f) * 2.0f * 3.14159265f;
        m_hdriSunEl = 1.5707963f - (py + 0.5f) / std::max(1u, img->height) * 3.14159265f;
    }
    if (!m_ipad && !m_cornell) m_scene.sun.direction = hdriSunDir();
    m_hdriPath = path;
    m_hdriImg = img;
    m_scene.env.hdri = m_opt.noEnv ? nullptr : img;   // --no-env: no environment image at all (profiling)
    m_hdriLoadMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
    m_renderer->resetAccumulation();
}

void BrickApp::loadHdriDialog() {
    plat::openFileDialog(L"HDRI (*.hdr, *.exr)\0*.hdr;*.exr\0Tous les fichiers\0*.*\0", nullptr, [this](const std::wstring& p) {
        if (std::find(m_hdriCustom.begin(), m_hdriCustom.end(), p) == m_hdriCustom.end()) m_hdriCustom.push_back(p);
        buildHdriList();
        setHdri(p);
        toast("HDRI loaded");
        savePrefs();
    });
}

uint32_t BrickApp::gridLineValue() const {
    if (m_gridAlpha <= 0.0f) return 0u;
    auto b = [](float v) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    return b(m_gridRgb.x) | (b(m_gridRgb.y) << 8) | (b(m_gridRgb.z) << 16) | (std::max(1u, b(m_gridAlpha)) << 24);
}


void BrickApp::applyLook() {
    if (m_cornell) { m_renderer->resetAccumulation(); return; }   // (the scene keeps its own look)
    auto lin = [](int hex) { return float3(srgbToLinear(((hex >> 16) & 255) / 255.0f), srgbToLinear(((hex >> 8) & 255) / 255.0f), srgbToLinear((hex & 255) / 255.0f)); };
    Material& g = m_scene.materials[0];
    {   // every mode (Wzx: the dark floor of the Lit views in Radiance Cascades and path tracing too)
        m_scene.env.top = m_scene.env.horizon = m_scene.env.bottom = lin(0x111214);
        m_scene.env.hdriIntensity = m_hdriInt;   // Réglages > Lumière (0.55 by default, the web's)
        m_scene.env.hdriRotation = radians(m_hdriRotDeg);
        m_scene.gridLine = gridLineValue();
        g.baseColor = lin(0x0e0f11);
        g.roughness = 0.8f;
        m_scene.sun.enabled = true;
        m_scene.sun.direction = hdriSunDir();   // (follows the HDRI and its rotation)
        m_scene.sun.color = lin(0xfff1e0);
        m_scene.sun.intensity = 3.4f;
        m_scene.env.hemiSky = lin(0x9aa3b8);   // HemisphereLight(0x9aa3b8, 0x1a1a1c, 0.25)
        m_scene.env.hemiGround = lin(0x1a1a1c);
        m_scene.env.hemiIntensity = 0.25f;
        if (m_rimLight >= 0) m_scene.lights[m_rimLight].enabled = true;
        m_rs.exposure = 1.0f;
        // (the view transform stays the one chosen in Render Settings: it was forced back to ACES here at every change of mode)
        // the background behind the floor: the colour the lit floor shows far away, so the horizon disappears
        m_rs.bgOverride = m_opt.bgLin >= 0 ? float3(m_opt.bgLin) : float3(kBgLin);
    }
    const bool kitStage = m_ipadCreme && m_themeId == "creme";
    if (m_ipad && !kitStage && !m_th.stage.light) {   // iPad, dark stage (Wzx 15/11/2026: « le ciel au loin est tout noir »): a
        // gradient behind, in the blue grey of the grid lines, lighter at the horizon where the grid fades into it
        m_scene.env.top = lin(0x14161b);
        m_scene.env.horizon = lin(0x2b303b);
        m_scene.env.bottom = lin(0x121317);
        m_scene.env.visibleToCamera = false;   // (the HDRI still lights and reflects)
    }
    if (!kitStage && m_th.stage.light) {   // a light theme (BrickTheme.cpp): a pale sky behind (the HDRI still lights), a light floor, its lines
        const theme::Stage& st = m_th.stage;   // (Crème · Ciel: #cfe3f5 / #f2f6fa / #dfe5ec, floor #b9c3cf, lines #8a96a8 at 25 %)
        m_scene.env.top = lin((int)st.top);
        m_scene.env.horizon = lin((int)st.horizon);
        m_scene.env.bottom = lin((int)st.bottom);
        m_scene.env.visibleToCamera = false;
        g.baseColor = lin((int)st.floor);   // (lit by the HDRI it reads paler)
        g.roughness = 0.9f;
        m_scene.env.hemiGround = lin((int)st.hemiGround);
        const uint32_t ga = (uint32_t)std::lround(std::clamp(st.gridAlpha, 0.0f, 1.0f) * 255);   // (the user's line colour is for the dark floor)
        m_scene.gridLine = (ga << 24) | ((st.grid & 255) << 16) | (((st.grid >> 8) & 255) << 8) | ((st.grid >> 16) & 255);
    }
    if (kitStage) {   // Crème (kit 2.0): a bright stage, white floor, Matin / Midi / Soir, a low sun
        // UI kit 2.0 (validated 08/11): a sand and peach sky, a cream floor, a low morning sun
        static const int top[3] = {0xe6e6e2, 0xe0e8ee, 0xd8d0e0}, hor[3] = {0xf6ece2, 0xf6f2ec, 0xf6e2d2}, floor_[3] = {0xfbf8f4, 0xfcfbf9, 0xfbf4ee};   // (Wzx 22/11/2026: a white floor, not cream)   // (warm: the neutral HDRI greys it)
        static const int sun[3] = {0xffe0b0, 0xfff8ee, 0xffbe80};
        const int i = std::clamp(m_lightPreset, 0, 2);
        // (the HDRI keeps the light and the shadows of the PC; the gradient only shows where the HDRI does not)
        m_scene.env.top = lin(top[i]);
        m_scene.env.horizon = lin(hor[i]);
        m_scene.env.bottom = lin(floor_[i]);
        m_scene.env.visibleToCamera = false;   // the sky of the kit behind (the HDRI still lights and reflects)
        g.baseColor = lin(floor_[i]);
        g.roughness = 0.9f;
        const float elev[3] = {24, 58, 12};
        const float az = radians(i == 2 ? 230.0f : 140.0f), el = radians(elev[i]);
        m_scene.sun.direction = normalize(float3(std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az)));
        m_scene.sun.color = lin(sun[i]);
        m_scene.sun.intensity = 3.0f;
        m_scene.env.hemiSky = lin(top[i]);
        m_scene.env.hemiGround = lin(floor_[i]);
        m_scene.env.hemiIntensity = 0.6f;
        m_gridRgb = float3(0.62f, 0.55f, 0.47f);
        m_gridAlpha = 0.07f;     // a grid you barely see
        m_rs.exposure = 1.2f;
        m_scene.gridLine = gridLineValue();
    }
    // the path tracer: the same stage as the raster HQ, but every bounce and the whole HDRI light the scene: brighter,
    // the yellows paler in the tone curve (Wzx 23/11/2026: « plus jaune et délavé en raytracing »): its exposure lowered
    // to match the HQ
    if (kitStage) m_rs.bgOverride = float3(-1.0f, 0.0f, 0.0f);   // (the stage of the kit keeps its sky, validated 08/11)
    else if (m_th.stage.light) {   // a light theme: its floor as it reads far away, lit (greyer, a little brighter: measured on Ardoise)
        const float3 f = lin((int)m_th.stage.floor);
        const float y = 0.2126f * f.x + 0.7152f * f.y + 0.0722f * f.z;
        m_rs.bgOverride = (f + (float3(y) - f) * 0.35f) * (m_opt.bgK > 0 ? m_opt.bgK : kBgFloorK);
    }
    if (!m_rs.raster && !m_rcMode) {
        m_rs.exposure *= m_opt.ptExposure > 0 ? m_opt.ptExposure : kPtExposure;
        const bool procSky = m_hdriPath.empty();
        const float userInt = m_scene.env.hdriIntensity;   // (Render Settings: HDRI intensity)
        m_scene.env.hdriIntensity *= m_opt.ptHdri > 0 ? m_opt.ptHdri : (procSky ? kPtHdriSky : kPtHdri);
        if (procSky && m_hdriImg && !m_opt.noEnv) {   // the sky as a gradient (its colours), the sun of the scene alone
            m_scene.env.hdri = nullptr;
            const float k = (m_opt.ptSky >= 0 ? m_opt.ptSky : kPtGradSky) * 0.9f * (userInt / 1.294f);   // (calibrated at the intensity 1.294; it follows the slider as the HQ does)
            const float sat = m_opt.ptSkySat >= 0 ? m_opt.ptSkySat : kPtSkySat;
            auto sky = [&](float3 c) { const float l = 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z; return (float3(l) + (c - float3(l)) * sat) * k; };
            m_scene.env.top = sky(float3(0.18f, 0.32f, 0.72f));
            m_scene.env.horizon = sky(float3(0.85f, 0.82f, 0.78f));
            m_scene.env.bottom = sky(float3(0.85f, 0.82f, 0.78f)) * (m_opt.ptGround >= 0 ? m_opt.ptGround : kPtGroundSky);
            m_scene.env.intensity = 1.0f;
        }
        if (procSky && !kitStage) {   // the floor under 1.8 x the sky: its albedo and its sheen lowered, so it reads as in the HQ
            const float kf = m_opt.ptFloor >= 0 ? m_opt.ptFloor : kPtFloorSky;
            g.baseColor = g.baseColor * kf;
            const bool grad = m_hdriImg && !m_opt.noEnv;   // (the gradient sky above)
            g.specular = m_opt.ptFloorSpec >= 0 ? m_opt.ptFloorSpec : (grad ? kPtFloorSpecSky : 0.5f) * kf;
            if (grad && m_opt.bgLin < 0 && !m_th.stage.light && m_rs.bgOverride.x >= 0) m_rs.bgOverride = m_rs.bgOverride * kPtBgSky;
            g.roughness = 0.95f;
        }
        // the plastic as the HQ shades it (Wzx 23/11/2026: « les couleurs ne sont toujours pas bonnes, ça vient de la
        // réponse du shading, peut-être le SSS »): no random walk under the surface, which paled and greened the yellows
        // (the light leaving a hollow brick of 1.2 mm walls after a walk tinted by the radius, not by the colour)
        m_rs.sssScale = m_opt.ptSss >= 0 ? m_opt.ptSss : 1.0f;   // (the random walk runs for the colours given an SSS in the Material panel; the others carry none, below)
        m_scene.sun.intensity *= procSky && m_hdriImg ? (m_opt.ptSunSky > 0 ? m_opt.ptSunSky : kPtSunSky) : (m_opt.ptSun > 0 ? m_opt.ptSun : kPtSun);
        if (procSky && m_hdriImg && !m_opt.noEnv) m_scene.sun.color = m_scene.sun.color * float3(m_opt.ptSunR > 0 ? m_opt.ptSunR : kPtSunR, 1.0f, m_opt.ptSunB > 0 ? m_opt.ptSunB : kPtSunB);
        const float hf = m_opt.ptHdri > 0 ? m_opt.ptHdri : (procSky ? kPtHdriSky : kPtHdri);
        m_rs.envSpecBoost = m_opt.ptEnvSpec >= 0 ? m_opt.ptEnvSpec : 1.0f / std::max(hf, 0.05f);   // (the reflections at the full HDRI, as in the HQ)
        if (m_hdriPath.empty() && !m_hdriImg) {   // (no image at all: the hemisphere of the HQ as the sky)
            // sees it in their varnish; the path tracer gets it as its sky, the background staying the dark of the stage
            const float k = (m_opt.ptSky >= 0 ? m_opt.ptSky : kPtSky) * m_scene.env.hemiIntensity * 4.0f;
            if (kitStage) m_rs.bgOverride = m_scene.env.top;   // (the others: the floor's colour behind, above)
            m_scene.env.top = m_scene.env.hemiSky * k;
            m_scene.env.horizon = (m_scene.env.hemiSky + m_scene.env.hemiGround) * (0.5f * k);
            m_scene.env.bottom = m_scene.env.hemiGround * k;
        }
    } else { m_rs.sssScale = 1.0f; m_rs.envSpecBoost = 1.0f; if (m_hdriImg && !m_opt.noEnv) m_scene.env.hdri = m_hdriImg; }
    studioLook();   // (the studio stage over all this, BrickStudio.cpp)
    m_rs.wideGamut = m_wideGamut;
    m_scene.sun.color = gamut(m_scene.sun.color);
    const bool ptLook = !m_rs.raster && !m_rcMode;
    if (ptLook != m_ptLook || ptLook || m_studioShader) { m_ptLook = ptLook; setLookdev(m_giLookdev); }   // (path tracing: its materials again, the flags of a capture included)
    ++m_scene.objectsVersion;
    m_renderer->resetAccumulation();
}

// the HD switch (header): the meshes of the scene that have an HD version swapped in place, the view rebuilt
void BrickApp::setHighPoly(bool on) {
    crumb("HD : %d", on ? 1 : 0);
    m_highPoly = on;
    if (!m_lib.hasHd) { if (on) toast("No HD parts yet: the HD library is not built"); return; }
    m_lib.setHighPoly(on);
    for (int i = 0; i < (int)m_partMesh.size(); ++i) {
        const int mesh = m_partMesh[i];
        if (mesh < 0 || m_lib.parts[i].hdPack < 0) continue;
        Part* p = m_lib.get(m_lib.parts[i].name);
        if (!p) continue;
        m_scene.meshes[mesh] = p->mesh;
        if (mesh < (int)m_scene.lods.size() && m_scene.lods[mesh].lod1 >= 0) {
            const float3 ext = p->bmax - p->bmin;
            m_scene.meshes[m_scene.lods[mesh].lod1] = simplifyCluster(p->mesh, std::max(0.12f, std::max(ext.x, std::max(ext.y, ext.z)) / 40.0f));
        }
    }
    ++m_scene.geometryVersion;
    m_renderer->resetAccumulation();
    m_teObj = -1;
    m_veObj = -1;
    savePrefs();
}

int BrickApp::meshOf(int part) {
    if (part < 0 || part >= (int)m_partMesh.size()) return -1;
    if (m_partMesh[part] >= 0) return m_partMesh[part];
    Part* p = m_lib.get(m_lib.parts[part].name);
    if (!p) return -1;
    const int mesh = m_scene.addMesh(p->name, p->mesh);
    m_partMesh[part] = mesh;
    // raster levels of detail: clustered (studs melted) then the box
    const float3 ext = p->bmax - p->bmin;
    const float cell = std::max(0.12f, std::max(ext.x, std::max(ext.y, ext.z)) / 40.0f);
    MeshData l1 = simplifyCluster(p->mesh, cell);
    Scene::MeshLod lod;
    if (l1.indices.size() * 2 < p->mesh.indices.size()) lod.lod1 = m_scene.addMesh(p->name + "_lod1", std::move(l1));
    lod.lod2 = m_scene.addMesh(p->name + "_lod2", boxLod(p->bmin, p->bmax));
    if ((int)m_scene.lods.size() <= mesh) m_scene.lods.resize(mesh + 1);
    m_scene.lods[mesh] = lod;
    return mesh;
}

void BrickApp::rebuildScene() {
    if (m_cornell) return;
    m_scene.objects.resize(m_firstBrickObject);
    m_scene.objects.reserve(m_firstBrickObject + m_bricks.size());
    for (const Brick& b : m_bricks) {
        Object o;
        o.mesh = meshOf(b.part);
        if (o.mesh < 0) o.visible = false;
        o.useRot = true;
        m_scene.addObject(o);
    }
    {   // ghost of the brick in hand (placement preview), after the bricks
        Object g;
        g.ghost = true;
        g.ghostAlpha = 0.32f;
        g.visible = false;
        g.selectable = false;
        g.useRot = true;
        g.material = m_ghostMaterial;
        m_ghostObject = m_scene.addObject(g);
    }
    m_settles.clear();
    syncObjects();
}

// Transforms and materials of the brick objects: colour, focus mode (the rest at 50 %), the brick in hand red and
// translucent when it cannot be dropped.
void BrickApp::syncObjects() {
    if (m_cornell) return;
    updateGridFade();
    const bool dim = (m_focusDim && (m_selected >= 0 || m_holding)) || m_pivotPick;   // (choosing the pivot: the rest at 50 %)
    for (size_t i = 0; i < m_bricks.size(); ++i) {
        Object& o = m_scene.objects[m_firstBrickObject + i];
        const Brick& b = m_bricks[i];
        o.visible = o.mesh >= 0 && !brickHidden((int)i) && !readHidden((int)i);   // a group hidden or another isolated (outliner), a step not read yet
        o.position = b.pos;
        o.rot = b.rot;
        const int c = std::clamp(b.color, 0, (int)m_colorMaterial.size() - 1);
        const bool focus = (int)i == m_selected || (m_holding && (int)i == m_held.brick) ||
                           std::find(m_multi.begin(), m_multi.end(), (int)i) != m_multi.end();
        o.material = dim && !focus ? m_dimMaterial[c] : m_colorMaterial[c];
        if (b.part >= 0 && b.part < (int)m_partRubber.size() && c < (int)m_rubberMaterial.size()) {   // the tyres: rubber
            int8_t& r = m_partRubber[b.part];
            if (r < 0) r = isRubberPart(m_lib.parts[b.part]) ? 1 : 0;
            if (r) o.material = dim && !focus ? m_rubberDim[c] : m_rubberMaterial[c];
        }
        if (m_mechOn && m_mechTint && i < m_mm.brickBody.size()) {   // Mechanical mode: one colour per body (golden angle hues)
            const int body = m_mm.brickBody[i];
            while ((int)m_tintMaterial.size() <= body) {
                const int k = (int)m_tintMaterial.size();
                float h = std::fmod(k * 0.618034f, 1.0f) * 6.0f, x = 1.0f - std::fabs(std::fmod(h, 2.0f) - 1.0f);
                float3 rgb = h < 1 ? float3(1, x, 0) : h < 2 ? float3(x, 1, 0) : h < 3 ? float3(0, 1, x) : h < 4 ? float3(0, x, 1) : h < 5 ? float3(x, 0, 1) : float3(1, 0, x);
                Material t;
                t.name = "Body tint";
                t.baseColor = float3(srgbToLinear(0.075f + rgb.x * 0.85f), srgbToLinear(0.075f + rgb.y * 0.85f), srgbToLinear(0.075f + rgb.z * 0.85f));
                t.roughness = 0.45f;
                m_tintMaterial.push_back(m_scene.addMaterial(t));
            }
            o.material = m_tintMaterial[body];
        }
        o.ghost = false;
        if (m_showVox && (int)i == focusBrick() && !m_mechOn) {   // voxels shown: the brick at 30 % so its dots show through
            o.ghost = true;
            o.ghostAlpha = 0.3f;
        }
        if (m_holding && (int)i == m_held.brick && m_held.blocked && !m_animOn) {   // no preview: the brick itself turns red
            o.material = m_blockedMaterial;
            o.ghost = true;
            o.ghostAlpha = 0.55f;
        }
    }
    ++m_scene.objectsVersion;
    m_renderer->resetAccumulation();
    if (!m_holding && !m_mechOn) autosave();
}

void BrickApp::toast(const std::string& text) {
    crumb("Message : %s", text.c_str());
    m_toast = text;
    m_toastTime = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
}

// Every part of the library on the ground, sorted by category then name, in rows of growing size.
void BrickApp::buildPartGrid() {
    std::string err;
    m_lib.loadAll(&err);
    std::vector<int> order;
    for (int i = 0; i < (int)m_lib.parts.size(); ++i)
        if (m_lib.parts[i].loaded) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
        const Part& A = m_lib.parts[a];
        const Part& B = m_lib.parts[b];
        if (A.base != B.base) return A.base;
        if (A.sub != B.sub) return A.sub < B.sub;
        return A.label < B.label;
    });
    // shelf packing: rows of about the same width (the footprint of the whole set as a square)
    double area = 0;
    float widest = 0;
    for (int i : order) {
        float3 e = m_lib.parts[i].bmax - m_lib.parts[i].bmin;
        area += (e.x + 0.8) * (e.z + 0.8);
        widest = std::max(widest, e.x);
    }
    const float rowWidth = std::max((float)std::sqrt(area) * 1.15f, widest);
    float x = 0, z = 0, rowDepth = 0;
    const float gap = 0.8f;
    const int standard[] = {3, 4, 1, 14, 0, 2, 10, 6};   // a few palette colours in turn
    for (size_t k = 0; k < order.size(); ++k) {
        const Part& p = m_lib.parts[order[k]];
        float3 ext = p.bmax - p.bmin;
        if (x > 0 && x + ext.x > rowWidth) { x = 0; z += rowDepth + gap; rowDepth = 0; }
        Brick b;
        b.part = order[k];
        b.color = standard[k % 8] % std::max<int>(1, (int)m_lib.palette.size());
        b.pos = float3(x - p.bmin.x, -p.bmin.y, z - p.bmin.z);
        m_bricks.push_back(b);
        x += ext.x + gap;
        rowDepth = std::max(rowDepth, ext.z);
    }
    char buf[128];
    snprintf(buf, sizeof(buf), "%d parts (%d base + %d Technic)", (int)order.size(), 50, (int)order.size() - 50);
    m_status = buf;
}

// count random bricks of the base set stacked on a stud grid (benchmark scenes).
void BrickApp::buildBench(int count) {
    std::mt19937 rng(1234);
    std::vector<int> pool;
    for (int i = 0; i < (int)m_lib.parts.size(); ++i)
        if (m_lib.parts[i].base && m_lib.parts[i].loaded) pool.push_back(i);
    const int side = (int)std::ceil(std::sqrt(count / 6.0));
    for (int n = 0; n < count; ++n) {
        Brick b;
        b.part = pool[rng() % pool.size()];
        do b.color = (int)(rng() % m_lib.palette.size());
        while (m_opt.opaque && m_lib.palette[b.color].group != "standard");
        int cell = n % (side * side), layer = n / (side * side);
        b.pos = float3((cell % side) * 3.2f, layer * 0.96f, (cell / side) * 3.2f);
        float a = (rng() % 4) * kPi * 0.5f;
        b.rot = float4(0, std::sin(a * 0.5f), 0, std::cos(a * 0.5f));
        m_bricks.push_back(b);
    }
}

int BrickApp::colorIndex(int ldrawId) const {
    for (int i = 0; i < (int)m_lib.palette.size(); ++i)
        if (m_lib.palette[i].id == ldrawId) return i;
    return 0;
}

// Small showcase on the stud grid (beauty captures): a running bond wall, coloured steps, round and transparent
// bricks, slopes, Technic gears and axles. The bricks touch: the bevel makes the grooves between them.
void BrickApp::buildDemo() {
    auto add = [&](const char* part, int color, float x, float y, float z, float yawDeg = 0) {
        int pi = m_lib.find(part);
        if (pi < 0 || !m_lib.get(part)) return;
        Brick b;
        b.part = pi;
        b.color = colorIndex(color);
        float a = radians(yawDeg);
        b.rot = float4(0, std::sin(a * 0.5f), 0, std::cos(a * 0.5f));
        // (x, y, z) = minimum corner of the turned part
        const Part& p = m_lib.parts[pi];
        const float c = std::cos(a), sn = std::sin(a);
        float3 mn(1e30f);
        for (int k = 0; k < 8; ++k) {
            float3 q((k & 1) ? p.bmax.x : p.bmin.x, (k & 2) ? p.bmax.y : p.bmin.y, (k & 4) ? p.bmax.z : p.bmin.z);
            mn = minv(mn, float3(c * q.x + sn * q.z, q.y, -sn * q.x + c * q.z));
        }
        b.pos = float3(x, y, z) - mn;
        m_bricks.push_back(b);
    };
    const float P = 0.8f, B = 0.96f, L = 0.32f;
    // wall: 2 x 4 bricks in running bond, 5 rows
    const int wallColors[5] = {4, 15, 4, 15, 4};
    for (int r = 0; r < 5; ++r)
        for (int k = 0; k < 4; ++k) {
            float off = (r % 2) ? 2 * P : 0.0f;
            if (r % 2 && k == 3) { add("3003", wallColors[r], 4 * P * k + off, r * B, 0); continue; }
            add("3001", wallColors[r], 4 * P * k + off, r * B, 0);
        }
    add("3003", 15, 0, 1 * B, 0);
    add("3003", 15, 0, 3 * B, 0);
    // slopes on top of the wall
    add("15068", 1, 0, 5 * B, 0);
    add("15068", 1, 2 * P, 5 * B, 0);
    add("3022", 14, 10 * P, 5 * B, 0);
    add("15068", 14, 12 * P, 5 * B, 0);
    add("15068", 14, 14 * P, 5 * B, 0);
    // steps of 2 x 2 bricks
    const int stepColors[4] = {14, 1, 10, 25};
    for (int i = 0; i < 4; ++i)
        for (int h = 0; h <= i; ++h) add("3003", stepColors[i], 18 * P + i * 2 * P, h * B, 0);
    // round, transparent and metal bricks in front
    for (int h = 0; h < 4; ++h) add("3062a", 47, 2 * P, h * B, 4 * P);
    for (int h = 0; h < 3; ++h) add("3062a", 36, 4 * P, h * B, 4 * P);
    add("3941", 15, 6 * P, 0, 4 * P);
    add("3941", 72, 6 * P, B, 4 * P);
    add("30367a", 297, 6 * P, 2 * B, 4 * P);
    add("3022", 0, 9 * P, 0, 4 * P);
    add("3022", 0, 9 * P, L, 4 * P);
    add("15068", 4, 9 * P, 2 * L, 4 * P);
    add("24947", 191, 12 * P, 0, 4 * P);
    // Technic: beam, axles, gears
    add("3707", 71, 0, 0, 8 * P);
    add("3705", 0, 0, 0, 9 * P);
    add("94925", 72, 10 * P, 0, 8 * P);
    add("3647", 72, 13 * P, 0, 8 * P);
    add("32064a", 4, 16 * P, 0, 8 * P);
    add("6541", 14, 19 * P, 0, 8 * P);
    add("60483", 71, 21 * P, 0, 8 * P);
    char buf[64];
    snprintf(buf, sizeof(buf), "Demo: %d bricks", (int)m_bricks.size());
    m_status = buf;
}

// F (Wzx 10/11/2026, as Maya): the camera framed on the selection, its direction kept; nothing selected: the whole scene
void BrickApp::frameSelection() {
    crumb("F: frame the selection");
    const std::vector<int> sel = selection();
    if (sel.empty()) { frameAll(); return; }
    float3 mn(1e30f), mx(-1e30f);
    for (int i : sel) {
        if (i < 0 || i >= (int)m_bricks.size() || !m_lib.parts[m_bricks[i].part].loaded) continue;
        const Box b = m_build.aabbOf(m_bricks[i].part, m_bricks[i].rot, m_bricks[i].pos);
        mn = minv(mn, b.mn);
        mx = maxv(mx, b.mx);
    }
    if (mn.x > mx.x) return;
    Camera& cam = m_scene.camera;
    const float r = std::max(0.4f, length(mx - mn) * 0.5f);
    // a glide rather than a jump (Wzx 10/11/2026): the target and the distance eased in 0.55 s, the view pulling back a
    // little half way (a short flight); any move of the camera stops it
    m_frameFromT = cam.target;
    m_frameFromD = cam.distance;
    m_frameToT = (mn + mx) * 0.5f;
    m_frameToD = std::max(1.0f, r / std::tan(cam.fovY * 0.5f) * 1.15f);
    m_frameT0 = ImGui::GetTime();
    m_frameAnim = true;
}
// touch: the target glides onto the selection (the distance kept), so the view turns around it
void BrickApp::orbitOnSelection() {
    if (!m_orbitAuto) return;   // (the HUD of the navigation: Centrage auto off)
    const std::vector<int> sel = selection();
    if (sel.empty()) return;
    float3 mn(1e30f), mx(-1e30f);
    for (int i : sel) {
        if (i < 0 || i >= (int)m_bricks.size() || !m_lib.parts[m_bricks[i].part].loaded) continue;
        const Box b = m_build.aabbOf(m_bricks[i].part, m_bricks[i].rot, m_bricks[i].pos);
        mn = minv(mn, b.mn);
        mx = maxv(mx, b.mx);
    }
    if (mn.x > mx.x) return;
    Camera& cam = m_scene.camera;
    const float3 c = (mn + mx) * 0.5f;
    if (length(c - cam.target) < 0.05f) return;
    m_frameFromT = cam.target;
    m_frameFromD = m_frameToD = cam.distance;
    m_frameToT = c;
    m_frameT0 = ImGui::GetTime();
    m_frameAnim = true;
}
// the glide of F, each frame
void BrickApp::frameAnimate() {
    if (!m_frameAnim) return;
    Camera& cam = m_scene.camera;
    const float t = std::clamp((float)(ImGui::GetTime() - m_frameT0) / 0.55f, 0.0f, 1.0f);
    const float e = t < 0.5f ? 4 * t * t * t : 1 - std::pow(-2 * t + 2, 3.0f) * 0.5f;   // (ease in-out, cubic)
    cam.target = m_frameFromT + (m_frameToT - m_frameFromT) * e;
    const float d = m_frameFromD + (m_frameToD - m_frameFromD) * e;
    const float bump = 0.18f * std::sin(3.14159265f * e) * std::min(1.0f, length(m_frameToT - m_frameFromT) / std::max(0.5f, d));
    cam.distance = d * (1 + bump);
    cam.focusDistance = cam.distance;
    m_renderer->resetAccumulation();
    if (t >= 1) m_frameAnim = false;
}

void BrickApp::frameAll() {
    float3 mn(1e30f), mx(-1e30f);
    for (const Brick& b : m_bricks) {
        const Part& p = m_lib.parts[b.part];
        if (!p.loaded) continue;
        mn = minv(mn, b.pos + p.bmin);
        mx = maxv(mx, b.pos + p.bmax);
    }
    if (mn.x > mx.x) { mn = float3(-5, 0, -5); mx = float3(5, 3, 5); }
    Camera& cam = m_scene.camera;
    cam.target = (mn + mx) * 0.5f;
    float r = length(mx - mn) * 0.5f;
    cam.distance = std::max(4.0f, r / std::tan(cam.fovY * 0.5f) * 1.05f);
    cam.focusDistance = cam.distance;
}

// Focus of the depth of field (Réglages › Mise au point): Auto = a reticle in the middle of the view (Wzx, 06/11/2026):
// a ray from the centre of the screen, the focus on the first brick or the floor it touches (nothing touched: the last
// distance kept); Sélection = the selection (or the brick in hand), else the orbit target; Manuel = a distance. Eased
// (~0.3 s), so the focus glides while the view moves.
void BrickApp::updateFocus(float dt) {
    Camera& cam = m_scene.camera;
    float aim = m_focusAim > 0 ? m_focusAim : cam.distance;
    if (m_focusMode == 2) aim = m_focusManual;
    else if (m_focusMode == 0) {
        // (the ray through the middle of the view hits the whole scene: 2.6 ms a frame on the house 31153, 947 parts;
        // only with the depth of field on, and only when the view or the scene changed, 23/11/2026)
        static float lastKey[6] = {0, 0, 0, 0, 0, 0};
        static uint64_t lastVer = ~0ull;
        static float lastAim = -1;
        const float key[6] = {cam.yaw, cam.pitch, cam.distance, cam.target.x, cam.target.y, cam.target.z};
        const bool same = lastVer == (uint64_t)m_scene.objectsVersion && std::equal(key, key + 6, lastKey);
        if (m_rs.dof <= 0 && !cam.dof) aim = cam.distance;   // (no depth of field: no focus to aim)
        else if (same && lastAim > 0) aim = lastAim;
        else {
            float3 o, d;
            const ImVec4 st = m_stage;
            view().ray((st.x + st.z) * 0.5f, (st.y + st.w) * 0.5f, o, d);
            const PickResult r = pick(m_scene, o, d);
            if (r.object >= 0 && r.t < 1e20f) aim = r.t;
            std::copy(key, key + 6, lastKey);
            lastVer = (uint64_t)m_scene.objectsVersion;
            lastAim = aim;
        }
    } else {
        aim = cam.distance;
        std::vector<int> s = selection();
        if (m_holding) s.assign(1, m_held.brick);
        if (!s.empty()) {
            float3 mn(1e30f), mx(-1e30f);
            for (int i : s) {
                const Box b = m_build.aabbOf(m_bricks[i].part, m_bricks[i].rot, m_bricks[i].pos);
                mn = minv(mn, b.mn);
                mx = maxv(mx, b.mx);
            }
            aim = length((mn + mx) * 0.5f - cam.eye());
        }
    }
    m_focusAim = std::max(aim, 0.5f);
    if (m_focusCur <= 0 || !m_opt.shotPath.empty()) m_focusCur = m_focusAim;   // (captures: no transition)
    else m_focusCur += (m_focusAim - m_focusCur) * (1.0f - std::exp(-dt * 10.0f));
    cam.focusDistance = m_focusCur;
}

// Radial fade of the ground grid around the model: whole within 1.5 x its radius, gone at 3 x (Raster.hlsl, PathTrace.hlsl).
void BrickApp::updateGridFade() {
    float3 mn(1e30f), mx(-1e30f);
    for (const Brick& b : m_bricks) {
        const Part& p = m_lib.parts[b.part];
        if (!p.loaded) continue;
        mn = minv(mn, b.pos + p.bmin);
        mx = maxv(mx, b.pos + p.bmax);
    }
    if (mn.x > mx.x) { mn = float3(-10, 0, -10); mx = float3(10, 0, 10); }
    const float r = std::max(24.0f, 0.5f * std::sqrt((mx.x - mn.x) * (mx.x - mn.x) + (mx.z - mn.z) * (mx.z - mn.z)));
    m_scene.gridFade = float3((mn.x + mx.x) * 0.5f, (mn.z + mx.z) * 0.5f, r);
}

// --------------------------------------------------------------------------- input

void BrickApp::cameraInput() {
    ImGuiIO& io = ImGui::GetIO();
    frameAnimate();   // (the glide of F, even with the mouse over a panel)
    if (io.WantCaptureMouse || m_overUi) return;
    if (m_stMenu || m_stMenuEat == ImGui::GetFrameCount()) return;   // the marking menu has the mouse (right held on a brick: no orbit)
    if (!m_opt.shotPath.empty()) return;   // a capture (--shot): the camera of the command line, whatever the mouse does
    Camera& cam = m_scene.camera;
    bool changed = false;
    if (m_frameAnim && (io.MouseWheel != 0 || (io.KeyAlt && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Middle) || ImGui::IsMouseDown(ImGuiMouseButton_Right)))))
        m_frameAnim = false;   // (the user takes the camera: the glide of F stops)
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_leftOrbit = false;
    // left drag on empty space (and in the Move / Rotate modes) orbits, as the web
    // Studio: the right button never moves the camera (it is the marking menu, Wzx 09/11/2026)
    // Maya navigation (Wzx 10/11/2026): the camera moves only with Alt. Alt + left: orbit, Alt + middle: pan,
    // Alt + right: dolly; the wheel zooms. Without Alt the mouse never moves the camera.
    const bool alt = io.KeyAlt;
    if (!alt && io.KeyShift && ImGui::IsMouseDown(ImGuiMouseButton_Right)) {   // Shift + right drag: the light turns (Substance Painter)
        if (io.MouseDelta.x != 0) {
            m_hdriRotDeg = std::fmod(m_hdriRotDeg + io.MouseDelta.x * 0.35f + 360.0f, 360.0f);
            m_scene.env.hdriRotation = radians(m_hdriRotDeg);
            if (!m_ipad) m_scene.sun.direction = hdriSunDir();   // (the sun turns with the HDRI)
            m_renderer->resetAccumulation();
            m_lightDragged = true;
        }
        return;
    }
    if (m_lightDragged && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) { m_lightDragged = false; savePrefs(); }
    const bool orbit = alt && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (!orbit) m_orbitCentred = false;
    const bool pan = alt && ImGui::IsMouseDown(ImGuiMouseButton_Middle);
    const bool dolly = alt && ImGui::IsMouseDown(ImGuiMouseButton_Right);
    if (dolly && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        cam.distance = std::max(1.0f, cam.distance * std::exp(-(io.MouseDelta.x + io.MouseDelta.y) * 0.004f));   // (up / down as Maya, Wzx 24/11/2026)
        changed = true;
    } else if (pan && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        float3 r, u, f;
        cam.basis(r, u, f);
        float k = cam.distance * std::tan(cam.fovY * 0.5f) * 2.0f / std::max(1.0f, io.DisplaySize.y);
        cam.target = cam.target - r * (io.MouseDelta.x * k) + u * (io.MouseDelta.y * k);
        changed = true;
    } else if (orbit && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) {
        if (!m_orbitCentred) { m_orbitCentred = true; orbitOnSelection(); }   // (Centrage auto: the view turns around the selection)
        cam.yaw -= io.MouseDelta.x * 0.006f;
        cam.pitch = clampf(cam.pitch + io.MouseDelta.y * 0.006f, radians(-5.0f), radians(89.0f));
        changed = true;
    }
    if (io.MouseWheel != 0) {
        cam.distance = std::max(1.0f, cam.distance * std::pow(0.88f, io.MouseWheel));
        changed = true;
    }
    if (!io.WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Home)) { frameAll(); changed = true; }   // (native: F is the focus mode, as the web)
        if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P)) { setRC(false); m_rs.raster = !m_rs.raster; applyLook(); changed = true; }
        if (ImGui::IsKeyPressed(ImGuiKey_L)) {   // levels of detail on / off (comparison)
            std::swap(m_scene.lods, m_lodsOff);
            changed = true;
        }
    }
    if (changed) { cam.focusDistance = cam.distance; m_renderer->resetAccumulation(); m_lastMove = ImGui::GetTime(); }
}

// --------------------------------------------------------------------------- frame

void BrickApp::frame() {
    LARGE_INTEGER t0;
    QueryPerformanceCounter(&t0);
    if (m_last.QuadPart) m_frameMs = m_frameMs * 0.9 + 0.1 * (t0.QuadPart - m_last.QuadPart) * 1000.0 / m_qpf.QuadPart;
    m_last = t0;
    if (m_renderer && m_frame > 2 && (m_frame % 30) == 0 && m_renderer->deviceRemoved() != 0) {
        // the graphics card was reset by Windows (a GPU job too long: TDR) or lost: nothing draws or loads any more
        // (empty thumbnails, a theme that does not apply, Wzx 23/11/2026). The scene kept, a report, BrickIt again
        crumb("GPU perdu (0x%08lX) : scène enregistrée, redémarrage", (unsigned long)m_renderer->deviceRemoved());
        autosave();
        crashWriteReport("gpu");
#ifdef _WIN32
        STARTUPINFOW si = {sizeof(si)};
        PROCESS_INFORMATION pi = {};
        if (CreateProcessW(nullptr, GetCommandLineW(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
#endif
        m_running = false;
        return;
    }
    if (m_teSave) saveThumbOverride();   // (Edit thumbnail: before anything is drawn this frame)
    bacRenderPending();                  // (the thumbnails of the tray, likewise)
    pipRender();                         // (the preview of the selected camera, likewise: offscreen)

    touchPump();   // fingers and Pencil (iPad), before the UI reads the mouse
    m_gui->newFrame();
    if (m_frame == 2 && !m_opt.spawnPart.empty()) {   // scripted test: a part in hand at a point of the view
        int pi = m_lib.find(m_opt.spawnPart);
        ImVec2 d = ImGui::GetIO().DisplaySize;
        if (pi >= 0) spawn(pi, d.x * m_opt.spawnX, d.y * m_opt.spawnY);
    }
    if (m_frame == 2) {   // the PDF of the manual: imported by a test, else the one of the last session
        if (!m_opt.pdfPath.empty()) { std::wstring p = m_opt.pdfPath; std::wstring n = p.substr(p.find_last_of(L"\\/") + 1); pdfOpen(p, std::string(n.begin(), n.end()), false); }
        else if (GetFileAttributesW((m_exeDir + L"\\manual_pdf\\current.pdf").c_str()) != INVALID_FILE_ATTRIBUTES && m_opt.shotPath.empty()) pdfOpen(m_exeDir + L"\\manual_pdf\\current.pdf", m_pdfName, false);
    }
    pdfPump();
    cloudTick();
    if (!m_opt.cloudSelfTest.empty() && m_frame == 5) {   // the network and the errors of Supabase, no account touched
        const std::wstring out = m_opt.cloudSelfTest;
        m_cloud.signIn("selftest@invalid.example", "pas-le-bon-mot-de-passe", [this, out](bool ok, const std::string& msg) {
            FILE* f = nullptr;
            if (_wfopen_s(&f, out.c_str(), L"wb") == 0 && f) { fprintf(f, "ok=%d msg=%s\n", ok ? 1 : 0, msg.c_str()); fclose(f); }
            m_running = false;
        });
    }
    if (m_prefsDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) { m_prefsDirty = false; savePrefs(); }
    mouseTestFrame();
    autoBuildFrame();
    touchTestFrame();
    if (!m_opt.ipadOpen.empty() && m_frame == 20) {
        const std::string& o = m_opt.ipadOpen;
        m_homeOpen = o == "home";
        m_libOpen = o == "lib";
        m_paletteOpen = o == "palette";
        m_newSceneOpen = o == "new";
        m_arcOpen = o == "arc" || (o == "palette" && m_selected >= 0);
        m_moreOpen = o == "more";
        m_crScene = o == "scene";   // (Crème A: the Scène pebble, the presets, Réglages, a mode, the « … » of the first card)
        m_crPresets = o == "presets";
        if (o == "settings") { m_popup = 5; m_popupAt = ImVec2(124 * m_ui, 84 * m_ui); }
        if (o == "paint") { m_paintMode = true; m_paintTool = true; }
        if (o == "mech") mechEnter();
        if (o == "notice") { m_pManual.visible = true; m_pManual.collapsed = false; }
        if (o == "cards") { m_homeOpen = true; m_crCardMenu = 0; m_crCardMenuAt = ImVec2(500 * m_ui, 420 * m_ui); }
        if (o == "demos") { m_homeOpen = true; m_hubSection = 3; }
        if (o == "ring") { m_crRing = true; m_crRingSticky = true; m_crRingT0 = ImGui::GetTime(); m_crRingAt = ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f); }
    }
    if (m_frame == 1 && !m_opt.ttBase.empty()) {   // self-test: a turntable base and its top on one axis -> one pivot
        Part* b = m_lib.get(m_opt.ttBase);
        Part* t = m_lib.get(m_opt.ttTop);
        FILE* f = nullptr;
        if (b && t && _wfopen_s(&f, (m_exeDir + L"\\mech_test.txt").c_str(), L"w") == 0 && f) {
            m_bricks.clear();
            Brick bb, tb;
            bb.part = m_lib.find(m_opt.ttBase);
            tb.part = m_lib.find(m_opt.ttTop);
            bb.color = tb.color = m_color;
            bb.pos = float3(0, -b->bmin.y, 0);
            const float3 cb = (b->bmin + b->bmax) * 0.5f, ct = (t->bmin + t->bmax) * 0.5f;
            tb.pos = float3(cb.x - ct.x, bb.pos.y + b->bmax.y - t->bmin.y, cb.z - ct.z);
            m_bricks.push_back(bb);
            m_bricks.push_back(tb);
            rebuildScene();
            MechModel mm;
            const bool ok = m_mech.build(m_bricks, mm);
            fprintf(f, "base=%s top=%s ok=%d bodies=%d joints=%zu cmds=%zu warnings=%zu\n", m_opt.ttBase.c_str(), m_opt.ttTop.c_str(), ok, mm.bodyCount, mm.tree.size(), mm.cmds.size(), mm.warnings.size());
            for (auto& w : mm.warnings) fprintf(f, "  %s\n", w.c_str());
            fclose(f);
        }
    }
    if (m_frame == 3 && !m_opt.mayaOut.empty()) mayaExportScene(m_opt.mayaOut);   // scripted test: Maya export
    if (!m_pendingLook.empty() && m_frame >= 2) { const std::string t = std::move(m_pendingLook); m_pendingLook.clear(); applySceneLook(t); }
    if (m_sceneLook && m_bricks.empty() && !m_holding && m_frame > 4) applySceneLook(std::string());   // (a new scene: the look of the last one goes)
    if (m_frame == 4 && m_opt.studioBrick) studioBrickScene();
    if (m_frame == 6 && (m_opt.studio >= 0 || m_opt.studioShader >= 0 || m_opt.noUserLights || m_opt.wideGamut >= 0)) {
        if (m_opt.studioShader >= 0) m_studioShader = m_opt.studioShader != 0;
        if (m_opt.wideGamut >= 0) { m_wideGamut = m_opt.wideGamut != 0; syncLights(); }
        if (m_opt.noUserLights) { for (UserLight& l : m_lights) l.visible = false; syncLights(); }
        if (m_opt.studio >= 0) setStudio(m_opt.studio != 0);
        applyLook();
    }
    if (m_frame == 12 && !m_opt.studioSave.empty()) { saveScene(m_opt.studioSave); }
    if (m_frame == 8 && m_opt.renderPanel > 0) { m_renderPanel = true; m_rsPos = ImVec2(-1, -1); m_rsFold = m_opt.renderPanel == 2 ? 0xfcu : m_opt.renderPanel == 3 ? 0x0fu : 0u; }   // (captures: the Render Settings panel)
    if (m_frame == 8 && m_opt.lcTest > 0) {   // (captures: the Lighting and Camera panels)
        m_lightPanel = m_camPanel = true;
        addLight();
        const Camera v = m_scene.camera;
        m_scene.camera.yaw += 0.9f;
        m_scene.camera.pitch = 0.15f;
        addCamera();
        m_scene.camera = v;
        if (m_opt.lcTest == 1) { m_selLight = 0; m_selCam = -1; }
        if (m_opt.lcTest == 1 || m_opt.lcTest == 4) m_scene.camera.distance *= 2.4f;   // (the light and the camera in the view)
        if (m_opt.lcTest == 4) { m_selLight = -1; m_selCam = 0; }
        if (m_opt.lcTest == 3) enterCamera(0);
        if (m_opt.lcTest == 5) { m_lights[0].color = float3(1.0f, 0.25f, 0.15f); m_lights[0].intensity *= 3; syncLights(); m_lightPanel = m_camPanel = false; m_selLight = -1; }   // (a red light: its effect seen)
    }
    if (m_frame == 6 && !m_opt.wzxOut.empty()) {   // the model as a WZX Engine scene (after an --import at frame 3)
        std::string rep;
        const bool ok = wzxExport(m_opt.wzxOut, m_modelName.empty() ? std::string("brickit") : m_modelName, rep);
        toast(ok ? "WZX Engine: " + rep : "WZX Engine export failed: " + rep);
        OutputDebugStringA(rep.c_str());
    }
    if (m_frame == 3 && !m_opt.devRoundtrip.empty()) {   // self-test: OBJ export of a part, re-import, fit (offset and scale must be identity)
        int pi = m_lib.find(m_opt.devRoundtrip);
        Part* pp = pi >= 0 ? m_lib.get(m_opt.devRoundtrip) : nullptr;
        FILE* f = nullptr;
        if (pp && _wfopen_s(&f, (m_exeDir + L"\\dev_roundtrip.txt").c_str(), L"w") == 0 && f) {
            std::string obj = devObjText(pi, pp->mesh, pp->ldrawOrigin, true);
            MeshData g;
            std::map<std::string, std::string> hd;
            bool ok = devParseObj(obj, g, hd);
            DevReview r;
            if (ok) devFit(pi, g, r);
            fprintf(f, "part=%s ok=%d bytes=%zu tris_in=%zu tris_out=%zu header=%s scale=%g offset=%g,%g,%g swapped=%d note=%s\n", pp->name.c_str(), ok, obj.size(),
                    pp->mesh.indices.size() / 3, g.indices.size() / 3, hd["brickit-part"].c_str(), r.scale, r.offset.x, r.offset.y, r.offset.z, r.swapped, r.note.c_str());
            fclose(f);
        }
    }
    if (m_frame == 24 && !m_opt.infoPart.empty()) m_infoPart = m_lib.find(m_opt.infoPart);   // scripted test: part sheet
    if (m_frame == 24 && !m_opt.thumbEdit.empty()) { openThumbEditor(m_lib.find(m_opt.thumbEdit)); m_teView.yaw += 0.6f; m_teView.zoom = 1.15f; }   // scripted test: Edit thumbnail
    if (m_frame == 90 && m_opt.thumbEditSave) m_teSave = true;
    if (m_frame == 24 && !m_opt.voxelEdit.empty()) { m_dev = true; openVoxelEditor(m_lib.find(m_opt.voxelEdit)); m_veView.yaw += 0.5f; if (m_opt.veSolid) m_veXray = false; }   // (captures: the Voxel Editor)
    if (m_frame == 20 && m_opt.bacTest) {   // scripted test: the tray open, ten bricks of the scene added (one thumbnail each)
        m_bacOpen = true;
        const int sel = m_selected;
        m_multi.clear();
        m_selected = std::min(590, (int)m_bricks.size() - 1);
        for (int i = 1; i < 10 && m_selected + i < (int)m_bricks.size(); ++i) m_multi.push_back(m_selected + i);
        bacAddSelection();
        m_multi.clear();
        m_selected = sel;
        syncObjects();
    }
    LARGE_INTEGER pA;
    QueryPerformanceCounter(&pA);
    if (!m_opt.noUi) drawUi();
    LARGE_INTEGER pB;
    QueryPerformanceCounter(&pB);
    if (m_opt.perfOrbit && m_frame > 30) { m_scene.camera.yaw += 0.01f; m_renderer->resetAccumulation(); m_lastMove = ImGui::GetTime(); }   // (--perf-orbit: the view turns)
    LARGE_INTEGER pI0, pI1, pI2;   // (--perf-trace: the input, the animations)
    QueryPerformanceCounter(&pI0);
    cameraInput();
    if (m_mechOn) mechUpdate((float)ImGui::GetIO().DeltaTime);
    else editInput();
    QueryPerformanceCounter(&pI1);
    updateAnim(std::min(0.05f, (float)ImGui::GetIO().DeltaTime));
    updateFocus(std::min(0.05f, (float)ImGui::GetIO().DeltaTime));
    camFollowView();   // (looked through a camera: it follows the view, or holds it when locked)
    QueryPerformanceCounter(&pI2);
    m_perfInput = (double)(pI1.QuadPart - pI0.QuadPart) * 1000.0 / m_qpf.QuadPart;
    m_perfAnim = (double)(pI2.QuadPart - pI1.QuadPart) * 1000.0 / m_qpf.QuadPart;
    if (ImGui::IsKeyPressed(ImGuiKey_M) && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl) { if (m_mechOn) mechExit(); else mechEnter(); }

    ImVec2 ds = ImGui::GetIO().DisplaySize;
    // Path tracing: half resolution while the view moves (and 0.25 s after), full resolution to converge when still.
    const bool moving = ImGui::GetTime() - m_lastMove < 0.25 && m_opt.shotPath.empty();
    // Réglages › Échelle de rendu (Rapide, HQ, RC): the image rendered smaller, enlarged and sharpened; the path tracer
    // converges at full size
    const float scale = (pathTraced() && moving) ? m_opt.ptMoveScale : (pathTraced() ? 1.0f : (m_opt.renderScale > 0 ? m_opt.renderScale : m_renderScale));
    // the stage: between the top bar and the tray (no UI: the whole window)
    if (m_opt.noUi || m_uiRects.size() < 2) m_stage = ImVec4(0, 0, ds.x, ds.y);
    else m_stage = ImVec4(m_dockL, m_uiRects[0].w, ds.x - m_dockR, std::max(m_uiRects[0].w + 16, m_uiRects[1].y));   // (minus the library docked on a side)
    const float sw = m_stage.z - m_stage.x, sh = m_stage.w - m_stage.y;
    m_vp = {0, 0, std::max(16, (int)(sw * scale)), std::max(16, (int)(sh * scale))};
    if (m_rs.raster || m_rcMode) m_rs.samplesPerFrame = 1;
    else if (!m_opt.shotPath.empty() || m_opt.ppf > 1) m_rs.samplesPerFrame = std::max(1, m_opt.ppf);   // captures: fixed
    else {   // adaptive, as WZX Engine (App::frame): 1 sample and 1 pixel in 4 while the view moves; still: every pixel,
             // one more sample per frame while the GPU stays under 9 ms (up to 8), one less above 22 ms
        if (moving) { m_adaptiveSpp = 1; m_rs.traceStride = m_opt.stride > 0 ? m_opt.stride : 4; }
        else {
            const float g = m_renderer->gpuFrameMs();
            if (g < 9.0f && m_adaptiveSpp < 8) ++m_adaptiveSpp;
            else if (g > 22.0f && m_adaptiveSpp > 1) --m_adaptiveSpp;
            m_rs.traceStride = m_opt.stride > 0 ? m_opt.stride : 1;
        }
        m_rs.samplesPerFrame = m_adaptiveSpp;
    }
    // HQ closer to the path tracing (Wzx): every light shadowed by rays, the environment occluded by rays (1.2 cm), the
    // parts and the HDRI reflected by traced rays on the glossy plastic (inline ray queries on the TLAS of the bevel)
    m_rs.rasterRT = m_rs.raster && m_quality == 1;
    m_rs.rasterAO = m_opt.hqAO >= 0 ? m_opt.hqAO : (m_ssaoOn ? 1.2f : 0.0f);   // Réglages > Occlusion HDRI (HQ), on by default
    m_rs.reflSamples = m_opt.hqRefl >= 0 ? m_opt.hqRefl : 1;
    if (m_opt.hqRefl == 0) m_rs.rtReflections = false;
    m_rs.reflMaxRough = 0.35f;
    m_rs.ssao = m_rs.raster && m_quality == 1 && m_ssaoOn && !m_rs.rasterRT;   // (the traced occlusion replaces the SSAOPass of the web)
    m_rs.ssaoRadius = 0.6f;
    m_rs.rasterBevel = m_quality == 1 || m_rcMode;
    // subsurface of the real time views (HQ, RC): the light wrapped past the terminator, tinted (Réglages › Lumière)
    m_rs.rasterSSS = (m_quality == 1 || m_rcMode) ? (m_opt.hqSSS >= 0 ? m_opt.hqSSS : m_hqSSSStrength) : 0.0f;
    // Radiance Cascades: GI bounds = the bricks + a margin, fading out over the same distance; the ground beyond gets
    // the analytic sky ambient (else its probe cells reached the horizon and overflowed the hash tables when the camera
    // tilts: light and dark squares). Recomputed when the scene changes.
    if (m_rcMode && m_giBoundsVersion != m_scene.objectsVersion) {
        m_giBoundsVersion = m_scene.objectsVersion;
        float3 lo(1e30f), hi(-1e30f);
        for (const Brick& b : m_bricks) {
            const Part& p = m_lib.parts[b.part];
            for (int c = 0; c < 8; ++c) {
                const float3 v((c & 1) ? p.bmax.x : p.bmin.x, (c & 2) ? p.bmax.y : p.bmin.y, (c & 4) ? p.bmax.z : p.bmin.z);
                const float3 wv = qRot(b.rot, v) + b.pos;
                lo = float3(std::min(lo.x, wv.x), std::min(lo.y, wv.y), std::min(lo.z, wv.z));
                hi = float3(std::max(hi.x, wv.x), std::max(hi.y, wv.y), std::max(hi.z, wv.z));
            }
        }
        if (m_bricks.empty()) { lo = float3(-8, 0, -8); hi = float3(8, 8, 8); }
        const float size = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
        const float margin = std::max(6.0f, size * 0.35f);
        m_rs.giBoundsMin = lo - float3(margin);
        m_rs.giBoundsMax = hi + float3(margin);
        m_rs.giBoundsFade = margin;
    }
    if (!m_rcMode || m_opt.noGiBounds) m_rs.giBoundsFade = 0.0f;   // rounded edges in the real time views: HQ and RC (inline ray queries, about 1 ms)
    std::vector<int> extra;
    for (int i : m_multi) extra.push_back(m_firstBrickObject + i);
    m_renderer->setExtraSelection(extra);
    {   // edge outline of the selected / held brick and the rest of the selection (thin white lines, red when blocked)
        std::vector<int> edge;
        const int fb = focusBrick();
        if (m_reading) for (int i : readStepBricks()) edge.push_back(m_firstBrickObject + i);   // the parts of the step read
        else {
            if (fb >= 0 && fb < (int)m_bricks.size() && !m_mechOn) edge.push_back(m_firstBrickObject + fb);
            if (!m_mechOn) for (int i : m_multi) edge.push_back(m_firstBrickObject + i);
        }
        // (Réglages › Lumière: Contour / Voile de sélection; red stays readable when the brick in hand is blocked)
        m_renderer->setEdgeOutline(edge, m_holding && m_held.blocked, m_holding && m_held.blocked ? std::max(0.35f, m_selOutline) : m_selOutline);
        m_rs.selectionFill = m_selFill;
    }
    const int selObj = (m_selected >= 0 && !m_holding) ? m_firstBrickObject + m_selected : -1;
    m_rs.pixelScale = scale;
    m_rs.sharpen = (!pathTraced() && scale < 0.99f) ? std::min(0.6f, (1.0f - scale) * 1.1f) : 0.0f;
    // Réglages › Lumière: depth of field (HQ, RC) and bloom (the raster views); the path tracer has its own lens
    m_rs.dof = m_ipad ? 0.0f : (m_quality == 1 || m_rcMode) ? (m_opt.dof >= 0 ? m_opt.dof : m_dof) : 0.0f;
    m_rs.bloom = pathTraced() ? (m_opt.bloomPt >= 0 ? m_opt.bloomPt : m_opt.bloom >= 0 ? m_opt.bloom : m_bloomPT) : (m_opt.bloom >= 0 ? m_opt.bloom : m_bloom);
    m_rs.glare = m_ipad ? 0.0f : (m_opt.glare >= 0 ? m_opt.glare : m_glare);
    if (m_studio) m_rs.bloom = m_opt.bloomPt >= 0 ? m_opt.bloomPt : 0.0f;   // (the studio stage: a bright background, everything would glow; the glare stays)
    m_rs.glassDepth = (m_opt.glassAbsorb >= 0 ? m_opt.glassAbsorb != 0 : m_glassAbsorb) ? kPtGlassDepth : 0.0f;
    m_rs.stillAA = m_opt.stillAA >= 0 ? m_opt.stillAA != 0 : m_stillAA;   // Réglages › Anti-aliasing au repos
    // part sheet open: the main view keeps its last image, the renderer draws the 3D viewer of the part
    const bool uiDrag = m_grip.id >= 0 && m_grip.moved;   // a panel dragged by its grip: the view frozen (heavy scenes stay fluid)
    const bool sheet = (m_infoPart >= 0 && !m_dev) || m_teditPart >= 0 || m_vePart >= 0 || uiDrag;   // (or the thumbnail editor, the Voxel Editor)
    if (sheet && !m_frozenTex && m_frame > 0) {
        std::vector<uint8_t> img;
        uint32_t w = 0, h = 0;
        if (m_renderer->readViewport(img, w, h) && w && h) m_frozenTex = m_gui->createTexture(img.data(), w, h);
    }
    if (!sheet && m_frozenTex) {
        m_gui->releaseTexture(m_frozenTex);
        m_frozenTex = 0;
        m_renderer->resetAccumulation();
    }
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(0x13, 0x14, 0x17, 255));
    if (m_frozenTex) {
        if (m_teditPart >= 0) renderThumbEditor();
        else if (m_vePart >= 0) renderVoxelEditor();
        else if (!uiDrag || m_infoPart >= 0) renderPreview();
        ImGui::GetBackgroundDrawList()->AddImage(m_frozenTex, ImVec2(m_stage.x, m_stage.y), ImVec2(m_stage.z, m_stage.w));
    } else {
        renderSteps();   // images of the manual asked by the UI this frame
        RenderSettings frs = m_rs;
        frs.oidn = frs.dlss = m_rtDlss;   // (Ray tracing: the a-trous filter as before; Ray tracing DLSS: OIDN still, DLSS moving)
        frs.adaptive = false;
        if (m_rs.raster && m_quality == 1 && m_softGI && !m_rcMode) {
            // HQ + GI douce: the raster view of the HQ reads the probes (DDGI, ray traced in the volume of the bricks,
            // long temporal average in world space: stable, converged while nothing moves)
            frs.raster = false;
            frs.ddgi = true;
            frs.ddgiRaster = false;
            frs.ddgiRasterView = true;
            frs.giMethod = 0;
            frs.rcSplit = false;
            frs.rcScreen = false;
            frs.ddgiHysteresis = 0.997f;   // (reached after ~300 still frames, 0.85 right after a change)
            frs.ddgiProgressive = true;
            frs.ddgiEnergy = m_softGIStrength;
            // a small view bias: under a roof overhang the lookup no longer reaches the probes out in the open
            // (maison_gi: gap to the PT 12.8 -> 10.9 %, under the overhang of the door view +55 -> +31 %)
            frs.ddgiViewBias = 0.10f;
            frs.ddgiProbeBudget = m_opt.softGIProbes > 0 ? m_opt.softGIProbes : m_softGIProbes;
            frs.ddgiShowProbes = m_opt.showProbes >= 0 ? m_opt.showProbes != 0 : m_showProbes;   // the probes as small spheres with their light (Réglages › Lumière)
            // a brick carried (picked, duplicated, from the library), the gizmo or a mechanism dragged: the probes are
            // held, the scene does not refresh around the brick in the air; released, one restart around where it was
            // and where it is (Wzx)
            // converged probes are left alone: only those around what changed are computed again (Wzx)
            frs.ddgiAgeCap = m_opt.giAgeCap;
            frs.ddgiSmooth = m_opt.giSmooth;   // (the cells of the probe grid melted on the flat walls, Wzx)
            frs.ddgiSoftWeights = m_opt.giSoft != 0;
            frs.ddgiHold = m_softGIHold && m_opt.giHold != 0 && (m_holding || m_gizmoDragging || m_mechDragging || m_groupDrag || m_testCarry);
            frs.samplesPerFrame = 1;
            frs.historyFixes = true;
            // the bounds of the probe grid: a change recreates the probes (all of the GI restarts). Held while a brick is
            // carried (else a brick lifted over the roof grew them: the whole scene refreshed, Wzx), and kept while the
            // bricks stay inside them (their margin included) with less than a margin of empty room on each axis
            if ((m_giBoundsVersionSoft != m_scene.objectsVersion || frs.giBoundsFade <= 0) && !(frs.ddgiHold && m_softMargin > 0)) {
                m_giBoundsVersionSoft = m_scene.objectsVersion;
                float3 lo(1e30f), hi(-1e30f);
                for (const Brick& b : m_bricks) {
                    const Part& p = m_lib.parts[b.part];
                    for (int c = 0; c < 8; ++c) {
                        const float3 v((c & 1) ? p.bmax.x : p.bmin.x, (c & 2) ? p.bmax.y : p.bmin.y, (c & 4) ? p.bmax.z : p.bmin.z);
                        const float3 wv = qRot(b.rot, v) + b.pos;
                        lo = float3(std::min(lo.x, wv.x), std::min(lo.y, wv.y), std::min(lo.z, wv.z));
                        hi = float3(std::max(hi.x, wv.x), std::max(hi.y, wv.y), std::max(hi.z, wv.z));
                    }
                }
                if (m_bricks.empty()) { lo = float3(-8, 0, -8); hi = float3(8, 8, 8); }
                const float size = std::max(hi.x - lo.x, std::max(hi.y - lo.y, hi.z - lo.z));
                const float margin = std::max(4.0f, size * 0.25f) * m_opt.softGIMargin;
                float3 nlo = lo - float3(margin * 0.5f, 0.0f, margin * 0.5f);
                nlo.y = std::min(lo.y, -0.5f);   // the probes start just under the ground
                const float3 nhi = hi + float3(margin * 0.5f);
                const float3 a = m_softLo, z = m_softHi;
                const bool fits = m_softMargin > 0 && lo.x >= a.x && lo.y >= a.y && lo.z >= a.z && hi.x <= z.x && hi.y <= z.y && hi.z <= z.z;
                const bool tight = fits && (nlo.x - a.x) + (z.x - nhi.x) < margin && (nlo.y - a.y) + (z.y - nhi.y) < margin &&
                                   (nlo.z - a.z) + (z.z - nhi.z) < margin;
                if (!tight) { m_softMargin = margin; m_softLo = nlo; m_softHi = nhi; }
            }
            frs.giBoundsMin = m_softLo;
            frs.giBoundsMax = m_softHi;
            frs.giBoundsFade = m_softMargin * 0.5f;
        }
        QueryPerformanceCounter(&m_perfD);
        m_renderer->renderToTexture(m_scene, frs, m_vp, m_thumbReq.empty() ? selObj : -1);
        hubTakeThumb();   // (a save into Mes scènes: its thumbnail, this view without the interface)
        QueryPerformanceCounter(&m_perfE);
        ImGui::GetBackgroundDrawList()->AddImage(m_gui->viewportTexture(), ImVec2(m_stage.x, m_stage.y), ImVec2(m_stage.z, m_stage.w));
        drawVoxels();          // over the 3D view, under the panels
        drawHoldOverlay();
        drawPivots();
        drawGizmo();   // over the pivot markers (renderOrder 1010 > 1003 in the web)
        drawObjOverlay();   // the user's lights and cameras, the handles of the selected one
        drawPivotPick();   // (W: choosing the pivot, its voxels over everything)
        drawMechOverlay();
        drawDevOverlay();
    }
    LARGE_INTEGER t1;
    QueryPerformanceCounter(&t1);
    m_cpuMs = m_cpuMs * 0.9 + 0.1 * (t1.QuadPart - t0.QuadPart) * 1000.0 / m_qpf.QuadPart;
    m_gui->render(true);
    LARGE_INTEGER pF;
    QueryPerformanceCounter(&pF);
    m_perfA = pA; m_perfB = pB; m_perfT1 = t1; m_perfF = pF; m_perfT0 = t0;
    ++m_frame;
    crashHeartbeat();
    if (m_opt.crashTest && m_frame == 30) { crumb("Test: deliberate crash"); volatile int* nul = nullptr; *nul = 1; }
    if (m_frame == 2 && !m_ipad && m_appIcon == 1) plat::setAppIcon(1);   // PC: the icon B on the window (the .exe keeps A)
    if (m_frame == 40 && m_opt.shotPath.empty()) {   // the last session crashed or froze: said once
        const std::wstring p = crashLastUnseen();
        if (!p.empty() && m_ipad)   // the iPad: no folder to look into, the report is sent from here (Mail, AirDrop, Fichiers)
            plat::confirm(L"BrickIt stopped", L"The last session ended abruptly. Send the report?\n(it also stays in Files › BrickIt › Rapports)",
                          [p]() { plat::shareFile(p); });
        else if (!p.empty()) toast("BrickIt crashed last time: report in " + plat::toUtf8(p));
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_F12)) {   // a report of a glitch (not a crash)
        const std::wstring p = crashWriteReport("REPORT (Ctrl+Shift+F12)");
        toast("Report written: " + std::string(p.begin(), p.end()));
    }
    // GI hold test: a brick carried in the air (swinging), then put down on the ground 3.5 cm in front of where it was
    if (!m_opt.groupTest.empty() && m_frame == 5) groupTest();
    if (m_opt.hubTest && m_frame == 12 && !m_opt.savePath.empty()) saveScene(m_opt.savePath);   // (its thumbnail at the next frame)
    if (m_opt.hubTest && m_frame == 16) { m_popup = 8; m_hubStale = true; }
    if (m_opt.editUiTest && m_frame == 16) { m_editUi = true; m_pGroups.visible = true; }
    if (m_opt.editUiDemo && m_frame == 20) {   // (captures: a layout rearranged by hand)
        if (m_opt.editUiDemo == 1) {
            m_boxes["tools"].x = 0.30f; m_boxes["tools"].y = 0.80f; m_boxes["tools"].k = 1.25f;
            m_boxes["nav"].x = 0.22f; m_boxes["nav"].y = 0.20f; m_boxes["nav"].k = 0.8f;
            m_boxes["render"].hidden = true;
            m_editDrag = "tools";
        } else {
            m_boxes["colors"].x = 0.20f; m_boxes["colors"].y = 0.42f; m_boxes["colors"].w = 0.30f; m_boxes["colors"].h = 0.30f;
            m_boxes["groups"].hidden = true;
            m_boxes["save"].k = 1.4f;
            m_boxes["scene"].x = 0.55f; m_boxes["scene"].y = 0.14f;
        }
    }
    if (m_opt.groupBarTest && m_frame == 8 && m_bricks.size() > 1) {
        m_selected = 0;
        m_multi.clear();
        for (int i = 1; i < (int)m_bricks.size() && i < 6; ++i) m_multi.push_back(i);
        groupSelected();
        m_multi.clear();
        select(0);
    }
    if (!m_opt.groupSnapTest.empty() && m_frame == 5) groupSnapTest();
    if (!m_opt.importPath.empty() && m_frame == 3) {   // an LDraw model, then the page asked
        const auto t0 = GetTickCount64();
        importLDraw(m_opt.importPath);
        const auto ms = GetTickCount64() - t0;
        if (m_opt.readStep > 0) readStepTo(m_opt.readStep);
        else if (m_opt.readStep == 0) { stopReading(); frameAll(); m_scene.camera.distance *= m_opt.zoom; }   // (--zoom: closer captures of an imported model)
        if (!m_opt.importReport.empty()) {
            FILE* rf = nullptr;
            if (_wfopen_s(&rf, m_opt.importReport.c_str(), L"wb") == 0 && rf) { fprintf(rf, "import_ms=%llu\n%s", (unsigned long long)ms, m_importReport.c_str()); fclose(rf); }
        }
    }
    if (m_opt.giCarryBrick >= 0 && m_opt.giCarryBrick < (int)m_bricks.size()) {
        static float3 home;
        Brick& b = m_bricks[m_opt.giCarryBrick];
        if (m_frame == m_opt.giCarryFrom) home = b.pos;
        if (m_frame >= m_opt.giCarryFrom && m_frame < m_opt.giCarryTo) {
            const float t = (m_frame - m_opt.giCarryFrom) * 0.05f;
            b.pos = home + float3(3.0f * std::sin(t), 2.5f + std::sin(t * 1.7f), -3.0f + 2.0f * std::cos(t));
            m_testCarry = true;
            rebuildScene();
        } else if (m_frame == m_opt.giCarryTo) {
            b.pos = float3(home.x, 0.0f, home.z - 3.5f);
            m_testCarry = false;
            rebuildScene();
        }
    }
    // GI reactivity test: a brick taken out, then put back (the frames the probes need to settle, in the captures)
    if (m_opt.giEditBrick >= 0 && m_opt.giEditBrick < (int)m_bricks.size() + 1) {
        static Brick removed;
        if (m_frame == m_opt.giEditOff && m_opt.giEditBrick < (int)m_bricks.size()) {
            removed = m_bricks[m_opt.giEditBrick];
            m_bricks.erase(m_bricks.begin() + m_opt.giEditBrick);
            rebuildScene();
        } else if (m_frame == m_opt.giEditOn && m_opt.giEditOn > m_opt.giEditOff) {
            m_bricks.insert(m_bricks.begin() + m_opt.giEditBrick, removed);
            rebuildScene();
        }
    }

    if (!m_opt.shotPath.empty()) {
        bool ready = (m_rs.raster || m_rcMode) ? m_frame >= m_opt.shotFrames : (int)m_renderer->sampleCount() >= m_opt.shotSpp;
        if (ready && m_frame > 6) {
            std::vector<uint8_t> img;
            uint32_t w, h;
            if (m_renderer->readBackBuffer(img, w, h)) savePng(m_opt.shotPath, img, w, h);
            if (!m_opt.savePath.empty()) saveScene(m_opt.savePath);
            // timings next to the capture (benchmarks): bricks, triangles drawn, GPU and CPU ms
            // picking cost: 64 rays over the view (the boxes are already cached by the first one)
            double pickMs = 0;
            {
                ImVec2 ds = ImGui::GetIO().DisplaySize;
                pickBrick(ds.x * 0.5f, ds.y * 0.5f);
                LARGE_INTEGER p0, p1;
                QueryPerformanceCounter(&p0);
                for (int k = 0; k < 64; ++k) pickBrick(ds.x * ((k % 8) + 0.5f) / 8, ds.y * ((k / 8) + 0.5f) / 8);
                QueryPerformanceCounter(&p1);
                pickMs = (p1.QuadPart - p0.QuadPart) * 1000.0 / m_qpf.QuadPart / 64;
            }
            FILE* f = nullptr;
            if (_wfopen_s(&f, (m_opt.shotPath + L".txt").c_str(), L"w") == 0 && f) {
                fprintf(f, "bricks=%d mode=%s gpu_ms=%.2f cpu_ms=%.2f frame_ms=%.2f tris_drawn=%.2fM spp=%u pick_ms=%.3f gi_update_ms=%.3f gi_blend_ms=%.3f\n", (int)m_bricks.size(),
                        m_rcMode ? "radiance_cascades" : (m_rs.raster ? "raster" : "pathtrace"), m_renderer->gpuFrameMs(), m_cpuMs, m_frameMs,
                        m_renderer->rasterTriangles() / 1e6, m_renderer->sampleCount(), pickMs, m_renderer->giUpdateMs(), m_renderer->giBlendMs());
                fclose(f);
            }
            m_running = false;
        }
    }
    m_renderer->present(m_opt.shotPath.empty());
    if (!m_opt.perfTrace.empty()) {   // --perf-trace: ms of each part of the frame (UI, render submit, ImGui, present / vsync), GPU
        static FILE* pf = nullptr;
        if (!pf) { _wfopen_s(&pf, m_opt.perfTrace.c_str(), L"w"); if (pf) fprintf(pf, "frame total pre ui logic render overlays imgui present gpu input anim\n"); }
        LARGE_INTEGER pG;
        QueryPerformanceCounter(&pG);
        auto ms = [&](const LARGE_INTEGER& a, const LARGE_INTEGER& b) { return (b.QuadPart - a.QuadPart) * 1000.0 / m_qpf.QuadPart; };
        const bool r = m_perfD.QuadPart > m_perfT0.QuadPart;
        if (pf) fprintf(pf, "%d %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n", m_frame, ms(m_perfT0, pG), ms(m_perfT0, m_perfA), ms(m_perfA, m_perfB), r ? ms(m_perfB, m_perfD) : ms(m_perfB, m_perfT1), r ? ms(m_perfD, m_perfE) : 0.0, r ? ms(m_perfE, m_perfT1) : 0.0, ms(m_perfT1, m_perfF), ms(m_perfF, pG), m_renderer->gpuFrameMs(), m_perfInput, m_perfAnim);
        if (m_frame >= m_opt.perfFrames) { if (pf) fclose(pf); pf = nullptr; m_running = false; }
    }
    if (!m_opt.ptTrace.empty()) {   // convergence: samples accumulated and the cost of each frame
        static FILE* tf = nullptr;
        if (!tf) _wfopen_s(&tf, m_opt.ptTrace.c_str(), L"w");
        if (tf) { fprintf(tf, "%d %u %.2f %.2f %d %d\n", m_frame, m_renderer->sampleCount(), m_renderer->gpuFrameMs(), m_frameMs, m_vp.w, m_vp.h); fflush(tf); }
    }
}

// The command line of BrickIt (tests, captures, tools): the same options on every platform.
void parseOptions(const std::vector<std::wstring>& args, Options& opt) {
    const int argc = (int)args.size();
    for (int i = 1; i < argc; ++i) {
        std::wstring a = args[i];
        auto next = [&]() -> std::wstring { return i + 1 < argc ? args[++i] : std::wstring(); };
        // (the Studio and HD thumbnail flags apart: the chain below is at the nesting limit of the compiler)
        if (!a.empty() && a[0] != L'-' && opt.openPath.empty()) { opt.openPath = a; continue; }   // a file opened from the system (a .brick double clicked)
        if (a == L"--excavator") { opt.excavator = true; continue; }
        if (a == L"--card-scale") { opt.cardScale = (float)_wtof(next().c_str()); continue; }
        if (a == L"--st-paint") { opt.stPaint = true; continue; }
        if (a == L"--st-groups") { opt.stGroups = true; continue; }
        if (a == L"--colors-min") { opt.colorsMin = true; continue; }
        if (a == L"--side-fold") { opt.sideFold = _wtoi(next().c_str()); continue; }
        if (a == L"--st-popup") { opt.stPopup = _wtoi(next().c_str()); continue; }
        if (a == L"--st-fam") { const std::wstring v = next(); opt.stFam = std::string(v.begin(), v.end()); continue; }
        if (a == L"--st-sub") { opt.stSub = _wtoi(next().c_str()); continue; }
        if (a == L"--lib-dock") { opt.libDock = _wtoi(next().c_str()); continue; }
        if (a == L"--high-poly") { opt.highPoly = _wtoi(next().c_str()); continue; }
        if (a == L"--lib-classic") { opt.libClassic = _wtoi(next().c_str()); continue; }
        if (a == L"--build-hq-thumbs") { opt.hqThumbs = next(); continue; }
        if (a == L"--hq-cat") { const std::wstring v = next(); opt.hqCat = std::string(v.begin(), v.end()); continue; }
        if (a == L"--hq-px") { opt.hqPx = _wtoi(next().c_str()); continue; }
        if (a == L"--hq-spp") { opt.hqSpp = _wtoi(next().c_str()); continue; }
        if (a == L"--shot") { opt.shotPath = next(); continue; }
        if (a == L"--spp") { opt.shotSpp = _wtoi(next().c_str()); continue; }
        if (a == L"--frames") { opt.shotFrames = _wtoi(next().c_str()); continue; }
        if (a == L"--grid") { opt.grid = true; continue; }
        if (a == L"--bench") { opt.bench = _wtoi(next().c_str()); continue; }
        if (a == L"--pt") { opt.pathTrace = true; continue; }
        if (a == L"--rc") { opt.rc = true; continue; }   // Radiance Cascades mode
        if (a == L"--no-gi-bounds") { opt.noGiBounds = true; continue; }
        if (a == L"--hdri") { opt.hdri = next(); continue; }
        if (a == L"--hdri-rot") { opt.hdriRot = (float)_wtof(next().c_str()); continue; }
        if (a == L"--hdri-int") { opt.hdriInt = (float)_wtof(next().c_str()); continue; }
        if (a == L"--grid-color") { opt.gridColor = (int)wcstol(next().c_str(), nullptr, 16); continue; }
        if (a == L"--grid-alpha") { opt.gridAlpha = (float)_wtof(next().c_str()); continue; }
        if (a == L"--soft-gi") { opt.softGI = _wtoi(next().c_str()); continue; }
        if (a == L"--gi-strength") { opt.giStrength = (float)_wtof(next().c_str()); continue; }
        if (a == L"--soft-gi-margin") { opt.softGIMargin = (float)_wtof(next().c_str()); continue; }
        if (a == L"--show-probes") { opt.showProbes = _wtoi(next().c_str()); continue; }
        if (a == L"--soft-gi-probes") { opt.softGIProbes = _wtoi(next().c_str()); continue; }
        if (a == L"--build-full-thumbs") { opt.fullThumbs = next(); continue; }
        if (a == L"--thumb-edit") { std::wstring w = next(); opt.thumbEdit.assign(w.begin(), w.end()); continue; }
        if (a == L"--thumb-edit-save") { opt.thumbEditSave = true; continue; }
        if (a == L"--ve-solid") { opt.veSolid = true; continue; }
        if (a == L"--crash-test") { opt.crashTest = true; continue; }
        if (a == L"--voxel-edit") { std::wstring w = next(); opt.voxelEdit.assign(w.begin(), w.end()); continue; }
        if (a == L"--thumb-dir") { opt.thumbDir = next(); continue; }
        if (a == L"--bac-file") { opt.bacFile = next(); continue; }
        if (a == L"--bac-test") { opt.bacTest = true; continue; }
        if (a == L"--thumb-sample") { opt.thumbSampleDir = next(); std::wstring w = next(); opt.thumbSampleParts.assign(w.begin(), w.end()); continue; }
        if (a == L"--import") { opt.importPath = next(); continue; }
        if (a == L"--build-plan") { opt.buildPlan = next(); continue; }   // (BrickAutoBuild.cpp)
        if (a == L"--build-out") { opt.buildOut = next(); continue; }
        if (a == L"--build-check") { opt.buildCheck = true; continue; }
        if (a == L"--build-steps") { opt.buildUpTo = _wtoi(next().c_str()); continue; }
        if (a == L"--build-preset") { opt.buildPreset = plat::toUtf8(next()); continue; }
        if (a == L"--read-step") { opt.readStep = _wtoi(next().c_str()); continue; }
        if (a == L"--import-report") { opt.importReport = next(); continue; }
        if (a == L"--group-test") { opt.groupTest = next(); continue; }
        if (a == L"--group-bar-test") { opt.groupBarTest = true; continue; }
        if (a == L"--hub") { opt.hubTest = true; continue; }
        if (a == L"--edit-ui") { opt.editUiTest = true; continue; }
        if (a == L"--edit-ui-demo") { opt.editUiTest = true; opt.editUiDemo = _wtoi(next().c_str()); continue; }
        if (a == L"--group-snap-test") { opt.groupSnapTest = next(); continue; }
        if (a == L"--still-aa") { opt.stillAA = _wtoi(next().c_str()); continue; }
        if (a == L"--touch-hud") { opt.touchHud = _wtoi(next().c_str()); continue; }
        if (a == L"--theme") { opt.theme = _wtoi(next().c_str()); continue; }
        if (a == L"--skin") { std::wstring w = next(); opt.skin.assign(w.begin(), w.end()); continue; }
        if (a == L"--skin-tint") { opt.skinTint = _wtoi(next().c_str()); continue; }
        if (a == L"--st-menu") { opt.stMenu = true; continue; }
        if (a == L"--card-sheet") { opt.cardSheet = _wtoi(next().c_str()); continue; }
        if (a == L"--lib-cards") { opt.libCards = _wtoi(next().c_str()); continue; }
        if (a == L"--skin-accent") { opt.skinAccent = _wtoi(next().c_str()); continue; }
        if (a == L"--settings-tab") { opt.settingsTab = _wtoi(next().c_str()); opt.settings = true; continue; }
        if (a == L"--ipad") { opt.ipad = true; continue; }
        if (a == L"--ipad-creme") { opt.ipadCreme = true; opt.ipad = true; continue; }
        if (a == L"--ipad-open") { std::wstring w = next(); opt.ipadOpen.assign(w.begin(), w.end()); opt.ipad = true; }
        else if (a == L"--touch-test") { std::wstring w = next(); opt.touchTest.assign(w.begin(), w.end()); opt.ipad = true; }
        else if (a == L"--free-rot") opt.freeRot = _wtoi(next().c_str());
        else if (a == L"--color-arc") opt.colorArc = true;
        else if (a == L"--arc-phase") opt.arcPhase = (float)_wtof(next().c_str());
        else if (a == L"--use-defaults") opt.useDefaults = true;
        else if (a == L"--dof") opt.dof = (float)_wtof(next().c_str());
        else if (a == L"--bloom") opt.bloom = (float)_wtof(next().c_str());
        else if (a == L"--render-scale") opt.renderScale = (float)_wtof(next().c_str());
        else if (a == L"--gi-soft") opt.giSoft = _wtoi(next().c_str());
        else if (a == L"--gi-smooth") opt.giSmooth = (float)_wtof(next().c_str());
        else if (a == L"--gi-hold") opt.giHold = _wtoi(next().c_str());
        else if (a == L"--hq-sss") opt.hqSSS = (float)_wtof(next().c_str());
        else if (a == L"--gi-age-cap") opt.giAgeCap = _wtoi(next().c_str());
        else if (a == L"--gi-carry") { opt.giCarryBrick = _wtoi(next().c_str()); opt.giCarryFrom = _wtoi(next().c_str()); opt.giCarryTo = _wtoi(next().c_str()); }
        else if (a == L"--gi-edit") { opt.giEditBrick = _wtoi(next().c_str()); opt.giEditOff = _wtoi(next().c_str()); opt.giEditOn = _wtoi(next().c_str()); }
        else if (a == L"--write-house") opt.writeHouse = next();
        else if (a == L"--gi-lookdev") opt.giLookdev = true;
        else if (a == L"--hq-ao") opt.hqAO = (float)_wtof(next().c_str());   // (measures: traced occlusion range, 0 = off)
        else if (a == L"--hq-refl") opt.hqRefl = _wtoi(next().c_str());   // (measures: traced reflection rays, 0 = off)   // (comparison: the GI over the whole visible ground)
        else if (a == L"--aa") opt.aa = _wtoi(next().c_str());
        else if (a == L"--shadows") opt.shadows = _wtoi(next().c_str());
        else if (a == L"--zoom") opt.zoom = (float)_wtof(next().c_str());
        else if (a == L"--bounces") opt.bounces = _wtoi(next().c_str());
        else if (a == L"--bevel-spp") opt.bevelSpp = _wtoi(next().c_str());
        else if (a == L"--opaque") opt.opaque = true;
        else if (a == L"--demo") opt.demo = true;
        else if (a == L"--no-sss") opt.sss = false;
        else if (a == L"--no-bevel") opt.bevelSpp = 0;
        else if (a == L"--tonemap") opt.tonemapper = _wtoi(next().c_str());
        else if (a == L"--clean") opt.cleanGround = true;
        else if (a == L"--exposure") opt.exposure = (float)_wtof(next().c_str());
        else if (a == L"--pt-exposure") opt.ptExposure = (float)_wtof(next().c_str());
        else if (a == L"--pt-hdri") opt.ptHdri = (float)_wtof(next().c_str());
        else if (a == L"--pt-floor") opt.ptFloor = (float)_wtof(next().c_str());
        else if (a == L"--pt-sun-sky") opt.ptSunSky = (float)_wtof(next().c_str());
        else if (a == L"--pt-sss-all") opt.ptSssAll = (float)_wtof(next().c_str());
        else if (a == L"--mat-rubber") opt.matRubber = true;
        else if (a == L"--pt-ground") opt.ptGround = (float)_wtof(next().c_str());
        else if (a == L"--pt-sky-sat") opt.ptSkySat = (float)_wtof(next().c_str());
        else if (a == L"--pt-sun-tint") { std::wstring v = next(); swscanf_s(v.c_str(), L"%f,%f", &opt.ptSunR, &opt.ptSunB); }
        else if (a == L"--pt-floor-spec") opt.ptFloorSpec = (float)_wtof(next().c_str());
        else if (a == L"--glare") opt.glare = (float)_wtof(next().c_str());
        else if (a == L"--bloom-pt") opt.bloomPt = (float)_wtof(next().c_str());
        else if (a == L"--glass-absorb") opt.glassAbsorb = _wtoi(next().c_str());
        else if (a == L"--render-panel") opt.renderPanel = _wtoi(next().c_str());
        else if (a == L"--studio") opt.studio = _wtoi(next().c_str());
        else if (a == L"--studio-plastic") opt.studioShader = _wtoi(next().c_str());
        else if (a == L"--studio-brick") opt.studioBrick = true;
        else if (a == L"--studio-save") opt.studioSave = next();
        else if (a == L"--studio-fp") opt.studioFp = (float)_wtof(next().c_str());
        else if (a == L"--studio-base") opt.studioBase = (float)_wtof(next().c_str());
        else if (a == L"--wide-gamut") opt.wideGamut = _wtoi(next().c_str());
        else if (a == L"--clay-albedo") opt.clayAlbedo = (float)_wtof(next().c_str());
        else if (a == L"--no-user-lights") opt.noUserLights = true;
        else if (a == L"--pt-glass-rough") opt.ptGlassRough = (float)_wtof(next().c_str());
        else if (a == L"--pt-glass-trans") opt.ptGlassTrans = (float)_wtof(next().c_str());
        else if (a == L"--pt-sss") opt.ptSss = (float)_wtof(next().c_str());
        else if (a == L"--bg-lin") opt.bgLin = (float)_wtof(next().c_str());
        else if (a == L"--bg-k") opt.bgK = (float)_wtof(next().c_str());
        else if (a == L"--pt-sky") opt.ptSky = (float)_wtof(next().c_str());
        else if (a == L"--pt-envspec") opt.ptEnvSpec = (float)_wtof(next().c_str());
        else if (a == L"--pt-sun") opt.ptSun = (float)_wtof(next().c_str());
        else if (a == L"--pt-coat") opt.ptCoat = (float)_wtof(next().c_str());
        else if (a == L"--pt-coatr") opt.ptCoatRough = (float)_wtof(next().c_str());
        else if (a == L"--pt-rough") opt.ptRough = (float)_wtof(next().c_str());
        else if (a == L"--pt-spec") opt.ptSpec = (float)_wtof(next().c_str());
        else if (a == L"--yaw") opt.yaw = (float)_wtof(next().c_str());
        else if (a == L"--pitch") opt.pitch = (float)_wtof(next().c_str());
        else if (a == L"--no-hdri") opt.noHdri = true;
        else if (a == L"--no-env") opt.noEnv = true;
        else if (a == L"--no-ground") opt.noGround = true;
        else if (a == L"--ground") opt.groundSize = (float)_wtof(next().c_str());
        else if (a == L"--denoise") opt.denoise = _wtoi(next().c_str());
        else if (a == L"--ppf") opt.ppf = _wtoi(next().c_str());
        else if (a == L"--no-ui") opt.noUi = true;
        else if (a == L"--ui-scale") opt.uiScale = (float)_wtof(next().c_str());
        else if (a == L"--open") opt.openPath = next();
        else if (a == L"--spawn") { std::wstring w = next(); opt.spawnPart.assign(w.begin(), w.end()); }
        else if (a == L"--at") { opt.spawnX = (float)_wtof(next().c_str()); opt.spawnY = (float)_wtof(next().c_str()); }
        else if (a == L"--select") opt.selectBrick = _wtoi(next().c_str());
        else if (a == L"--mode") opt.mode = _wtoi(next().c_str());
        else if (a == L"--info") { std::wstring w = next(); opt.infoPart.assign(w.begin(), w.end()); }
        else if (a == L"--pivot-edit") opt.pivotEdit = true;
        else if (a == L"--dev") opt.dev = true;
        else if (a == L"--pdf") opt.pdfPath = next();
        else if (a == L"--manual") opt.manual = true;
        else if (a == L"--manual-dock") { opt.manual = true; opt.manualDock = _wtoi(next().c_str()); }
        else if (a == L"--manual-size") { opt.manual = true; opt.manualW = (float)_wtof(next().c_str()); opt.manualH = (float)_wtof(next().c_str()); }
        else if (a == L"--float-tray") { opt.floatTray = true; opt.floatX = (float)_wtof(next().c_str()); opt.floatY = (float)_wtof(next().c_str()); }
        else if (a == L"--opts-right") opt.optsRight = true;
        else if (a == L"--cornell") opt.cornell = true;
        else if (a == L"--mechtests") opt.mechTests = true;
        else if (a == L"--parts-test") opt.partsTest = next();   // the Cornell box of WZX Engine (comparison of the renderers)
        else if (a == L"--perf-trace") { opt.perfTrace = next(); opt.perfFrames = _wtoi(next().c_str()); }
        else if (a == L"--perf-orbit") opt.perfOrbit = 1;
        else if (a == L"--cloud-selftest") opt.cloudSelfTest = next();
        else if (a == L"--pt-trace") opt.ptTrace = next();   // per frame: samples, ms (convergence)
        else if (a == L"--settings") opt.settings = true;
        else if (a == L"--quality") opt.quality = _wtoi(next().c_str());   // 0 Rapide, 1 HQ
        else if (a == L"--mouse-test") { std::wstring w = next(); opt.mouseTest.assign(w.begin(), w.end()); }
        else if (a == L"--turntable-test") { std::wstring w1 = next(), w2 = next(); opt.ttBase.assign(w1.begin(), w1.end()); opt.ttTop.assign(w2.begin(), w2.end()); }
        else if (a == L"--maya") opt.mayaOut = next();
        else if (a == L"--wzx-export") opt.wzxOut = next();
        else if (a == L"--lc-test") opt.lcTest = _wtoi(next().c_str());
        else if (a == L"--pt-dlss") { opt.ptDlss = true; opt.pathTrace = true; }
        else if (a == L"--bevel-radius") opt.bevelUser = (float)_wtof(next().c_str());
        else if (a == L"--mat-edit") { std::wstring w = next(); opt.matEdit.assign(w.begin(), w.end()); }
        else if (a == L"--dev-roundtrip") { std::wstring w = next(); opt.devRoundtrip.assign(w.begin(), w.end()); }   // 0 select, 1 visor, 2 move, 3 rotate
        else if (a == L"--cat") opt.libCategory = _wtoi(next().c_str());
        else if (a == L"--focus") opt.focusDim = true;
        else if (a == L"--save") opt.savePath = next();
        else if (a == L"--ux") { std::wstring w = next(); opt.ux.assign(w.begin(), w.end()); }
        else if (a == L"--dup") opt.duplicate = true;
        else if (a == L"--mechdemo") opt.mechDemo = true;
        else if (a == L"--mech") opt.mech = true;
        else if (a == L"--stride") opt.stride = _wtoi(next().c_str());
        else if (a == L"--motor") opt.motor = (float)_wtof(next().c_str());
        else if (a == L"--size") {
            std::wstring s = next();
            swscanf_s(s.c_str(), L"%dx%d", &opt.width, &opt.height);
        }
    }
}

} // namespace brickit
