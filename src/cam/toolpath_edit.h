// Private to src/cam (feature gap B16): toolpath trimming and pass deletion. An operation may carry edits that remove
// passes or regions from its generated toolpath; the CAM engine applies them after the type (and the pattern) made the
// toolpath (engine.cpp runGenerator), so they apply again after every regeneration, with the links around what was
// removed rebuilt and proven against the stock as linking proves any link.
//
// STORAGE. Operation::extraJson's key "toolpathEdits" (kEditsKey), an array in the order the edits were made. Absent
// (or empty): no edits, and the operation's bytes and input hash are those it had before edits existed. Each edit,
// lengths in mm in the setup's WCS:
//   {"kind": "pass", "x", "y", "z", "pass"?, "moves"?}   remove the pass through the point (x, y, z): the point lies on
//       the pass the user picked (the middle of the picked move); "pass" (its index) and "moves" (its move count) are
//       what it was when picked, used only to tell apart passes equally near the point.
//   {"kind": "region", "polygon": [[x, y], ...], "zMin"?, "zMax"?}   remove every cutting move, or the part of one,
//       whose path lies inside the polygon (even-odd, at least 3 points) and between zMin and zMax (each optional).
// The document command cam.operation.trim (src/doc/commands/cam_commands.cpp) sets the list whole and checks its form;
// operationInputHash covers it (state.cpp), so an edit makes the operation stale like any change of its inputs.
//
// PASSES. A pass is a maximal run of consecutive cutting moves: lines and arcs whose role is Cut, Plunge, Ramp, LeadIn
// or LeadOut. A rapid, a dwell, a cycle, and a feed move whose role is Link, Retract or Approach ends it. passesOf
// gives them in toolpath order; that index is the "pass" of an edit and of the UI's picks.
//
// MATCHING. A pass edit removes the pass whose Cut moves (all its moves when it has none) come nearest its point (3D
// distance; an arc measured at the angle nearest the point in XY), if that distance is at most passTolerance
// (kPassMatchMm, 0.05 mm, or a quarter of the tool radius for a tool under 0.4 mm). Of passes within it equally near
// (to 1 nm), the one with the stored index, then the one with the stored move count, then the first. None within it:
// the edit no longer matches (a parameter change moved or removed the pass); it is reported in Toolpath::warnings and
// nothing else is removed in its place. A region edit that removes nothing is reported too.
//
// CUTTING. A region splits a move where its path crosses the polygon's edges or the Z limits (lines: exactly in their
// parameter; arcs and helices: at the angles where the circle crosses an edge, Z linear in the angle). Crossings within
// kSnapNm (10 um, along the path) of a move's end move onto it; a kept piece of a move shorter than kSnapNm is dropped
// with what is removed; a kept piece of an arc whose chord is under geom2d::kMinArcChord becomes a line (as geom2d
// writes such arcs). Every kept point lies on the original path (within the nanometre rounding), so a kept cut is never
// off the path the type proved.
//
// LINKING (applyEdits). The kept moves form PIECES: runs of kept cutting moves with nothing removed between them.
// Everything of the toolpath before the first removal is kept as it was, links and entries included (nothing it relies
// on was removed). From there on:
//   STOCK MODE (every type but the 3D finishing ones): the pieces after the first removal are linked again by linking
//     (link.h linkPasses, keepOrder), on the stock box (link::stockOf; the setup's in-process stock slices as cleared
//     area when the geometry has them) with, as cleared area, what the kept moves before the first removal cut (their
//     sweep, from each piece's highest Z plus the tool's tip height up) and the column over each pass start the
//     original toolpath descended into before any of its own cuts came within two tool radii of it (free from the
//     start: an earlier operation's cut, a drilled hole, the outside of the part). Removed cuts are never counted as
//     cut: the kept moves after them meet the material they leave. So every link is linking's proven one: rapids only
//     at the travel height or down to where linking proves the tool's column free, stay-down links only through area
//     the kept cuts cleared, and every entry into material by a ramp along the piece's own path (zigzag, or round a
//     closed piece) at the operation's ramp angle, or a straight plunge only for a tool that cuts at its centre
//     (Tool::cutsAtCentre). A piece that starts where its pass started is first offered with its own entry moves (the
//     leading Ramp and Plunge moves the type made: its helix, its ramp) when linking proves their top free; otherwise
//     they are left off and linking enters it. A piece no allowed entry reaches is left out, with a warning naming why;
//     the pieces after it are linked without it (it cuts nothing, so nothing is counted as cut by it).
//   PART MODE (parallel3d, waterline3d, scallop3d, pencil3d, flatarea3d: finishing types whose own linking takes the
//     material as the part alone, finishing.h): the links between two kept pieces that were consecutive passes with
//     nothing removed between are kept as they were (proven against the part, which removing cuts does not change);
//     elsewhere the tool leaves straight up (feed to the feed plane first when the type did), rapids across at the
//     travel height and goes straight down over the next piece's start: a rapid to the feed plane (or 1 mm above the
//     start when that is higher) and a feed down to it. A vertical move over a point of the original path is free of
//     the part and the fixtures: the tool sat at that point, and everything of it above stands in the column it then
//     occupied (the reach of the holder included).
//   THE HEIGHTS (absolute WCS): travel = the highest rapid across (in XY) the original toolpath made, and at least 1 mm
//     above the highest of the stock box, the part bodies and the fixtures (their boxes in the WCS); clearance = the
//     higher of travel and the toolpath's start height; the feed plane = the lowest rapid end of the original toolpath
//     (part mode: at least the stock top), raised to the highest kept cutting point when one lies above it.
//   CUTTER COMPENSATION in the control: a piece with compensated moves is kept only whole (its own lead-in switches it
//     on and its lead-out off) and entered only where linking proves its start free; otherwise it is left out.
// What is NOT checked again: the load of a kept cut after a removed one (a deeper or wider cut than the type planned:
// one warning says so), and the engagement statistics (left as the type computed them). Cut and rapid lengths and the Z
// range are computed again.
//
// THE NOTE. What the edits did ("Trimmed: 1 pass removed: 12.5 of the 480 mm of cut taken out. The links after ...")
// is a note, not a warning: the edits did what the user asked. Toolpath has no list of notes (its warnings are what a
// generator warns of, and include/ray is not changed for this), so it is the one entry of Toolpath::warnings that
// begins with kNotePrefix, and isNote tells it apart. What does call for attention stays a warning: an edit that no
// longer matches or removes nothing, a piece left out, the load not checked again, an empty toolpath, edits not
// applied. The CAM tree shows the note in the neutral colour under the row, never as the warning mark
// (src/ui/cam/setup_tree.h NotesRole; ray_api/cam_trim.h isNote); the operation panel leaves it out.
//
// REFUSED. A toolpath with canned cycles or dwells (drilling) is returned unchanged with a warning that its edits are
// ignored (the command refuses edits on a "drill" operation). Edits that cannot be read are reported and skipped.
//
// DETERMINISM: integer nanometres out; doubles in a fixed order; dmath for trigonometry; no clock, no threads.
#pragma once

#include <ray/cam.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ray::cam::trim {

inline constexpr std::string_view kEditsKey = "toolpathEdits";
inline constexpr double kPassMatchMm = 0.05;     // a pass edit's point lies within this of the pass it removes
inline constexpr Nm kSnapNm = 10'000;            // 10 um: crossings this near a move's end move onto it
inline constexpr Nm kApproachGapNm = 1'000'000;  // part mode: rapids stop at least 1 mm above a piece's start
inline constexpr Nm kTravelMarginNm = 1'000'000; // travel at least 1 mm above the stock, part and fixture boxes
inline constexpr std::size_t kMaxEdits = 1000;
inline constexpr std::size_t kMaxRegionPoints = 1000;
inline constexpr std::size_t kMaxDropped = 200; // more pieces left out than this: the edits are not applied at all
inline constexpr std::string_view kNotePrefix = "Trimmed: "; // THE NOTE: the summary of what the edits did

// Whether an entry of Toolpath::warnings is THE NOTE (the summary of what the edits did), not a warning.
inline bool isNote(std::string_view warning)
{
    return warning.substr(0, kNotePrefix.size()) == kNotePrefix;
}

struct RemovePass {
    Vec3 at;       // WCS mm
    int pass = -1; // the pass's index when picked; -1 unknown
    int moves = 0; // its move count when picked; 0 unknown
};
struct RemoveRegion {
    std::vector<Vec2> polygon; // WCS XY mm
    std::optional<double> zMin, zMax;
};
using Edit = std::variant<RemovePass, RemoveRegion>;

// The edits an operation carries, and what could not be read ("Toolpath edit 2: ..."), in order.
struct Stored {
    std::vector<Edit> edits;
    std::vector<std::string> problems;
    bool any() const { return !edits.empty() || !problems.empty(); }
};
Stored editsOf(const Operation& op);
// The canonical JSON of the stored array (the input hash's part, state.cpp); empty when the operation has none.
std::string editsHashText(const Operation& op);
// One edit read from its JSON (the stored form above); InvalidArgument naming the problem.
Result<Edit> editFromJson(std::string_view json);

// ---------- Passes ----------
bool isCutting(const Move& m);
struct PassSpan {
    std::size_t first = 0, last = 0; // inclusive indices into Toolpath::moves
};
std::vector<PassSpan> passesOf(const Toolpath& path);
// The index into `passes` of the pass holding move `move`; nullopt when that move is not a cutting move.
std::optional<std::size_t> passOfMove(std::span<const PassSpan> passes, std::size_t move);
// The tool's position before move `index` (the toolpath start for 0), nm.
Vec3 startOfMove(const Toolpath& path, std::size_t index);
// A point on move `index` (WCS mm): its middle (an arc at half its sweep, a helix at half its rise).
Vec3 middleOfMove(const Toolpath& path, std::size_t index);
// The point a pass edit stores for a pick of move `picked` of pass `pass` (WCS mm): the middle of that move when its
// role is Cut, else of the pass's Cut move nearest to it in the move order (a pick on a helix or a lead names the pass
// by its cut, which a regeneration with an entry of another depth does not move), else of the picked move.
Vec3 pickPoint(const Toolpath& path, const PassSpan& pass, std::size_t picked);
// The tolerance of pass matching for a tool of this diameter (mm).
double passTolerance(double toolDiameterMm);

// ---------- Applying ----------
struct Context {
    const Operation& op;
    const lib::Tool& tool;
    const ResolvedGeometry& geom;
};
// Part mode (LINKING above) for this operation type.
bool partMode(std::string_view type);
// `path` with `edits` applied (the whole header). Errors: Cancelled; Internal for linking failing in a way that names
// no pass. A toolpath without cutting moves, or edits that remove nothing, come back with warnings only.
Result<Toolpath> applyEdits(const Toolpath& path, std::span<const Edit> edits, const Context& ctx, JobContext& jc);
// The operation's stored edits applied (unchanged when it has none; unreadable edits reported).
Result<Toolpath> applyOperationEdits(const Toolpath& path, const Context& ctx, JobContext& jc);

} // namespace ray::cam::trim
