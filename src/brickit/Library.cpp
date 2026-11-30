#include "Library.h"
#include "CrashLog.h"
#include "Platform.h"
#ifdef _WIN32
#include <shlobj.h>
#include <windows.h>
#endif
#include "app/Json.h"
#include "vp3d/EnvImage.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace brickit {

using app::Json;

float srgbToLinear(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }

static bool readFile(const std::wstring& path, std::vector<uint8_t>& out) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    size_t got = n > 0 ? fread(out.data(), 1, out.size(), f) : 0;
    fclose(f);
    return got == out.size();
}

static bool fail(std::string* e, const std::string& m) {
    if (e) *e = m;
    return false;
}

static Conn connOf(const std::string& t) {
    if (t == "stud") return CONN_STUD;
    if (t == "antistud") return CONN_ANTISTUD;
    if (t == "pin") return CONN_PIN;
    if (t == "pinhole") return CONN_PINHOLE;
    if (t == "axle") return CONN_AXLE;
    if (t == "axlehole") return CONN_AXLEHOLE;
    if (t == "rim") return CONN_RIM;
    if (t == "tyre") return CONN_TYRE;
    if (t == "bar") return CONN_BAR;
    if (t == "barhole") return CONN_BARHOLE;
    return CONN_STUD;
}

// Part metas shared by base.json, index.json and the pack metas (fields that are present overwrite).
static void readMeta(const Json& j, Part& p) {
    if (j["label"].type == Json::String) p.label = j["label"].s;
    const Json& info = j["info"];
    if (info["category"].type == Json::String) p.category = info["category"].s;
    if (j["sub"].type == Json::String) p.sub = j["sub"].s;
    else if (info["sub"].type == Json::String) p.sub = info["sub"].s;
    if (j["heightPlates"].type == Json::Number) p.heightPlates = (int)j["heightPlates"].n;
    if (j["topY"].type == Json::Number) p.topY = (float)j["topY"].n;
    if (j["hasStuds"].type == Json::Bool) p.hasStuds = j["hasStuds"].b;
    if (info["family"].type == Json::String) p.family = info["family"].s;
    if (info["ldraw"].type == Json::String) p.ldraw = info["ldraw"].s;
    if (info["ldrawOrigin"].type == Json::Array) {
        p.ldrawOrigin = float3((float)info["ldrawOrigin"][0].num(), (float)info["ldrawOrigin"][1].num(), (float)info["ldrawOrigin"][2].num());
        p.hasOrigin = true;
    }
    if (info["title"].type == Json::String) p.title = info["title"].s;
    if (info["author"].type == Json::String) p.author = info["author"].s;
    if (info["license"].type == Json::String) p.license = info["license"].s;
    if (info["release"].type == Json::String) p.release = info["release"].s;
    if (info["keywords"].type == Json::String) p.keywords = info["keywords"].s;
    if (info["history"].type == Json::Number) p.history = (int)info["history"].n;
    if (info["triangles"].type == Json::Number) p.triangles = (int)info["triangles"].n;
    if (info["vertices"].type == Json::Number) p.vertices = (int)info["vertices"].n;
    if (info["sizeCm"].type == Json::Array) { for (int k = 0; k < 3; ++k) p.sizeCm[k] = (float)info["sizeCm"][k].num(); p.hasSizeCm = true; }
    if (info["sizeStuds"].type == Json::Array) { for (int k = 0; k < 2; ++k) p.sizeStuds[k] = (float)info["sizeStuds"][k].num(); p.hasSizeStuds = true; }
    if (info["connectors"].type == Json::Object) {
        p.connectors.clear();
        for (auto& [k, v] : info["connectors"].o) p.connectors.push_back({k, (int)v.num()});
    }
    if (j["grab"].type == Json::Array) { p.grab[0] = (float)j["grab"][0].num(); p.grab[1] = (float)j["grab"][1].num(); }
    if (j["voxels"].type == Json::Array) {
        p.voxels.clear();
        for (const Json& v : j["voxels"].a) p.voxels.push_back(float3((float)v[0].num(), (float)v[1].num(), (float)v[2].num()));
    }
    if (j["connectorTypes"].type == Json::Array) {
        p.conn.clear();
        for (const Json& t : j["connectorTypes"].a) p.conn.push_back(connOf(t.str()));
    }
    if (p.conn.size() != p.voxels.size()) p.conn.assign(p.voxels.size(), CONN_STUD);
    // Found by the build driver (Wzx 29/11/2026, BrickAutoBuild.cpp): an anti-stud a little above the bottom (0.11 to
    // 0.17 cm: LDCad starts the hole of a round tile 1 x 1 inside the part) let the part sink into
    // the brick under it (a round tile on a stud: 1.6 mm too low, never flush). It goes to the bottom when no anti-stud is
    // there (lower ones are the real bottom of a part with something under it, a plate with a clip; higher ones, the raised
    // anti-studs of the curved bricks, stay).
    for (size_t i = 0; i < p.voxels.size(); ++i) {
        if (p.conn[i] != CONN_ANTISTUD || p.voxels[i].y < 0.11f || p.voxels[i].y > 0.17f) continue;
        bool low = false;
        for (size_t k = 0; k < p.voxels.size(); ++k)
            low = low || (k != i && p.conn[k] == CONN_ANTISTUD && p.voxels[k].y <= 0.01f && std::fabs(p.voxels[k].x - p.voxels[i].x) < 0.01f && std::fabs(p.voxels[k].z - p.voxels[i].z) < 0.01f);
        if (!low) p.voxels[i].y = 0;
    }
    // an anti-stud just under a stud of the same part, high in the part (the round brick 1 x 1 3062b: the hole of its hollow
    // stud read as an anti-stud 0.16 cm under the stud): a stud aimed at the top of the brick went into it, the next round
    // brick sank 1.6 mm into the first (found by the build driver on the roll bar of the Rally Raid, Wzx 30/11/2026). That
    // hole takes a bar (clipbars.json), not a stud: dropped (15 parts)
    for (size_t i = p.voxels.size(); i-- > 0;) {
        if (p.conn[i] != CONN_ANTISTUD || p.voxels[i].y < 0.3f) continue;
        bool under = false;
        for (size_t k = 0; k < p.voxels.size(); ++k) {
            const float dy = p.voxels[k].y - p.voxels[i].y;
            under = under || (p.conn[k] == CONN_STUD && dy > 0.01f && dy <= 0.2f && std::fabs(p.voxels[k].x - p.voxels[i].x) < 0.01f && std::fabs(p.voxels[k].z - p.voxels[i].z) < 0.01f);
        }
        if (under) { p.voxels.erase(p.voxels.begin() + i); p.conn.erase(p.conn.begin() + i); }
    }
    // a tyre and a wheel (found by the build driver: no connector held a tyre on its wheel, it could only be put by eye):
    // the tyre, one voxel at its centre (its own studs dropped); a wheel, one more at its centre. The snap puts the centre
    // of the tyre on the centre of the wheel (the size of the part: its box from 0 in the BrickIt frame).
    if (p.hasSizeCm || info["sizeCm"].type == Json::Array) {
        const std::string& l = p.label;
        auto starts = [&](const char* w) { return l.rfind(w, 0) == 0; };
        const float3 c(p.sizeCm[0] * 0.5f, p.sizeCm[1] * 0.5f, p.sizeCm[2] * 0.5f);
        if (starts("Tyre") || starts("Tire")) {
            p.voxels.assign(1, c);
            p.conn.assign(1, CONN_TYRE);
        } else if (starts("Wheel") && l.find("Arch") == std::string::npos && l.find("Cover") == std::string::npos && l.find("Holder") == std::string::npos &&
                   l.find("Bearing") == std::string::npos && l.find("Hub") == std::string::npos) {
            p.voxels.push_back(c);
            p.conn.push_back(CONN_RIM);
        }
    }
    Library::mergePinHoles(p);
    if (j["columns"].type == Json::Array) {
        p.columns.clear();
        for (const Json& c : j["columns"].a) p.columns.push_back({(float)c[0].num(), (float)c[1].num()});
    }
}

void Library::loadHinges(const std::wstring& path) {
    hinges.clear();
    std::vector<uint8_t> text;
    if (!readFile(path, text)) return;
    Json j;
    if (!Json::parse(std::string(text.begin(), text.end()), j)) return;
    for (const auto& [name, rows] : j.o)
        for (const Json& r : rows.a)
            if (r.a.size() >= 6)
                hinges[name].push_back({std::clamp((int)r[0].num(), 0, 2), float3((float)r[1].num(), (float)r[2].num(), (float)r[3].num()), (float)r[4].num(), r[5].num() > 0.5});
}

// a hinge: its pins (male) or its holes (female) on the axis, one per 0.8 cm (a hinge 1 x 2: two), their axis known
// (vaxis): the pin of the top snaps into the hole of the base, and turns there in Mécanique
void Library::applyHinges(Part& p) const {
    auto it = hinges.find(p.name);
    if (it == hinges.end()) return;
    if (p.vaxis.size() != p.voxels.size()) p.vaxis.assign(p.voxels.size(), 255);
    if (p.conn.size() != p.voxels.size()) p.conn.assign(p.voxels.size(), CONN_STUD);
    for (const HingeAxis& h : it->second) {
        const int n = std::max(1, (int)std::lround(h.len / 0.8f));
        const float w = h.len / n;
        for (int k = 0; k < n; ++k) {
            float3 q = h.c;
            (&q.x)[h.axis] = (&h.c.x)[h.axis] - h.len * 0.5f + w * (k + 0.5f);
            p.voxels.push_back(q);
            p.conn.push_back(h.male ? CONN_PIN : CONN_PINHOLE);
            p.vaxis.push_back((uint8_t)h.axis);
        }
    }
    p.hinge = true;
}

void Library::loadClipBars(const std::wstring& path) {
    clipbars.clear();
    std::vector<uint8_t> text;
    if (!readFile(path, text)) return;
    Json j;
    if (!Json::parse(std::string(text.begin(), text.end()), j)) return;
    for (const auto& [name, rows] : j.o)
        for (const Json& r : rows.a)
            if (r.a.size() >= 6)
                clipbars[name].push_back({std::clamp((int)r[1].num(), 0, 2), float3((float)r[2].num(), (float)r[3].num(), (float)r[4].num()), (float)r[5].num(), r[0].num() > 0.5});
}

// Found by the build driver (Wzx 29/11/2026): a bar had nothing to hold it (the conversion typed it as a Technic pin), a
// clip nothing to take a bar (dropped). A bar: voxels CONN_BAR every 0.2 cm along it (the pins the conversion had put on
// it removed); a clip or a bar holder: CONN_BARHOLE at its middle and every 0.2 cm along it. A clip takes a bar anywhere
// along it, by steps of 0.2 cm (5 LDU).
void Library::loadRims(const std::wstring& path) {
    rims.clear();
    std::vector<uint8_t> text;
    if (!readFile(path, text)) return;
    Json j;
    if (!Json::parse(std::string(text.begin(), text.end()), j)) return;
    for (const auto& [name, pts] : j.o)
        for (const Json& r : pts.a)
            if (r.a.size() >= 3) rims[name].push_back(float3((float)r[0].num(), (float)r[1].num(), (float)r[2].num()));
}

void Library::applyClipBars(Part& p) const {
    // the rims of a wheel: where its tyres sit in the assemblies of LDraw (Wzx 30/11/2026: the centre of the box of the wheel
    // was off for 22 of the 112 assemblies, up to 0.36 cm: a hub sticking out on one side); one per place when the wheel
    // takes tyres at different places
    auto rt = rims.find(p.name);
    if (rt != rims.end() && std::find(p.conn.begin(), p.conn.end(), CONN_RIM) != p.conn.end()) {
        if (p.vaxis.size() != p.voxels.size()) p.vaxis.assign(p.voxels.size(), 255);
        for (size_t i = p.voxels.size(); i-- > 0;)
            if (p.conn[i] == CONN_RIM) { p.voxels.erase(p.voxels.begin() + i); p.conn.erase(p.conn.begin() + i); p.vaxis.erase(p.vaxis.begin() + i); }
        for (const float3& q : rt->second) { p.voxels.push_back(q); p.conn.push_back(CONN_RIM); p.vaxis.push_back(255); }
    }
    auto it = clipbars.find(p.name);
    if (it == clipbars.end()) return;
    if (p.conn.size() != p.voxels.size()) p.conn.assign(p.voxels.size(), CONN_STUD);
    if (p.vaxis.size() != p.voxels.size()) p.vaxis.assign(p.voxels.size(), 255);
    for (const ClipBar& c : it->second) {
        const float half = c.len * 0.5f;
        if (c.bar)   // the pins the conversion put on the bar: gone
            for (size_t i = p.voxels.size(); i-- > 0;) {
                if (p.conn[i] != CONN_PIN) continue;
                float3 d = p.voxels[i] - c.c;
                const float t = (&d.x)[c.axis];
                (&d.x)[c.axis] = 0;
                if (length(d) < 0.05f && std::fabs(t) <= half + 0.05f) {
                    p.voxels.erase(p.voxels.begin() + i);
                    p.conn.erase(p.conn.begin() + i);
                    p.vaxis.erase(p.vaxis.begin() + i);
                }
            }
        // a voxel every 0.04 cm (1 LDU) along a bar and along a clip / bar hole, on the LDU lattice of the part (counted from
        // its LDraw origin): a clip sits anywhere along a bar, a bar goes more or less deep into a hollow stud; the models of
        // LDraw put them at any LDU (a step of 0.2 cm missed most of them, Wzx 30/11/2026: « pareil pour clip et barre »)
        const float step = 0.04f;
        const float o = p.hasOrigin ? (&p.ldrawOrigin.x)[c.axis] : 0.0f, a = (&c.c.x)[c.axis];
        int k0 = (int)std::ceil((a - half - o) / step - 1e-3f), k1 = (int)std::floor((a + half - o) / step + 1e-3f);
        if (k1 < k0) k0 = k1 = (int)std::lround((a - o) / step);   // (shorter than a step: its middle on the lattice)
        for (int k = k0; k <= k1; ++k) {
            float3 q = c.c;
            (&q.x)[c.axis] = o + k * step;
            p.voxels.push_back(q);
            p.conn.push_back(c.bar ? CONN_BAR : CONN_BARHOLE);
            p.vaxis.push_back((uint8_t)c.axis);
        }
    }
}

// the pin hole voxels on one line (one axis, 0.5 cm apart at most) become the middles of its holes (one per 0.8 cm, the
// width of a Technic hole); a lone voxel stays as it is (axis unknown)
void Library::mergePinHoles(Part& p) {
    p.vaxis.assign(p.voxels.size(), 255);
    std::vector<size_t> idx;
    for (size_t i = 0; i < p.voxels.size(); ++i) if (p.conn[i] == CONN_PINHOLE) idx.push_back(i);
    if (idx.size() < 2) return;
    std::vector<bool> used(idx.size(), false);
    std::vector<float3> outV;
    std::vector<uint8_t> outA;
    for (size_t a = 0; a < idx.size(); ++a) {
        if (used[a]) continue;
        std::vector<size_t> line{a};
        used[a] = true;
        int axis = -1;
        for (bool grow = true; grow;) {
            grow = false;
            for (size_t b = 0; b < idx.size() && !grow; ++b) {
                if (used[b]) continue;
                for (size_t c : line) {
                    const float3 pb = p.voxels[idx[b]], pc = p.voxels[idx[c]];
                    const float d[3] = {std::fabs(pb.x - pc.x), std::fabs(pb.y - pc.y), std::fabs(pb.z - pc.z)};
                    int nd = 0, kk = -1;
                    for (int j = 0; j < 3; ++j) if (d[j] > 0.02f) { ++nd; kk = j; }
                    if (nd != 1 || d[kk] > 0.5f || (axis >= 0 && kk != axis)) continue;
                    axis = kk;
                    line.push_back(b);
                    used[b] = true;
                    grow = true;
                    break;
                }
            }
        }
        if (axis < 0) { outV.push_back(p.voxels[idx[a]]); outA.push_back(255); continue; }
        float lo = 1e30f, hi = -1e30f;
        for (size_t i : line) { const float v = (&p.voxels[idx[i]].x)[axis]; lo = std::min(lo, v); hi = std::max(hi, v); }
        const float len = hi - lo;
        const int n = std::max(1, (int)std::lround(len / 0.8f));
        for (int k = 0; k < n; ++k) {
            float3 q = p.voxels[idx[line[0]]];
            (&q.x)[axis] = n == 1 ? (lo + hi) * 0.5f : lo + len / n * (k + 0.5f);
            outV.push_back(q);
            outA.push_back((uint8_t)axis);
        }
    }
    std::vector<float3> v;
    std::vector<uint8_t> c, ax;
    for (size_t i = 0; i < p.voxels.size(); ++i)
        if (p.conn[i] != CONN_PINHOLE) { v.push_back(p.voxels[i]); c.push_back(p.conn[i]); ax.push_back(255); }
    for (size_t i = 0; i < outV.size(); ++i) { v.push_back(outV[i]); c.push_back(CONN_PINHOLE); ax.push_back(outA[i]); }
    p.voxels.swap(v);
    p.conn.swap(c);
    p.vaxis.swap(ax);
}

static void finishMesh(Part& p) {
    p.mesh.bounds(p.bmin, p.bmax);
    p.loaded = !p.mesh.indices.empty();
}

// The real colours of each part (tools/brickit/part_colors.py): "name code code ..." per line
static void loadPartColors(const std::wstring& path, std::unordered_map<std::string, std::vector<int>>& out) {
    std::vector<uint8_t> t;
    out.clear();
    if (!readFile(path, t)) return;
    size_t i = 0;
    while (i < t.size()) {
        size_t e = i;
        while (e < t.size() && t[e] != '\n') ++e;
        if (e > i && t[i] != '#') {
            size_t sp = i;
            while (sp < e && t[sp] != ' ') ++sp;
            std::string name((const char*)&t[i], sp - i);
            std::vector<int>& v = out[name];
            int x = 0;
            bool any = false;
            for (size_t k = sp; k <= e; ++k) {
                if (k < e && t[k] >= '0' && t[k] <= '9') { x = x * 10 + (t[k] - '0'); any = true; }
                else { if (any) v.push_back(x); x = 0; any = false; }
            }
        }
        i = e + 1;
    }
}

const std::vector<int>* Library::colorsOf(int part) const {
    if (part < 0 || part >= (int)parts.size() || m_partColors.empty()) return nullptr;
    std::string n = parts[part].name;
    for (auto& c : n) c = (char)tolower((unsigned char)c);
    auto it = m_partColors.find(n);
    if (it == m_partColors.end()) {   // a mould letter the table does not know (3062 for 3062b...)
        std::string base = n;
        while (!base.empty() && base.back() >= 'a' && base.back() <= 'z') base.pop_back();
        if (base != n) it = m_partColors.find(base);
        if (it == m_partColors.end()) for (char m : std::string("abcd")) { it = m_partColors.find(base + m); if (it != m_partColors.end()) break; }
    }
    return it == m_partColors.end() ? nullptr : &it->second;
}

bool Library::hasColorTable(int part) const { return colorsOf(part) != nullptr; }

bool Library::colorExists(int part, int paletteIndex) const {
    const std::vector<int>* v = colorsOf(part);
    if (!v || paletteIndex < 0 || paletteIndex >= (int)palette.size()) return true;
    return std::binary_search(v->begin(), v->end(), palette[paletteIndex].id);
}

std::wstring brickitDataDir() { return plat::dataDir(); }

std::vector<std::wstring> legacyDataDirs() {
    std::vector<std::wstring> v;
#ifdef _WIN32
    PWSTR la = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &la)) && la) {
        const std::wstring base(la);
        v.push_back(base + L"\\BrickIt");
        WIN32_FIND_DATAW fd;   // (the private AppData of the Claude app, where the earlier builds wrote)
        HANDLE h = FindFirstFileW((base + L"\\Packages\\Claude_*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do v.push_back(base + L"\\Packages\\" + fd.cFileName + L"\\LocalCache\\Local\\BrickIt");
            while (FindNextFileW(h, &fd));
            FindClose(h);
        }
    }
    if (la) CoTaskMemFree(la);
#endif
    return v;
}

std::wstring fullLibraryDir(const std::wstring& assets) {
    auto has = [](const std::wstring& d) { return plat::fileExists(d + L"\\index.json"); };
    if (has(assets + L"\\full")) return assets + L"\\full";
    const std::wstring d = brickitDataDir();
    if (!d.empty() && has(d + L"\\full")) return d + L"\\full";
    for (const std::wstring& o : legacyDataDirs())
        if (has(o + L"\\full")) return o + L"\\full";
    return L"";
}

bool Library::load(const std::wstring& dir, std::string* error) {
    m_dir = dir;
    loadPartColors(dir + L"\\part_colors.txt", m_partColors);
    loadHinges(dir + L"\\hinges.json");
    loadClipBars(dir + L"\\clipbars.json");
    loadRims(dir + L"\\rims.json");
    parts.clear();
    palette.clear();
    m_byName.clear();
    std::vector<uint8_t> text, bin;
    if (!readFile(dir + L"\\base.json", text) || !readFile(dir + L"\\base.bin", bin))
        return fail(error, "assets/brickit/base.json or base.bin missing (tools/brickit/extract_base.py)");
    Json lib;
    if (!Json::parse(std::string(text.begin(), text.end()), lib)) return fail(error, "base.json: bad JSON");
    for (const Json& c : lib["palette"].a) {
        Color col;
        col.id = (int)c["id"].num();
        col.name = c["name"].str();
        col.srgb = float3((float)c["rgb"][0].num() / 255.0f, (float)c["rgb"][1].num() / 255.0f, (float)c["rgb"][2].num() / 255.0f);
        col.group = c["group"].str("standard");
        palette.push_back(col);
    }
    for (const Json& j : lib["parts"].a) {
        Part p;
        p.name = j["name"].str();
        p.base = true;
        readMeta(j, p);
        size_t vo = (size_t)j["vertexOffset"].num(), vc = (size_t)j["vertexCount"].num();
        size_t io = (size_t)j["indexOffset"].num(), ic = (size_t)j["indexCount"].num();
        if (vo + vc * 24 <= bin.size() && io + ic * 4 <= bin.size()) {
            const float* v = (const float*)(bin.data() + vo);
            p.mesh.vertices.resize(vc);
            for (size_t i = 0; i < vc; ++i)
                p.mesh.vertices[i] = {float3(v[i * 6], v[i * 6 + 1], v[i * 6 + 2]), float3(v[i * 6 + 3], v[i * 6 + 4], v[i * 6 + 5]), {0, 0}};
            p.mesh.indices.resize(ic);
            memcpy(p.mesh.indices.data(), bin.data() + io, ic * 4);
        }
        finishMesh(p);
        m_byName[p.name] = (int)parts.size();
        parts.push_back(std::move(p));
    }

    // Technic index (optional: the base set works alone)
    if (readFile(dir + L"\\technic\\index.json", text)) {
        Json idx;
        if (Json::parse(std::string(text.begin(), text.end()), idx)) {
            packCount = (int)idx["packs"].a.size();
            m_packLoaded.assign(packCount, false);
            m_packFile.clear();
            for (int i = 0; i < packCount; ++i) { wchar_t nm[64]; swprintf_s(nm, L"\\technic\\g%d.wasm", i); m_packFile.push_back(dir + nm); }
            for (const Json& j : idx["parts"].a) {
                std::string name = j["name"].str();
                if (m_byName.count(name)) continue;
                Part p;
                p.name = name;
                p.pack = (int)j["pack"].num(-1);
                readMeta(j, p);
                if (p.category.empty()) p.category = "Technic";
                m_byName[p.name] = (int)parts.size();
                parts.push_back(std::move(p));
            }
        }
    }
    technicPacks = packCount;
    // the whole official LDraw library (tools/brickit/build_full.mjs, optional): its parts load pack by pack, on demand;
    // next to the exe (assets\\brickit\\full) or, out of the synced folders, in %LOCALAPPDATA%\\BrickIt\\full
    fullDir = fullLibraryDir(dir);
    m_alias.clear();
    if (!fullDir.empty()) {
        std::vector<uint8_t> at;
        if (readFile(fullDir + L"\\aliases.txt", at)) {
            std::string s(at.begin(), at.end());
            size_t i = 0;
            while (i < s.size()) {
                size_t e = s.find('\n', i);
                if (e == std::string::npos) e = s.size();
                if (s[i] != '#') {
                    const size_t sp = s.find(' ', i);
                    if (sp != std::string::npos && sp < e) m_alias[s.substr(i, sp - i)] = s.substr(sp + 1, e - sp - 1);
                }
                i = e + 1;
            }
        }
    }
    if (!fullDir.empty() && readFile(fullDir + L"\\index.json", text)) {
        Json idx;
        if (Json::parse(std::string(text.begin(), text.end()), idx)) {
            const int first = packCount, n = (int)idx["packs"].a.size();
            for (const Json& pk : idx["packs"].a) {
                wchar_t nm[64];
                swprintf_s(nm, L"\\f%d.bin", (int)pk["no"].num());
                m_packFile.push_back(fullDir + nm);
            }
            packCount += n;
            m_packLoaded.resize(packCount, false);
            for (const Json& j : idx["parts"].a) {
                std::string name = j["name"].str();
                if (m_byName.count(name)) continue;
                Part p;
                p.name = name;
                p.pack = first + (int)j["pack"].num(-1);
                readMeta(j, p);
                if (p.category.empty()) p.category = "Autre";
                m_byName[p.name] = (int)parts.size();
                parts.push_back(std::move(p));
            }
        }
    }
    if (!fullDir.empty() && readFile(fullDir + L"_hd\\index.json", text)) {   // the HD set: its packs, the parts it has
        Json idx;
        if (Json::parse(std::string(text.begin(), text.end()), idx)) {
            const int first = packCount, n = (int)idx["packs"].a.size();
            for (const Json& pk : idx["packs"].a) {
                wchar_t nm[64];
                swprintf_s(nm, L"_hd\\f%d.bin", (int)pk["no"].num());
                m_packFile.push_back(fullDir + nm);
            }
            packCount += n;
            m_packLoaded.resize(packCount, false);
            for (const Json& j : idx["parts"].a) {
                auto it = m_byName.find(j["name"].str());
                if (it == m_byName.end()) continue;
                parts[it->second].hdPack = first + (int)j["pack"].num(-1);
                hasHd = true;
            }
        }
    }
    if (!fullDir.empty() && readFile(fullDir + L"\\conn_status.json", text)) {   // where the connectors of every part come from
        Json st;
        if (Json::parse(std::string(text.begin(), text.end()), st))
            for (const auto& [id, v] : st.o) {
                int i = find(id);
                if (i < 0) i = find(id + ".dat");
                if (i < 0) continue;
                const std::string t = v.str();
                Part& p = parts[i];
                p.connAuto = t == "shadow" ? 1 : t == "auto" ? 2 : t == "old" ? 5 : t == "fail" ? 3 : 0;   // (5: the locators of the old BrickIt, Maya)
                p.connOld = t == "old";
                p.connSrc = p.connAuto;
            }
    }
    return true;
}

void Library::unloadPack(int no) {
    if (no < 0 || no >= packCount || !m_packLoaded[no]) return;
    for (Part& p : parts)
        if (p.pack == no && p.loaded) { p.mesh = decltype(p.mesh)(); p.loaded = false; }
    m_packLoaded[no] = false;
}

bool Library::loadPack(int no, std::string* error) {
    crumb("Bibliothèque : chargement du pack %d", no);
    if (no < 0 || no >= packCount) return fail(error, "bad pack number");
    if (m_packLoaded[no]) return true;
    m_packLoaded[no] = true;   // tried once
    std::vector<uint8_t> z, raw;
    if (no >= (int)m_packFile.size() || !readFile(m_packFile[no], z)) return fail(error, "pack missing");
    if (!vp3d::inflateZlibStream(z.data(), z.size(), raw, z.size() * 3) || raw.size() < 4) return fail(error, "technic pack: bad data");
    uint32_t jl;
    memcpy(&jl, raw.data(), 4);
    if (4 + (size_t)jl > raw.size()) return fail(error, "technic pack: bad header");
    Json metas;
    if (!Json::parse(std::string((const char*)raw.data() + 4, jl), metas)) return fail(error, "technic pack: bad JSON");
    const uint8_t* data = raw.data() + 4 + jl;
    const size_t dataSize = raw.size() - 4 - jl;
    for (const Json& m : metas.a) {
        auto it = m_byName.find(m["name"].str());
        if (it == m_byName.end()) continue;
        Part& p = parts[it->second];
        if (p.loaded) continue;
        readMeta(m, p);
        applyVoxEdit(p);   // (the voxels placed by hand)
        applyHinges(p);    // (the hinge axes of LDCad)
        applyClipBars(p);  // (its bars and clips, LDCad)
        const Json& q = m["q"];
        size_t off = (size_t)q["off"].num(), vc = (size_t)q["vc"].num(), ic = (size_t)q["ic"].num();
        bool big = q["big"].type == Json::Bool && q["big"].b;
        float mn[3], sc[3];
        for (int k = 0; k < 3; ++k) { mn[k] = (float)q["mn"][k].num(); sc[k] = (float)q["sc"][k].num(); }
        size_t pb = (vc * 6 + 3) / 4 * 4;
        const size_t ib4 = (ic * (big ? 4 : 2) + 3) / 4 * 4;
        const bool printed = q["col"].type == Json::Bool && q["col"].b;   // the full library: a colour per vertex
        size_t end = off + pb + vc * 4 + (printed ? ib4 + vc * 4 : ic * (big ? 4 : 2));
        if (end > dataSize) continue;
        const uint16_t* pos = (const uint16_t*)(data + off);
        const int8_t* nrm = (const int8_t*)(data + off + pb);
        p.mesh.vertices.resize(vc);
        for (size_t i = 0; i < vc; ++i) {
            float3 n(nrm[i * 4] / 127.0f, nrm[i * 4 + 1] / 127.0f, nrm[i * 4 + 2] / 127.0f);
            float l = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
            n = l > 0 ? n * (1.0f / l) : float3(0, 1, 0);
            p.mesh.vertices[i] = {float3(mn[0] + pos[i * 3] * sc[0], mn[1] + pos[i * 3 + 1] * sc[1], mn[2] + pos[i * 3 + 2] * sc[2]), n, {0, 0}};
        }
        p.mesh.indices.resize(ic);
        const uint8_t* ib = data + off + pb + vc * 4;
        if (big) memcpy(p.mesh.indices.data(), ib, ic * 4);
        else
            for (size_t i = 0; i < ic; ++i) p.mesh.indices[i] = ((const uint16_t*)ib)[i];
        // the print: its colour in the uv (x = 0xRRGGBB, y = 1; the brick materials read it, MAT_FLAG_VCOLOR)
        p.printed = printed;
        if (printed) {
            const uint32_t* col = (const uint32_t*)(data + off + pb + vc * 4 + ib4);
            for (size_t i = 0; i < vc; ++i)
                if (col[i] != 0xffffffffu) p.mesh.vertices[i].uv = {(float)(col[i] & 0xffffffu), 1.0f};
        }
        finishMesh(p);
    }
    return true;
}

bool Library::loadAll(std::string* error) {
    bool ok = true;
    for (int i = 0; i < technicPacks; ++i) ok &= loadPack(i, error);
    return ok;
}

int Library::find(const std::string& name) const {
    auto it = m_byName.find(name);
    if (it != m_byName.end()) return it->second;
    std::string n = name;   // LDraw models: any case, aliases and moved parts
    for (auto& c : n) c = (char)tolower((unsigned char)c);
    it = m_byName.find(n);
    if (it != m_byName.end()) return it->second;
    for (int hop = 0; hop < 4; ++hop) {
        auto a = m_alias.find(n);
        if (a == m_alias.end()) break;
        n = a->second;
        it = m_byName.find(n);
        if (it != m_byName.end()) return it->second;
    }
    return -1;
}

// HD on / off: the parts that have an HD mesh take it from their HD pack (or back from the normal one); their meshes are
// let go, loaded again when asked (the base parts keep their normal mesh aside)
void Library::setHighPoly(bool on) {
    if (on == highPoly) return;
    highPoly = on;
    for (Part& p : parts) {
        if (p.hdPack < 0) continue;
        if (on) {
            if (p.pack == p.hdPack) continue;
            if (p.pack < 0 && p.loaded && !p.sdSaved) { p.sdMesh = p.mesh; p.sdSaved = true; }
            p.sdPack = p.pack;
            p.pack = p.hdPack;
        } else {
            if (p.pack != p.hdPack) continue;
            p.pack = p.sdPack;
        }
        p.mesh = vp3d::MeshData();
        p.loaded = false;
        if (!on && p.pack < 0 && p.sdSaved) { p.mesh = p.sdMesh; finishMesh(p); }
    }
    std::fill(m_packLoaded.begin(), m_packLoaded.end(), false);
}

Part* Library::get(const std::string& name) {
    int i = find(name);
    if (i < 0) return nullptr;
    Part& p = parts[i];
    if (!p.loaded && p.pack >= 0) loadPack(p.pack);
    return p.loaded ? &p : nullptr;
}

} // namespace brickit
