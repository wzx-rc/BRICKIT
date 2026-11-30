// BrickIt - part library: the 50 base parts (assets/brickit/base.json + base.bin) and the 730 LDraw Technic parts
// (assets/brickit/technic: index.json + zlib packs g{n}.wasm, geometry loaded per pack on demand).
// Units: cm (1 LDU = 0.04 cm), LDraw parts turned 180 degrees around X, origin at the minimum corner.
#pragma once
#include "vp3d/MeshGen.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace brickit {

using vp3d::float3;

// Connector type of a voxel (snap): studs go into anti-studs, pins into round holes, axles into cross or round holes.
// CONN_RIM / CONN_TYRE: a wheel and its tyre (set at load, Library.cpp readMeta: the tyre slides on the wheel, centre on centre)
enum Conn : uint8_t { CONN_STUD, CONN_ANTISTUD, CONN_PIN, CONN_PINHOLE, CONN_AXLE, CONN_AXLEHOLE, CONN_RIM, CONN_TYRE, CONN_BAR, CONN_BARHOLE, CONN_COUNT };   // (BAR / BARHOLE: a bar, a clip or a bar holder: clipbars.json)

struct Color {
    int id = 0;               // LDConfig code
    std::string name;
    float3 srgb;              // 0..1, sRGB encoded
    std::string group;        // standard, transparent, metal, ...
};

struct Part {
    std::string name;         // LDraw reference (file name without .dat)
    std::string label;        // English title
    std::string category;     // LDraw category (Brick, Plate, Technic ...)
    std::string sub;          // Technic sub-family (Poutres, Axes ...), empty for the base set
    std::string family;       // LDraw family of the base set (Brique, Technic ...)
    std::string ldraw;        // LDraw file name without .dat (info.ldraw)
    float3 ldrawOrigin;       // LDraw origin in the part frame (info.ldrawOrigin, export .ldr)
    bool hasOrigin = false;
    // info of the part sheet in DEV mode (title, author, licence, release, history, keywords, sizes, mesh, connectors)
    std::string title, author, license, release, keywords;
    int history = 0, triangles = 0, vertices = 0;
    float sizeCm[3] = {0, 0, 0}, sizeStuds[2] = {0, 0};
    bool hasSizeCm = false, hasSizeStuds = false;
    std::vector<std::pair<std::string, int>> connectors;
    bool base = false;        // one of the 50 base parts
    int pack = -1;            // Technic pack holding the geometry (-1: base part)
    int sdPack = -1, hdPack = -1;   // HD (full_hd: the 48-segment primitives, bevelled studs): its pack, and the normal one
    vp3d::MeshData sdMesh;    // (a base part: its normal mesh kept while the HD one is shown)
    bool sdSaved = false;
    int heightPlates = 3;
    float topY = 0.96f;
    bool hasStuds = false;    // studs on top (above topY): left out of the body box (overlap safety, stacking)
    float grab[2] = {0, 0};   // default grab column (x, z)
    std::vector<float3> voxels;
    std::vector<uint8_t> conn;            // Conn per voxel
    std::vector<uint8_t> vaxis;           // axis of a voxel (0 x, 1 y, 2 z; 255 unknown): a pin hole merged to its middle
    std::vector<std::pair<float, float>> columns;
    // geometry (empty until its pack is loaded)
    vp3d::MeshData mesh;
    bool loaded = false;
    bool available() const { return loaded || pack >= 0; }
    bool printed = false;     // a printed part: the colour of the print per vertex (uv = 0xRRGGBB, 1)   // geometry in memory or in a pack (loaded on demand)
    vp3d::MeshData ldrawMesh;  // DEV mode: the LDraw mesh while a replacement is shown
    bool hasLdrawMesh = false, devActive = false;
    // where its connectors come from (mode DEV, its colour): 0 unknown, 1 LDCad shadow library, 2 automatic (rules), 3 none
    // (failed), 4 validated by hand, 5 the locators of the old BrickIt (Maya, when LDraw does not know the part). connAuto: the value of the conversion (conn_status.json)
    uint8_t connSrc = 0, connAuto = 0;
    bool connOld = false;     // (automatic, from the voxels of the old BrickIt)
    bool hinge = false;       // hinge axes added from the LDCad fingers (assets/brickit/hinges.json): pins / holes with their axis
    float3 bmin, bmax;
};

class Library {
public:
    // dir: folder holding base.json, base.bin and technic/. Returns false with a message when the base set is missing.
    bool load(const std::wstring& dir, std::string* error = nullptr);
    // Loads the geometry of a Technic pack (all its parts). Returns false when the file is missing or broken.
    bool loadPack(int pack, std::string* error = nullptr);
    bool loadAll(std::string* error = nullptr);    // every Technic pack (benchmarks, the part grid; not the full library)
    void unloadPack(int pack);                      // frees the geometry of a pack (thumbnails of the full library)
    // HD meshes (<full>_hd, Wzx 10/11/2026: « un switcher HighPoly qui switch sur la pièce HD quand elle existe »)
    bool hasHd = false;
    bool highPoly = false;
    void setHighPoly(bool on);
    int technicPacks = 0;
    std::wstring fullDir;                           // folder of the full library (empty: not built)                           // packs [0, technicPacks): Technic; then the full LDraw library
    // Part geometry, loading its pack when needed (nullptr when unknown or not loadable).
    Part* get(const std::string& name);
    int find(const std::string& name) const;
    // the voxels placed by hand (Voxel Editor, <data>/voxel_edits.json): over those of the conversion, when a part loads
    std::unordered_map<std::string, std::pair<std::vector<float3>, std::vector<uint8_t>>> voxEdits;
    void applyVoxEdit(Part& p) const {
        auto it = voxEdits.find(p.name);
        if (it == voxEdits.end()) return;
        p.voxels = it->second.first;
        p.conn = it->second.second;
        mergePinHoles(p);
    }
    // a pin hole: one voxel at its middle, not one every half stud along it (Wzx 13/11/2026: « les pins receveurs ne
    // devraient avoir qu'un voxel au milieu pour faciliter l'encapsulage »); its axis kept in vaxis (mechanics)
    static void mergePinHoles(Part& p);
    // the hinge axes of the LDCad shadow library (SNAP_FGR, tools/brickit/hinges_from_ldcad.py), the conversion having
    // kept none (Wzx 22/11/2026: a hinge base 3937 and its top 3938 did not join): {part: (axis, centre, length, male)}
    struct HingeAxis { int axis; float3 c; float len; bool male; };
    std::unordered_map<std::string, std::vector<HingeAxis>> hinges;
    void loadHinges(const std::wstring& path);
    void applyHinges(Part& p) const;
    // the bars and the clips of LDCad (assets/brickit/clipbars.json, tools/brickit/clipbars_from_ldcad.py)
    struct ClipBar { int axis; float3 c; float len; bool bar; };
    std::unordered_map<std::string, std::vector<ClipBar>> clipbars;
    void loadClipBars(const std::wstring& path);
    void applyClipBars(Part& p) const;
    // where a tyre sits on a wheel, from the wheel + tyre assemblies of LDraw (assets/brickit/rims.json, tools/brickit/rims_from_ldraw.py)
    std::unordered_map<std::string, std::vector<float3>> rims;
    void loadRims(const std::wstring& path);

    std::vector<Part> parts;
    std::vector<Color> palette;
    // colours that exist for real per part (assets/brickit/part_colors.txt, Rebrickable data, LDraw colour codes):
    // true when the palette colour exists for the part, or when the part is not in the table
    bool colorExists(int part, int paletteIndex) const;
    bool hasColorTable(int part) const;
    int packCount = 0;

private:
    std::wstring m_dir;
    std::unordered_map<std::string, int> m_byName;
    std::unordered_map<std::string, std::vector<int>> m_partColors;
    std::unordered_map<std::string, std::string> m_alias;   // LDraw alias / moved part -> target (full\\aliases.txt)   // LDraw part name -> LDraw colour codes (sorted)
    const std::vector<int>* colorsOf(int part) const;
    std::vector<bool> m_packLoaded;
    std::vector<std::wstring> m_packFile;   // file of each pack, relative to m_dir
};

// Folder of the full LDraw library: <assets>\\full, else %LOCALAPPDATA%\\BrickIt\\full (empty when neither exists).
std::wstring fullLibraryDir(const std::wstring& assets);
// The data folder of BrickIt (full library, thumbnail overrides, tray, user defaults): %USERPROFILE%\\BrickIt (out of
// AppData: the programs started by the Claude app see a private copy of AppData, the user's double click the real one,
// 06/11/2026), created when missing; legacyDataDirs: the older places, read when the data is not there yet.
std::wstring brickitDataDir();
std::vector<std::wstring> legacyDataDirs();

// sRGB to linear (one channel).
float srgbToLinear(float c);

} // namespace brickit
