// Private to src/cam (3D operations; first used by parallel3d and waterline3d): the DROP-CUTTER. For a tool whose axis
// stands vertical at (x, y), the highest height of its tip at which it touches a triangle mesh (part_mesh.h), found
// with the mesh's BVH. Everything here is millimetres in the mesh's frame (the WCS) and double precision; callers round
// the result up to nanometres.
//
// THE TOOL (Cutter). A solid of revolution about its axis, from its tip up: a flat disc of radius `flat` at the tip,
// joined to a vertical cylinder of radius R = flat + corner by a quarter torus of tube radius `corner` (centre circle
// of radius `flat` at height `corner` above the tip). flat end mill: corner 0; ball end mill: flat 0, corner = R; bull
// nose: both. The cylinder carries on upward without end, so material anywhere above the tip within R of the axis
// holds the tool up (an overhang counts: a 3-axis tool cannot get under it). The height of the lower surface above the
// tip at distance d <= R from the axis is h(d) = 0 for d <= flat, else corner - sqrt(corner^2 - (d - flat)^2). The tool
// with its tip at height t touches a material point p (horizontal distance d <= R) exactly when t = p.z - h(d), and
// is free of it above. So the drop (the lowest free tip height, which is also the first touch coming down) is the
// largest p.z - h(d(p)) over every mesh point within R, or kNoContact when no triangle comes within R.
//
// PER TRIANGLE (triangleContact), the largest p.z - h(d) over the triangle is found exactly at one of:
//   VERTEX  each vertex within R: its z - h(d).
//   FACET   the tool's support point against the triangle's plane: with n the plane's unit normal pointing up
//           (nz > 0; planes with nz <= 1e-12 are vertical and their largest value lies on an edge), the point of the
//           tool lowest along n lies at the axis moved by -flat nh/|nh| - corner nh (nh = (nx, ny); for a level plane
//           anywhere on the flat, taken at the axis), corner (1 - nz) above the tip. When that point's projection lies
//           in the triangle (closed), the tip is the plane's height there less corner (1 - nz). A value outside the
//           triangle's own Z range (a near-vertical facet's ill-conditioned plane) is discarded; the edges cover it.
//   EDGE    in the edge's line, u the distance along it from the foot of the perpendicular from the axis (perpendicular
//           distance e), d(u) = sqrt(e^2 + u^2) and z(u) linear. Where d <= flat (|u| <= sqrt(flat^2 - e^2)) the value
//           is z(u), largest at an end of that stretch. Where flat <= d <= R the value g(u) = z(u) - h(d(u)) is concave
//           (d - flat >= 0 is convex in u, its square too, so corner^2 - (d - flat)^2 is concave, its square root
//           concave, plus a linear term), on at most two stretches (u >= 0 and u <= 0); its largest value on each
//           stretch clipped to the edge is at an end where g' does not point inward, else found by bisection on the
//           sign of g' (monotone), 64 halvings. The value returned there is an UPPER BOUND of the maximum: the smaller
//           of the two tangent lines' values over the last bracket [lo, hi] (g(lo) + g'(lo)(hi - lo), g(hi) - g'(hi)(hi
//           - lo), each at least the maximum of a concave function), never less than g(lo) and g(hi). So the edge case
//           never returns less than the true contact (CONSERVATIVE), and exceeds it by rounding only. 40 halvings (the
//           bound holds whatever the bracket's width; it is then tight to about 1e-11 of the stretch's slope). A BALL
//           (flat 0) has the closed form u* = m sqrt(corner^2 - e^2) / sqrt(1 + m^2) (m the edge's slope), clamped to
//           the stretch, its value raised by 1e-11 mm for rounding.
// An edge is skipped when its higher end less h(e) is not above the best contact so far (no point of it is nearer
// than e). A vertical edge (no XY length) has its largest value at its top vertex. The triangle's result is clamped
// to its highest Z (no contact can be higher; an upper bound may round past it). Points within 1e-9 mm beyond R are
// taken as at R (rounding of d errs towards contact).
//
// THE WALK (drop). Depth first over the BVH from the root, a node skipped when its XY box is farther than R from the
// axis or when its bound box.max.z - h(the box's nearest distance) is not above the best contact so far (no point in it
// can give more: h grows with d), the child with the larger bound visited first. Deterministic: the result is the
// maximum over the same candidate set whatever the order (max of doubles is exact). A HINT triangle's contact seeds
// the best so far (it is a true contact, so nothing is pruned that could be higher): pruning then starts at once. A
// result can differ by rounding (ulps) with the hint, as the set of triangles visited differs; a caller's sequence of
// drops and hints is deterministic, so its results are too. Read-only: any number of threads may drop at once.
//
// WHAT THE CALLER ADDS (finishing.h): the mesh is not the surface (it lies within about the kernel's chord tolerance of
// a curved face, either side), so a caller raises the result by that chord plus a small epsilon; stock to leave is a
// bigger cutter (finishing.h STOCK TO LEAVE).
#pragma once

#include "part_mesh.h"

#include <limits>

namespace ray::cam::surface3d {

inline constexpr double kNoContact = -std::numeric_limits<double>::infinity();
inline constexpr double kReachEpsMm = 1e-9;           // a point this far beyond R is taken as at R
inline constexpr std::uint32_t kNoHint = 0xffffffffu; // DropCutter::drop: no hint

struct Cutter {
    double flat = 0;   // radius of the flat bottom, mm, >= 0
    double corner = 0; // corner (torus tube) radius, mm, >= 0
    double radius() const { return flat + corner; }
    // h(d): the lower surface's height above the tip at distance d from the axis (d clamped to [0, R]).
    double heightAt(double d) const;
};

// The largest p.z - h(d(p)) over triangle (a, b, c) for the tool's axis at (x, y), or kNoContact when no point of it
// lies within R (PER TRIANGLE above), at most the triangle's highest Z. With `floor`: an edge that cannot give more
// than floor (its higher end less h(its distance)) is skipped, so a result at or below floor may be kNoContact.
double triangleContact(const Cutter& cutter, double x, double y, const Vec3& a, const Vec3& b, const Vec3& c,
                       double floor = kNoContact);

class DropCutter {
public:
    // Both must outlive the drop-cutter.
    DropCutter(const TriMesh& mesh, const Bvh& bvh) : mesh_(mesh), bvh_(bvh) {}

    // The tip height (mm) at which `cutter` with its axis at (x, y) first touches the mesh coming down, or kNoContact.
    // `hint` (optional, in and out): a triangle whose contact here seeds the best so far (any triangle's contact is a
    // true lower bound of the drop, so the walk prunes from it at once); out: the triangle that gave the result. A
    // caller dropping at points close together passes the last one's (THE WALK).
    double drop(const Cutter& cutter, double x, double y, std::uint32_t* hint = nullptr) const;

    // The highest Z of the triangles whose XY boxes meet the rectangle [x0, x1] x [y0, y1] (a quick upper bound of the
    // material over it), or kNoContact.
    double highestOver(double x0, double y0, double x1, double y1) const;

    const TriMesh& mesh() const { return mesh_; }

private:
    const TriMesh& mesh_;
    const Bvh& bvh_;
};

} // namespace ray::cam::surface3d
