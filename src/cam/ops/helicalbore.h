// The "helicalbore" operation type (feature gap 10), private to src/cam and its tests: a round hole or counterbore
// milled to size with an end mill on a helix. Parameters: schemas/ops/helicalbore.schema.json; the pattern every type
// follows: docs/operation_types.md.
//
// WHY A TYPE OF ITS OWN. pocket2d picks floor faces or closed edge outlines (a through hole has no floor), clears in
// rings per step-down with a helix only as its entry, and has no finishing helix; a bore wants one continuous helix to
// depth from hole picking, as the drilling operation picks holes.
//
// HOLES. Each selected element must be a face of a hole recognised along the setup's Z (recognizeHoles, the drilling
//   operation's rules); its centre (x, y). Target "bore": the main bore B (RecognizedHole::bore), top B.zTop, bottom
//   B.zBottom, or for a through hole the hole's exit less the breakthrough. Target "counterbore": the first cylinder
//   above B wider than it (none: refused), to its floor. Param depthFrom "value": the bottom is the hole's top less the
//   depth. Holes in the shortest-path order from the work origin, or the selection's.
// RADII (tool centre, nm): finished Rf = D / 2 - Dt / 2 - stockToLeave (D the param diameter, else the target's;
//   Dt the tool's); roughing Rr = Rf - finishAllowance with the finishing pass, else Rf. Rr must be at least 0.01 mm.
//   When Rr > Dt / 2 the tool does not reach the centre: a core of diameter 2 Rr - Dt is left unless the hole was
//   drilled first (a warning).
// PITCH: param pitch, else 2 pi R tan(rampAngle) for the helix's radius R; at least 0.01 mm. A helix of height H turns
//   N = ceil(H / pitch) times in 2N half-turn arcs about the centre, every arc's end exactly on the circle and the k-th
//   at H k / (2N) rounded half to even, the last exactly at the end.
// DIRECTION: the spindle must turn clockwise; climb travels counter-clockwise (G3), conventional clockwise (G2).
// MOTION per hole: rapid at the clearance over (x + Rr, y); rapid down to the retract plane (hole top + retract); rapid
//   to the feed plane (hole top + feedPlane), where the helix starts; the helix down to the bottom at the ramp feed
//   (0: the cutting feed); one flat circle at the bottom at the cutting feed. Finishing: a radial move out to Rf at the
//   lead-in feed (with compensation, it switches G41 climb / G42 conventional on), one flat circle, a helix UP to the
//   feed plane at the finish pitch (0: the roughing pitch of Rf), a radial move back to Rr at the lead-out feed
//   (compensation off). Without it: a radial move in by min(0.5 mm, Rr) at the lead-out feed. Then rapid up to the
//   clearance. Compensation "control" programs the finishing pass on the wall's radius (Rf + Dt / 2) and "wear" on
//   Rf, both with the G41/G42 flag; both need the finishing pass.
// REFUSED, naming the cause: a tool that is not an end mill (flat or bull nose); a counter-clockwise spindle; a tool
//   not smaller than the bore; a radius under 0.01 mm; flutes or stick-out too short for the depth; a pitch under
//   0.01 mm or more than 100000 turns; compensation in the control without the finishing pass; a counterbore target on
//   a hole without one; a clearance below the highest point of the stock, the part bodies or the fixture bodies (their
//   boxes in the WCS, mill::highestNm), since the tool travels between the holes at the clearance height.
#pragma once

#include <ray/cam.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::cam::ops {

// Everything generate needs, worked out (and checked) once: the toolpath's moves.
struct HelicalBorePlan {
    Toolpath path; // moves, start, stats and warnings; operation id not set
};

Result<HelicalBorePlan> planHelicalBore(const GenerateInput& in, JobContext& ctx);

std::unique_ptr<IOperationType> makeHelicalBoreOperationType();

} // namespace ray::cam::ops
