#include "ArchMesh.h"
#include "ArchJoinery.h"
#include "ArchLight.h"
#include "ArchPool.h"
#include "ArchRoof.h"
#include "ArchStair.h"
#include "ArchTextures.h"
#include "vp3d/MeshGen.h"
#include "vp3d/shaders/Shared.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace archviz {

using namespace vp3d;

static float3 lin(int hex) {
    return float3(srgbToLinear(((hex >> 16) & 255) / 255.0f), srgbToLinear(((hex >> 8) & 255) / 255.0f), srgbToLinear((hex & 255) / 255.0f));
}

// quad with its corners turned to face n (whatever order they come in)
static void quad(MeshData& m, float3 a, float3 b, float3 c, float3 d, float3 n) {
    if (dot(cross(b - a, c - a), n) < 0) std::swap(b, d);
    m.addQuad(a, b, c, d, n);
}

// A box in the frame of a wall: s along the axis (from a), o along the left normal, z up (above the floor at elev).
struct Frame {
    float2 a, u, n;
    float elev;
    float3 P(float s, float o, float z) const { return world(a + u * s + n * o, elev + z); }
    float3 U() const { return world(u, 0) - world(float2(0, 0), 0); }
    float3 N() const { return world(n, 0) - world(float2(0, 0), 0); }
};

static void box(MeshData& m, const Frame& f, float s0, float s1, float o0, float o1, float z0, float z1) {
    const float3 U = f.U(), N = f.N(), Y(0, 1, 0);
    quad(m, f.P(s0, o1, z0), f.P(s1, o1, z0), f.P(s1, o1, z1), f.P(s0, o1, z1), N);
    quad(m, f.P(s0, o0, z0), f.P(s1, o0, z0), f.P(s1, o0, z1), f.P(s0, o0, z1), -N);
    quad(m, f.P(s0, o0, z1), f.P(s1, o0, z1), f.P(s1, o1, z1), f.P(s0, o1, z1), Y);
    quad(m, f.P(s0, o0, z0), f.P(s1, o0, z0), f.P(s1, o1, z0), f.P(s0, o1, z0), -Y);
    quad(m, f.P(s0, o0, z0), f.P(s0, o1, z0), f.P(s0, o1, z1), f.P(s0, o0, z1), -U);
    quad(m, f.P(s1, o0, z0), f.P(s1, o1, z0), f.P(s1, o1, z1), f.P(s1, o0, z1), U);
}

// A piece of wall between two cuts: each side has its own start / end (mitred ends), z0..z1. Its two faces go to mL / mR
// (their finish), the top, the bottom and the ends to m.
static void wallPiece(MeshData& m, MeshData& mL, MeshData& mR, const Frame& f, float t, float sl0, float sr0, float sl1, float sr1, float z0, float z1) {
    const float3 Y(0, 1, 0), N = f.N();
    const float3 L0b = f.P(sl0, t, z0), L1b = f.P(sl1, t, z0), L0t = f.P(sl0, t, z1), L1t = f.P(sl1, t, z1);
    const float3 R0b = f.P(sr0, -t, z0), R1b = f.P(sr1, -t, z0), R0t = f.P(sr0, -t, z1), R1t = f.P(sr1, -t, z1);
    quad(mL, L0b, L1b, L1t, L0t, N);
    quad(mR, R0b, R1b, R1t, R0t, -N);
    quad(m, L0t, L1t, R1t, R0t, Y);
    if (z0 > 0.001f) quad(m, L0b, L1b, R1b, R0b, -Y);
    // end caps (slanted when mitred): normal away from the piece
    auto cap = [&](float3 a, float3 b, float3 c, float3 d, float3 out) {
        const float3 e = b - a;
        float3 n = normalize(cross(e, Y));
        if (dot(n, out) < 0) n = -n;
        quad(m, a, b, c, d, n);
    };
    cap(L0b, R0b, R0t, L0t, -f.U());
    cap(L1b, R1b, R1t, L1t, f.U());
}

// Texture coordinates in metres / the size of one repeat: a face of a wall (along its axis, up from its floor), a floor
// (the plan turned by angle degrees), the ground (the plan).
static void uvWall(MeshData& m, const Frame& f, float metres, bool mirror) {
    const float3 o = f.P(0, 0, 0), U = f.U();
    const float k = 1.0f / std::max(0.01f, metres);
    for (Vertex& v : m.vertices) {
        const float s = dot(v.pos - o, U);
        v.uv = float2((mirror ? -s : s) * k, -(v.pos.y - o.y) * k);
    }
}
static void uvPlan(MeshData& m, float metres, float angleDeg, uint32_t from = 0) {
    const float a = angleDeg * 3.14159265f / 180.0f, c = std::cos(a), s = std::sin(a), k = 1.0f / std::max(0.01f, metres);
    for (size_t i = from; i < m.vertices.size(); ++i) {
        Vertex& v = m.vertices[i];
        const float x = v.pos.x, y = -v.pos.z;   // the plan
        v.uv = float2((x * c + y * s) * k, (-x * s + y * c) * k);
    }
}

static void floorPrism(MeshData& m,const std::vector<float2>& poly, float y0, float y1) {
    std::vector<int> tris;
    triangulate(poly, tris);
    const uint32_t base = (uint32_t)m.vertices.size();
    for (const float2& p : poly) m.vertices.push_back({world(p, y1), float3(0, 1, 0), float2(p.x, p.y)});
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {   // plan CCW -> world (z = -y) turns it: wind for +Y
        const float3 a = m.vertices[base + tris[i]].pos, b = m.vertices[base + tris[i + 1]].pos, c = m.vertices[base + tris[i + 2]].pos;
        if (dot(cross(b - a, c - a), float3(0, 1, 0)) >= 0) m.addTri(base + tris[i], base + tris[i + 1], base + tris[i + 2]);
        else m.addTri(base + tris[i], base + tris[i + 2], base + tris[i + 1]);
    }
    if (y1 - y0 > 0.001f)
        for (size_t i = 0; i < poly.size(); ++i) {
            const float2 a = poly[i], b = poly[(i + 1) % poly.size()];
            const float2 n2 = -perp(norm2(b - a));   // CCW polygon: outside is to the right
            quad(m, world(a, y0), world(b, y0), world(b, y1), world(a, y1), world(n2, 0) - world(float2(0, 0), 0));
        }
}

// A floor slab with a hole (the opening of a stair from the level below): the hole joined to the outline by a bridge
// (a weakly simple polygon for the ear clipping); without a usable bridge, the slab without its hole.
static void floorPrismHole(MeshData& m, const std::vector<float2>& poly, std::vector<float2> hole, float y0, float y1) {
    if (hole.size() < 3) { floorPrism(m, poly, y0, y1); return; }
    if (polyArea(hole) > 0) std::reverse(hole.begin(), hole.end());   // clockwise inside the counter-clockwise outline
    size_t bi = 0, bj = 0;
    float bd = 1e30f;
    for (size_t i = 0; i < poly.size(); ++i)
        for (size_t j = 0; j < hole.size(); ++j) { const float d = len2(poly[i] - hole[j]); if (d < bd) { bd = d; bi = i; bj = j; } }
    std::vector<float2> P;
    for (size_t k = 0; k <= bi; ++k) P.push_back(poly[k]);
    for (size_t t = 0; t <= hole.size(); ++t) P.push_back(hole[(bj + t) % hole.size()]);
    P.push_back(poly[bi]);
    for (size_t k = bi + 1; k < poly.size(); ++k) P.push_back(poly[k]);
    std::vector<int> tris;
    triangulate(P, tris);
    if (tris.size() < 3 * (poly.size() + hole.size() - 2)) { floorPrism(m, poly, y0, y1); return; }
    const uint32_t base = (uint32_t)m.vertices.size();
    for (const float2& p : P) m.vertices.push_back({world(p, y1), float3(0, 1, 0), float2(p.x, p.y)});
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        const float3 a = m.vertices[base + tris[i]].pos, b = m.vertices[base + tris[i + 1]].pos, c = m.vertices[base + tris[i + 2]].pos;
        if (dot(cross(b - a, c - a), float3(0, 1, 0)) >= 0) m.addTri(base + tris[i], base + tris[i + 1], base + tris[i + 2]);
        else m.addTri(base + tris[i], base + tris[i + 2], base + tris[i + 1]);
    }
    if (y1 - y0 > 0.001f)
        for (const std::vector<float2>* ring : std::array<const std::vector<float2>*, 2>{&poly, &hole})
            for (size_t i = 0; i < ring->size(); ++i) {
                const float2 a = (*ring)[i], b = (*ring)[(i + 1) % ring->size()];
                const float2 n2 = -perp(norm2(b - a));
                quad(m, world(a, y0), world(b, y0), world(b, y1), world(a, y1), world(n2, 0) - world(float2(0, 0), 0));
            }
}

// The ground: a square of side s at the height 0 with holes (the pools), each joined to the outline by a bridge (a
// weakly simple polygon for the ear clipping), the holes taken from the right so that the bridges do not cross.
static MeshData groundWithHoles(float s, std::vector<std::vector<float2>> holes) {
    const float h = s * 0.5f;
    std::vector<float2> P = {{-h, -h}, {h, -h}, {h, h}, {-h, h}};
    std::sort(holes.begin(), holes.end(), [](const std::vector<float2>& a, const std::vector<float2>& b) {
        float ma = -1e9f, mb = -1e9f;
        for (const float2& p : a) ma = std::max(ma, p.x);
        for (const float2& p : b) mb = std::max(mb, p.x);
        return ma > mb;
    });
    for (std::vector<float2> hole : holes) {
        if (hole.size() < 3) continue;
        if (polyArea(hole) > 0) std::reverse(hole.begin(), hole.end());   // clockwise
        size_t hj = 0;   // its rightmost point, bridged to the nearest point of the outline on its right
        for (size_t j = 1; j < hole.size(); ++j) if (hole[j].x > hole[hj].x) hj = j;
        size_t bi = 0;
        float bd = 1e30f;
        for (size_t i = 0; i < P.size(); ++i) {
            if (P[i].x < hole[hj].x) continue;
            const float d = len2(P[i] - hole[hj]);
            if (d < bd) { bd = d; bi = i; }
        }
        std::vector<float2> Q;
        for (size_t k = 0; k <= bi; ++k) Q.push_back(P[k]);
        for (size_t t = 0; t <= hole.size(); ++t) Q.push_back(hole[(hj + t) % hole.size()]);
        Q.push_back(P[bi]);
        for (size_t k = bi + 1; k < P.size(); ++k) Q.push_back(P[k]);
        P.swap(Q);
    }
    MeshData m;
    std::vector<int> tris;
    triangulate(P, tris);
    if (tris.size() < 3) return makePlane(s);
    for (const float2& p : P) m.vertices.push_back({world(p, 0), float3(0, 1, 0), float2(p.x, p.y)});
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        const float3 a = m.vertices[tris[i]].pos, b = m.vertices[tris[i + 1]].pos, c = m.vertices[tris[i + 2]].pos;
        if (dot(cross(b - a, c - a), float3(0, 1, 0)) >= 0) m.addTri(tris[i], tris[i + 1], tris[i + 2]);
        else m.addTri(tris[i], tris[i + 2], tris[i + 1]);
    }
    return m;
}

void buildScene(const Building& B, Scene& scene, const BuildOptions& o, SceneMap& map) {
    // everything of the building is rebuilt; the assets (head of the meshes / materials, the textures) stay
    scene.objects.clear();
    scene.meshes.resize(std::min((size_t)map.keepMeshes, scene.meshes.size()));
    scene.meshNames.resize(scene.meshes.size());
    scene.materials.resize(std::min((size_t)map.keepMaterials, scene.materials.size()));
    scene.lods.clear();
    ++scene.geometryVersion;
    scene.unitsPerMeter = 1.0f;

    auto mat = [&](const char* name, int hex, float rough, float bevel = 0.0f) {
        Material m;
        m.name = name; m.baseColor = lin(hex); m.roughness = rough; m.bevelRadius = bevel;
        return scene.addMaterial(m);
    };
    Material g;
    g.name = "Ground"; g.baseColor = lin(0xdfe3e8); g.roughness = 0.9f; g.flags = MAT_FLAG_GRID;
    const int mGround = scene.addMaterial(g);
    const int mWall = mat("Plaster", 0xeeebe4, 0.85f);
    const int mWallSel = mat("Plaster selected", 0xb9cdf5, 0.85f);
    map.mWallHover = mat("Plaster hovered", 0xd9e4fa, 0.85f);
    const int mFrame = mat("Alu anthracite", 0x3a4250, 0.35f, 0.004f);
    const int mFrameSel = mat("Frame selected", 0x7fa2ff, 0.35f, 0.004f);   // (a light accent: the handles show the selection)
    const int mDoor = mat("Oak door", 0xb88c5e, 0.55f, 0.004f);
    const int mSlab = mat("Slab", 0xd2d2ce, 0.85f);
    Material gl;
    gl.name = "Glass"; gl.baseColor = float3(0.95f, 0.97f, 0.98f); gl.roughness = 0.0f; gl.transmission = 1.0f;
    gl.ior = 1.5f; gl.flags = MAT_FLAG_THIN;
    const int mGlass = scene.addMaterial(gl);
    // joinery: the frames per finish, the panels of the doors, the handles
    const int mFin[kFinishCount] = {mFrame, mat("PVC white", 0xeeeeea, 0.4f, 0.003f), mat("Oak joinery", 0xb88c5e, 0.5f, 0.003f), mat("Steel black", 0x24262a, 0.32f, 0.003f)};
    const int mPanel[kFinishCount] = {mFrame, mFin[1], mDoor, mFin[3]};
    Material hm;
    hm.name = "Handle steel"; hm.baseColor = lin(0xc9c9c6); hm.roughness = 0.22f; hm.metallic = 1.0f;
    const int mHandle = scene.addMaterial(hm);
    hm.name = "Handle black"; hm.baseColor = lin(0x1b1c1e); hm.roughness = 0.35f; hm.metallic = 0.6f;
    const int mHandleBlack = scene.addMaterial(hm);

    // The finishes (walls, floors, ground): one material per finish and colour, made when first used. A texture finish
    // is the texture tinted by the colour (white by default); without room for its texture, a plain colour close to it.
    struct Finish { const char* name; int tex; uint32_t tint, plain; float rough; };
    static const Finish wallFin[kWallFinishCount] = {
        {"Paint", -1, 0xeeebe4, 0xeeebe4, 0.85f}, {"Wall tiles", kTexTiles, 0xf4f4f0, 0xe8e8e4, 0.18f},
        {"Brick", kTexBrick, 0xffffff, 0x9a5a44, 0.85f}, {"Wood cladding", kTexCladding, 0xffffff, 0xa57c55, 0.6f},
        {"Wall concrete", kTexConcrete, 0xf2f2f0, 0xa8a8a4, 0.8f}};
    static const Finish floorFin[kFloorCount] = {
        {"Oak parquet", kTexParquet, 0xffffff, 0xc9a479, 0.42f}, {"Floor tiles", kTexTiles, 0xdedad2, 0xdedad2, 0.22f},
        {"Floor concrete", kTexConcrete, 0xf0f0ee, 0xb8b8b4, 0.7f}, {"Carpet", kTexCarpet, 0x8d9096, 0x8d9096, 0.95f}};
    static const Finish groundFin[kGroundCount] = {
        {"Ground", -1, 0, 0, 0.9f}, {"Grass", kTexGrass, 0xffffff, 0x4f7a3a, 0.95f},
        {"Gravel", kTexGravel, 0xffffff, 0x9c958a, 0.9f}, {"Paving", kTexPaving, 0xffffff, 0xa9a59e, 0.75f}};
    std::vector<std::pair<uint64_t, int>> finCache;
    auto finishMat = [&](int group, int kind, const Finish& F, uint32_t color) {
        const uint64_t key = ((uint64_t)group << 40) | ((uint64_t)kind << 32) | color;
        for (const auto& p : finCache) if (p.first == key) return p.second;
        Material m;
        m.name = F.name; m.roughness = F.rough;
        const int tex = F.tex >= 0 ? buildTexture(scene, F.tex) : -1;
        m.baseColorTex = tex;
        m.baseColor = lin((int)(color ? color : tex >= 0 ? F.tint : F.plain));
        const int id = scene.addMaterial(m);
        finCache.push_back({key, id});
        return id;
    };
    auto append = [](MeshData& to, const MeshData& from) {
        const uint32_t base = (uint32_t)to.vertices.size();
        to.vertices.insert(to.vertices.end(), from.vertices.begin(), from.vertices.end());
        for (uint32_t i : from.indices) to.indices.push_back(base + i);
    };

    std::vector<PoolGeom> pg;   // the pools (their holes cut the ground)
    Object go;
    go.name = "Ground"; go.part = "GROUND";
    {
        const int gk = std::clamp(B.ground, 0, kGroundCount - 1);
        std::vector<std::vector<float2>> holes;
        pg.resize(B.pools.size());
        for (size_t i = 0; i < B.pools.size(); ++i)
            if (B.pools[i].alive && B.pools[i].level == 0) { buildPool(B, B.pools[i], pg[i]); holes.push_back(pg[i].hole); }
        MeshData gm = holes.empty() ? makePlane(400.0f) : groundWithHoles(400.0f, holes);
        if (gk == kGroundPlain) go.material = mGround;
        else {
            uvPlan(gm, buildTexMetres(groundFin[gk].tex), 0);
            go.material = finishMat(2, gk, groundFin[gk], 0);
        }
        go.mesh = scene.addMesh("ground", std::move(gm));
    }
    go.selectable = false;
    map.ground = scene.addObject(go);
    // the pools: coping, terrace, stone of the feature, lining, water, falling water, foam
    map.poolObject.assign(B.pools.size(), -1);
    map.poolMaterial.assign(B.pools.size(), 0);
    if (!B.pools.empty()) {
        auto texMat = [&](const char* name, int tex, uint32_t tint, float rough, float bevel = 0.0f) {
            Material m;
            m.name = name; m.roughness = rough; m.bevelRadius = bevel;
            m.baseColorTex = buildTexture(scene, tex);
            m.baseColor = lin((int)tint);
            return scene.addMaterial(m);
        };
        static const uint32_t stoneTint[kPoolStoneCount] = {0xd6c9b3, 0x55585c, 0xcdb48a};
        static const float stoneRough[kPoolStoneCount] = {0.62f, 0.5f, 0.7f};
        Material w;
        w.name = "Pool water"; w.baseColor = lin(0x9ed6e2); w.roughness = 0.015f; w.transmission = 1.0f; w.ior = 1.33f;
        const int mWater = scene.addMaterial(w);
        w.name = "Falling water"; w.baseColor = lin(0xf6fcfc); w.roughness = 0.03f; w.transmission = 0.88f; w.flags = MAT_FLAG_THIN;
        const int mSheet = scene.addMaterial(w);
        w.name = "Foam"; w.baseColor = lin(0xffffff); w.roughness = 0.28f; w.transmission = 0.72f;
        const int mFoam = scene.addMaterial(w);
        map.mPoolSel = mat("Pool selected", 0x9db6ff, 0.6f, 0.008f);
        for (size_t i = 0; i < B.pools.size(); ++i) {
            const Pool& p = B.pools[i];
            PoolGeom& G = pg[i];
            if (!p.alive || p.level != 0 || p.level > o.activeLevel) continue;
            const int st = std::clamp(p.stone, 0, kPoolStoneCount - 1);
            const int mCoping = texMat("Coping", kTexStone, stoneTint[st], stoneRough[st], 0.008f);
            const int mStone = texMat("Pool stone", kTexStone, stoneTint[st], stoneRough[st], 0.004f);
            const int mLining = p.lining == 1 ? texMat("Pool mosaic", kTexTiles, 0xcde8ee, 0.15f) : texMat("Pool lining", kTexStone, 0xd9d8cf, 0.55f);
            auto add = [&](const char* nm, MeshData& m, int mt) {
                if (m.vertices.empty()) return -1;
                Object ob;
                ob.name = std::string("Pool ") + std::to_string(i) + " " + nm;
                ob.part = "POOL";
                ob.mesh = scene.addMesh(ob.name, std::move(m));
                ob.material = mt;
                return scene.addObject(ob);
            };
            map.poolMaterial[i] = mCoping;
            map.poolObject[i] = add("coping", G.coping, (int)i == o.selectedPool ? map.mPoolSel : mCoping);
            add("terrace", G.terrace, mStone);
            add("stone", G.stone, mStone);
            add("lining", G.shell, mLining);
            add("water", G.water, mWater);
            add("falling water", G.sheet, mSheet);
            add("foam", G.foam, mFoam);
        }
    }

    map.wallObject.assign(B.walls.size(), -1);
    map.frameObject.assign(B.walls.size(), -1);
    map.wallFaces.clear();
    map.joinery.clear();
    map.leaves.clear();
    map.mWall = mWall; map.mWallSel = mWallSel; map.mFrame = mFrame; map.mFrameSel = mFrameSel;
    for (int w = 0; w < (int)B.walls.size(); ++w) {
        const Wall& W = B.walls[w];
        if (!W.alive) continue;
        const int lv = B.nodes[W.a].level;
        if (lv > o.activeLevel) continue;
        const WallGeom& G = B.geom[w];
        const Frame f{G.a, G.u, G.n, B.levels[lv].elevation};
        const float t = W.thickness * 0.5f, H = W.height;
        MeshData m, mL, mR;
        std::vector<int> order(W.ops.size());
        for (int i = 0; i < (int)order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) { return W.ops[a].pos < W.ops[b].pos; });
        float cl = G.sL0, cr = G.sR0;   // current start of each side
        for (int oi : order) {
            const Opening& op = W.ops[oi];
            const float s0 = op.pos - op.width * 0.5f, s1 = op.pos + op.width * 0.5f;
            const float z0 = op.sill, z1 = std::min(H, op.sill + op.height);
            if (s0 > std::max(cl, cr) + 0.001f) wallPiece(m, mL, mR, f, t, cl, cr, s0, s0, 0, H);
            if (z0 > 0.001f) wallPiece(m, mL, mR, f, t, s0, s0, s1, s1, 0, z0);
            if (z1 < H - 0.001f) wallPiece(m, mL, mR, f, t, s0, s0, s1, s1, z1, H);
            cl = cr = s1;
        }
        if (std::min(G.sL1, G.sR1) > std::max(cl, cr) - 0.001f || W.ops.empty()) wallPiece(m, mL, mR, f, t, cl, cr, G.sL1, G.sR1, 0, H);
        // the faces in plain plaster stay in the wall's mesh; a finished face is an object of its own
        std::vector<std::pair<MeshData, int>> faces;
        for (int side = 0; side < 2; ++side) {
            MeshData& fm = side ? mR : mL;
            const WallFace& F = side ? W.faceR : W.faceL;
            if (F == WallFace{} || fm.vertices.empty()) { append(m, fm); continue; }
            const int k = std::clamp(F.kind, 0, kWallFinishCount - 1);
            if (wallFin[k].tex >= 0) uvWall(fm, f, k == kWallTiles ? 2.0f * std::max(0.05f, F.tile) : buildTexMetres(wallFin[k].tex), side == 1);
            faces.push_back({std::move(fm), finishMat(0, k, wallFin[k], F.color)});
        }
        Object wo;
        wo.name = "Wall " + std::to_string(w);
        wo.part = "WALL";
        wo.mesh = scene.addMesh(wo.name, std::move(m));
        wo.material = w == o.selectedWall ? mWallSel : w == o.hoverWall ? map.mWallHover : mWall;
        map.wallObject[w] = scene.addObject(wo);
        for (size_t fi = 0; fi < faces.size(); ++fi) {
            Object fo;
            fo.name = wo.name + " face " + std::to_string(fi);
            fo.part = "WALL";
            fo.mesh = scene.addMesh(fo.name, std::move(faces[fi].first));
            fo.material = w == o.selectedWall ? mWallSel : w == o.hoverWall ? map.mWallHover : faces[fi].second;
            map.wallFaces.push_back({scene.addObject(fo), w, faces[fi].second});
        }
        // the joinery of each opening: its fixed frame and its leaves, one object per piece and material (the leaves
        // move with Opening::open, placeJoinery)
        std::vector<JoineryPiece> pieces;
        const float4 q = qFromBasis(f.U(), float3(0, 1, 0), -f.N());
        for (int oi : order) {
            const Opening& op = W.ops[oi];
            buildJoinery(op, W.thickness, B.openingSide(w, op), pieces);
            const float3 org = f.P(op.pos - op.width * 0.5f, 0, op.sill);
            const bool sel = w == o.selectedOpeningWall && oi == o.selectedOpening;
            const int fin = std::clamp(op.finish, 0, kFinishCount - 1);
            for (int pi = 0; pi < (int)pieces.size(); ++pi) {
                JoineryPiece& P = pieces[pi];
                int leafIdx = -1;
                if (P.moving && P.leaf >= 0) {
                    SceneMap::JoineryLeaf L;
                    L.wall = w; L.op = oi; L.leaf = std::min(P.leaf, 3); L.handleKind = P.handleKind;
                    L.origin = org; L.rot = q;
                    L.pivot = P.pivot; L.axis = P.axis; L.slide = P.slide; L.angle = P.angle;
                    L.hasTilt = P.hasTilt; L.pivot2 = P.pivot2; L.axis2 = P.axis2; L.angle2 = P.angle2;
                    L.anchor = P.anchor; L.anchor2 = P.anchor2;
                    float3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
                    for (const MeshData& md : P.mesh) { if (md.vertices.empty()) continue; float3 a, b; md.bounds(a, b); mn = float3(std::min(mn.x, a.x), std::min(mn.y, a.y), std::min(mn.z, a.z)); mx = float3(std::max(mx.x, b.x), std::max(mx.y, b.y), std::max(mx.z, b.z)); }
                    L.bmin = mn + P.pivot; L.bmax = mx + P.pivot;
                    leafIdx = (int)map.leaves.size();
                    map.leaves.push_back(L);
                }
                for (int mi = 0; mi < kJMatCount; ++mi) {
                    if (P.mesh[mi].vertices.empty()) continue;
                    const int base = mi == kJFrame ? mFin[fin] : mi == kJGlass ? mGlass : mi == kJPanel ? mPanel[fin] : (fin == kFinishBlack ? mHandleBlack : mHandle);
                    Object x;
                    x.name = wo.name + " opening " + std::to_string(oi) + " piece " + std::to_string(pi);
                    x.part = mi == kJGlass ? "GLASS" : mi == kJPanel ? "DOOR" : "FRAME";
                    x.mesh = scene.addMesh(x.name, std::move(P.mesh[mi]));
                    x.material = sel && mi == kJFrame && !P.moving ? mFrameSel : base;   // (the frame only: the handles show the rest)
                    x.useRot = true;
                    SceneMap::JoineryObj j;
                    j.wall = w; j.op = oi; j.mat = mi; j.baseMaterial = base;
                    j.origin = org; j.rot = q; j.leaf = leafIdx;
                    j.obj = scene.addObject(x);
                    map.joinery.push_back(j);
                }
            }
        }
    }
    {   // joints of 3+ walls
        MeshData m;
        for (const Joint& J : B.joints)
            if (J.level <= o.activeLevel) floorPrism(m, J.poly, B.levels[J.level].elevation, B.levels[J.level].elevation + J.height);
        if (!m.vertices.empty()) {
            Object jo;
            jo.name = "Wall joints"; jo.part = "WALL";
            jo.mesh = scene.addMesh(jo.name, std::move(m));
            jo.material = mWall;
            scene.addObject(jo);
        }
    }
    for (int r = 0; r < (int)B.rooms.size(); ++r) {
        const Room& R = B.rooms[r];
        if (R.level > o.activeLevel) continue;
        const float e = B.levels[R.level].elevation;
        MeshData m;
        std::vector<float2> hole;   // the opening of a stair coming up from the level below
        for (const Stair& st : B.stairs) {
            if (!st.alive || st.level != R.level - 1 || !hole.empty()) continue;
            StairGeom sg;
            buildStair(B, st, sg);
            bool inside = sg.footprint.size() == 4;
            for (const float2& q : sg.footprint) inside = inside && pointInPoly(q, R.poly);
            if (inside) hole = sg.footprint;
        }
        floorPrismHole(m, R.poly, hole, R.level == 0 ? e : e - 0.30f, e + 0.02f);
        const RoomLabel* RL = R.label >= 0 ? &B.labels[R.label] : nullptr;
        const int fm = RL ? std::clamp(RL->floor, 0, kFloorCount - 1) : kFloorConcrete;
        uvPlan(m, fm == kFloorTile ? 2.0f * std::max(0.05f, RL->floorTile) : buildTexMetres(floorFin[fm].tex), RL ? RL->floorAngle : 0.0f);
        Object fo;
        fo.name = "Floor " + std::to_string(r);
        fo.part = "FLOOR";
        fo.mesh = scene.addMesh(fo.name, std::move(m));
        fo.material = finishMat(1, fm, floorFin[fm], RL ? RL->floorColor : 0);
        scene.addObject(fo);
        if (o.ceilings && R.level == o.activeLevel) {   // closes the room: the light comes through the openings alone
            const float top = e + B.levels[R.level].height;
            MeshData c;
            floorPrism(c, R.poly, top - 0.04f, top);   // (under the roof: nothing pokes through its eaves)
            Object co;
            co.name = "Ceiling " + std::to_string(r);
            co.part = "CEILING";
            co.mesh = scene.addMesh(co.name, std::move(c));
            co.material = mSlab;
            scene.addObject(co);
        }
    }
    // the items: one object per part of their asset
    map.itemObjects.assign(B.items.size(), {0, 0});
    for (int i = 0; i < (int)B.items.size(); ++i) {
        const Item& it = B.items[i];
        if (it.level > o.activeLevel || !o.assets) continue;
        const AssetInfo* a = nullptr;
        for (const AssetInfo& x : *o.assets) if (x.slug == it.asset && x.firstMesh >= 0) a = &x;
        if (!a) continue;
        map.itemObjects[i] = {(int)scene.objects.size(), a->partCount};
        for (int k = 0; k < a->partCount; ++k) {
            Object ob;
            ob.name = a->name + " " + std::to_string(i);
            ob.part = "ITEM";
            ob.mesh = a->firstMesh + k;
            ob.material = a->firstMaterial + k;
            scene.addObject(ob);
        }
        placeItem(scene, map, B, i);
    }
    // stairs (the levels shown), the roof over the top level (with the ceilings: the closed, finished building)
    {
        const int mStair[kStairFinishCount] = {mat("Stair oak", 0xb88c5e, 0.5f, 0.003f), mat("Stair concrete", 0xb5b3ae, 0.8f, 0.003f), mat("Stair white", 0xf0efec, 0.45f, 0.003f)};
        const int mRail = mat("Rail black", 0x1e2024, 0.35f);
        const int mStairSel = mat("Stair selected", 0x9db6ff, 0.5f, 0.003f);
        map.stairObject.assign(B.stairs.size(), -1);
        map.stairMaterial.assign(B.stairs.size(), mStair[0]);
        map.mStairSel = mStairSel;
        for (int i = 0; i < (int)B.stairs.size(); ++i) {
            const Stair& st = B.stairs[i];
            if (!st.alive || st.level > o.activeLevel) continue;
            StairGeom sg;
            buildStair(B, st, sg);
            const int fin = mStair[std::clamp(st.finish, 0, kStairFinishCount - 1)];
            map.stairMaterial[i] = fin;
            Object so;
            so.name = "Stair " + std::to_string(i);
            so.part = "STAIR";
            so.mesh = scene.addMesh(so.name, std::move(sg.steps));
            so.material = i == o.selectedStair ? mStairSel : fin;
            map.stairObject[i] = scene.addObject(so);
            if (!sg.rail.vertices.empty()) {
                Object ro;
                ro.name = so.name + " rail"; ro.part = "STAIR";
                ro.mesh = scene.addMesh(ro.name, std::move(sg.rail));
                ro.material = mRail;
                scene.addObject(ro);
            }
        }
        const int top = roofTopLevel(B);
        RoofGeom rg;
        if (o.ceilings && top >= 0 && o.activeLevel >= top && buildRoof(B, top, rg)) {
            const int fin = B.levels[top].roof == kRoofFlat ? mat("Roof gravel", 0x9f9c95, 0.9f) :
                            std::array<int, kRoofFinishCount>{mat("Roof tiles grey", 0x3d4148, 0.7f), mat("Roof tiles red", 0x9c4f36, 0.72f),
                                                              mat("Roof zinc", 0x8c9299, 0.4f), mat("Roof slate", 0x46505c, 0.6f)}[std::clamp(B.levels[top].roofFinish, 0, kRoofFinishCount - 1)];
            Object ro;
            ro.name = "Roof"; ro.part = "ROOF";
            ro.mesh = scene.addMesh(ro.name, std::move(rg.roof));
            ro.material = fin;
            scene.addObject(ro);
            if (!rg.walls.vertices.empty()) {
                Object gw;
                gw.name = "Roof walls"; gw.part = "WALL";
                gw.mesh = scene.addMesh(gw.name, std::move(rg.walls));
                gw.material = mWall;
                scene.addObject(gw);
            }
        }
    }
    // the light fixtures: their body (one object each, tinted when selected) and their light
    {
        scene.lights.clear();
        const int mFix[kFixKindCount] = {mat("Fixture white", 0xf1f1ee, 0.5f, 0.002f), mat("Pendant black", 0x232427, 0.4f), 0, 0, 0};
        const int mAlu = mat("Fixture alu", 0xb9bcc0, 0.35f);
        const int byKind[kFixKindCount] = {mFix[0], mFix[1], mFix[1], mFix[0], mAlu};
        map.mFixtureSel = mat("Fixture selected", 0x9db6ff, 0.5f);
        map.fixtureObject.assign(B.fixtures.size(), -1);
        map.fixtureMaterial.assign(B.fixtures.size(), mFix[0]);
        for (int i = 0; i < (int)B.fixtures.size(); ++i) {
            const Fixture& fx = B.fixtures[i];
            if (!fx.alive || fx.level > o.activeLevel) continue;
            MeshData body;
            AreaLight L;
            buildFixture(B, fx, body, L);
            map.fixtureMaterial[i] = byKind[std::clamp(fx.kind, 0, kFixKindCount - 1)];
            Object fo;
            fo.name = std::string(fixtureName(fx.kind)) + " " + std::to_string(i);
            fo.part = "LIGHT";
            fo.mesh = scene.addMesh(fo.name, std::move(body));
            fo.material = i == o.selectedFixture ? map.mFixtureSel : map.fixtureMaterial[i];
            map.fixtureObject[i] = scene.addObject(fo);
            scene.lights.push_back(L);
        }
    }
    placeJoinery(scene, map, B);
}

void applySelection(Scene& scene, const SceneMap& map, const BuildOptions& o) {
    for (int w = 0; w < (int)map.wallObject.size(); ++w) {
        if (map.wallObject[w] >= 0) scene.objects[map.wallObject[w]].material = w == o.selectedWall ? map.mWallSel : w == o.hoverWall ? map.mWallHover : map.mWall;
    }
    for (const SceneMap::WallFaceObj& F : map.wallFaces) scene.objects[F.obj].material = F.wall == o.selectedWall ? map.mWallSel : F.wall == o.hoverWall ? map.mWallHover : F.material;
    for (int i = 0; i < (int)map.poolObject.size(); ++i)
        if (map.poolObject[i] >= 0) scene.objects[map.poolObject[i]].material = i == o.selectedPool ? map.mPoolSel : map.poolMaterial[i];
    for (int i = 0; i < (int)map.fixtureObject.size(); ++i)
        if (map.fixtureObject[i] >= 0) scene.objects[map.fixtureObject[i]].material = i == o.selectedFixture ? map.mFixtureSel : map.fixtureMaterial[i];
    for (int i = 0; i < (int)map.stairObject.size(); ++i)
        if (map.stairObject[i] >= 0) scene.objects[map.stairObject[i]].material = i == o.selectedStair ? map.mStairSel : map.stairMaterial[i];
    for (const SceneMap::JoineryObj& j : map.joinery)
        if (j.mat == kJFrame && j.leaf < 0)
            scene.objects[j.obj].material = (j.wall == o.selectedOpeningWall && j.op == o.selectedOpening) ? map.mFrameSel : j.baseMaterial;
}

void placeItem(Scene& scene, const SceneMap& map, const Building& B, int item) {
    if (item < 0 || item >= (int)map.itemObjects.size()) return;
    const Item& it = B.items[item];
    const float e = B.levels[std::clamp(it.level, 0, (int)B.levels.size() - 1)].elevation + 0.02f + it.elev;   // (on the floor finish)
    for (int k = 0; k < map.itemObjects[item].second; ++k) {
        Object& ob = scene.objects[map.itemObjects[item].first + k];
        ob.position = world(it.p, e);
        ob.yaw = it.yaw;
    }
}

void leafTransform(const SceneMap::JoineryLeaf& L, float t, float3& pos, float4& rot) {
    if (t < 0 && L.hasTilt) {   // tilt & turn, tilted: around its bottom rail
        const float4 qt = qAxisAngle(L.axis2, L.angle2 * std::min(1.0f, -t));
        rot = qNormalize(qMul(L.rot, qt));
        pos = L.origin + qRot(L.rot, L.pivot2 + qRot(qt, L.pivot - L.pivot2));
        return;
    }
    t = std::clamp(t, 0.0f, 1.0f);
    rot = qNormalize(qMul(L.rot, qAxisAngle(L.axis, L.angle * t)));
    pos = L.origin + qRot(L.rot, L.pivot + L.slide * t);
}

float3 leafPoint(const SceneMap::JoineryLeaf& L, float t, const float3& p) {
    float3 pos;
    float4 rot;
    leafTransform(L, t, pos, rot);
    return pos + qRot(rot, p - L.pivot);
}

void placeJoinery(Scene& scene, const SceneMap& map, const Building& B, int wall, int op) {
    for (const SceneMap::JoineryObj& j : map.joinery) {
        if (wall >= 0 && (j.wall != wall || j.op != op)) continue;
        if (j.wall < 0 || j.wall >= (int)B.walls.size() || j.op < 0 || j.op >= (int)B.walls[j.wall].ops.size() || j.obj < 0 || j.obj >= (int)scene.objects.size()) continue;
        Object& ob = scene.objects[j.obj];
        ob.useRot = true;
        if (j.leaf < 0 || j.leaf >= (int)map.leaves.size()) { ob.rot = j.rot; ob.position = j.origin; continue; }
        const SceneMap::JoineryLeaf& L = map.leaves[j.leaf];
        leafTransform(L, B.walls[j.wall].ops[j.op].leafOpen[L.leaf], ob.position, ob.rot);
    }
}
} // namespace archviz
