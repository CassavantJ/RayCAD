// Private to src/cam (3D finishing: parallel3d and waterline3d): what the two finishing types share. The checks of the
// tool, cutting data, heights and picks; the part as the drop-cutter sees it with the stock to leave (the SURFACE D);
// the boundary; the reach of the tool's body and holder; and the linking of the passes, which never crosses material.
//
// THE MESH. The part bodies and the setup's fixture bodies (protected like the part) meshed per face in the WCS
// (part_mesh.h) at the chord c = clamp(tolerance / 4, 0.0005, 0.01) mm, with their BVH.
//
// THE SURFACE D(p) (FinishSurface::tipAt): the lowest tip height of the tool with its axis at p that keeps the stock to
// leave from the part, in nanometres rounded up:
//   D(p) = max(floor, drop(grown cutter, p) + axial + raise),
// where
//   STOCK TO LEAVE: radial (XY) and axial (Z), as the 2D operations and adaptive3d take them: the material is grown by
//     a vertical cylinder of radius `radial` and half-height `axial`, which is the same as growing the tool by a
//     horizontal disc of radius `radial` (a flat of radius flat + radial, the same corner) and lowering its tip by
//     `axial`: drop that grown cutter, add `axial`. On a slope the stock left along the normal lies between the two
//     values and their sum (exact on level and vertical faces). A ball with radial stock is dropped as a bull nose.
//   RAISE: chord + kFinishEpsNm (1 um): the mesh lies within about its chord of a curved face on either side, so a
//     contact with the mesh may be up to the chord below the contact with the face; planes mesh exactly.
//   FLOOR: the lowest point of the part's mesh plus `axial`: where nothing is within the tool's reach (beyond the part,
//     over a hole through it) the tool runs at the part's bottom.
// Anything at or above D(p) is free: the tool is a cylinder upward without end (drop_cutter.h), so if no material
// point touches it at D(p) none does higher. A vertical move at p ending at or above D(p) is therefore always free.
// tipAtGrown(p, g): D of the cutter grown sideways by g more (flat + radial + g); since the tool at any q with
// |q - p| <= g lies inside that grown tool at p, D(q) <= tipAtGrown(p, g) (the PROOF used for links and staircases).
//
// FIXTURES. The fixture bodies are in the mesh, so D keeps the tool off them as off the part; but a finishing pass is
// for the part: where only a fixture holds the tool up (D over the part alone is lower than D), running there would
// skim the fixture's top or walls at the stock to leave. partTipAt() is D over the part alone; each type leaves such
// points out (its header says how).
//
// THE BOUNDARY (outline). Faces picked: the shadow (shadow.h, the exact union of their mesh triangles' projections) of
// those faces; none: the shadow of the part's up-facing triangles (its silhouette from above). Each type grows it as
// it says.
//
// REACH (blocked). Above its flutes the tool cannot cut: at a tip position (p, z) the tool is blocked when material
// lies within a zone's radius of the axis above the zone's start over the tip (the highest material within a disc is
// the drop of a flat cutter of that radius; plus the chord):
//   flutes  from the flute length (unknown: 4 diameters) up, radius R + radial + kReachMarginMm: the part above the
//           flutes beside the tool (a wall taller than the flutes reach);
//   neck    a stated neck wider than the cut: from the flute length, its radius + kReachMarginMm;
//   shank   a shank wider than the cut: from max(shoulder, neck length; else the flute length), its radius +
//           kReachMarginMm;
//   holder  with a holder and a stick-out: from the stick-out, its widest segment's radius + kHolderMarginMm.
// The types leave a blocked point out of their passes, with a warning. reachClear() is the quick test over a box (the
// highest triangle over the box grown by the widest zone, against the lowest tip in it). A MOVE is tested, not only its
// ends (a long straight pass beside a tall wall can have both ends clear and its middle blocked): along it at points
// at most kReachSampleNm apart, ends included, every point of the move then lies within kReachSampleNm / 2 of a tested
// point, which every zone's margin covers (kReachMarginMm, kHolderMarginMm >= that), so a stretch between two clear
// tested points is clear (with the tip at the lower of their heights or above: a higher tip is only clearer).
//
// LINKING (linkFinishing). Rapids only above the stock top: R0 = max(feed plane, stock top) is the lowest a rapid goes.
//   First pass: rapid to (start XY, clearance), APPROACH.
//   APPROACH to a pass start s: rapid down to max(R0, s.z + kApproachGapNm) (never lower than where the tool is), feed
//     down to s.z at the plunge feed (a vertical move ending at s.z >= D(s): free, THE SURFACE).
//   Between passes, from the end e of one to the start s of the next: STAY DOWN when |e s| <= kMaxStayDownDiameters
//     tool diameters and the PROVEN height H = max(e.z, s.z, segmentHeight(e, s)) is at most R0: feed up at e to H,
//     across at H, down to s.z (Link moves, cut feed; down at the plunge feed). segmentHeight samples the straight XY
//     move at most kLinkSampleNm apart (both ends included) and takes the largest tipAtGrown(sample, spacing / 2):
//     every point of the move is within spacing / 2 of a sample, so the tool at H anywhere on it is free (THE SURFACE).
//     Else RETRACT: feed up to R0 (if below), rapid up to the travel height, rapid across, APPROACH. The travel height
//     is the retract height when the rapid across is proven clear there (segmentHeight with a flat cutter of the widest
//     zone radius, samples kRapidSampleNm apart), else the clearance height (a fixture or the part above the retract
//     plane) when proven clear there, else that proven height above the clearance height (never through material),
//     with a warning. A stay-down link's move across at H must also be clear of REACH (moveClear), else it retracts.
//   After the last pass: feed up to R0 (if below), rapid up to the clearance height.
// Moves shorter than 1 nm are dropped. Statistics as the 2D types: cut length (every feed), rapid length, min and
// max Z.
//
// DETERMINISM: integer nanometres out, doubles in a fixed order (src/cam is built with strict floating point), no
// clock, no threads. CANCEL: polled by the callers per pass or level and here per pass.
#pragma once

#include "../../geom2d.h"
#include "../../link.h"
#include "drop_cutter.h"
#include "part_mesh.h"

#include <ray/cam.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ray::cam::surface3d {

inline constexpr Nm kFinishEpsNm = 1'000;      // the raise beyond the chord; the slack of a chord check
inline constexpr double kReachMarginMm = 0.05; // REACH: flutes, neck and shank zones' extra radius
inline constexpr double kHolderMarginMm = 0.5; // REACH: the holder's extra radius
inline constexpr Nm kReachSampleNm = 100'000;  // REACH: a move is tested at points at most this far apart
static_assert(static_cast<double>(kReachSampleNm) / 2 <= kReachMarginMm * 1e6, "REACH: the margin covers the gaps");
inline constexpr Nm kLinkSampleNm = 500'000;         // LINKING: stay-down proof samples at most this far apart
inline constexpr Nm kRapidSampleNm = 2'000'000;      // LINKING: rapid proof samples
inline constexpr Nm kApproachGapNm = 1'000'000;      // LINKING: rapids stop this far above a pass start (at the least)
inline constexpr double kMaxStayDownDiameters = 2.0; // LINKING: the longest stay-down link, in tool diameters

struct FinishParams {
    double radial = 0, axial = 0; // stock to leave, mm
    double tolerance = 0.01;      // mm
};

// What the checks found (CHECKS in each type's header).
struct FinishSetup {
    double R = 0, flat = 0, corner = 0; // the real tool, mm
    Nm r = 0;                           // its radius, nm
    std::int32_t feedCut = 0, feedPlunge = 0;
    Nm stockTop = 0, clearance = 0, retract = 0, feedPlane = 0, rapidFloor = 0; // absolute WCS Z; rapidFloor = R0
    FinishParams params;
    double chordMm = 0;   // THE MESH
    Nm raise = 0;         // THE SURFACE
    std::string title;    // "3D parallel finishing"
    std::string toolText; // "the 8 mm ball end mill"
};

// The checks every finishing type makes (tool: flat, bull nose or ball end mill with a usable diameter and corner;
// spindle; feeds; heights clearance >= retract >= feed plane, retract not below the stock top; picks are faces; a
// usable stock). InvalidArgument / Internal naming the cause.
Result<FinishSetup> checkFinishing(const GenerateInput& in, const FinishParams& p, std::string_view title);

class FinishSurface {
public:
    // THE MESH, the BVH, the floor, the outline and the reach zones. The kernel's meshing errors, Cancelled.
    static Result<std::unique_ptr<FinishSurface>> build(const GenerateInput& in, const FinishSetup& s, JobContext& ctx);

    Nm tipAt(geom2d::Pt p, std::uint32_t* hint = nullptr) const; // D(p); hint: drop_cutter.h DropCutter::drop
    Nm tipAtGrown(geom2d::Pt p, Nm by) const;                    // D of the tool grown sideways by `by`
    // SLOPE: the angle from vertical (degrees, 0 to 90) of the normal of mesh triangle `tri`, the drop's contact
    // triangle that tipAt's hint returns (the triangle that holds the tool up there); 0 for kNoHint (no contact: the
    // floor). On a curved face it is within the mesh's chord angle of the face's slope at the contact; where the tool
    // touches an edge or a crease it is the slope of one of the triangles that meet there.
    double contactSlopeDeg(std::uint32_t tri) const;
    Nm floorZ() const { return floor_; }
    Nm lowestPart() const { return lowest_; }
    // The proven height over the XY segment a-b (LINKING): samples at most `spacing` apart, the cutter grown by half.
    // `cutter` null: the tool with its stock (as tipAt).
    Nm segmentHeight(geom2d::Pt a, geom2d::Pt b, Nm spacing, const Cutter* cutter = nullptr) const;
    const geom2d::Regions& outline() const { return outline_; }

    struct Zone {
        double start = 0, radius = 0; // mm above the tip; mm from the axis
        std::string what;             // "flutes", "neck", "shank", "holder"
    };
    const std::vector<Zone>& zones() const { return zones_; }
    // The first zone that material reaches with the tool's tip at (p, z), or null (REACH).
    const Zone* blocked(geom2d::Pt p, Nm z) const;
    // True when no zone can be reached anywhere over `b` with the tip at minZ or higher.
    bool reachClear(const geom2d::Bounds& b, Nm minZ) const;
    // REACH, a MOVE: true when the straight XY move a-b with the tip at z (or higher) reaches no zone anywhere; else
    // false, with the first blocked tested point and its zone when asked for.
    bool moveClear(geom2d::Pt a, geom2d::Pt b, Nm z, const Zone** zone = nullptr, geom2d::Pt* at = nullptr) const;
    // The widest of the tool and its zones (mm), for the rapids.
    double widest() const { return widest_; }

    // FIXTURES: whether the setup has fixture bodies, and D over the part alone (its mesh without the fixtures'), the
    // cutter grown sideways by `by` (0: the tool with its stock, as tipAt). Without fixtures it is tipAtGrown.
    bool hasFixtures() const { return partDrop_ != nullptr; }
    Nm partTipAt(geom2d::Pt p, Nm by = 0) const;

    const DropCutter& dropCutter() const { return *drop_; }
    const Cutter& cutter() const { return cutter_; }
    std::size_t triangleCount() const { return mesh_.triangles.size(); }

private:
    FinishSurface() = default;
    TriMesh mesh_;
    Bvh bvh_;
    std::unique_ptr<DropCutter> drop_;
    TriMesh partMesh_; // FIXTURES: the part's triangles alone, when there are fixtures
    Bvh partBvh_;
    std::unique_ptr<DropCutter> partDrop_;
    Cutter cutter_; // the tool grown by the radial stock
    double axial_ = 0, raiseMm_ = 0, chordMm_ = 0, floorMm_ = 0, widest_ = 0;
    Nm floor_ = 0, lowest_ = 0;
    geom2d::Regions outline_;
    std::vector<Zone> zones_;
};

// One finishing pass: feed moves (Linear, or XY arcs at one Z), role Cut, from `start`.
struct FinishPass {
    link::Pt3 start;
    std::vector<Move> moves;
};

// LEADS (an option of parallel3d, waterline3d, scallop3d, pencil3d and flatarea3d, off by default). A lead-in before
// each pass and a lead-out after it, tangent in XY to the pass's first move at its start (its last move at its end; a
// move with no XY length there: no lead at that end):
//   line      a straight move of length r along the tangent, at the pass end's height;
//   arc       a quarter circle of radius r at the pass end's height, its centre r to one side of the pass end (an XY
//   arc
//             move, centre left of the travel: counter-clockwise);
//   vertical  a quarter circle of radius r in the vertical plane along the tangent: down from r above and r behind the
//             start onto it, and from the end up and on (kLeadPieces straight moves).
// PROOF, as the links (LINKING): every move of a lead is covered by samples q, each with the tool grown sideways by g
// free at the lower of the move's end heights (tipAtGrown(q, g) <= z: so is the tool anywhere within g of q, THE
// SURFACE), not on a fixture there (with fixture bodies, D over the part alone not below D: a lead does not skim a
// fixture), and no zone reached (REACH, a MOVE: g <= kLeadSampleNm / 2 <= kReachSampleNm / 2). The samples go out from
// the end on the pass, the first at that end itself, each covering up to the next: g starts at kLeadSampleNm / 2 and is
// halved where a sample is not free (by the pass's own end the tool touches the part, a waterline's contour or a pass
// beside a wall only fractions of a micrometre off it), down to kLeadMinGrowNm, then doubled again. An arc is tried on
// the side the caller prefers (the free side when it knows one), then on the other. A lead that is not proven is left
// out: the pass then starts (or ends) as before, the tool feeding down onto it (or up from it). Lead moves have the
// roles LeadIn and LeadOut and the cutting feed.
enum class LeadKind : std::uint8_t { None, Line, Arc, Vertical };
inline constexpr Nm kLeadSampleNm = 50'000; // LEADS: proof samples at most this far apart
static_assert(kLeadSampleNm <= kReachSampleNm, "LEADS: the reach test's spacing");
inline constexpr Nm kLeadMinGrowNm = 20; // LEADS: the smallest growth a proof sample is tried with
inline constexpr int kLeadPieces = 8;    // LEADS: straight moves of a vertical lead
struct LeadParams {
    LeadKind kind = LeadKind::None;
    Nm radius = 0;
    bool preferLeft = true; // the side an arc is tried on first (relative to the travel)
};
// "none", "line", "arc", "vertical" (anything else: None).
LeadKind leadKindOf(std::string_view text);
struct LeadCount {
    std::size_t wanted = 0, added = 0; // pass ends a lead was asked for (with an XY tangent), leads added
};
// LEADS: adds the proven lead-in and lead-out to `pass`.
void addLeads(FinishPass& pass, const LeadParams& p, const FinishSetup& s, const FinishSurface& surface,
              LeadCount& count);
// The warning when leads were asked for and none was proven (empty otherwise).
std::string leadWarning(const LeadParams& p, const LeadCount& count);

// LINKING. `warnings` gets linking's own, after what it holds.
Result<Toolpath> linkFinishing(const std::vector<FinishPass>& passes, const FinishSetup& s,
                               const FinishSurface& surface, std::vector<std::string> warnings, JobContext& ctx);

// Millimetres as text, rounded to the micrometre, no trailing zeros ("12.5", "-0.03").
std::string mmText(Nm nm);
std::string mmText(double mm);
// "X12.5 Y-3"
std::string atText(geom2d::Pt p);
Nm ceilNm(double mm);

} // namespace ray::cam::surface3d
