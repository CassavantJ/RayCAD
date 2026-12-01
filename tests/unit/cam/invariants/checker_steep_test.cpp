// The gouge check on long steep moves (task T-058, after the 3D finishing types): a straight move and a helical arc
// climbing along a 60 degree slope and a steep helix down a conical pocket's wall, each 3 um clear of the part, pass
// with flat, ball and bull nose tools; the same moves shifted into the part by 0.05 and 0.5 mm are reported as gouges.
// Before the checker split such a piece in its parameter, its bound paired the lowest tip within reach of a square with
// the square's nearest distance to the path, never settled on a long steep piece, and reported the upper bound as a
// gouge: the ball and the bull nose climbing the slope read 2.19 mm and 0.73 mm (README.md, "Part contacts").
#include "checker_test_util.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ray;
using namespace ray::cam;
using namespace ray::cam::invariants;
using namespace ray::cam::invariants::test;

namespace {

constexpr double kPi = 3.14159265358979323846;

// A tool given by its shape: f the flat's radius, c the corner radius (flat: c 0; ball: f 0), radius f + c.
struct Shape3 {
    const char* name;
    lib::Tool tool;
    double f, c;
};

std::vector<Shape3> tools()
{
    lib::Tool bull = flatMill(6);
    bull.type = lib::ToolType::BullEndMill;
    bull.cornerRadius = 1;
    return {{"flat 6", flatMill(6), 3, 0}, {"ball 6", ballMill(6), 0, 3}, {"bull 6 r1", bull, 2, 1}};
}

Claims steepClaims(const ResolvedGeometry& g)
{
    Claims k = claims(g);
    k.initialStock = InitialStock::Part; // no stock: the part contacts alone
    k.rapidFloorZ = -40;                 // the M2 floor out of the way: the rapids go down beside the part
    return k;
}

// ---------- A straight climb along a slope ----------
// A block x -10..30, y -30..0, Z -5..0 whose top rises from (x 0, Z 0) at 60 degrees to Z 20 (x 11.55) and is level
// beyond. The slope's outward normal n = (-sin 60, 0, cos 60); its plane n . P = 0.
constexpr double kSlope = 60 * kPi / 180;

kernel::Shape slopeBlock()
{
    const double xs = 20 / std::tan(kSlope);
    const auto line = [](Vec2 a, Vec2 b) {
        return kernel::ProfileCurve{kernel::ProfileCurve::Kind::Line, {a, b}};
    };
    kernel::ProfileLoop loop;
    loop.curves = {line({-10, -5}, {30, -5}), line({30, -5}, {30, 20}), line({30, 20}, {xs, 20}),
                   line({xs, 20}, {0, 0}),    line({0, 0}, {-10, 0}),   line({-10, 0}, {-10, -5})};
    const kernel::Profile p{kernel::Plane{Vec3{0, 0, 0}, Vec3{0, -1, 0}, Vec3{1, 0, 0}}, {loop}};
    JobContext ctx;
    auto r = kernel::extrude(p, 30, 0, ctx);
    REQUIRE(r);
    return r->op.shape;
}

// The tip at height z with the tool `clear` mm from the slope along its normal (negative: into it), at y -15. The
// tool's extent towards the plane (its support in -n, from the tip) is f |nx| + c (1 - nz).
Vec3 onSlope(const Shape3& t, double z, double clear)
{
    const double nx = -std::sin(kSlope), nz = std::cos(kSlope);
    const double support = t.f * std::abs(nx) + t.c * (1 - nz);
    return Vec3{(nz * z - support - clear) / -nx, -15, z};
}

// Down beside the slope, one straight feed up along it from Z 2 to Z 16 (8.1 mm in XY, 14 mm in Z), straight up.
Toolpath slopeClimb(const Shape3& t, double clear)
{
    const Vec3 a = onSlope(t, 2, clear), b = onSlope(t, 16, clear);
    PathBuilder p(Vec3{a.x, a.y, 40});
    p.rapid(Vec3{a.x, a.y, a.z + 2}, MoveRole::Approach);
    p.feed(a, 300, MoveRole::Plunge);
    p.feed(b, 800);
    p.feed(Vec3{b.x - 1, b.y, b.z}, 800, MoveRole::Link); // off the slope before the rapid up
    p.rapid(Vec3{b.x - 1, b.y, 40}, MoveRole::Retract);
    return p.take();
}

// A helical arc up the slope: radius 50 about (x, -65) through the tip at Z 2 (`clear` from the slope there), turning
// clockwise through 0.16 radian (8 mm in XY) while Z rises 50 tan 60 per radian (13.9 mm), tangent to the slope at its
// start: x = x0 + 50 sin a, so it draws away from the slope by 50 (a - sin a) sin 60, up to 0.03 mm at its end.
Toolpath slopeHelix(const Shape3& t, double clear)
{
    constexpr double kRa = 50, kSweep = 0.16;
    const Vec3 a = onSlope(t, 2, clear);
    const Vec2 centre{a.x, a.y - kRa};
    const Vec3 b{centre.x + kRa * std::sin(kSweep), centre.y + kRa * std::cos(kSweep),
                 a.z + kRa * std::tan(kSlope) * kSweep};
    PathBuilder p(Vec3{a.x, a.y, 40});
    p.rapid(Vec3{a.x, a.y, a.z + 2}, MoveRole::Approach);
    p.feed(a, 300, MoveRole::Plunge);
    p.arc(b, centre, false, 800);
    p.feed(Vec3{b.x - 1, b.y, b.z}, 800, MoveRole::Link);
    p.rapid(Vec3{b.x - 1, b.y, 40}, MoveRole::Retract);
    return p.take();
}

// ---------- A helix down a conical wall ----------
// A block 40 x 40, Z -20..0, with a conical pocket about (20, 20): radius 6 at its floor Z -15, its wall leaning out 30
// degrees from the vertical (radius 6 + (z + 15) tan 30 at height z).
constexpr double kLean = 30 * kPi / 180;

kernel::Shape conePocket()
{
    const double top = 16; // the cone reaches Z 1, above the block
    const auto line = [](Vec2 a, Vec2 b) {
        return kernel::ProfileCurve{kernel::ProfileCurve::Kind::Line, {a, b}};
    };
    kernel::ProfileLoop loop;
    const double rt = 6 + top * std::tan(kLean);
    loop.curves = {line({0, 0}, {6, 0}), line({6, 0}, {rt, top}), line({rt, top}, {0, top}), line({0, top}, {0, 0})};
    const kernel::Profile p{kernel::Plane{Vec3{20, 20, -15}, Vec3{0, -1, 0}, Vec3{1, 0, 0}}, {loop}};
    JobContext ctx;
    auto cone = kernel::revolve(p, Vec3{20, 20, -15}, Vec3{0, 0, 1}, 2 * kPi, ctx);
    REQUIRE(cone);
    return cut(box(Vec3{0, 0, -20}, Vec3{40, 40, 0}), cone->op.shape);
}

// The radius about the cone's axis that puts the tool `clear` mm from the wall (negative: into it) with its tip at z:
// in the half-plane of the axis the tool's corner circle (radius f + rho, height z + c) is c + clear from the wall's
// line.
double onCone(const Shape3& t, double z, double clear)
{
    return 6 + std::tan(kLean) * (z + t.c + 15) - (t.c + clear) / std::cos(kLean) - t.f;
}

// Down the pocket's axis, out to the start, a half turn of helix from Z -2 to Z -12 at the radius that is `clear` from
// the wall at Z -12 (18.6 mm of arc, 10 mm of Z), back to the axis and up. Higher up the wall is farther.
Toolpath coneHelix(const Shape3& t, double clear)
{
    const double rho = onCone(t, -12, clear);
    PathBuilder p(Vec3{20, 20, 40});
    p.rapid(Vec3{20, 20, -1}, MoveRole::Approach);
    p.feed(Vec3{20 + rho, 20, -2}, 300, MoveRole::Link);
    p.arc(Vec3{20 - rho, 20, -12}, Vec2{20, 20}, true, 800);
    p.feed(Vec3{20, 20, -12}, 800, MoveRole::Link);
    p.rapid(Vec3{20, 20, 40}, MoveRole::Retract);
    return p.take();
}

void gougeOf(const std::vector<Finding>& f, double depth)
{
    onlyThis(f, "gouge");
    const Finding* g = find(f, "gouge");
    REQUIRE(g != nullptr);
    // The checker measures how deep the part's material lies inside the tool (min of its horizontal and vertical depth,
    // checker.h): on a smooth contact at least the normal overlap `depth`; at a flat end mill's sharp corner against a
    // face at angle a, depth / (sin a + cos a), at least depth / sqrt 2. Either way within the error bound of that, and
    // a contact is measured to a tenth.
    const ErrorBounds e = errorBounds(CheckOptions{}, Box3{});
    CHECK(g->measured > (depth / std::sqrt(2.0) - e.partBelow) / 1.1);
    CHECK(g->measured < 2.5 * depth + 0.01);
}

} // namespace

TEST_CASE("invariants: a long steep climb along a slope, clear by 3 um, passes; into it, a gouge",
          "[cam][invariants][geometry][steep]")
{
    const kernel::Shape part = slopeBlock();
    const ResolvedGeometry g = geometryOn(part);
    const Claims c = steepClaims(g);
    for (const Shape3& t : tools()) {
        DYNAMIC_SECTION(t.name)
        {
            clean(run(slopeClimb(t, 0.003), g, t.tool, c));
            gougeOf(run(slopeClimb(t, -0.05), g, t.tool, c), 0.05);
            gougeOf(run(slopeClimb(t, -0.5), g, t.tool, c), 0.5);
            clean(run(slopeHelix(t, 0.003), g, t.tool, c));
            gougeOf(run(slopeHelix(t, -0.05), g, t.tool, c), 0.05);
            gougeOf(run(slopeHelix(t, -0.5), g, t.tool, c), 0.5);
        }
    }
}

TEST_CASE("invariants: a steep helix down a conical wall, clear by 3 um, passes; into it, a gouge",
          "[cam][invariants][geometry][steep]")
{
    const kernel::Shape part = conePocket();
    const ResolvedGeometry g = geometryOn(part);
    const Claims c = steepClaims(g);
    for (const Shape3& t : tools()) {
        DYNAMIC_SECTION(t.name)
        {
            clean(run(coneHelix(t, 0.003), g, t.tool, c));
            gougeOf(run(coneHelix(t, -0.05), g, t.tool, c), 0.05);
            gougeOf(run(coneHelix(t, -0.5), g, t.tool, c), 0.5);
        }
    }
}
