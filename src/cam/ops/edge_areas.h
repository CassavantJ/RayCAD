// Areas bounded by picked edges, down to a height (gaps G1 and G2 of docs/proving/parts.md, after T-104), private to
// src/cam and its tests: what adaptive2d and pocket2d rough with `area` "outside", and what slot cuts with `slotFrom`
// "edges", where the part has no floor face to pick (the outside of a part cut down to its bottom, a through slot, the
// rest of a flipped part's outside).
//
// THE CHAINS. The picked edges are chained per part body (geom2d::chainEdges, tangent edges followed); every chain must
// be closed. Its height zc is the lowest point of its edges; the area's floor is zc + bottomOffset (the operation's
// parameter: + above the edges, - below).
// THE SIDE. The material is on one side of the chain: the part's slice just above zc, and if that decides nothing just
// below the chain's top (kProbeBelowNm), is probed kProbeNm either side of the middle of the chain's longest span. The
// first level where exactly one side is material decides (contour2d.h SIDE, the same rule); none: refused, naming the
// chain.
//   material inside the chain (an outline of the part): the area is OUTSIDE the chain, out to the stock: its footprint
//     is the stock box's outline grown by `runOut` (the operation's room to run out past the stock, as an open pocket's
//     strip) less the chain's interior; `open` is set.
//   material outside the chain (a through hole, slot or pocket outline): the area is the chain's interior.
// THE OPEN RUNS (with a run-out, so not for a slot): where the part's slice just above the floor has no material
// kEdgeAreaOpenProbeNm across the chain on the material's side (an opening in the outline above the floor, such as a
// step down to below it, or a slot through the side), the area runs on across the chain: a strip `runOut` wide on
// that side is added to the footprint, as an open pocket's strip past its open edges (pocket2d.h THE POCKET), so the
// stock to leave on the walls is not left standing as a skin across the opening. Probed in pieces of at most 1 mm.
// The floor region given to area_depths is the footprint before those strips (the ring round the outline, or the
// outline's interior), so every piece of the area at a depth that meets it is kept (there is no floor face to meet);
// a piece of a strip cut off from it by material (another pocket beyond the opening's wall) is not. Pieces inside the
// part's outline (its pockets) are not part of an outside area: the chain's interior is taken out of its footprint.
// DETERMINISM: integer nanometres (geom2d), chains in chainEdges' order (sorted by start point), parts in order.
#pragma once

#include "../geom2d.h"

#include <ray/cam.h>

#include <string>
#include <vector>

namespace ray::cam::ops {

inline constexpr Nm kEdgeAreaProbeNm = 10'000;     // 10 um either side of the chain
inline constexpr Nm kEdgeAreaProbeBelowNm = 2'000; // the second probe level, 2 um under the chain's top
inline constexpr Nm kEdgeAreaOpenProbeNm = 20'000; // THE OPEN RUNS: 20 um across the chain (an open pocket's probe)

struct EdgeArea {
    std::size_t part = 0;       // index into ResolvedGeometry::partShapes
    std::size_t selection = 0;  // index into ResolvedGeometry::selected of the chain's first picked edge
    Nm chainZ = 0;              // the lowest point of the chain's edges, WCS
    Nm floor = 0;               // chainZ + bottomOffset
    bool outside = false;       // the material is inside the chain: the area runs from it out past the stock
    geom2d::Region loop;        // the chain's interior (counter-clockwise, no holes)
    geom2d::Regions footprint;  // outside: the stock outline grown by runOut, less `loop`; else `loop`; + open strips
    geom2d::Region floorRegion; // what area_depths keeps pieces meeting: the footprint without the open strips
    std::string where;          // "the area outside the edges at Z0 around X10 Y20"
};

// The areas of the picked edges (every selection must be an edge: InvalidArgument naming the first that is not).
// `bottomOffset` and `runOut` in nanometres; the stock box is ResolvedGeometry::stockBounds. Errors: InvalidArgument
// for an open chain, a chain whose side cannot be found, or a floor at or above the stock top; KernelFailure and
// Cancelled from the kernel.
Result<std::vector<EdgeArea>> edgeAreas(const ResolvedGeometry& g, Nm bottomOffset, Nm runOut, JobContext& ctx);

} // namespace ray::cam::ops
