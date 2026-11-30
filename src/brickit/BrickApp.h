// BrickIt - native brick builder (PC, DirectX 12) on the vp3d renderer, with the WZX Engine Dear ImGui theme.
//   BrickApp.cpp  window, loop, stage, scene sync, test scenes
//   BrickEdit.cpp mouse and keys: brick in hand, selection, undo, files
//   BrickUi.cpp   panels: toolbar, library (two rows at the bottom), colours (right), stats
//   Thumbs.cpp    part thumbnails rendered by the engine (atlas, cached on disk)
#pragma once
#include "Build.h"
#include "Pdf.h"
#include "Mech.h"
#include "Library.h"
#include "Gfx.h"
#include "Svg.h"
#include "BrickTheme.h"
#include "Cloud.h"
// the family Personnages of the library (the minifigs): 0 = left out of the builds for now, its code kept (Wzx 14/11/2026)
#ifndef BRICKIT_PERSONNAGES
#define BRICKIT_PERSONNAGES 0
#endif
#ifndef BRICKIT_NATURE
#define BRICKIT_NATURE 0   // (the family Nature, animals included: likewise)
#endif
#ifndef BRICKIT_AUTRES
#define BRICKIT_AUTRES 0   // (the family Autres gammes: likewise)
#endif
#include <windows.h>   // (iPad / Linux: compat/windows.h, the portable subset)
#include <string>
#include <map>
#include <set>
#include <memory>
#include <vector>

namespace brickit {

struct Ui;   // drawing helper of BrickUi.cpp
// view of a thumbnail (Thumbs.cpp): angles, zoom (1 = the box at 85 % of the image), pan (fractions of the half view)
struct ThumbView { float yaw = 0, pitch = 0, zoom = 1, panX = 0, panY = 0, light = 0; };   // (light: the lights turned around the part, degrees)
struct ThumbLook { float key = 32.0f, rim = 4.0f, env = 1.05f, exposure = 1.0f, bevel = 0.04f; int spp = 256, bounces = 4, neutral = 1; float base = 0.85f; int tm = 0; };   // (neutral: Wzx chose B, 06/11/2026)   // light of the thumbnails (spp > 0: path traced)   // light of the thumbnails

using namespace vp3d;

// An LDraw model read (BrickLDraw.cpp parseLDraw): the import, and the plan of the build driver (BrickAutoBuild.cpp)
struct LDrawModel {
    std::vector<Brick> bricks;
    std::vector<Group> groups;
    std::vector<std::string> titles;   // per step: the submodel built ("" = the model)
    int steps = 0, submodels = 0, missing = 0, mirrored = 0;
    std::map<std::string, int> missingNames;
};

struct Options {
    int width = 1600, height = 900;
    std::wstring shotPath;    // --shot file.png: window capture then exit
    int shotSpp = 64;         // --spp N: path tracing samples before the capture
    int shotFrames = 20;      // raster: frames before the capture
    bool grid = false;        // --grid: every part of the library side by side
    int bench = 0;            // --bench N: N random bricks
    bool pathTrace = false;   // --pt: progressive path tracing
    int bounces = -1;         // --bounces N (path tracing, 0 = primary rays only)
    int bevelSpp = -1;
    bool rc = false;          // --rc: Radiance Cascades mode
    bool noGiBounds = false;  // --no-gi-bounds
    std::wstring hdri;        // --hdri name (part of a file name of assets\hdri, "ciel" = procedural sky) or path
    float hdriRot = -1, hdriInt = -1;   // --hdri-rot degrees, --hdri-int
    int gridColor = -1;       // --grid-color RRGGBB (hex)
    float gridAlpha = -1;     // --grid-alpha 0..1
    int softGI = -1;          // --soft-gi 0 / 1
    float giStrength = -1;    // --gi-strength 0..2
    int showProbes = -1;     // --show-probes 0 / 1
    int softGIProbes = -1;   // --soft-gi-probes n: probe budget of the soft GI (-1: the setting)
    float softGIMargin = 1.0f;  // --soft-gi-margin k (measures: the margin of the probe volume around the bricks, x k)
    int giAgeCap = 400;   // --gi-age-cap n: updates after which a probe is converged and left alone (0: always updated)
    float hqSSS = -1;   // --hq-sss s: subsurface of the HQ view (0 = off, -1: the setting)
    std::wstring thumbSampleDir; std::string thumbSampleParts;   // --thumb-sample <dir> <part,part,...>
    std::string thumbEdit;      // --thumb-edit <part>: the thumbnail editor open (captures); --thumb-edit-save: saved at frame 90
    bool thumbEditSave = false;
    std::string voxelEdit;      // --voxel-edit <part>: the Voxel Editor open (captures)
    bool veSolid = false;       // --ve-solid: without the X-ray
    bool crashTest = false;
    bool excavator = false;     // --excavator: the demo of the excavator and the gears (captures)     // --crash-test: a crash at frame 30 (the crash log checked)
    std::wstring bacFile;       // --bac-file <file>: the tray there (tests); --bac-test: the tray open with the selection + bricks 590..599
    bool bacTest = false;
    std::wstring thumbDir;      // --thumb-dir <dir>: the overrides there instead of %LOCALAPPDATA% (tests)
    std::wstring hqThumbs;     // --build-hq-thumbs pack [--hq-cat Brick] [--hq-px 512] [--hq-spp 2048]: HD thumbnails of one category
    std::string hqCat = "Brick";
    int hqPx = 512, hqSpp = 2048;
    std::wstring fullThumbs;   // --build-full-thumbs pack: renders the thumbnails of the full library and exits
    std::wstring importPath;   // --import model.mpd: an LDraw model (OMR), the reading mode opened
    int readStep = -1;         // --read-step n: the page read for the capture
    std::wstring importReport; // --import-report file: pieces, steps, parts not found
    std::wstring groupSnapTest;   // --group-snap-test file
    std::wstring groupTest;   // --group-test file: the groups checked (BrickGroups.cpp)
    bool useDefaults = false;   // --use-defaults: a capture with the default settings (assets / %LOCALAPPDATA%)
    int stillAA = -1;   // --still-aa 0 / 1
    int touchHud = -1;  // --touch-hud 0 / 1
    int theme = -1;     // --theme 1 clair / 2 sombre (captures)
    std::string skin;   // --skin classic | creme | minimal | sommet (captures; the theme of Réglages › Thème)
    int skinTint = -1, skinAccent = -1, settingsTab = -1;
    int libCards = -1;     // --lib-cards 0 / 1: the cards of the drawer, Image / Fiche (captures)
    std::string stFam;     // --st-fam basique / technic ...: the family of the drawer (captures)
    int stSub = -2;
    int libDock = -1, libClassic = -1, highPoly = -1;   // (--high-poly 0|1)   // (captures: --lib-dock 0|1|2, --lib-classic 0|1)
    int manualDock = -1; float manualW = 0, manualH = 0;   // --manual-dock 0|1|2, --manual-size w h (points; captures)
    float bgLin = -1, bgK = -1;   // --bg-lin: the background colour (linear grey), calibration
    float ptSss = -1;
    float ptSun = -1;
    float ptEnvSpec = -1;
    float ptSky = -1;   // --pt-sky: without HDRI, the sky of the path tracer (the HQ hemisphere light) x this   // --pt-envspec: the HDRI in the sharp reflections of the path tracer (x)   // --pt-sun: the sun of the path tracer against the HQ one
    float ptCoat = -1, ptCoatRough = -1, ptRough = -1, ptSpec = -1;   // --pt-coat, --pt-coatr, --pt-rough, --pt-spec: the ABS of the path tracer (calibration)   // --pt-sss: the random-walk subsurface of the path tracer (off by default since 23/11/2026)
    float ptHdri = 0;   // --pt-hdri: the HDRI of the path tracer against the raster HQ (calibration)
    float ptGlassRough = -1, ptGlassTrans = -1;   // --pt-glass-rough r, --pt-glass-trans t: the glass of the path tracer (calibration)
    float ptSunR = -1, ptSunB = -1;   // --pt-sun-tint r,b: the sun of the path tracer under the procedural sky, its red and blue x (calibration)
    float ptSkySat = -1, ptFloorSpec = -1;   // --pt-sky-sat k: the saturation of the gradient sky of the path tracer; --pt-floor-spec k: the sheen of its floor (calibration)
    float glare = -1, bloomPt = -1;   // --glare g, --bloom-pt b: the glare, the bloom of the Ray tracing (captures)
    int glassAbsorb = -1;   // --glass-absorb 0/1: the glass absorbed by its thickness (Ray tracing)
    int studio = -1, studioShader = -1;   // --studio 0/1, --studio-plastic 0/1: the studio stage, the studio plastic (captures)
    bool studioBrick = false;             // --studio-brick: the lookdev scene of the yellow brick (BrickStudio.cpp)
    std::wstring studioSave;              // --studio-save <file>: that scene written to this file (frame 12)
    float studioBase = -1;   // --studio-base g: the studio plastic with this grey as its colour and no SSS (calibration: 0 = its reflections alone)
    int wideGamut = -1;      // --wide-gamut 0/1
    float studioFp = -1, clayAlbedo = -1; // --studio-fp k: the strength of the fingerprints map; --clay-albedo a: the grey of the clay render, linear, no SSS (calibration)
    bool noUserLights = false;            // --no-user-lights: the lights of the Lighting panel off (calibration)
    int renderPanel = 0;    // --render-panel 1: the Render Settings panel open (captures); 2: its sections folded
    float ptGround = -1;   // --pt-ground g: the light from below under the procedural sky (g x the horizon), calibration
    bool matRubber = false;   // --mat-rubber: the Material panel on the rubber (captures)
    float ptSssAll = -1;   // --pt-sss-all k: the subsurface of every plastic in path tracing, x k (calibration; default: the SSS setting of Réglages › Lumière)
    float ptSunSky = -1;   // --pt-sun-sky k: the sun of the path tracer under the procedural sky (calibration)
    float ptFloor = -1; // --pt-floor k: the floor's albedo in path tracing with the procedural sky (calibration)
    float ptExposure = 0;   // --pt-exposure: the exposure of the path tracer against the raster HQ (calibration)
    std::string ux;   // --ux grey | black | kit (captures: the interface, apart from the theme)
    bool stPaint = false, stGroups = false, colorsMin = false;
    int sideFold = -1;   // --side-fold: 1 the left panel folded, 2 the right column, 3 both (captures)   // (--colors-min: the panel Couleur reduced)   // --st-paint, --st-groups: the mode Peindre, the panel Groupes (captures)
    float cardScale = 0;   // --card-scale k: the size of the cards of the drawer (captures)
    int stPopup = 0;       // --st-popup N: a popup of the Studio header open (8: the scene menu) (captures)        // --st-sub N: its category (-1: Toutes) (captures)
    int cardSheet = -1;    // --card-sheet N: the sheet of the card N of the drawer shown (captures)
    bool ipadCreme = false;   // --ipad-creme: the cream touch kit instead of Studio (implied by --ipad-open)
    bool stMenu = false;   // --st-menu: the Studio marking menu open on the selection (captures)   // --skin-tint N, --skin-accent N, --settings-tab 0 / 1
    bool ipad = false;  // --ipad: the iPad version (set by the iOS shell): touch gestures of the web, simpler interface
    std::string ipadOpen;    // --ipad-open home | lib | palette | new: a panel of the iPad open (captures)
    std::string touchTest;   // --touch-test orbit | pinch | undo | pick | hold2: scripted finger gestures (BrickTouch.cpp)
    int freeRot = 0;    // --free-rot n: the selection turned n x 15 degrees at start (captures)
    bool colorArc = false;   // --color-arc: the colour arc of the touch HUD open (captures)
    float arcPhase = -1;     // --arc-phase t: the arrival of the swatches frozen at t (0..1, captures of the animation)
    float dof = -1, bloom = -1;   // --dof s, --bloom s (-1: the settings)
    float renderScale = -1;  // --render-scale s: the image rendered at s of the window (-1: the setting)
    int giSoft = 1;          // --gi-soft 0: the sharp visibility weights of the probes (comparison)
    float giSmooth = 0.0f;   // --gi-smooth r: probe GI read over the surface (radius in spacings, 0 = off; 0.5: +6 ms at 2000 x 1125)
    int giHold = 1;   // --gi-hold 0: the probes go on updating while a brick is carried (comparison)
    int giCarryBrick = -1, giCarryFrom = 0, giCarryTo = 0;   // --gi-carry i f1 f2: brick i carried in the air from frame f1, put down 3.5 cm in front at f2 (GI hold)
    int giEditBrick = -1, giEditOff = 0, giEditOn = 0;   // --gi-edit i f1 f2: brick i removed at frame f1, back at f2 (GI reactivity)  // --soft-gi-probes n (measures: probe budget of the soft GI)
    std::wstring writeHouse;  // --write-house file: builds the GI reference house (light grey bricks) and saves it
    bool giLookdev = false;   // --gi-lookdev: one light grey material, rough, no specular / coat, a light SSS
    float hqAO = -1;          // --hq-ao cm
    int hqRefl = -1;          // --hq-refl rays
    int aa = -1, shadows = -1;   // --aa 0..2 (MSAA 4x / 8x / AAA), --shadows 0..4 (ray traced shadows of the RC mode)        // --bevel-spp N (0 = bevel off)
    bool opaque = false;      // --opaque: benchmark bricks in standard colours only
    int denoise = -1;         // --denoise 0|1
    int ppf = 1;              // --ppf N: path tracing samples per frame
    bool noHdri = false, noGround = false;   // --no-hdri, --no-ground (render cost tests)
    float groundSize = 2000.0f;   // --ground size (cm)
    float ptMoveScale = 0.5f;     // path tracing resolution while the view moves
    bool sss = true;              // --no-sss
    bool demo = false;            // --demo: showcase of a few bricks (beauty captures)
    bool cleanGround = false;     // --clean: floor without the grid lines
    float exposure = 1.3f;        // --exposure
    int tonemapper = 0;           // --tonemap 0 ACES (default, as the web builder), 1 AgX, 2 AgX Punchy, 3 Standard
    float yaw = -1000, pitch = -1000;   // --yaw / --pitch degrees (camera)
    int stride = 0;           // --stride 1|4: path tracing pixels per frame (0 = 4 interactive, 1 for captures)
    float zoom = 1.0f;        // --zoom f: camera distance x f after framing everything
    bool noUi = false;        // --no-ui: viewport and stats only (benchmarks, beauty captures)
    float uiScale = 0.0f;     // --ui-scale f: forced UI scale (1 = 100 %, 1.5 = 150 %), 0 = the monitor's
    std::wstring openPath;    // --open scene.v3d.json
    // scripted UI test (captures): spawn a part in hand at a screen point, select a brick, a library category
    std::string spawnPart;    // --spawn PART
    float spawnX = 0.5f, spawnY = 0.5f;   // --at x y (fractions of the viewport)
    int selectBrick = -1;     // --select N
    int mode = -1;
    std::string infoPart;   // --info <part>: open the part sheet (captures)
    bool pivotEdit = false;
    bool dev = false;
    std::wstring pdfPath;       // --pdf <file>: import a PDF into the manual (captures)
    bool manual = false;        // --manual: show the manual window
    bool floatTray = false, optsRight = false;   // --float-tray x y, --opts-right (captures)
    float floatX = 0, floatY = 0;
    std::string ttBase, ttTop;
    std::string mouseTest;
    std::wstring buildPlan;   // --build-plan model.ldr: the model rebuilt by a simulated user (BrickAutoBuild.cpp)
    std::wstring buildOut;    // --build-out dir: its report, its scene, its captures (default: next to the plan)
    bool buildCheck = false;  // --build-check: the connections of the plan only, no build
    int buildUpTo = 0;        // --build-steps N: stop after step N (0 = all)
    std::string buildPreset;  // --build-preset name: the model saved as a preset at the end (Mes presets)
    std::wstring partsTest;     // --parts-test <file>: every part of the drawer built for real (BrickUiCreme.inl), then quit
    bool mechTests = false;     // --mechtests: the battery of mechanics tests, then quit
    int quality = -1;
    bool settings = false;
    bool cornell = false;       // --cornell
    bool noEnv = false;         // --no-env
    std::wstring perfTrace;     // --perf-trace <file> <frames> [orbit]: the time of each part of each frame, then quits
    int perfFrames = 600, perfOrbit = 0;
    bool editUiTest = false;
    int editUiDemo = 0;          // --edit-ui-demo N: blocks moved / resized / hidden (captures of the UI editor)     // --edit-ui: the UI editor open (captures)
    bool hubTest = false;        // --hub: the hub of the scenes open (captures)
    bool groupBarTest = false;   // --group-bar-test: the bricks of the scene grouped and selected (the box and the bar of the group, captures)
    std::wstring cloudSelfTest;   // --cloud-selftest <file>: a sign-in with a wrong password (the network, the answer of Supabase), then quits
    std::wstring ptTrace;       // --pt-trace <file>      // --settings: the settings panel open (captures)           // --quality 0 | 1      // --mouse-test marquee | gizmo | ring | mech  // --turntable-test <base> <top>: mechanics self-test
    std::string devRoundtrip;
    float bevelUser = -1;       // --bevel-radius r: the bevel radius setting (0..5)
    bool ptDlss = false;        // --pt-dlss: the Ray tracing DLSS mode (with --pt)
    int lcTest = 0;             // --lc-test N: lights and cameras (1 a light selected, 2 a camera selected: its preview, 3 looked through) for captures
    std::string matEdit;        // --mat-edit id,r,g,b,metal,trans,rough: a Material panel edit (captures)
    std::wstring wzxOut;        // --wzx-export <WZX Engine project>: the model as a WZX Engine scene (OBJ + .wzx) then quit
    std::wstring mayaOut;       // --maya <file.zip>: export the scene to Maya then quit (tests)   // --dev-roundtrip <part>: OBJ export / import self-test
    int libCategory = -1;     // --cat N
    bool focusDim = false;    // --focus
    std::wstring savePath;    // --save file: the scene saved at the capture (file format test)
    bool duplicate = false;   // --dup: Ctrl+D on the selection at start
    bool mechDemo = false;    // --mechdemo: Technic gear train
    bool mech = false;        // --mech: start in Mechanical mode
    float motor = 0;          // --motor deg: value of the first command (Mechanical mode test)
};

void parseOptions(const std::vector<std::wstring>& args, Options& opt);   // args[0] = the program

class BrickApp {
public:
#ifdef _WIN32
    // BrickAppWin.cpp: the PC shell (window, DirectX 12, message loop)
    bool init(HINSTANCE inst, const Options& opt);
    int run();
    LRESULT wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
#endif
    // The shared part, the same on every platform: the shell creates the window and the graphics backend, then
    // initCommon loads everything; frame() once per display refresh; shutdownCommon on exit.
    bool initCommon(const Options& opt, std::unique_ptr<GfxRenderer> renderer, std::unique_ptr<GfxGui> gui,
                    const std::wstring& exeDir, float dpi);
    void frame();
    void shutdownCommon();
    bool running() const { return m_running; }
    void saveSession() { if (userSession()) { savePrefs(); autosave(); } }   // iPad: before the app may be ended
    void resize(uint32_t width, uint32_t height);   // the drawable changed size (iPad rotation, split view)
    // Fingers and Apple Pencil (iPad shell; BrickTouch.cpp): raw touches in pixels, queued and read at the next frame.
    // A touch that starts on a panel is the mouse of the PC for the UI; one that starts in the 3D view follows the touch
    // gestures of the web builder (orbit, pinch / pan, press to take a brick, second finger turns it, two-finger tap undo).
    void touchBegan(uint64_t id, float x, float y, bool pen) { m_touchQueue.push_back({0, id, x, y, pen}); }
    void touchMoved(uint64_t id, float x, float y) { m_touchQueue.push_back({1, id, x, y, false}); }
    void touchEnded(uint64_t id, float x, float y, bool cancelled) { m_touchQueue.push_back({cancelled ? 3 : 2, id, x, y, false}); }
    // a scene handed by the system (iPad: a .brick from Fichiers, AirDrop, Mail; PC: the command line)
    bool openSceneFile(const std::wstring& path) { return openScene(path); }

private:
    // BrickApp.cpp
    void showWindow();   // the platform window becomes visible (PC; nothing on the iPad)
    void cameraInput();
    void rebuildScene();      // bricks -> vp3d scene (meshes once per part, one object per brick)
    void syncObjects();       // brick transforms and materials only
    int meshOf(int part);     // scene mesh of a part (uploaded once)
    void buildPartGrid();
    void buildBench(int count);
    void buildDemo();
    int colorIndex(int ldrawId) const;   // palette index of an LDraw colour code
    void setupStage();        // ground, HDRI, materials of the palette
    void buildHouse();        // the GI reference house (--write-house)
    void setLookdev(bool on); // GI look development: every colour the same light grey (live, Réglages › Lumière)
    void openTestHouse();
    int m_veKeysFrame = -100;   // the last frame the Voxel Editor had the keyboard
    void buildExcavatorDemo();   // Scène › Démo : pelleteuse et engrenages
    void buildMechShowcase(float originX);   // the stations of the mechanical demo (BrickMechTests.cpp)     // Dossier › Ouvrir la maison test (docs/brickit/tests/maison_gi.v3d.json)
    // Réglages > Lumière (native addition): environment image, its rotation and intensity, colour of the ground grid;
    // the same scene for every renderer (Rapide, HQ, RC, path tracing), saved in brickit_prefs.json ("light")
    void buildHdriList();     // L"" (procedural sky), assets\hdri\*.hdr | *.exr, then the user's HDRI
    void setHdri(const std::wstring& path);
    float3 hdriSunDir() const;   // the sun follows the HDRI (Wzx 09/11/2026): its brightest spot, turned with the HDRI
    bool m_hdriSun = false;      // the HDRI has a sun (a spot far brighter than the rest)
    float m_hdriSunAz = 0, m_hdriSunEl = 0;   // where, in the image (radians: azimuth of its column, elevation)
    void loadHdriDialog();
    uint32_t gridLineValue() const;
    std::vector<std::wstring> m_hdriPaths, m_hdriCustom;
    std::wstring m_hdriPath = L"*";   // "*": the studio of the web (first start)
    std::map<std::wstring, vp3d::EnvImagePtr> m_hdriCache;
    float m_hdriRotDeg = 0.0f, m_hdriInt = 0.55f, m_hdriLoadMs = 0.0f;
    float3 m_gridRgb{0.6f, 0.64f, 0.72f};
    float m_gridAlpha = 0.0f;   // 0 = the default lines
    int m_setDrag = -1;         // slider of the settings being dragged
    void applyLook();         // real time = the dark stage of the web; path tracing = the bright studio
    void frameAll();
    bool savePng(const std::wstring& path, std::vector<uint8_t> rgba, uint32_t w, uint32_t h);
    void toast(const std::string& text);

    // BrickTouch.cpp: the touch gestures of the web (canvas pointer events), iPad
    enum { TG_NONE, TG_MOUSE, TG_ORBIT, TG_TWO, TG_PRESS, TG_HOLD, TG_GIZMO, TG_MARQUEE, TG_GROUP, TG_AIM, TG_MENU, TG_VENAV };   // TG_VENAV: two fingers turn / zoom the view of the Voxel Editor   // TG_MENU: a long press opened the marking menu (Studio)
    struct TouchEvent { int type; uint64_t id; float x, y; bool pen; };   // type 0 began, 1 moved, 2 ended, 3 cancelled
    static constexpr float kIpadTopStrip = 12;   // iPad: points above the top bar, no touch starts there (the system swipe)
    struct TouchPt { float x, y, sx, sy; double t; bool pen; };
    struct TouchGesture {
        int type = 0;                 // TG_* (BrickTouch.cpp)
        uint64_t pid = 0;             // the finger that leads it
        int f0 = 0;                   // TG_PRESS: the frame of the press (the marking menu waits a few frames too)
        bool hasPid = false;          // a finger leads it
        bool kept = false;            // a brick kept in hand after the Pencil was cancelled: the next touch carries it
        int hit = -1;                 // press: the brick touched
        float3 hitPoint;
        float sx = 0, sy = 0, moved = 0;
        bool tap = false;
        bool penEmpty = false;        // the Pencil on the empty view: held still, it draws the selection rectangle (Wzx 22/11/2026)
        bool paint = false;           // TG_MOUSE in the view: the Pinceau / Pipette (a second finger turns it into the camera)
        bool second = false, rotated = false;   // a second finger while a brick is in hand: swipe turns / tilts, tap turns
        uint64_t secondId = 0;
        float ax = 0, ay = 0;
        float d = 0, mx = 0, my = 0;  // two fingers: last distance and middle
        float ang = 0, twist = 0;     // two fingers: last angle, the turn accumulated (a twist turns the view past 4 degrees)
        bool twisting = false, centred = false;
        double t0 = 0;
        int fingers = 0;              // most fingers down at once (tap of 2 = undo, 3 = redo)
        bool still = true;            // no finger moved since the second came
    };
    std::vector<TouchEvent> m_touchQueue;
    std::map<uint64_t, TouchPt> m_touches;
    TouchGesture m_tg;
    double m_lastTapTime = -10;
    int m_lastTapBrick = -1;
    void touchPump();                 // frame(), before the UI: the queued touches
    void touchDown(const TouchEvent& e);
    void touchMove(const TouchEvent& e);
    void touchUp(const TouchEvent& e);
    bool touchOverUi(float x, float y) const;
    void touchCamera();               // after a camera change by the fingers
    void touchTestFrame();            // --touch-test
    void finishMarquee(bool add);     // the selection rectangle released (mouse and finger)
    ImVec2 m_holdPos{0, 0};           // where the brick in hand was last aimed (screen pixels)
    bool m_ipad = false;              // Options::ipad

    // BrickEdit.cpp
    View view() const;
    void editInput();                       // viewport mouse and keys
    int pickBrick(float sx, float sy, float3* point = nullptr, int exclude = -1);
    void spawn(int part, float sx, float sy);
    void beginMove(int brick, float sx, float sy);
    void updateHeld(float sx, float sy);
    void shiftHeldGrab(int ax, int az);   // the arrows on the part in hand: a stud along the view
    void dropHeld(bool keepCopy = false);
    void cancelHeld();
    void select(int brick, bool add = false);
    // groups (BrickGroups.cpp)
    std::vector<int> m_groupCtx;   // the group entered by a double click (and its parents), outermost first
    int m_isolateGroup = -1;       // outliner: only this group shown (-1 = all)
    int unitGroup(int brick) const;              // the group selected with the brick at the level entered, -1 = alone
    std::vector<int> unitOf(int brick) const;    // the bricks selected with it
    std::vector<int> groupMembers(int group) const;
    bool brickHidden(int i) const;
    void fitGroupContext(int brick);
    void enterGroup(int brick);
    bool leaveGroup();
    void groupSelected();
    void ungroupSelected();
    void rotateGroup(const std::vector<int>& s, int dir);
    bool duplicateGroup(const std::vector<int>& s);
    bool m_groupDrag = false;
    std::vector<int> m_groupDragBricks;
    std::vector<float3> m_groupDragPos;
    float3 m_groupDragStart;
    float m_groupDragY = 0;
    int m_groupLead = -1;                // the member grabbed: the group snaps through its connectors (its own Held)
    Held m_groupHeld;
    void beginGroupDrag(const std::vector<int>& s, float sx, float sy);
    void updateGroupDrag(float sx, float sy);
    void endGroupDrag();
    void uiGroups();   // the outliner of the groups (BrickUi.cpp)
    void groupTest();  // --group-test file
    void groupSnapTest();   // --group-snap-test file: a group dragged onto studs / into Technic holes
    std::string prefsJson();
    void applyPrefs(const std::string& text);
    bool readDefaultPrefs(std::string& text);
    void saveDefaultPrefs();     // Réglages › Enregistrer comme réglages par défaut
    void resetToDefaultPrefs();  // Réglages › Rétablir
    void openOfficialHouse();
    // LDraw models and the reading of their instructions (BrickLDraw.cpp, BrickRead.cpp)
    bool importLDraw(const std::wstring& path);
    bool parseLDraw(const std::wstring& path, LDrawModel& M);
    void standOnFloor(std::vector<Brick>& bricks) const;
    bool hasSteps() const;
    void startReading(int step);
    void stopReading();
    void readStepTo(int step);
    void frameReadStep();
    bool readHidden(int i) const;
    std::vector<int> readStepBricks() const;
    void readInput();
    void uiReader();
    bool m_reading = false;
    int m_readStep = 1, m_readSteps = 0;
    std::vector<std::string> m_readTitles;   // per step: the submodel built ("" = the model)
    std::string m_modelName, m_importReport;
    std::vector<int> m_groupsOpen;   // outliner: the groups unfolded
    int m_renameGroup = -1;
    char m_renameBuf[64] = {};
    std::vector<int> selection() const;
    void deleteSelected();
    void duplicateSelected();
    void rotateSelected(int dir);
    void applyColor(int color);
    void pushUndo();
    void undo();
    void redo();
    void restore(const std::vector<Brick>& snap);
    bool saveScene(const std::wstring& path);
    bool openScene(const std::wstring& path);
    void shareScene();               // iPad: Partager (the .brick to another app)
    void sendReport();               // iPad: Envoyer un rapport (state + journal + last crash, share sheet)
    void saveDialog();
    void openDialog();
    void noteRecent(int part);

    // BrickUi.cpp: the interface of the web builder v26, element by element (CSS colours, sizes, icons, texts)
    void drawUi();
    void uiHeader();
    void uiRadial();
    void uiColors();
    void uiColorsTouch();                   // iPad: a column of round swatches, the whole palette beside it on a tap
    void uiToolDock();                      // iPad: the tools of the selection, big labelled buttons on the left
    std::vector<int> m_recentColors;        // the last colours applied, most recent first
    bool m_paletteOpen = false;
    // iPad interface v5 (BrickUiIpad.inl)
    void drawUiIpad();
    void ipadPucks();
    void ipadDrawer();                      // the library drawer (m_uiRects[1])
    void ipadBubbles();
    void ipadColorArc();
    void ipadNuancier();
    void ipadHomeMenu();
    void ipadNewScene();
    void newScene(int kind);                // 0 green baseplate, 1 free floor
    bool selectionRect(ImVec2& a, ImVec2& b) const;   // the screen rectangle of the selection
    bool m_libOpen = false, m_homeOpen = false, m_newSceneOpen = false;
    int m_dockPress = -1;                   // the dock button pressed (drag up = take the part)
    ImVec2 m_dockPressPos{0, 0};
    int m_paletteFilter = 0;                // 0 all, 1 in the scene, 2 for this part
    int m_lightPreset = 0;                  // 0 morning, 1 noon, 2 evening
    bool m_pencilOnly = false;              // fingers never build (camera only)
    int m_ipadUiWas = -1;                   // (the interface of the last frame: the stage follows a change)
    bool m_stMenuWait = false;   // touch: the marking menu waits until ImGui has seen the finger down (the event lands a frame later)
    bool m_ipadCreme = false;               // this frame: the touch kit 2.0 drawn (m_ux 2) instead of the Studio interface
    // Wzx 22/11/2026: the Interface (the layout and the way of working: « Grey, Black (les 2 actuelles) et ajoute crème »)
    // apart from the Thème (Classique, Brique, Crème: the colours), each theme on each interface. Réglages › Interface,
    // the hub of the kit. 0 Grey (the layout of Brique), 1 Black (the layout of Classique), 2 Crème (the touch kit)
    int m_ux = 0;
    bool m_clsBarDrag = false, m_cardsBarDrag = false;   // the scroll bars of the library taken
    double m_perfInput = 0, m_perfAnim = 0;   // --perf-trace: ms of the input (camera, edit) and of the animations
    float m_kitLibFrac = 0.36f;   // the height of the drawer of the kit (its grip), part of the screen
    // UI kit 2.0 (docs/brickit/ui_kit/KIT.md): the kit's images, colours and drawing components
    struct KitColor { int ldraw = 0; std::string nom, famille; int index = -1; };
    std::map<std::string, ImTextureID> m_kitTex;
    std::vector<KitColor> m_kitColorList;
    bool m_kitColorsLoaded = false;
    std::vector<int> m_drawerParts;         // the parts of the drawer's tab (cached)
    std::string m_drawerKey;
    int m_libSel = -1;                      // the part last taken from the drawer / the dock
    int m_selKey = -1;                      // the selection the bubbles appeared for
    double m_selT0 = 0;
    ImTextureID kitTex(const std::string& name);
    void kitColors();
    std::string colorNameFr(int index);
    void kitIcon(ImDrawList* dl, const char* name, ImVec2 c, float size, ImU32 tint, bool shadow = false);
    void kitShadowCircle(ImDrawList* dl, ImVec2 c, float diam, ImU32 tint, float dy);
    void kitShadowRect(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 tint, float dy, float blur);
    void kitStud(ImDrawList* dl, ImVec2 c, float size, int color, int where, bool current);   // where: 0 scene, 1 sheet
    bool kitGalet(Ui& u, ImVec2 c, float diam, const char* icon, int state);                  // 0 normal 1 active 2 inactive 3 white
    bool kitBubble(Ui& u, ImVec2 c, float diam, const char* icon, float scale, bool red = false);
    void kitSheet(ImDrawList* dl, ImVec2 a, ImVec2 b, ImDrawFlags flags = 0);
    int kitSegmented(Ui& u, ImVec2 a, float h, const std::vector<const char*>& opts, int cur, bool alignRight);
    bool kitRow(Ui& u, ImVec2 a, float w, const char* icon, const char* label, const char* note, bool red = false);
    void kitLabel(ImDrawList* dl, ImVec2 centre, const std::string& t);
    void ipadTopBar();
    void ipadCorners();
    void ipadDock();
    void ipadMoreMenu(ImVec2 bubble);
    void ipadMessage();
    void shareImage();
    void uiTray();
    void uiMechPanel();
    void uiHud();
    void uiInfoSheet();
    void uiPopups();
    void drawToast();
    void exportLdrDialog();                 // the scene as an LDraw model (.ldr)
    void buildNav();                        // library families / categories counts
    std::vector<int> visibleParts() const;  // parts of the current family / category / search
    const std::string& partCat(int part) const;    // LDraw category of a part
    void tiltSelected(int dir);             // radial: tilt towards the viewer (up / down)
    void turnSelectedFree(int dir);         // touch HUD: 15 degrees about the vertical axis through the centre
    void uiSelHud();                        // touch HUD around the selection: turn 15 degrees, duplicate, colour arc
    void drawVoxels();                      // voxel display (studs yellow, pins cyan, axles magenta)

    // Mechanical mode (BrickMech.cpp)
    void mechEnter();
    void mechExit();
    void mechUpdate(float dt);
    void mechApplyPose();     // bricks drawn at the pose of their body
    void drawMechOverlay();
    void buildMechDemo();

    // BrickPrefs.cpp: what the web keeps in localStorage, in files next to the exe; scene of the first launch; .ldr
    void loadPrefs();
    void savePrefs();
    void autosave();                 // vp3d-builder-scene: the scene after every change
    bool restoreAutosave();
    static std::wstring versionString();   // « BrickIt - 0.02 - main - PC Win Local - <commit> » (build.bat: VERSION + git)
    bool m_autosaveGuard = false;          // the scene restored had parts not found: the autosave file is not overwritten
    void writeStartLog();                  // brickit_start.log next to the exe: where the libraries were found
    void sampleScene();
    std::string sceneLdr() const;
    void uiSceneSheet();
    void pickUpSelected();           // Space: the selected brick comes into the hand
    void cycleGrab();                // C: next pivot voxel of the selection / brick in hand

    // BrickAnim.cpp: animations of the web (brick in hand, drop, settle), placement preview (ghost, visor, drop
    // line, ring, glow of the aimed voxel), selection rectangle
    void updateAnim(float dt);
    void updateFocus(float dt);             // focus distance of the depth of field (Réglages › Mise au point)
    void updateGridFade();                  // radial fade of the ground grid around the model
    void finishDrop();
    void drawHoldOverlay();
    void placeAnimated(int brick, const float3& pos, const float4& rot, float squash, float tiltX, float tiltZ);
    int m_idleBrick = -1;             // « hey, j'attends » (Wzx 15/11/2026): a selected brick not moved for 5 s hops
    float m_idleT = 0;
    bool m_idleAnim = false;
    float3 m_idlePos{0, 0, 0};
    float4 m_idleRot{0, 0, 0, 1};
    struct Settle { int brick; float s, v, t; };
    std::vector<Settle> m_settles;
    int m_ghostObject = -1;            // translucent copy of the brick in hand at its landing spot
    bool m_marquee = false;
    ImVec2 m_marquee0, m_marquee1;

    // BrickGizmo.cpp: move / rotate manipulators of the web (arrows by studs / plates, rings by 90 degrees, centre
    // sphere = free move in hand)
    struct GizmoHandle { int kind = -1; int axis = 0; };   // kind 0 move along an axis, 1 rotate, 3 move in the plane normal to axis (the « équerres »)
    struct GizmoDrag {
        GizmoHandle h;
        int brick = -1, steps = 0;
        float3 startPos, pivot, v0;
        float4 startRot{0, 0, 0, 1};
        float t0 = 0, angle = 0;
        bool hasV0 = false;
        std::vector<int> others;
        std::vector<Brick> othersStart;
    };
    bool gizmoVisible() const;
    float3 gizmoPivot(int b) const;
    float gizmoScale(const float3& piv) const;
    GizmoHandle pickGizmo(float sx, float sy) const;
    void gizmoStart(const GizmoHandle& h, float sx, float sy);
    void gizmoDragTo(float sx, float sy);
    void drawGizmo();
    // pivot edit (P): the voxels of the focus brick as markers, the cursor aims the nearest one
    int focusBrick() const { return m_holding ? m_held.brick : m_selected; }
    void aimPivot(float sx, float sy);
    void drawPivots();
    GizmoHandle m_gizmoHover;
    bool m_navClassic = false;        // Réglages (iPad): the classic navigation, no turn of two fingers (Wzx 15/11/2026)
    bool m_permRotate = true;         // Réglages: the rotate gizmo shown, light, on any selected brick (Wzx 15/11/2026)
    void resetRotation();
    void stToolOptions(Ui& u, ImVec2 at, bool row, float colW);
    int m_rotStep = 15;               // Tourner: the step of the rings in degrees (15, 45, 90; 0 = free), Wzx 14/11/2026
    bool m_gizmoDragging = false, m_leftOrbit = false;
    GizmoDrag m_gz;

    // BrickDev.cpp / BrickUi.cpp: DEV mode of the web (connectors by type on every brick, LDraw outline over a
    // replacement, export for Maya, re-import with review, replacements kept in dev_overrides next to the exe)
    struct DevOverride { std::string id, label, baseRelease, importedAt, fileName; int triangles = 0, ldrawTriangles = 0; MeshData geometry; };
    struct DevReview {
        bool open = false, swapped = false, wasUse = true;
        int part = -1;
        MeshData g, prev;
        std::string fileName, note;
        float scale = 1;
        float3 offset, size, ref;
    };
    std::map<std::string, DevOverride> m_devOverrides;
    bool m_devShowVox = true, m_devShowEdges = true, m_devUseOverrides = true;
    DevReview m_devReview;
    std::map<int, std::vector<std::pair<float3, float3>>> m_devEdgeCache;
    std::string devId(int part) const;
    int devPartById(const std::string& id) const;
    std::wstring devDir() const;
    std::string devObjText(int part, const MeshData& g, const float3& origin, bool markers) const;
    std::string devReadme(int part) const;
    void devExport(int part);
    bool devParseObj(const std::string& text, MeshData& g, std::map<std::string, std::string>& header) const;
    void devFit(int part, MeshData& g, DevReview& r);
    void devSetGeometry(int part, const MeshData& g);
    void devApplyAll();
    void devLoadAll();
    bool devSave(const DevOverride& o, const std::string& obj);
    void devDelete(const std::string& id);
    void devImport(int forcedPart);
    void devImportFile(const std::wstring& path, int forcedPart);   // (after the file dialog)
    void devReviewCancel();
    void devReviewRecenter();
    void devReviewKeep();
    void devRevert(int part);
    void devSetOn(bool on);
    const std::vector<std::pair<float3, float3>>& devEdges(int part);
    void drawDevOverlay();
    void uiDevPanel();
    void uiDevSheet();
    void uiDevReview();

    // BrickMaya.cpp: scene export to Maya (web: maya_export.js + maya_template.py)
    struct MayaStats { int bricks = 0, parts = 0, bodies = 0, joints = 0, cmds = 0; std::vector<std::string> fails; double coupling = 0; };
    bool mayaExportScript(std::string& py, MayaStats& st, std::string& err);
    void mayaExportScene(const std::wstring& forcedPath = std::wstring());
    bool wzxExport(const std::wstring& projectDir, const std::string& name, std::string& report);   // BrickWzxExport.cpp
    void mayaWriteZip(const std::wstring& path, const std::wstring& forcedPath, const std::string& zip, const std::string& py,
                      const std::string& nm, const MayaStats& st);   // (after the file dialog)

    // BrickManual.cpp / BrickUi.cpp: instruction manual of the web (steps of the scene read vertically, large book,
    // imported PDF read vertically, resizable window)
    void manualDirty();
    void renderSteps();
    ImTextureID stepImage(int n);
    float manualPage(Ui& u, ImVec2 a, float w, int n, int corner, bool big, bool draw);
    void pdfView(Ui& u, ImVec2 a, ImVec2 b, float& scroll, bool main);
    // iPad: a finger or the Pencil dragged on a page scrolls it, as in any iPad app, with a little inertia (Wzx 10/11/2026)
    void dragScroll(Ui& u, ImVec2 a, ImVec2 b, float& scroll, int id);
    int m_dsId = -1, m_dsFling = -1;
    float m_dsVel = 0;
    void uiManual();
    void uiManualBig();
    void pdfOpen(const std::wstring& path, const std::string& name, bool save);
    void pdfPump();
    void pdfDialog();
    std::map<int, ImTextureID> m_stepTex;
    std::vector<int> m_stepWanted;
    std::map<int, int> m_hiMaterial;     // material -> its copy highlighted (current step)
    int m_manRight = 2;
    float m_manW = 0, m_manH = 0, m_manScroll = 0, m_bigScroll = 0;
    int m_manDock = 0;                // Notice docked (Wzx 11/11/2026): 0 no, 1 in the dock space on the left, 2 on the right
    float m_manDockX = 0;             // its x this frame (after the library docked on that side)
    float manualWidth() const;
    void manualReserveDock();         // drawUiStudio, after the library: the docked Notice takes its band (m_dockL / m_dockR)
    bool m_manBig = false, m_pdfBig = false, m_manResizing = false;
    ImVec2 m_manResize0;
    float m_manW0 = 0, m_manH0 = 0, m_manX0 = 0;
    int m_manResizeSide = 1;          // (the corner held: 0 bottom left, 1 bottom right)
    bool m_manPageDrag = false;
    float m_manPageScale = 1.0f;      // the size of the pages in the Notice (its slider, 0.5 to 1)
    std::unique_ptr<PdfReader> m_pdf;
    float m_pdfWheel = 0;   // (the wheel over the page: a page per notch)
    bool m_pdfOn = false, m_pdfOpening = false, m_pdfScrollSmooth = false, m_prefsDirty = false;
    std::string m_pdfName, m_pdfMsg;
    int m_pdfPage = 1, m_pdfScrollTo = 0, m_bigScrollTo = 0;
    float m_pdfScroll = 0, m_pdfScrollGoal = -1;
    double m_pdfLock = 0;
    std::vector<std::pair<float, float>> m_pdfSizes;
    struct PdfTex { ImTextureID tex = 0; int w = 0, h = 0; bool asked = false; };
    std::vector<PdfTex> m_pdfTex;

    // BrickMouseTest.cpp: scripted mouse tests
public:
    struct MouseStep { int frame; float x, y; int btn; };   // btn -1 move, 0 press, 1 release
private:
    void mouseTestInput();
    void mouseTestFrame();
    // BrickAutoBuild.cpp: --build-plan, the model rebuilt by a simulated user (keys and mouse injected, the snap places)
    struct AbEvent { int frame; int kind; float x, y; int key; bool down; };   // kind 0 mouse move, 1 button, 2 key
    struct AbConn { int k; float3 s; uint8_t type; };   // a voxel k of the part in its planned pose on a free voxel s
    struct AutoBuild {
        LDrawModel plan;
        std::vector<int> todo;        // plan indices not placed yet, in the order of the steps
        std::vector<int> deferred;    // (placed later: nothing to hold them yet)
        int cur = -1;                 // plan index in hand
        int phase = 0, wait = 0, tries = 0, keysSent = 0, cPresses = 0, arrows = 0, views = 0;
        float3 T;                     // plan -> scene (set by the first part, placed on the floor)
        bool haveT = false;
        float3 tpos;                  // the pose it must end in (scene)
        float4 trot{0, 0, 0, 1};
        std::vector<AbConn> conns;
        size_t ci = 0;
        int vi = 0;
        bool cDone = false;
        std::vector<AbEvent> ev;
        int ok = 0, okRetry = 0, failed = 0, mismatched = 0, skipped = 0, placedStep = 0;
        std::string log;              // build_report.txt
        std::string trace;            // the attempts of the part in hand (into the log if it fails)
        std::map<std::string, int> issues;
        double t0 = 0;
        int lastStep = -1;
        std::vector<int> scenes;      // scene brick of each plan brick (-1: not placed)
        int ref = -1;                 // a placed brick watched: the model lifted by the app moves it
        float3 refPos;
    };
    AutoBuild m_ab;
    bool m_abOn = false;
    void autoBuildInput();
    void autoBuildFrame();
    void abNext();
    void abKey(int frame, int key, bool shift = false);
    void abMouse(int frame, float x, float y);
    void abClick(int frame);
    bool abConnections(const Brick& planned, std::vector<AbConn>& out, int ignoreBrick);
    bool abAim();
    void abFinish();
    void abIssue(const std::string& kind, const std::string& text);
    void runMechTests();   // BrickMechTests.cpp (--mechtests)
    std::vector<MouseStep> m_mouseScript;
    int m_mtGrab0 = -1, m_mtGrabWant = -1;   // (--mouse-test pivot)
    Brick m_mtBefore;
    std::vector<double> m_mtQ;
    int m_mtBrick = -1;
    std::string m_mtDiag;
    float m_mtScroll0 = 0, m_mtScrollRel = 0;

    // Thumbs.cpp
    void buildThumbs();
    int buildHqThumbs();         // --build-hq-thumbs pack: the HD thumbnails of one LDraw category
    int m_hqSpp = 0;             // (while it runs: the samples of the path tracing, the denoiser light)
    std::vector<uint8_t> m_hqThumbData;   // full\thumbs_hq.pack ("BTF1"): the HD thumbnails, preferred over the others
    std::vector<std::pair<uint32_t, uint32_t>> m_hqThumbAt;
    int buildFullThumbs();       // --build-full-thumbs pack: the thumbnails of the full library
    void loadFullThumbIndex();
    bool lazyThumb(int part, ImTextureID& tex);
    bool thumbRgba(int part, std::vector<uint8_t>& rgba, int& w, int& h);   // the image of a part from the packs (HD first)
    ImTextureID sheetTexture(int part, int px);   // the image of the sheet of a card, at the size it is drawn
    ImTextureID m_sheetTex = 0;
    int m_sheetTexPart = -1, m_sheetTexPx = 0;
    std::vector<uint8_t> m_fullThumbData;
    std::vector<std::pair<uint32_t, uint32_t>> m_fullThumbAt;   // per part: offset, size in m_fullThumbData
    std::unordered_map<int, std::pair<ImTextureID, int>> m_lazyThumbs;   // part -> texture, frame last used
    int m_lazyThumbBudget = 0;
    static bool decodeImage(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& w, int& h);
    int setupStudio(Scene& ts);
    int setupStudio2(Scene& ts, int& glassMat);   // thumbnails v2: + a soft fill light, a glass material
    bool renderThumb2(Scene& ts, int obj, const Part& p, const ThumbView& v, int px, std::vector<uint8_t>& rgba);
    static ThumbView defaultThumbView();
    static RenderSettings thumbSettings();
    static ThumbLook thumbLook();
    static void placeThumbLights(Scene& ts, const Part& p, float lightDeg = 0.0f);
    static void fitThumbCamera(Camera& c, const Part& p, const ThumbView& v);
    // Edit thumbnail (DEV, BrickThumbEdit.cpp): right click menu, viewer, overrides in %LOCALAPPDATA%\\BrickIt\\thumb_overrides
    std::wstring thumbOverrideDir() const;
    ImTextureID overrideTexture(const std::vector<uint8_t>& rgba, int w, int h);
    void loadThumbOverrides();
    bool readThumbView(int part, ThumbView& v);
    void openThumbEditor(int part);
    void renderThumbEditor();
    void saveThumbOverride();
    void uiCtxMenu();
    void frameSelection();   // F: the view on the selection (a glide)
    void frameAnimate();
    void orbitOnSelection();
    // the HUD of the navigation and the brick of the views (BrickUiStudio.inl, Wzx 14/11/2026)
    void stNavHud();
    void viewTurnTo(const float3& n);
    bool m_orbitAuto = true;          // the view centres on the selection when it turns (touch, the Tourner button, Alt + drag)
    bool m_orbitCentred = false;     // (an Alt + drag that turns: centred once per drag)
    int m_navDrag = -1;               // the gesture button held: 0 turn, 1 move, 2 zoom
    float m_colPanelX = 0;            // the left of the colours panel (the HUD of the navigation goes left of it)
    bool m_viewAnim = false, m_cubeDrag = false, m_cubeMoved = false;   // (the brick of the views: pressed, dragged)
    int m_cubeFace = -1;
    ImVec2 m_cubeP0;
    double m_viewT0 = 0;
    float m_viewFromYaw = 0, m_viewFromPitch = 0, m_viewToYaw = 0, m_viewToPitch = 0;   // touch: the view glides to turn around the selection (Wzx 14/11/2026)
    bool m_frameAnim = false;
    double m_frameT0 = 0;
    float3 m_frameFromT, m_frameToT;
    float m_frameFromD = 0, m_frameToD = 0;
    void setHighPoly(bool on);   // HD: the parts with their HD mesh (48-segment primitives, bevelled studs)
    bool m_highPoly = false;
    // Voxel Editor (mode DEV, BrickVoxelEditor.inl): the connectors of a part placed by hand, assisted
    struct VeSug { std::string label, detail; std::vector<float3> v; std::vector<uint8_t> t; };
    int m_vePart = -1, m_veMat = -1, m_veGlass = -1, m_veObj = -1, m_veSel = -1, m_veTool = 1, m_veType = 0, m_veMirror = 0, m_veSugHot = -1, m_veCtx = -1;
    bool m_veBuilt = false, m_veDirty = false, m_veLineA = false, m_veAutoType = true, m_veXray = true, m_veXrayShown = true, m_veNav = false;
    Scene m_veScene;
    ThumbView m_veView;
    ImVec4 m_veRect{0, 0, 0, 0};
    float3 m_veLineP;
    std::vector<float3> m_veVox;
    std::vector<uint8_t> m_veConn;
    std::vector<std::pair<std::vector<float3>, std::vector<uint8_t>>> m_veUndo;
    std::vector<VeSug> m_veSugs;
    std::vector<int> m_veSimilar;
    struct VeCyl { int axis; float u, v, r; bool outward; float lo, hi; };   // the cylinders found (the smart snap: their axis)
    std::vector<VeCyl> m_veCyl;
    void openVoxelEditor(int part);
    void renderVoxelEditor();
    void uiVoxelEditor();
    void veAnalyze();
    void vePush();
    void veAdd(const float3& q, uint8_t t);
    void veSave(bool validate);
    int veNextPart() const;
    void loadVoxEdits();
    void saveVoxEdits();
    void loadConnLabels();   // mode DEV: the source of the connectors of the parts, the labels set by hand
    void saveConnLabels();
    void stConnLegend();     // mode DEV: the legend of the colours of the cards (and their counts)
    bool m_connCountsDirty = true;
    int m_connCounts[6] = {0, 0, 0, 0, 0, 0};
    // temporary brick tray (BrickBac.cpp): thumbnails in their colour, placed freely, kept in bac.json
    struct BacItem { int part = -1, color = 0; float x = 0, y = 0; ImTextureID tex = 0; };
    std::vector<BacItem> m_bac;
    bool m_bacOpen = false, m_bacDirty = false, m_bacBuilt = false, m_bacDragMoved = false, m_bacPanning = false, m_bacPanned = false;
    ImVec4 m_bacRect{0, 0, 0, 0};                // x, y, w, h
    float m_bacZoom = 1.0f;
    ImVec2 m_bacPan{0, 0}, m_bacGrab, m_bacPress;
    int m_bacMove = 0, m_bacDrag = -1, m_bacMat = -1, m_bacGlass = -1;
    Scene m_bacScene;
    std::wstring bacFile() const;
    void bacAdd(int part, int color, float x, float y);
    void bacAddSelection();
    void bacRenderPending();
    void loadBac();
    void saveBac();
    void uiBac();
    void uiThumbEditor();
    std::map<int, ImTextureID> m_thumbOverride;   // part -> its saved thumbnail
    int m_ctxPart = -1;                          // right click menu (DEV) on this part
    ImVec2 m_ctxPos;
    int m_teditPart = -1, m_teMat = -1, m_teGlass = -1, m_teObj = -1;   // thumbnail editor
    ThumbView m_teView;
    bool m_teSave = false, m_teBuilt = false, m_teDrag = false;
    Scene m_te;
    ImVec4 m_teRect{0, 0, 0, 0};
    int thumbSample();           // --thumb-sample dir parts
    // 3D viewer of the part sheet (web: partViewer): the part alone in the thumbnail studio, turned by dragging. While the
    // sheet is open the main view is frozen (its last image) and the renderer draws the viewer instead.
    void renderPreview();
    Scene m_pv;
    bool m_pvBuilt = false;
    int m_pvObj = -1, m_pvPart = -1, m_pvMat = -1;
    float m_pvYaw = 0, m_pvPitch = 0;
    bool m_pvDrag = false;
    ImVec4 m_pvRect{0, 0, 0, 0};
    ImTextureID m_frozenTex = 0;
    bool m_teLightDrag = false;     // Modifier la miniature: the slider of the lights held
    bool thumbUv(int part, ImTextureID& tex, ImVec2& uv0, ImVec2& uv1);

#ifdef _WIN32
    HWND m_hwnd = nullptr;
    bool m_offscreen = false;   // captures and tests: the window off the desktop, not activated
#endif
    Options m_opt;
    std::wstring m_exeDir;
    float m_dpi = 1.0f;
    bool m_running = true, m_minimized = false;
    std::unique_ptr<GfxRenderer> m_renderer;   // DirectX 12 (PC) or Lit (iPad), see Gfx.h
    std::unique_ptr<GfxGui> m_gui;
    RenderSettings m_rs;
    Scene m_scene;
    Library m_lib;
    Builder m_build{m_lib};
    std::vector<Brick>& m_bricks = m_build.bricks;
    std::vector<int> m_partMesh;       // part -> scene mesh (-1 = not uploaded)
    std::vector<int> m_colorMaterial;  // palette index -> scene material
    std::vector<int> m_dimMaterial;    // palette index -> same material at 50 % (focus mode)
    std::vector<int> m_rubberMaterial, m_rubberDim;   // palette index -> the rubber of the tyres (and its 50 % copy)
    std::vector<Material> m_rubberOrig, m_rubberFactory;   // (factory: as Stage.cpp makes them, the Reset of the Material panel)
    std::vector<int8_t> m_partRubber;  // part -> 1 rubber, 0 not, -1 not known yet
    std::vector<int> m_tintMaterial;   // Mechanical mode: one material per body (Couleurs par corps)
    int m_blockedMaterial = -1;        // brick in hand that cannot be dropped (red ghost)
    int m_ghostMaterial = -1, m_ghostBlockedMaterial = -1;
    int m_rimLight = -1;
    // ---- Lighting and Camera panels (Wzx 24/11/2026, BrickLights.cpp): area lights and cameras of the user, a list each,
    // their settings, handles in the view (move, rotate; W / H of a light), a camera looked through or shown in a preview
    struct UserLight {
        std::string name = "Area light";
        float3 pos{0, 30, 0};
        float4 rot{0, 0, 0, 1};         // its frame without target: x the width edge, y the height edge, z where it shines
        float w = 12, h = 12;           // cm
        float3 color{1, 1, 1};          // sRGB
        float intensity = 25;           // radiance
        bool visible = true;
        bool targetOn = false;
        float3 target{0, 0, 0};
        float3 dir() const;
        float3 upv() const;
    };
    struct UserCam {
        std::string name = "Camera";
        Camera cam;          // its pose and lens (orbit form: target, yaw, pitch, distance, fovY)
        bool locked = false; // looked through: the view does not move
        bool targetOn = false;   // aimed at a point (cam.target), kept when the camera moves
    };
    std::vector<UserLight> m_lights;
    std::vector<UserCam> m_cams;
    int m_firstUserLight = 0;     // m_scene.lights: the stage's first, then the user's
    int m_selLight = -1, m_selCam = -1;   // the one picked in the panels or the view (one at a time)
    bool m_lightPanel = false, m_camPanel = false;
    int m_inCam = -1;             // the view looks through this camera
    Camera m_perspSave;           // the perspective view, back when the camera is left
    struct ObjDrag { int kind = -1, axis = 0; float3 p0, q0, axv, hit0; float4 rot0{0, 0, 0, 1}; float yaw0 = 0, pitch0 = 0, w0 = 0, h0 = 0; ImVec2 m0, c0; };
    ObjDrag m_od, m_odHover;
    bool m_odDragging = false;
    int m_lcRename = -1, m_lcRenameKind = 0;   // the row renamed (kind 0 light, 1 camera)
    int m_lcMenu = -1, m_lcMenuKind = 0;       // right click on a row: Rename, Delete
    ImVec2 m_lcMenuAt;
    ImTextureID m_pipTex = 0;
    double m_pipT = 0;
    std::string m_pipKey;
    int m_lcDrag = -1;            // slider of the panels being dragged
    // Render Settings (Wzx 24/11/2026): a floating panel with every setting of the render and the lighting
    bool m_renderPanel = false, m_rsMove = false;
    ImVec2 m_rsPos{-1, -1}, m_rsGrab;   // its right edge from the right of the window and its top, interface units (x < 0: its default place)
    float m_rsScroll = 0, m_rsH = 0;
    unsigned m_rsFold = 1u << 6;       // its folded sections (bit = section; Radiance Cascades folded at first)
    int m_rsDrag = -1;
    // the studio stage and the look a scene keeps (BrickStudio.cpp)
    bool m_wideGamut = false;   // the scene rendered in ACEScg primaries (Render Settings › Image; RenderSettings::wideGamut)
    float3 gamut(const float3& linSrgb) const;   // a colour of the scene: as it is, or in ACEScg when m_wideGamut
    bool m_studio = false, m_studioShader = false;   // the cyclo stage; the studio plastic (fingerprints, no varnish)
    bool m_sceneLook = false;                         // the open scene came with a lookdev block (its lights, cameras, materials)
    int m_cycloObj = -1, m_fpTex = -1;
    bool m_fpLoaded = false;
    vp3d::Texture m_fpImage;
    float3 m_studioCyclo{0, 0, 0};
    float m_studioCycloK = 1.0f;
    float m_studioFloorY = -1e30f;                    // (> -1e20: the scene says where its cyclo is, m_studioCyclo)
    struct EnvKeep { std::wstring hdri; float rot = 0, intensity = 0.55f; int tonemapper = 0, engine = 1; } m_keep;
    bool m_envKept = false;                           // the environment of the user kept aside while a studio scene is open
    std::string m_pendingLook;                        // the scene text whose lookdev block is applied once the stage is up
    std::wstring studioFile(const wchar_t* name) const;
    void ensureStudioTex();
    void setStudio(bool on);
    float studioScale(float3* centre) const;
    void studioRig(const float3& c, float k);
    bool m_studioAuto = false;   // the softboxes came with the stage switch (they go with it)
    void studioLook();
    bool hasSceneLook() const;
    std::string sceneLookJson() const;
    std::string sceneJson() const;
    void applySceneLook(const std::string& text);
    void studioBrickScene();
    void addLight();
    void addCamera();
    void deleteLight(int i);
    void deleteCamera(int i);
    void duplicateLightOrCamera();   // Ctrl+D on a selected light / camera: a copy, a little aside, selected
    void syncLights();            // m_lights into m_scene.lights (and the renderers)
    void enterCamera(int i);
    void exitCamera();
    void frameCamera(int i);
    bool camLocked() const { return m_inCam >= 0 && m_inCam < (int)m_cams.size() && m_cams[m_inCam].locked; }
    void camFollowView();         // looked through and free: the camera follows the view
    float3 lcPivot(int kind, int i) const;
    void lcAxes(int kind, int i, float3& o, float3 ax[3]) const;   // the local frame of a light (U, V, its normal) or a camera (right, up, forward)
    ObjDrag pickObj(float sx, float sy) const;   // a handle of the selected light / camera, or the icon of one (kind 9)
    bool objInput(ImVec2 mp);     // the view's clicks on lights, cameras and their handles; true when it took the mouse
    void drawObjOverlay();
    void pipRender();             // the preview of the selected camera (offscreen, a few times a second)
    void stLightPanel();
    void stCamPanel();
    void stRenderPanel();   // the floating Render Settings panel (BrickUiRender.inl)
    void stLcButtons(Ui& u, ImVec2 a, float bw, float s);
    bool m_startMaximized = false;
    bool m_cornell = false;
    int m_adaptiveSpp = 1;             // path tracing samples per frame (adaptive, see frame)            // --cornell: the WZX Engine Cornell box instead of bricks
    // native settings (gear button): UI scale over the screen scale, ambient occlusion of the HQ mode, automatic save
    float m_uiScaleUser = 1.0f;
    bool m_ssaoOn = true, m_autosaveOn = true;
    void uiSettings();
    // drag scrolling of the library rows (cards, families, categories): direction of the first pixels, inertia
    struct Swipe { int id = -1; ImVec2 start, last; int dir = 0; double t = 0; };
    Swipe m_swipe;
    ImVec2 m_mtCard{0, 0};             // mouse tests: the centre of a card of the library
    int m_swipeDragged = -1;           // row whose drag just ended (its release is not a click)
    float m_cardsVel = 0, m_famVel = 0, m_catVel = 0;
    // vertical: the library docked on a side (Wzx 10/11/2026): an up / down drag scrolls, a sideways drag takes the part
    bool swipeRow(int id, ImVec2 a, ImVec2 b, float& scroll, float& vel, float maxScroll, bool live, bool vertical = false);
    float m_clsVel = 0;
    bool swipeTaken(int id) const { return m_swipe.id == id && m_swipe.dir == 1; }   // the default size does not fit the screen               // cool rim light of the web (raster)   // placement preview (ghostMat of the web)
    int m_firstBrickObject = 0;        // scene objects before it: the stage
    ViewRect m_vp;
    int m_frame = 0;
    double m_cpuMs = 0, m_frameMs = 0;
    LARGE_INTEGER m_qpf{}, m_last{};
    std::string m_status;
    double m_lastMove = -10.0;   // time of the last camera or scene change (dynamic resolution)
    std::vector<Scene::MeshLod> m_lodsOff;   // the levels of detail while they are turned off (L)

    // editing
    Held m_held;
    bool m_holding = false;
    int m_selected = -1;
    std::vector<int> m_multi;
    int m_color = 0;                   // current colour (palette index)
    std::vector<std::vector<Brick>> m_undo, m_redo;
    bool m_focusDim = false;
    bool m_pressed = false, m_dragStarted = false;
    int m_pressBrick = -1;
    float3 m_pressPoint;
    ImVec2 m_pressPos, m_rmbPos;
    bool m_rmbMoved = false;
    std::wstring m_scenePath;
    std::vector<Box> m_pickBoxes;      // world boxes of the bricks (picking), for the scene revision m_pickVersion
    uint32_t m_pickVersion = 0;

    // UI (web builder state)
    struct NavItem { std::string label; int kind; std::string key; int fam = -1; };   // kept for --cat
    std::vector<std::string> m_families;
    std::vector<NavItem> m_nav;
    int m_navSel = 2;
    std::string m_fam = "Basique";     // "recent", "fav", "all" or an LDraw family
    std::string m_cat, m_sub;          // LDraw category / Technic sub-family ("" = Tout)
    std::string m_search;
    bool m_searchOpen = false;
    std::vector<int> m_recent, m_fav;
    int m_thumbSize = 0;               // 0 small, 1 medium, 2 large (64 / 84 / 112 px as the web; the web starts at 64)
    float m_ui = 1.0f;                 // UI scale (dpi or --ui-scale)
    std::string m_toast;
    double m_toastTime = -10.0;
    bool m_overUi = false;             // the mouse is over a panel this frame
    int m_mode = 1;                    // 0 select, 1 visor, 2 move, 3 rotate
    bool m_autoPivot = false, m_animOn = true, m_showVox = false, m_dev = false;
    int m_quality = 1;                 // 0 Rapide, 1 HQ
    // Radiance Cascades (native addition, Réglages): the Split Radiance Cascades of WZX Engine (real time GI, ray
    // traced, no history: sparse world probes around the visible surfaces), with the path tracing look
    bool m_rcMode = false;
    // HQ + GI douce (Tiny Glade like): the HQ view reads a world probe volume (DDGI, ray traced, long hysteresis,
    // bounded to the bricks): soft bounces and occlusion, stable, no ray per pixel for the GI
    bool m_softGI = true;
    float m_softGIStrength = 1.0f;
    int m_softGIProbes = 16384;       // Réglages › Lumière › Sondes GI: probe budget of the soft GI
    bool m_showProbes = false;        // Réglages › Lumière › Afficher les sondes
    size_t m_countsFor = 0;   // the library tray: parts counted for this many parts
    std::unordered_map<std::string, int> m_catCount, m_techSubCount;
    int m_availCount = 0;
    bool m_allColors = false;         // Couleurs: every colour offered, even those that do not exist for the part
    // PC theme 2.0 (BrickUi.cpp): Réglages › Thème (0 Système, 1 Clair, 2 Sombre), the HUD of the selection, its pipette
    int m_uiThemePref = 0;
    bool m_darkUi = true, m_sysDark = true;
    double m_sysThemeT = -1;
    // the theme module (BrickTheme.h): Réglages › Thème, the theme, and its tint and accent remembered per theme
    struct ThemeLook { int tint = 0, accent = 0; };
    std::string m_themeId = "brique";
    std::map<std::string, ThemeLook> m_themeLooks;
    theme::Tokens m_th;               // the theme resolved for this frame (BrickUi.cpp applyTheme)
    std::string m_thKey;              // what m_th was resolved for (id, mode, tint, accent)
    int m_setTab = 0;                 // Réglages: 1 = open on Thème (--settings-tab)
    int m_setSec = 0;                 // Réglages: the active section (Interface, Bibliothèque, Construction, Rendu, Caméra, Lumière, Thème, Fichiers)
    float m_setSecH[12] = {};          // Réglages: the height of each section as drawn last frame
    LARGE_INTEGER m_perfT0{}, m_perfA{}, m_perfB{}, m_perfD{}, m_perfE{}, m_perfT1{}, m_perfF{};   // (--perf-trace)
    float m_setScroll = 0;
    // ---- the cloud (BrickCloud.cpp, Cloud.h; Wzx 14/11/2026: the scenes between the iPad and the PC)
    static constexpr int kSetCloud = 5;   // Réglages › Cloud (its section)
    Cloud m_cloud;
    std::string m_cloudId, m_cloudSentKey, m_cloudMsg, m_cloudAuthMsg, m_cloudListErr;
    int m_cloudVer = 0, m_cloudChanges = 0;
    bool m_cloudAuto = true, m_cloudDirty = false, m_cloudSending = false, m_cloudChecking = false, m_cloudLoading = false, m_cloudListBusy = false;
    double m_cloudDirtyAt = 0, m_cloudPollAt = 0, m_cloudOkAt = -1, m_cloudSendAt = 0;   // (m_cloudSendAt: the next send, one per minute at most)
    std::vector<CloudScene> m_cloudList;
    float m_cloudScroll = 0;
    char m_cloudEmail[160] = {}, m_cloudPw[160] = {};
    void cloudInit();
    void cloudTick();
    void cloudNoteChange();
    void cloudForget();
    void cloudSend();
    void cloudCheck();
    void cloudOpen(const CloudScene& c, bool fromPoll);
    void cloudRefreshList();
    bool loadSceneText(const std::string& text, const std::string& name, bool camera);
    void stCloudList();
    // ---- the group selected: its box, its bar; presets (BrickGroups.cpp, Wzx 14/11/2026)
    void stGroupBar();
    // the scale of the UI at 100 %: the screen's, x 0.5 on the iPad (Wzx 14/11/2026: everything was too big there; at
    // 75 % three times smaller than the 75 % of before)
    float uiBase() const { return (m_opt.uiScale > 0 ? m_opt.uiScale : m_dpi) * (m_ipad ? 0.6f : 1.0f); }   // (iPad: 20 % bigger than the 0.5 of the 14/11, Wzx 15/11/2026)
    bool inSelection(int brick) const;              // one of a selection of several
    std::vector<int> dragSetOf(int brick) const;    // what a drag on it moves: the selection, its group, or itself
    void stPresets();
    int barGroup(std::vector<int>& members, bool& open) const;
    bool savePreset(int group, const std::vector<int>& members);
    bool placePreset(const std::wstring& path, const std::string& name);
    std::vector<std::pair<std::string, std::wstring>> listPresets();
    std::wstring presetsDir() const;
    // ---- the hub of the scenes (BrickHub.cpp, BrickHub.inl; Wzx 15/11/2026: « un hub quand on clique sur l'espace de
    // sauvegarde de la scène : gestion des sauvegardes, sync, vignettes, renommer ») - opened by the name of the scene
    struct HubScene { std::string name; std::wstring path; long long mtime = 0; int bricks = 0; };
    std::vector<HubScene> m_hubLocal;
    bool m_hubStale = true;
    int m_hubTab = 0;                   // 0 this device, 1 the cloud, 2 the demos
    float m_hubScroll = 0;
    int m_hubEdit = -1;                 // the card being renamed (-2: the scene open), -1 none
    bool m_hubEditFocus = false;
    char m_hubName[160] = {};
    std::string m_hubFilter;
    std::wstring m_thumbReq;            // a thumbnail to take of the 3D view at the next frame (.brick.png next to the scene)
    std::map<std::wstring, std::pair<long long, ImTextureID>> m_hubTex;
    std::wstring scenesDir() const;
    void hubRefresh();
    void hubSaveHere();                 // the scene open into « Mes scènes » (its name), with its thumbnail
    bool hubRename(int i, const std::string& name);   // i: a card of m_hubLocal, -2 the scene open
    void hubDuplicate(int i);
    void hubDelete(int i);
    void hubTakeThumb();                // (frame(): after the 3D view is rendered)
    ImTextureID hubThumb(const std::wstring& scenePath);
    static long long hubFileTime(const std::wstring& path);
    void stHub();
    // ---- the « Brique » interface (BrickUiBrique.inl; Wzx 15/11/2026) and its UI editor (Réglages › Interface)
    struct UiBox { float x = -1, y = -1, w = -1, h = -1, k = 1; bool hidden = false, sized = false; ImVec4 def{0, 0, 0, 0}, last{0, 0, 0, 0}; std::string label; };
    std::map<std::string, UiBox> m_boxes;          // the blocks moved / resized / hidden (fractions of the screen), « uiBoxes »
    std::vector<std::string> m_editIds;
    bool m_editUi = false;
    std::string m_editDrag;
    int m_editMode = 0;
    ImVec2 m_editP0{0, 0};
    UiBox m_editB0;
    int m_hubSection = 0;                          // the hub page: 0 Mes scènes, 1 Récentes, 2 Cloud, 3 Démos
    float m_bqColX = 0, m_bqColW = 0, m_bqSceneY = 0, m_bqGroupsY = 0, m_bqGroupsTop = 0;
    float m_colScroll = 0, m_colContentH = 0;
    float m_stColCol = 0;   // Studio: the width of the right column of Colour (0: none)   // the swatches of Colour scrolled
    bool m_grpDrag = false;   // Studio: the grip of Groups held
    ImVec2 m_grpDrag0{0, 0}, m_grpDragP{0, 0};
    ImVec4 m_stageB{0, 0, 0, 0};                    // the 3D view inset in its frame (this frame)
    void stHeaderBrique();
    void stBriqueStage();
    void stBriqueCorners();
    void stEditUi();
    void stHubPage();
    void stHubClassic();
    float bqLeftW() const;
    ImVec2 bqOff(const char* id);
    float bqK(const char* id);
    ImVec2 bqSize(const char* id, ImVec2 def);
    bool bqHidden(const char* id);
    void bqReg(const char* id, const char* label, ImVec4 def, ImVec4 now, bool sized);
    int bqEditField(Ui& u, ImVec2 ea, ImVec2 eb, float px);
    // the drawer of the Crème kit on the families of the library (BrickUiCreme.inl)
    int crFamCount();
    std::string crFamKey(int i);
    const char* crFamLabel(int i);
    int crFamFirst(int i);
    int crSubCount();
    const char* crSubLabel(int j);
    void crLibParts();
    // Crème A (Wzx 22/11/2026): the modes beside Maison, the tools in pebbles, the angle over Tourner, the Scène pebble,
    // the hub (the Maison menu and « Nouvelle scène » in one cream sheet), the presets
    void ipadModes();
    void ipadTools();
    bool ipadAngles(ImVec2 above);
    void crTurn(int dir = 1);
    void crFrame();
    void partsTest(const std::wstring& outPath);                // Recadrer: the selection in the middle, closer (all the scene without one)
    void ipadColorRing();          // a long press on a brick: all the colours in rings around it
    void crSwatch(ImDrawList* dl, ImVec2 p, float r, int color, bool current, float alpha);
    bool m_crRing = false, m_crRingSticky = false;
    ImVec2 m_crRingAt{0, 0};
    double m_crRingT0 = 0;
    void ipadScenePanel();
    void ipadPresets();
    void ipadHub();
    bool m_crScene = false, m_crPresets = false;
    float m_crHubScroll = 0, m_crHubPressY = 0, m_crSceneScroll = 0;
    bool m_crHubDragging = false;
    int m_crCardMenu = -1, m_crHubRename = -1;   // the card of the « … » menu (kind * 100000 + index), the local card renamed
    ImVec2 m_crCardMenuAt{0, 0};
    char m_crSearch[96] = {};
    ImVec2 m_kitMoreAt{0, 0};
    ImVec4 m_kitMoreSheet{0, 0, 0, 0};   // its sheet (a, b)   // the « … » bubble of the selection (touch test « more »)
    // one button, icon or element moved on its own (a long press on it in the UI editor): its offset, « el:<id> » in m_boxes
    ImVec2 bqEl(const std::string& id, const char* label, ImVec4 r);
    std::vector<std::string> m_editEls;
    bool m_editPend = false;
    double m_editT0 = 0;
    std::string m_editPendEl, m_editPendBlock;
    std::vector<std::pair<std::string, std::wstring>> m_presets;
    std::string m_presetsKey;
    float m_presetsScroll = 0;            // Réglages: scrolled (a section taller than the screen)
    std::map<std::string, ImTextureID> m_themeTex;
    bool applyTheme();                // true when the theme changed (the 3D stage then follows)
    void loadThemeFonts();
    ImTextureID themeTex(const char* file);
    void uiThemeTab(Ui& u, ImVec2 p0, ImVec2 p1);
    // the Studio interface (BrickUiStudio.inl, Maquette 4.0, Wzx 09/11/2026)
    bool m_studioUi = true;           // Réglages › Interface: Studio (new) / Classique
    bool m_paintMode = false;         // the mode PEINDRE of the header (its panel in place of the tools)
    bool m_paintGroup = true;         // Peindre › Groupe entier: a click paints the whole group of the brick (off: the brick alone)
    bool m_paintTool = false;         // tool Pinceau: a click on a brick gives it the current colour
    std::string m_stFam = "basique";  // the family of the drawer (Maquette 4.1)
    int m_stSub = -1;
    std::unordered_map<std::string, int> m_stFamSub;   // the last category of each family (back on a family: there)
    bool m_hideDeco = true;           // Réglages: the decorated parts (stickers, printed patterns) hidden from the library (Wzx 09/11/2026)                 // its category (-1: Toutes, the tiles of its categories)
    float m_stSubScroll = 0;
    std::unordered_map<std::string, float> m_stScrollMem;   // the scroll of the cards, kept per family and category
    std::string m_stScrollKey;          // the row of the categories, scrolled sideways
    bool m_stSizeDrag = false;        // the size picker held: the size follows the cursor until release
    std::vector<int> m_stSubFirst;
    std::map<std::string, std::string> m_covers;   // DEV › Mettre en couverture: "<family>|<category>" -> the part shown (<data>/covers.json)
    bool m_coversLoaded = false;
    void loadCovers();
    void setCover(int part);                        // the part becomes the image of its category (the family shown)
    int coverOf(const std::string& key);            // the part of a cover, -1
    std::map<std::string, int> m_famFirst;   // the first part of each family (its image on its tab), cached
    int m_famFirstAvail = -1;
    int stFamFirst(const std::string& key);   // (BrickUiStudio.inl)
    bool stPartIco(ImDrawList* dl, int part, ImVec2 c, float size, float alpha, float zoom = 1.4f);   // the image of a part as an icon    // the first part of each category (its image on the tile, Wzx 14/11/2026)
    std::vector<int> m_stSubCount;    // the parts of each category of the family (cached with m_stKey)
    int m_stW = 0, m_stL = 0;         // the size filter in studs (0: every size)
    float m_stCardScale = 1.0f;       // the size of the cards of the drawer (its slider, 0.6 to 2)
    bool m_stCardDrag = false;
    int m_stCardMode = 0;             // Réglages › Bibliothèque: 0 Image (the image alone), 1 Fiche (image, size, name, id)
    std::vector<int> m_stParts;
    std::string m_stKey;
    bool m_stMenu = false;            // the marking menu open (a press held still on a brick)
    bool m_stMenuShown = false;
    ImVec2 m_stMenuAt;
    double m_pressT = 0;
    int m_stMenuBtn = 0;              // the button that opened it (0 left held, 1 right held): its release acts
    bool m_stMenuSticky = false;      // opened by a quick right click: stays open, the next click acts
    int m_stMenuEat = -1;             // the frame whose click closed a sticky menu: that click is not passed to the view
    int m_rmbBrick = -1;              // the brick under a right press (Studio: right held still = the marking menu)
    double m_rmbT = 0;
    void drawUiStudio();
    void stHeader();
    void stTools();
    void stPaintPanel();
    void stPaintColors();   // PEINDRE: every colour in a strip under the header
    void nudgeSelected(int dx, int dy, int dz);   // the arrows of the keyboard: the selection moved by a stud (a plate up / down)
    struct PaintFx { ImVec2 p; int color; double t0; int kind; };   // 0 Pipette (a drop to the active colour), 1 / 2 a splash
    std::vector<PaintFx> m_paintFx;
    void stPaintFx();
    bool m_colPressBig = false;       // (the big swatch of the current colour pressed: a click folds / unfolds the panel, a drag paints)
    void colorDrag(Ui& u, ImVec2 a, ImVec2 b, bool filter, int fpart);   // (a swatch pressed: its click, its drag onto a brick)
    int m_colPress = -1;              // the colours on the right: the swatch pressed (a drag out of the panel takes a 1x1 of that colour, Wzx 10/11/2026)
    ImVec2 m_colPressPos, m_colCurAt = ImVec2(-1, -1);   // (the swatch of the current colour, for the touch test)
    bool paintHit(int brick, ImVec2 at, bool fx);
    ImVec2 m_paintSwatchAt = ImVec2(-1, -1);   // the active colour of the panel Peindre (where the drop of the Pipette lands)
    double m_paintSwatchPop = -10;
    bool m_paintStroke = false, m_paintCircle = false, m_paintUndo = false;   // the Pinceau held: a stroke; past a moment, the circle
    double m_paintStrokeT0 = 0, m_paintSampleT = 0;
    ImVec2 m_paintStrokeAt, m_paintSampleAt;
    std::vector<int> m_paintDone;     // the bricks of the stroke already painted
    float m_paintRadius = 17;         // the circle of the brush (px at the scale 1; halved, Wzx 09/11/2026)
    double m_paintT0 = -1;            // PEINDRE: when its colours came out (the arc pops like the marking menu)
    std::vector<float> m_paintHov;    // PEINDRE: the hover of each colour (it grows)
    // the library: docked at the bottom (0), on the left (1) or the right (2), its size (its grip), Studio or Classic
    int m_libDock = 0;
    float m_libH = 0, m_libW = 0;   // (0: the height of before, 540 px at the scale 1 on a side)
    bool m_libClassic = false;
    int m_libGrip = 0, m_libDockPreview = -1;
    ImVec2 m_libGripAt;
    float m_libGrip0 = 0;
    float m_dockL = 0, m_dockR = 0;   // the width the library takes on the left / the right
    std::set<std::string> m_clsOpen = {"basique", "technic"};   // Classic: the families open in the tree
    float m_clsTreeScroll = 0, m_clsGridScroll = 0;
    bool m_clsTechnic = false;
    void stDrawerClassic();
    void stLibGrip(Ui& u, ImVec2 a, ImVec2 b, bool live);
    void stLibPressEnd(Ui& u, ImVec2 p0, ImVec2 p1);
    int m_libFound = -1;              // the part found in the library from the marking menu (its card ringed)
    bool m_libFoundScroll = false;
    double m_stMenuT0 = 0;  // when the marking menu opened (the colours come out one by one)   // PEINDRE: the Pinceau and the Pipette in big, « Groupe entier »
    void paintOne(int brick);
    void stFile();         // the scene menu (m_popup 8): Nouvelle scène, Ouvrir, Enregistrer, Enregistrer sous
    void newScene();
    void saveNow();
    void stGroups();       // Groupes, Studio style
    float m_groupsScroll = 0;
    void stTool(int id);
    void stBadge();
    void stMore();
    void stColors();
    void stDrawer();
    void stSelHud();
    // Réglages › Brique en main (Wzx 10/11/2026): the look of the placement preview (the ghost and the yellow marks)
    int m_ghostCol = 0;               // 0 jaune, 1 blanc, 2 bleu, 3 vert, 4 rose, 5 la couleur de la brique
    float m_ghostAlphaPref = 0.32f;   // its opacity
    int m_appIcon = 0;                // Réglages › Icône de l'app: 0 A (viewfinder), 1 B (the brick alone); the header logo too
    int m_ghostGlow = 2;              // its glow: 0 none, 1 soft, 2 normal, 3 strong
    float3 ghostSrgb() const;         // the colour of the marks (sRGB 0..1)
    ImU32 ghostU32(float alpha) const;
    void applyGhostLook();            // into the ghost material and object
    void stRing();                    // Studio: the ring of the left hand (Réglages › Anneau tactile): turn, tilt, duplicate / place
    int stRingHit(float x, float y) const;   // the part of the ring under a point (-1 none, 0..3 the wedges, 4 the centre)
    void stRingAct(int part);
    ImVec2 m_ringC = ImVec2(-1, -1);  // the ring of this frame (its centre, its radius; -1 hidden)
    float m_ringR = 0;
    ImVec4 m_ringBtn[5];              // (the buttons of the bar of the left hand, this frame: 0 tilt up, 1 turn right, 2 tilt down, 3 turn left, 4 Dupliquer)
    double m_ringFlashT = -10;        // a part touched: it lights up a moment
    int m_ringFlash = -1;
    void stHeld();
    void stCardSheet(int part, ImVec2 a, ImVec2 b, float t);
    int m_stHov = -1;                 // the card under the cursor, since m_stHovT (its sheet after 0.5 s)
    double m_stHovT = 0;
    double m_stSheetSeen = -1;        // when the sheet of a card was last shown (moving to the next card: at once)
    ImVec2 m_stHovA, m_stHovB;
    std::vector<int> stArcColors() const;
    bool settingsTabs(Ui& u, ImVec2 p);   // Réglages | Thème; true when clicked
    bool m_tabClicked = false;
    float m_themeTabH = 0;            // height of the Thème tab, as drawn last frame
    bool m_selHud = true;             // Réglages › HUD de sélection (on by default, apart from the iPad ring)
    bool m_pipette = false;           // the pipette of the HUD: the next brick clicked gives its colour
    bool m_matPick = false;           // the pipette of the Material panel: the next brick clicked gives its material to edit
    std::map<std::string, ImTextureID> m_pcIcons;
    bool pcDarkNow();
    ImTextureID pcIcon(const char* name, bool white);
    void drawIcon(ImDrawList* dl, svg::Icon i, ImVec2 c, float size, ImU32 col);
    bool m_touchHud = true;           // Réglages › HUD tactile (iPad): the radial ring and the HUD around the selection
    bool m_arcOpen = false, m_arcDrag = false;   // colour arc of the touch HUD open; opened by a press still held (marking menu)
    static constexpr int HUD_ICONS = 7;          // turn left / right, duplicate, move, more, colour drop, hexagon (assets/brickit/hud)
    ImTextureID m_hudTex[HUD_ICONS] = {};
    void loadHudIcons();
    int m_hudKey = -1;                           // the selection the HUD eased in for
    double m_hudT0 = 0, m_arcT0 = 0, m_arcPickT = 0, m_moreT0 = 0;
    ImVec2 m_hudA, m_hudB;                       // the frame, following the selection smoothly
    float m_hudHover[8] = {}, m_arcHover[64] = {};
    int m_arcPick = -1;                          // the swatch picked (popping, the arc folding back)
    bool m_arcApplied = false, m_moreOpen = false;
    int m_arcPage = 0;
    ImVec2 m_arcPress;
    bool m_stillAA = false;           // Réglages › Anti-aliasing au repos (HQ: jittered frames accumulated while still)
    float m_bloomPT = 0.24f, m_glare = 0.0f;   // Render Settings: the bloom of the Ray tracing (its own, Wzx 24/11/2026), the glare
    bool m_glassAbsorb = false;   // Render Settings: the glass absorbed by its thickness (Ray tracing)
    float m_dof = 0.0f, m_bloom = 0.0f;   // Réglages › Lumière › Profondeur de champ / Bloom (0 = off)
    int m_focusMode = 0;              // Réglages › Lumière › Mise au point: 0 auto (the selection / held brick), 1 centre of the screen, 2 manual
    float m_focusManual = 40.0f;      // manual focus distance (cm)
    bool m_focusReticle = true;       // the reticle of the Auto focus shown in the middle of the view
    float m_focusCur = -1.0f, m_focusAim = -1.0f;   // focus distance shown (eased towards the aim)
    float m_renderScale = 1.0f;       // Réglages › Échelle de rendu (1, 0.85, 0.75, 0.67)
    float m_selOutline = 0.22f, m_selFill = 0.15f;   // Réglages › Lumière: Contour / Voile de sélection
    float m_lumColumnH = 0.0f;        // Réglages: height of the Lumière column drawn last frame
    float m_bevelUser = 0.5f;         // Réglages › Rendu › Bevel radius, 0..5 (0.5 = the BrickIt bevel as made: RenderSettings::bevelScale 1)
    float m_hqSSSStrength = 1.0f;     // Réglages › Lumière › SSS (HQ): strength 0..2 (0 = off)
    bool m_softGIHold = true;   // Réglages › Lumière › Figer la GI pendant le déplacement: the probes held while a brick is carried
    bool m_giLookdev = false;
    bool m_ptLook = false;
    bool m_lightDragged = false;
    bool m_swatchFlat = false;
    bool m_sideLFold = false, m_sideRFold = false;   // the left panel (the library docked on the left) / the right column folded (its arrow)
    void stSideTabs();                // Settings › Interface › Colour swatches: the flat squares (else the 1x1 brick seen from above)
    std::string m_libStateKey;                // the library as the user left it (saved when it changes)              // Shift + right drag turned the light (saved on release)                    // the materials of the path tracer applied (glossier ABS, applyLook)                 // (not saved: a test view, off at the next launch)
    EnvImagePtr m_hdriImg;   // the environment image of the view (the HDRI file, or the procedural sky)
    std::vector<Material> m_colorMaterialFactory;   // the palette materials as BrickIt makes them (the « Reset » of the Material panel)
    // Material panel (Wzx 24/11/2026): the edits of a colour's material (colour, metalness, transparency, roughness), by
    // LDraw colour id; they apply to every brick of that colour, now and later, and are kept in the preferences
    struct MatEdit { float3 srgb{1, 1, 1}; float metal = 0, trans = 0, rough = 0.24f; float sss = -1, sssScale = 1; float3 ap1{-1, -1, -1}; float spec = 0.5f; };   // (ap1.x >= 0: the colour given in ACEScg, linear; srgb is then its nearest sRGB)   // sss < 0: the factory subsurface (none in path tracing)
    std::map<int, MatEdit> m_matEdits;
    std::map<int, MatEdit> m_sceneMats;               // the materials edited for this scene only (over m_matEdits)
    const MatEdit* editOf(int colourKey) const { auto s = m_sceneMats.find(colourKey); if (s != m_sceneMats.end()) return &s->second; auto p = m_matEdits.find(colourKey); return p != m_matEdits.end() ? &p->second : nullptr; }
    void studioPlastic(vp3d::Material& m, const MatEdit* e);
    int m_matDrag = -1;
    bool m_matRubber = false;   // the Material panel edits the rubber of the colour (tyres), not its plastic
    static constexpr int kRubberKey = 100000;   // m_matEdits: the rubber of colour id is at kRubberKey + id
    int matKey(int colorIndex) const { return m_lib.palette[colorIndex].id + (m_matRubber ? kRubberKey : 0); }
    void applyMatEdits();                    // m_matEdits over the factory materials, then the lookdev / path tracer looks
    MatEdit matEditOf(int colorIndex) const; // the edit of a colour, or its factory values
    void setMatEdit(int colorIndex, const MatEdit& e);
    void resetMatEdit(int colorIndex);
    float stMaterial(Ui& u, ImVec2 a, ImVec2 b);   // the Material section under the swatches; its height
    std::vector<Material> m_colorMaterialOrig;   // the palette materials as made, restored when the lookdev ends
    uint64_t m_giBoundsVersionSoft = ~0ull;
    float3 m_softLo{0, 0, 0}, m_softHi{0, 0, 0};
    float m_softMargin = 4.0f;
    uint64_t m_giBoundsVersion = ~0ull;   // scene version of the GI bounds (Radiance Cascades)
    void setRC(bool on);
    bool userSession() const;   // not a test / demo / capture run: the preferences and the autosave may be written
    bool pathTraced() const { return !m_rs.raster && !m_rcMode; }
    // Ray tracing DLSS (Wzx 24/11/2026: « les deux versions dans BrickIt avant de valider »): the same path tracer, its
    // image denoised by Intel Open Image Denoise while the view is still and by NVIDIA DLSS Ray Reconstruction while it
    // moves (WZX Engine main); Ray tracing keeps its a-trous filter
    bool m_rtDlss = false;
    struct PanelState { bool visible = true, collapsed = false, floating = false; float x = 0, y = 0; };
    // grip of the library / brick actions: click folds, click-drag undocks into a floating window, dropped on the
    // bottom edge (library) or a side edge (actions) it docks again (web: dockable panels)
    struct GripDrag { int id = -1; ImVec2 start; bool moved = false; float ox = 0, oy = 0; };
    GripDrag m_grip;
    bool m_optsRight = false;
    bool gripPanel(int id, PanelState& P, ImVec2 ga, ImVec2 gb, ImVec2 panelTopLeft);
    void drawDropzone();
    PanelState m_pTray, m_pOpts, m_pColors, m_pHud{false, false}, m_pManual{false, false}, m_pGroups{false, false};
    int m_popup = 0;                   // 0 none, 1 quality, 2 tonemap, 3 windows, 4 scene
    ImVec2 m_popupAt;
    int m_libPress = -1;               // library card pressed (drag / long press)
    ImVec2 m_libPressPos;
    double m_libPressTime = 0;
    bool m_libLong = false;
    int m_infoPart = -1;               // part sheet (long press on a card)
    float m_cardsScroll = 0, m_famScroll = 0, m_catScroll = 0;
    ImVec4 m_stage{0, 0, 1, 1};        // the 3D view: between the top bar and the tray (as the web's main.stage)
    std::vector<ImVec4> m_uiRects;     // panels of this frame (x0, y0, x1, y1): the mouse over one = UI
    bool m_mechJoints = true, m_mechTint = false;
    bool m_sheetOpen = false;          // « Scène partagée » sheet
    std::string m_sheetText;
    bool m_pivotEdit = false;          // P
    // W, the centre sphere of the gizmo (Wzx 24/11/2026): choose the pivot. The axes hide, the voxels of the brick appear
    // (one after the other), the other bricks at 50 %; a click, or a drag over the voxels then release, sets the pivot
    // the sphere of W pressed (Wzx 24/11/2026): held still 0.35 s, the choice of the pivot; dragged, the free move with the
    // gizmo still shown on the brick
    bool m_sphPress = false, m_freeFromSphere = false;
    ImVec2 m_sphPressAt{0, 0};
    double m_sphPressT = 0;
    bool m_pivotPick = false, m_pivotPickPressed = false;   // (pressed: a press since it opened; the click that opened it does not choose)
    int m_pivotPickBrick = -1, m_pivotHot = -1;
    double m_pivotPickT0 = 0, m_pivotDoneT = -1;
    float3 m_pivotDoneAt{0, 0, 0};
    void pivotPickBegin();
    void pivotPickEnd(bool apply);
    void pivotPickInput(ImVec2 mp, bool inView);
    void drawPivotPick();
    int m_voxStep = 0;                 // V: voxels hidden / shown

    // Mechanical mode
    Mech m_mech{m_lib};
    MechModel m_mm;
    bool m_mechOn = false;
    std::string m_mechFlash;
    Mech::Drag m_mechDrag;
    float3 m_mechDragPlaneN;
    bool m_mechDragging = false;
    // the rings of the pivots (Mécanique): thick handles, a drag along one turns its pivot (Wzx 22/11/2026)
    int m_mechRingDrag = -1, m_mechRingHot = -1;
    int mechRingHit(float x, float y);
    bool mechRingFrame(int t, float3& c, float3& u, float3& a, float3& b);
    bool m_testCarry = false;   // --gi-carry: a brick carried by the test
    double m_mechFlashTime = -10;

    // thumbnails
    std::vector<ImTextureID> m_thumbAtlas;
    std::vector<int> m_thumbSlot;      // part -> slot (-1 none)
    int m_thumbPx = 128, m_thumbCols = 21;   // the web images are 240 x 192: 128 px cells stay sharp at 4K
};

} // namespace brickit
