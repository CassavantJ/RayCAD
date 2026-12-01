// Hidden-line projection for 2D drawings (feature-gaps.md 2.4). Not one of the contract headers in include/ray: a seam
// for src/drawing, as mesh_batch.h is for src/api. hlr.cpp says how it runs.
#pragma once

#include <ray/kernel.h>

#include <optional>
#include <span>
#include <vector>

namespace ray::kernel {

// The projection: an orthographic view looking along `dir`, with `up` up. Projected coordinates are x along
// dir x up, y along up, in mm, with the model origin at (0, 0).
struct HlrView {
    Vec3 dir{0, 1, 0};
    Vec3 up{0, 0, 1};
};

// What an edge piece is: a sharp edge, a tangent (smooth) edge, or the outline (silhouette) of a curved face.
enum class HlrClass : std::uint8_t { Sharp, Smooth, Outline };

// One visible or hidden piece of a projected edge. A line or a circular arc stays one (`kind`); any other curve is a
// polyline within `chordTol` of the projected curve.
struct HlrCurve {
    enum class Kind : std::uint8_t { Line, Arc, Polyline } kind = Kind::Line;
    HlrClass cls = HlrClass::Sharp;
    bool visible = true;
    std::vector<Vec2> pts;     // Line: {a, b}; Arc: {start, end}; Polyline: the points
    Vec2 centre{};             // Arc
    double radius = 0;         // Arc
    bool ccw = true;           // Arc: from start to end counter-clockwise
    std::uint32_t body = 0;    // index into the shapes given
    std::optional<SubId> edge; // the model edge it shows (also an Outline drawn on one); none for a silhouette
};

// Where a hole or a round boss is: a circle seen end on (a centre mark) or a cylinder seen from the side (a centre
// line along its axis), for every cylinder or cone made of faces that together go more than half way round.
struct HlrCentreMark {
    Vec2 centre{};
    double radius = 0;
    std::uint32_t body = 0;
};
struct HlrCentreLine {
    Vec2 a{}, b{}; // the axis from end to end of the faces, projected
    double radius = 0;
    std::uint32_t body = 0;
};

struct HlrResult {
    std::vector<HlrCurve> curves;
    std::vector<HlrCentreMark> marks;
    std::vector<HlrCentreLine> axes;
    Box3 bounds{}; // of every curve (x, y; z 0); empty (min > max) when there is none
};

struct HlrOptions {
    bool hidden = true;     // compute hidden pieces
    bool smooth = true;     // tangent edges
    bool centres = true;    // centre marks and lines
    double chordTol = 0.01; // mm, for curves that are not lines or arcs
};

// The exact hidden-line projection (HLRBRep_Algo) of `shapes` together: each hides the others. Sorted so the result
// does not depend on OCCT's internal order: by body, class, visibility, then the first point. Checks ctx.cancel before
// and after the hidden-line pass; the pass itself (seconds for a large part) runs to its end. KernelFailure when OCCT
// fails, InvalidArgument for a zero or parallel dir and up, Cancelled.
Result<HlrResult> projectHidden(std::span<const Shape> shapes, const HlrView& view, const HlrOptions& options,
                                JobContext& ctx);

// The box of `shapes` in the view's projected coordinates (x, y), z along -dir (towards the eye); cheap (no hidden
// lines). Empty (min > max) for no shapes.
Result<Box3> projectedBounds(std::span<const Shape> shapes, const HlrView& view);

} // namespace ray::kernel
