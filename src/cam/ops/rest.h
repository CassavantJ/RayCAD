// Rest machining within a setup (gap A2 of docs/reports/feature-gaps.md), private to src/cam and its tests: what the
// operation types that offer it (adaptive2d, pocket2d) share. The parameters (schemas/ops/<type>.schema.json):
//   restMachining         "off" (the default; the type as before), "previous" or "tool";
//   restToolDiameter      "tool" only: the diameter of the earlier tool (mm, > 0);
//   restToolCornerRadius  "tool" only: its corner radius (mm, at most half its diameter; a ball's is half).
// Each carries "x-storeDefault": false, so operations made before them keep their params, hashes and toolpaths.
//
// THE MATERIAL LEFT at a depth z of an area (what the operation may have to cut), always an over-estimate (more
// material, never less: a link or an entry planned through material that is not there costs time, one planned through
// material that is there is a crash):
//   "previous"  ResolvedGeometry::stockSlices, which the CAM engine fills with what the operations before this one in
//               its setup leave (src/cam/stock.h REST STOCK: simulated at 0.25 mm and grown by a cell); the material at
//               z is the union of the slices at the highest listed Z at or below z and every listed Z above (adaptive2d
//               op.h STOCK SLICES, sliceMaterial below). With no slices (no operation before it, or a generator run
//               outside the engine) nothing is known: the whole stock box is material, and the type runs as without
//               rest.
//   "tool"      the stock box (or the slices, when there are any) less what a tool of the given diameter D and corner
//               radius cr can have cleared of the area at that depth (toolCleared): the area shrunk by D / 2 + keep
//               (keep: this operation's stock to leave on the walls, and its wall allowance), the tool centre's room,
//               grown back by D / 2 - cr, the reach of the tool's flat at its tip, then shrunk by kToolMarginNm. The
//               tip's reach is taken at every height, because the earlier tool's depths are not known: a bull nose or
//               ball leaves its corner radius on every wall at the foot of each of its steps, and a ball (cr = D / 2)
//               is credited with its centre's room only. ASSUMED, as the schema says: the earlier tool roughed this
//               area down to this operation's floors, leaving no more stock on walls and floors than this one does,
//               and cleared everything its tool fits into (an offset pocket with a stepover above its radius can leave
//               cusps that this does not see). The engine's "previous" assumes nothing; prefer it. Since "tool" is
//               assumed, not proven, it only decides WHERE a type cuts: the types take their zones as material (the
//               slices', or the box) for entries, engagement and linking, and never tell linking the earlier tool
//               cleared anything (each type's header). If it did not clear what is assumed, that is left uncut.
// The part's own material is added by each type as before (it is material whatever the slices say).
//
// WHAT IS WORTH CUTTING (worthCutting): the material left inside what the tool can reach at the depth (the room of its
// centre grown by its radius), shrunk by kThinNm. Material thinner than 2 kThinNm (a wall skin, the simulation's own
// growth along walls the earlier tool cut to) is not chased: the operation leaves it, and every free test still counts
// it as material (link::Stock::cleared is the box less the material left, never less the worth-cutting part). A depth
// with nothing worth cutting is not cut; an operation with nothing worth cutting at any depth gives an empty toolpath
// (no moves, starting at the clearance height) with a warning, never an error.
// AIR IN "previous" (measured, not removed): the slices stand up to a cell beyond the walls the earlier tool cut (its
// columns, then the growth by a cell: up to 0.5 mm at kCarriedStockCellMm, and the cells' staircase along a wall that
// runs across the grid), so that skin can be wider than 2 kThinNm, count as worth cutting, and the rest runs along the
// walls in air. Measured on rest3d_engine_test.cpp's pocket (a 16 mm adaptive3d rough, then a 6 mm rest): 101 mm of the
// 216 mm of straight cutting moves run along the walls away from the corners, in air (the whole rest cuts 324 mm
// against 3896 mm without rest). Not reduced: a larger kThinNm would also leave real thin material uncut (the corner a
// tool 2 mm smaller leaves is about 0.4 mm thick), and shrinking the slices would take material the tool may hit as
// gone.
//
// HOW EACH TYPE USES IT:
//   adaptive2d  the engine's regions are the area at the depth cut to the zone within 2 r + kThinNm + kKeepMarginNm
//               of what is worth cutting (r the tool radius; the tool reaches all of it from inside the zone and never
//               leaves it), its stock is the material left, its cleared area the box less it, and the light finishing
//               pass along the walls is off (it would run along every wall in air);
//   pocket2d    the rings are made as before; a stretch of a ring is kept where the tool centre comes within
//               r + kThinNm + kKeepMarginNm of what is worth cutting (keptStretches), the rest dropped; a ring kept
//               whole stays a closed, rotatable pass, the stretches of one that is not are open passes with its
//               levels. Linking enters each through the area it is told is free, else by the entry order (helix, ramp,
//               pre-drilled hole, plunge) as any pass. The wall finishing passes are kept whole: the skin they cut is
//               thinner than the rest model sees.
#pragma once

#include "../geom2d.h"
#include "../link.h"
#include "op_params.h"

#include <ray/cam.h>

#include <functional>
#include <map>
#include <vector>

namespace ray::cam::ops::rest {

inline constexpr Nm kThinNm = 250'000;       // material thinner than twice this is not chased
inline constexpr Nm kKeepMarginNm = 100'000; // a pass is kept where the tool comes within this of material to cut
inline constexpr Nm kToolMarginNm = 20'000;  // "tool": what the earlier tool cleared is shrunk by this
inline constexpr Nm kSampleNm = 100'000;     // rings are tested at points this far apart along them
inline constexpr Nm kSnapNm = 20'000;        // a stretch's end this near a span's end moves onto it (no short arcs)

enum class Mode : std::uint8_t { Off, Previous, Tool };
struct Params {
    Mode mode = Mode::Off;
    Nm toolRadius = 0, toolCornerRadius = 0; // "tool"
};
// The three parameters of a type's schema (every type that offers rest has them). InvalidArgument for "tool" without
// a diameter, or with a corner radius above half of it.
Result<Params> readParams(const OpParams& p);

// The material at each listed Z of ResolvedGeometry::stockSlices (adaptive2d op.h STOCK SLICES): by Z, highest first,
// the union of the slices at that Z and above, and for each Z the stock box less it as linking's free area.
struct SliceMaterial {
    std::map<Nm, geom2d::Regions, std::greater<>> above;
    std::vector<link::Cleared> cleared;
    bool known() const { return !above.empty(); }
    // The material at depth z: that of the highest listed Z at or below it; nullptr when none is (the whole box).
    const geom2d::Regions* at(Nm z) const;
};
// Empty when the geometry has no slices. InvalidArgument for a slice at a height that is not a usable number.
Result<SliceMaterial> sliceMaterial(const ResolvedGeometry& geom, const geom2d::Regions& box, JobContext& ctx);

// "tool": what the earlier tool can have cleared of `area` (the empty area at a depth), keeping `keep` from its walls
// (THE MATERIAL LEFT).
Result<geom2d::Regions> toolCleared(const geom2d::Regions& area, const Params& p, Nm keep, JobContext& ctx);

// What is worth cutting (WHAT IS WORTH CUTTING): `material` inside `reach`, shrunk by kThinNm.
Result<geom2d::Regions> worthCutting(const geom2d::Regions& material, const geom2d::Regions& reach, JobContext& ctx);

// The stretches of the closed `loop` that come into `zone`, tested every kSampleNm or closer (at least 8 points), each
// run of points inside it taken from the point before it to the point after it (so each stretch starts and ends
// outside the zone, a sample step at most from it), the ends moved onto a span end within kSnapNm, outwards. `zone`
// must be grown by kSampleNm / 2 beyond what a stretch must reach, so the path between two points outside it never
// reaches that. {loop} when every point is inside, nothing when none is.
std::vector<geom2d::Path> keptStretches(const geom2d::Path& loop, const geom2d::Regions& zone);

} // namespace ray::cam::ops::rest
