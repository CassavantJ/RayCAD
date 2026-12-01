// Plane geometry of the sketch mode (task T-092), without Qt: a display form of a sketch model (points, curves and
// their polylines in mm on the sketch plane), hit tests, and the constructions the drawing tools need (arc through
// three points, tangent arc, carriers crossing horizontal and vertical lines).
//
// Display only: nothing here decides geometry that is stored, except the coordinates the tools give new entities,
// which the solver then owns. The math library is used freely (src/ui is not deterministic code, PLAN.md 8).
#pragma once

#include <ray/api.h>

#include <optional>
#include <set>
#include <vector>

namespace ray::ui::sketchui {

// ---------- vectors ----------
inline Vec2 add(Vec2 a, Vec2 b)
{
    return {a.x + b.x, a.y + b.y};
}
inline Vec2 sub(Vec2 a, Vec2 b)
{
    return {a.x - b.x, a.y - b.y};
}
inline Vec2 mul(Vec2 a, double s)
{
    return {a.x * s, a.y * s};
}
inline double dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}
inline double cross(Vec2 a, Vec2 b)
{
    return a.x * b.y - a.y * b.x;
}
double length(Vec2 a);
double distance(Vec2 a, Vec2 b);
Vec2 unit(Vec2 a); // (0, 0) for a zero vector
Vec2 perpLeft(Vec2 a);
Vec2 polar(Vec2 center, double radius, double angle);
double angleOf(Vec2 v);     // atan2, radians
double normAngle(double a); // to [0, 2 pi)

constexpr double kPi = 3.14159265358979323846;

// ---------- the display form of a model ----------
struct ViewPoint {
    SketchEntId id;
    Vec2 p;
    bool construction = false;
    bool center = false; // the centre of an arc or circle
    bool used = false;   // some curve uses it (a lone point is not)
    bool origin = false; // the sketch's origin (ray_api/sketch_edit.h): fixed at (0, 0), maybe not in the model yet
};

struct ViewCurve {
    enum class Kind {
        Line,
        Arc,
        Circle,
        Spline,
        Slot,
        Ellipse,
        EllipseArc
    } kind = Kind::Line; // Ellipse: c centre, r minor radius; EllipseArc: the same, a and b its start and end
    SketchEntId id;
    bool construction = false;
    Vec2 a, b, c;                    // line ends; arc start, end; arc / circle centre; slot centres a, b
    double r = 0;                    // arc / circle radius; slot half width
    bool ccw = true;                 // arc direction
    Vec2 majorEnd;                   // Ellipse, EllipseArc: the end of the major semi-axis
    double start = 0;                // arc: angle of a
    double sweep = 0;                // arc: angle from a to b in its direction (> 0)
    std::vector<SketchEntId> points; // the point entities it uses
    std::vector<Vec2> poly;          // the curve as a polyline (closed curves repeat their first point)
};

class SketchView {
public:
    SketchView() = default;
    explicit SketchView(const sketch::Sketch& model);
    // The model's view with the sketch's origin `origin` (its id) marked, and added at (0, 0) when the model does
    // not have it yet: the sketch mode shows it, snaps to it and picks it like a point.
    SketchView(const sketch::Sketch& model, const SketchEntId& origin);

    const std::vector<ViewPoint>& points() const { return points_; }
    const std::vector<ViewCurve>& curves() const { return curves_; }
    std::optional<Vec2> point(const SketchEntId& id) const;
    const ViewPoint* pointEntry(const SketchEntId& id) const;
    const ViewCurve* curve(const SketchEntId& id) const;
    // The curves that use a point.
    std::vector<const ViewCurve*> curvesAt(const SketchEntId& point) const;
    // The sketch's origin (nullptr when this view was made without it).
    const ViewPoint* origin() const;
    // Nothing but (maybe) the origin.
    bool empty() const;
    // Bounds of everything but the origin (nullopt when empty).
    std::optional<std::pair<Vec2, Vec2>> bounds() const;

    struct Hit {
        enum class Kind { None, Point, Curve } kind = Kind::None;
        SketchEntId id;
        Vec2 at;      // the point, or the nearest point on the curve
        double d = 0; // distance from the query, mm
    };
    // The point within `tol` nearest `q` (points win over curves; another point wins over the origin it lies on), else
    // the nearest curve within `tol`. Entities in `exclude` are skipped.
    Hit hit(Vec2 q, double tol, const std::set<SketchEntId>& exclude = {}) const;
    Hit hitPoint(Vec2 q, double tol, const std::set<SketchEntId>& exclude = {}) const;
    Hit hitCurve(Vec2 q, double tol, const std::set<SketchEntId>& exclude = {}) const;

private:
    std::vector<ViewPoint> points_; // sorted by id
    std::vector<ViewCurve> curves_; // in model order
};

// ---------- the sketch grid (view.sketchGrid, view.sketchGridSnap) ----------
// One spacing for the grid drawn and the grid snapped to: 1, 2 or 5 times a power of ten in the display unit
// (`unitMm`: 1 for mm, 25.4 for inches), the smallest whose lines are at least `minPx` apart where one pixel is
// `mmPerPx` mm; major lines on every multiple of the next power of ten. nullopt when the scale is not usable.
struct GridSpacing {
    double minor = 0;          // mm
    double major = 0;          // mm
    long long majorEvery = 10; // minor steps per major line
};
inline constexpr double kGridMinPx = 14.0;
std::optional<GridSpacing> gridSpacing(double mmPerPx, double unitMm, double minPx = kGridMinPx);
// The grid crossing nearest q (lines through the origin every `step` mm along x and y).
Vec2 nearestGridPoint(Vec2 q, double step);

// ---------- curves ----------
// A whole ellipse as a closed polyline (centre, end of the major semi-axis, minor radius).
std::vector<Vec2> ellipsePolyline(Vec2 center, Vec2 majorEnd, double minorRadius);
// Part of one, from start to end (points on it), counter-clockwise or not.
std::vector<Vec2> ellipseArcPolyline(Vec2 center, Vec2 majorEnd, double minorRadius, Vec2 start, Vec2 end, bool ccw);
// The polyline of a circle arc from angle `start` sweeping `sweep` (signed: positive counter-clockwise).
std::vector<Vec2> arcPolyline(Vec2 center, double r, double start, double sweep);
std::vector<Vec2> splinePolyline(const std::vector<Vec2>& control, int degree, bool closed);
// A slot's outline: two sides and two half-circle caps around the centres a and b, half width r.
std::vector<Vec2> slotPolyline(Vec2 a, Vec2 b, double r);
// The nearest point to q on a curve (analytic for lines, arcs and circles; the polyline otherwise).
Vec2 nearestOn(const ViewCurve& c, Vec2 q);
// Tangent direction (unit) of a line or arc at one of its ends, pointing away from the curve's body:
// the direction a curve continuing tangentially from that end leaves in.
std::optional<Vec2> tangentOut(const ViewCurve& c, const SketchEntId& endPoint);

// The centre of the circle through three points; nullopt when they are (nearly) in line.
std::optional<Vec2> circleThrough(Vec2 a, Vec2 b, Vec2 c);
// An arc from `start`, leaving in direction `dir` (unit), ending at `end`: its centre and direction (ccw).
struct ArcFit {
    Vec2 center;
    bool ccw = true;
    double r = 0;
};
std::optional<ArcFit> tangentArc(Vec2 start, Vec2 dir, Vec2 end);
// Where the carrier of a line or circle (arcs: their circle) meets the line y = value (horizontal) or x = value.
std::vector<Vec2> crossAxisLine(const ViewCurve& c, bool horizontal, double value);

} // namespace ray::ui::sketchui
