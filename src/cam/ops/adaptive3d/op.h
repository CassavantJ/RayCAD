// The "adaptive3d" operation type (gap B3 of docs/reports/feature-gaps.md, the first 3-axis 3D operation), private to
// src/cam and its tests: 3D adaptive roughing by Z level. At each level the area the tool may clear is found against
// the part's exact shadow, and the 2D constant-engagement engine of adaptive2d (adaptive2d/entry.h planAdaptive) clears
// it; the passes are linked as adaptive2d links them. Parameters: schemas/ops/adaptive3d.schema.json.
// docs/operation_types.md describes the pattern of an operation type; adaptive2d/op.h is its nearest sibling, and every
// rule below that says "as adaptive2d" is that header's.
//
// THE TOOL. A flat, bull nose or ball end mill, taken as a cylinder of its radius r from its tip up (a ball or bull
// nose lies inside that cylinder, so the rules below are conservative for them against the part). Linking takes it as
// that cylinder too (link.h tipHeight 0): with the corner's height, linking counts the area a level cut as free only
// a corner radius (a ball: its radius, more than a step) above the level, and a pass restarting beside the part after
// a retract could then be entered only by a helix that has no room there. What a round tool leaves in the area it cut
// is stock, never part: ridges between passes (at most `ridge`, PASSES below, which links lift over) and its corner's
// fillet at the foot of the walls it cut along (in the shape of that same corner, so a descent to where it cut meets
// it only where it already fits). Below the feed plane linking only feeds (rapids stay above it), so at worst a
// descent or link brushes that residue at a feed; the part is kept by THE SHADOW, not by linking.
//
// THE MESH (../surface3d/part_mesh.h). The part bodies and the setup's fixture bodies are meshed at kMeshChordMm, per
// face, and moved into the WCS; each face is classified (a plane square to Z, another plane, curved). Fixtures are
// protected like the part (stock to leave included); only the part sets the bottom.
//
// THE SHADOW (../surface3d/shadow.h). At a level z (the tool's tip) the tool must keep out of the XY projection of all
// material above z - axialStock: the shadow of the mesh above h = z - axialStock (curved faces' triangles clipped
// kShadowMarginNm lower, other planes' kPlanarSlackNm higher, planes square to Z whole when strictly above h),
// projected exactly (a union of the clipped triangles' projections, no heights sampled, so a dome, a drafted wall or a
// sphere's equator between two levels is fully inside it), grown by radialStock + kShadowMarginNm +
// kAdaptiveFitToleranceNm (the arc fitting's room, as adaptive2d). kShadowMarginNm, twice the mesh's chord tolerance
// plus 1 um, covers a curved face's mesh lying up to its chord inside the true surface, and the rounding to the
// nanometre; planes mesh exactly (to the kernel's float positions, kPlanarSlackNm). So with the tool's centre at least
// r from the grown shadow (the engine keeps the tool inside its regions), every part point above z - axialStock is at
// least r + radialStock from the tool's axis, and every lower point is at least axialStock below its tip (less
// kPlanarSlackNm on a sloped plane): gouge free with the stock to leave. Rapids and links are linking's, against the
// stock box and the area cut.
//
// THE BOUNDARY. S: with faces picked, the shadow of those faces' triangles of the part mesh (the boundary only says
// what to cut, the shadow above keeps the part safe); with none, the stock box's rectangle. The tool's centre may go up
// to `centreReach` beyond S (r + radialStock + the margins above + the engine's finishing allowance + kRoomMarginNm),
// so the tool reaches the picked faces' outline from outside it and, with none picked, runs out past the stock's edge
// (an open area, entered from outside the stock). The engine's area at a level is S grown by centreReach + r +
// allowance, less the grown shadow.
//
// LEVELS (Operation::heights from the top of the stock box, as adaptive2d: clearance, retract, feedPlane, top; bottom
// is not read). Top: stock top + heights.top. Bottom: the lowest point of the picked faces (none picked: of the part
// mesh), snapped to a planar face's height within kSnapNm, plus axialStock. n = ceil((top - bottom) / stepdown) equal
// steps z_i = top - round((top - bottom) i / n), and h + axialStock for every up-facing planar face of the part at h
// with that strictly between bottom and top where it MATTERS: where the area the tool reaches at that level (the area
// shrunk by r and grown back by r) overlaps the face in a part wider than 2 kFaceMeetNm (area_depths.h's rule): the top
// of a block, a step, a pocket's floor. Levels are cut top down.
//
// AT EACH LEVEL, as adaptive2d AT EACH DEPTH: regions = the area above, each connected piece kept when the tool's
// centre has room in it (shrunk by r + allowance + kRoomMarginNm), else left with a warning (when it holds more than
// kNarrowWarnMm2 of stock); stock = the stock box (or the material left, STOCK SLICES) united with the grown shadow;
// cleared = with slices, the box less that; finishing pass on; allowUnentered: a piece no entry reaches is left with a
// warning, never an error. A level whose engine input equals an earlier level's reuses that result.
// ENTRY ORDER: "helix": helix, ramp; "ramp": ramp, helix; then a straight plunge when the tool cuts at its centre
// (plunge_entry.h), never otherwise; an area open to the outside of the stock, or with area cleared by an earlier
// operation, is entered from there.
//
// STOCK SLICES and REST MACHINING ("restMachining": "off" or "previous"; ../rest.h): as adaptive2d's STOCK SLICES and
// "previous" (the slices the CAM engine fills from the operations before this one; with stock carried from an earlier
// setup the slices are there without rest too). With "previous": a level with nothing worth cutting is not cut; else
// the regions are cut to the zone round what is worth cutting and the finishing pass is off. Nothing at any level: an
// empty toolpath and a warning. "tool" (a larger tool's rest) is not offered: in 3D the earlier tool's levels are not
// known.
//
// PASSES, LINKS, STATS: adaptive2d's PASSES, with every level a depth of one area (cluster 0, keepOrder, levels top
// down). Links through cleared area lift by `lift` = max(kAdaptiveLinkLiftNm, ridge + kRidgeClearNm) (at most the step
// from the level above), and linking's stay-down lift and entry clearance are at least that: a ball or bull nose leaves
// ridges between its passes up to `ridge` high (ridgeHeightNm at twice the stepover's spacing), which a link at a
// quarter of a millimetre could rub. Arcs: geom2d::fitArcs at kAdaptiveFitToleranceNm (adaptive2d's), so G2/G3 come out
// where the engine's paths are round.
// WARNINGS, in this order: the engine's (adaptive2d's words, with the levels they happened at), the pieces left as too
// narrow, linking's, the plunges.
// CHECKS (refusals name the cause): the tool (flat, bull nose or ball end mill with a diameter, flutes at least the
// stepdown, neck, shank and holder as adaptive2d), the spindle, feeds, heights out of order, a top not above the
// bottom, a pick that is not a face, the smallest helix above the helix; the kernel's meshing errors. VALIDATE and
// CHECK run the checks only (Adaptive3dStage::Checks): no mesh, no engine. DETERMINISM: as adaptive2d; the mesh is a
// pure function of the shapes (part_mesh.h).
#pragma once

#include "../../geom2d.h"
#include "../../link.h"
#include "../adaptive2d/entry.h"

#include <ray/cam.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::cam::ops {

inline constexpr double kMeshChordMm = 0.01;  // the part mesh's chord tolerance (THE SHADOW)
inline constexpr Nm kShadowMarginNm = 21'000; // twice the chord, plus 1 um
inline constexpr Nm kPlanarSlackNm = 100;     // a sloped plane is clipped this much higher (float positions)
inline constexpr Nm kRoomMarginNm = 5'000;    // a piece is kept when the tool centre has this much more room
inline constexpr Nm kSnapNm = 1'000;          // the bottom snaps to a planar face this near
inline constexpr Nm kRidgeClearNm = 100'000;  // links lift this far above the ridges a round tool leaves
inline constexpr double kNarrowWarnMm2 = 1.0; // a piece left as too narrow is reported when it holds this much
inline constexpr std::size_t kAdaptive3dMaxLevels = 10'000;

enum class Adaptive3dStage { Checks, Full };

// One level as the plan made it (for the tests and the report).
struct Adaptive3dLevel {
    Nm z = 0;
    bool flat = false;   // added at a flat face (LEVELS)
    bool cut = false;    // the engine ran (or its output was reused) here
    bool reused = false; // the engine's result of an earlier level with the same input
    std::size_t output = 0;
    geom2d::Regions shadow;  // the shadow at this level, not grown
    geom2d::Regions regions; // what the engine was given
    std::vector<adaptive2d::EntryMode> entries;
};

struct Adaptive3dPlan {
    std::vector<link::Pass> passes;
    link::Options options;
    link::Stock stock;
    std::vector<Adaptive3dLevel> levels;
    std::vector<std::string> warnings;
    std::size_t engineCalls = 0;
    std::vector<adaptive2d::Output> outputs;
    double maxEngagementDeg = 0, p99EngagementDeg = 0, airCutLengthMm = 0;
    Nm top = 0, bottom = 0;
    geom2d::Regions boundary; // S (THE BOUNDARY)
    std::size_t meshTriangles = 0;
};

Result<Adaptive3dPlan> planAdaptive3d(const GenerateInput& in, JobContext& ctx,
                                      Adaptive3dStage stage = Adaptive3dStage::Full);
Result<Toolpath> adaptive3dToolpath(const Adaptive3dPlan& plan, JobContext& ctx);

// The height of the ridge a tool of radius r with a corner of radius cr (0 flat, r ball) leaves between two parallel
// passes `spacing` apart on a flat floor: 0 while the flat of its tip (r - cr wide on each side) overlaps, else the
// corner's sagitta, at most cr. Nanometres, rounded up.
Nm ridgeHeightNm(Nm r, Nm cr, Nm spacing);

std::unique_ptr<IOperationType> makeAdaptive3dOperationType();

} // namespace ray::cam::ops
