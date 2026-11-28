// ArchViz - a pool dug in the ground: the shell lined with stone or mosaic, the stone coping around it (a slight
// overhang over the water), a terrace of slabs, the water (a finely divided surface with ripples: the engine has no
// normal maps) and a water feature on one side: a stone wall pouring a curved sheet of water with its foam, or an
// overflow edge whose film of water spills into a gutter. Plan coordinates as ArchModel.h, world through world().
#pragma once
#include "ArchModel.h"
#include "vp3d/MeshGen.h"

namespace archviz {

const char* poolStoneName(int s);

struct PoolGeom {
    vp3d::MeshData coping, terrace, stone;   // coping (bevelled), terrace slabs, the stone of the feature / weir / gutter
    vp3d::MeshData shell;                    // the lining (walls and floor)
    vp3d::MeshData water;                    // the pool's water surface (and the gutter's)
    vp3d::MeshData sheet;                    // the falling water (sheet or overflow film), thin
    vp3d::MeshData foam;                     // where the sheet hits the water
    std::vector<vp3d::float2> hole;          // the hole in the ground (plan, counter-clockwise)
};

// The rectangle of the water (lo, hi) and of everything with the coping and the terrace (outer).
void poolRects(const Pool& p, vp3d::float2& lo, vp3d::float2& hi, vp3d::float2& outerLo, vp3d::float2& outerHi);
void buildPool(const Building& B, const Pool& p, PoolGeom& g);
int poolAt(const Building& B, vp3d::float2 p, int level);   // the pool whose coping / water contains p, -1

} // namespace archviz
