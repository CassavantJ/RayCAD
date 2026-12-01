// 3D finishing (gap B3): the drop-cutter (src/cam/ops/surface3d/drop_cutter.h) against analytic shapes and brute
// force, and the two finishing types, parallel3d and waterline3d, on a part with an overhanging sphere cap, a drafted
// boss and a round pocket, with flat, ball and bull nose end mills, stock to leave 0 and above 0. Every toolpath goes
// through the independent invariant checker (tests/unit/cam/invariants: the tool as a solid of revolution, its ball or
// torus corner exact, against the part meshed at 1 um and grown by the stock to leave, every feed move and every rapid)
// and through a second independent check written here: the tool's lower surface sampled densely along every move
// against the part's analytic top heights. Then: no rapid below the stock top; the surface is finished (the envelope
// of the tool's lower surface over a flat face and the sphere cap; the waterline's distance to the boss's drafted
// walls); and, hidden ("[.measure]"), the time of a 100 x 100 mm part at a 0.2 mm stepover.
#include "pocket2d_test_util.h"

#include "cam/ops/parallel3d/op.h"
#include "cam/ops/surface3d/drop_cutter.h"
#include "cam/ops/surface3d/finishing.h"
#include "cam/ops/surface3d/part_mesh.h"
#include "cam/ops/waterline3d/op.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace ray::cam {
namespace {

namespace ct = test;
namespace s3 = surface3d;
using Catch::Matchers::ContainsSubstring;

// ---------- Small meshes ----------

struct Meshed {
    s3::TriMesh mesh;
    s3::Bvh bvh;
};

Meshed meshOf(const std::vector<std::array<Vec3, 3>>& tris)
{
    Meshed m;
    for (const auto& t : tris) {
        s3::Triangle tri;
        for (std::size_t k = 0; k < 3; ++k) {
            tri.v[k] = static_cast<std::uint32_t>(m.mesh.vertices.size());
            m.mesh.vertices.push_back(t[k]);
        }
        m.mesh.triangles.push_back(tri);
    }
    JobContext ctx;
    auto b = s3::Bvh::build(m.mesh, ctx);
    REQUIRE(b);
    m.bvh = std::move(*b);
    return m;
}

Meshed meshOf(const kernel::Shape& s, double chord)
{
    Meshed m;
    JobContext ctx;
    const std::vector<kernel::Shape> shapes{s};
    auto mesh = s3::meshShapes(shapes, Xform::identity(), chord, ctx);
    REQUIRE(mesh);
    m.mesh = std::move(*mesh);
    auto b = s3::Bvh::build(m.mesh, ctx);
    REQUIRE(b);
    m.bvh = std::move(*b);
    return m;
}

// The lower surface of a tool (flat radius f, corner c) at distance d from its axis, written here again from the
// definition (a disc, then a quarter circle).
double lower(double f, double c, double d)
{
    if (d <= f) {
        return 0;
    }
    const double w = std::min(d - f, c);
    return c - std::sqrt(std::max(0.0, c * c - w * w));
}

struct ToolShape {
    const char* name;
    double f, c;
};
const std::vector<ToolShape> kShapes = {{"flat", 3, 0}, {"ball", 0, 3}, {"bull", 2, 1}};

kernel::Shape unite(const kernel::Shape& a, const kernel::Shape& b)
{
    JobContext ctx;
    auto r = kernel::boolean(kernel::BoolOp::Union, a, b, ctx);
    if (!r) {
        FAIL("union failed: " << r.error().message);
    }
    return r->shape;
}

kernel::Shape sphereCap(double cx, double cy, double cz, double R, double z0)
{
    const double h0 = z0 - cz;
    const double base = std::sqrt(R * R - h0 * h0);
    const double top = cz + R - z0;
    kernel::ProfileLoop loop;
    loop.curves = {ct::lineC({0, 0}, {base, 0}), ct::arcC({base, 0}, {0, top}, {0, cz - z0}, R),
                   ct::lineC({0, top}, {0, 0})};
    const kernel::Profile p{kernel::Plane{Vec3{cx, cy, z0}, Vec3{0, -1, 0}, Vec3{1, 0, 0}}, {loop}};
    JobContext ctx;
    auto r = kernel::revolve(p, Vec3{cx, cy, z0}, Vec3{0, 0, 1}, 2 * ct::kPi, ctx);
    if (!r) {
        FAIL("revolve failed: " << r.error().message);
    }
    return r->op.shape;
}

kernel::Shape drafted(std::vector<kernel::ProfileLoop> loops, double z0, double height, double draftRad)
{
    const kernel::Profile p{kernel::Plane{Vec3{0, 0, z0}, Vec3{0, 0, 1}, Vec3{1, 0, 0}}, std::move(loops)};
    JobContext ctx;
    auto r = kernel::extrude(p, height, draftRad, ctx);
    if (!r) {
        FAIL("extrude failed: " << r.error().message);
    }
    return r->op.shape;
}

// ---------- The part ----------
// adaptive3d_test.cpp's gouge part: a block x 0..60, y 0..50, Z -20..0; a sphere cap of radius 12 about (18, 25, 3)
// (top Z 15, its equator at Z 3 overhangs its base circle of radius 11.62 at Z 0); a boss x 40..52, y 6..18 rising 8
// mm with a 10 degree draft; a round pocket r 6 at (46, 37) down to Z -8.
constexpr double kDraft = 10 * ct::kPi / 180;

const kernel::Shape& bossAlone()
{
    static const kernel::Shape s = drafted({ct::roundedRect(40, 6, 52, 18, 0)}, 0, 8, kDraft);
    return s;
}

const kernel::Shape& gougePart()
{
    static const kernel::Shape part = [] {
        kernel::Shape s = ct::box(Vec3{0, 0, -20}, Vec3{60, 50, 0});
        s = unite(s, sphereCap(18, 25, 3, 12, 0));
        s = unite(s, bossAlone());
        s = ct::cut(s, ct::prism({ct::circleLoop(46, 37, 6)}, -8, 1));
        return s;
    }();
    return part;
}

// Whether the boss's draft leans in (its top smaller than its base), read from the kernel's own box of it.
bool draftLeansIn()
{
    return kernel::bounds(bossAlone()).max.x < 52.5;
}

// The highest material over (x, y) of the gouge part, from its definition (not from any mesh); -inf: none.
double partTop(double x, double y)
{
    double top = -std::numeric_limits<double>::infinity();
    if (x >= 0 && x <= 60 && y >= 0 && y <= 50) {
        top = std::hypot(x - 46, y - 37) < 6 ? -8 : 0;
    }
    const double rho = std::hypot(x - 18, y - 25);
    if (rho <= 12) {
        top = std::max(top, 3 + std::sqrt(144 - rho * rho));
    }
    if (x >= 40 && x <= 52 && y >= 6 && y <= 18) {
        const double inset = std::min({x - 40, 52 - x, y - 6, 18 - y});
        const double h = draftLeansIn() ? std::min(8.0, inset / std::tan(kDraft)) : 8.0;
        top = std::max(top, h);
    }
    return top;
}

lib::Tool ballMill(double d, double flutes = 30)
{
    lib::Tool t = ct::endMill(d, flutes);
    t.type = lib::ToolType::BallEndMill;
    t.cornerRadius = d / 2;
    return t;
}

Operation finishOp(const std::string& type, const std::string& params)
{
    Operation op = ct::pocketOp(params, 8000, 1500);
    op.type = type;
    op.name = type;
    op.tool.stickOut = 60;
    return op;
}

struct Run {
    Toolpath path;
    double seconds = 0;
};

Run generate(const IOperationType& type, const Operation& op, const lib::Tool& tool, const ResolvedGeometry& g,
             const lib::Holder* holder = nullptr)
{
    const lib::MachineDef m = ct::machine();
    JobContext ctx;
    const auto t0 = std::chrono::steady_clock::now();
    auto p = type.generate(GenerateInput{op, tool, holder, m, g}, ctx);
    const auto t1 = std::chrono::steady_clock::now();
    if (!p) {
        FAIL("generate failed: " << p.error().message);
    }
    return Run{*p, std::chrono::duration<double>(t1 - t0).count()};
}

std::size_t countKind(const Toolpath& p, MoveKind k)
{
    return static_cast<std::size_t>(
        std::count_if(p.moves.begin(), p.moves.end(), [&](const Move& m) { return m.kind == k; }));
}

// The tool positions along a toolpath, every `step` mm along each move (arcs included), with the move's index.
struct Pos {
    double x, y, z;
    std::size_t move;
    bool rapid;
};
std::vector<Pos> positions(const Toolpath& p, double step)
{
    std::vector<Pos> out;
    double cx = toMm(p.startX), cy = toMm(p.startY), cz = toMm(p.startZ);
    for (std::size_t i = 0; i < p.moves.size(); ++i) {
        const Move& m = p.moves[i];
        const double ex = toMm(m.x), ey = toMm(m.y), ez = toMm(m.z);
        const bool rapid = m.kind == MoveKind::Rapid;
        if (m.kind == MoveKind::ArcCW || m.kind == MoveKind::ArcCCW) {
            const double ix = toMm(m.i), iy = toMm(m.j);
            const double r = std::hypot(cx - ix, cy - iy);
            const double a0 = std::atan2(cy - iy, cx - ix);
            double a1 = std::atan2(ey - iy, ex - ix);
            double sweep = a1 - a0;
            if (m.kind == MoveKind::ArcCCW) {
                while (sweep <= 0) {
                    sweep += 2 * ct::kPi;
                }
            } else {
                while (sweep >= 0) {
                    sweep -= 2 * ct::kPi;
                }
            }
            const int n = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) * r / step)));
            for (int k = 0; k <= n; ++k) {
                const double a = a0 + sweep * k / n;
                out.push_back(Pos{ix + r * std::cos(a), iy + r * std::sin(a), cz + (ez - cz) * k / n, i, false});
            }
        } else {
            const double len = std::sqrt((ex - cx) * (ex - cx) + (ey - cy) * (ey - cy) + (ez - cz) * (ez - cz));
            const int n = std::max(1, static_cast<int>(std::ceil(len / step)));
            for (int k = 0; k <= n; ++k) {
                out.push_back(Pos{cx + (ex - cx) * k / n, cy + (ey - cy) * k / n, cz + (ez - cz) * k / n, i, rapid});
            }
        }
        cx = ex;
        cy = ey;
        cz = ez;
    }
    return out;
}

// The second, independent gouge check: at tool positions every `step` mm (0.05) along every move, the tool grown by
// the stock to leave (flat + radial, corner c, tip lowered by axial) against the part's analytic top heights on a polar
// grid round the axis (`rings` rings of `spokes` points). Returns the deepest penetration (mm, > 0 is a gouge) and
// where. The quick tier's light case samples it coarser.
struct Deepest {
    double depth = -1e9;
    Pos at{};
};
Deepest analyticGouge(const Toolpath& p, double f, double c, double radial, double axial, double step = 0.05,
                      int rings = 16, int spokes = 48)
{
    Deepest worst;
    const double fg = f + radial, rg = fg + c;
    for (const Pos& q : positions(p, step)) {
        for (int i = 0; i <= rings; ++i) {
            const double d = rg * i / rings;
            const int na = i == 0 ? 1 : spokes;
            for (int a = 0; a < na; ++a) {
                const double ang = 2 * ct::kPi * a / na;
                const double top = partTop(q.x + d * std::cos(ang), q.y + d * std::sin(ang));
                // The checker's measure (checker.h): the smaller of the vertical and the horizontal depth of the
                // column's top inside the tool (an overhang's rim at the tool's own radius only touches it).
                const double g = top - (q.z - axial);
                const double vertical = g - lower(fg, c, d);
                const double radiusAtG =
                    g >= c ? rg : (g < 0 ? -1e9 : fg + std::sqrt(std::max(0.0, c * c - (c - g) * (c - g))));
                const double depth = std::min(vertical, radiusAtG - d);
                if (depth > worst.depth) {
                    worst.depth = depth;
                    worst.at = q;
                }
            }
        }
    }
    return worst;
}

// Every rapid stays at or above the stock top (its start and its end).
std::size_t rapidsBelow(const Toolpath& p, Nm stockTop)
{
    std::size_t bad = 0;
    Nm z = p.startZ;
    for (const Move& m : p.moves) {
        if (m.kind == MoveKind::Rapid && (std::min(z, m.z) < stockTop)) {
            ++bad;
        }
        z = m.z;
    }
    return bad;
}

invariants::Claims claims(const Operation& op, const ResolvedGeometry& g, double radial, double axial)
{
    invariants::Claims k = invariants::claimsFor(op, g);
    k.wcsInMachine = Vec3{100, 100, -400};
    k.stockToLeaveWall = radial;
    k.stockToLeaveFloor = axial;
    k.direction = invariants::Direction::Any;
    k.initialStock = invariants::InitialStock::Part; // finishing: the roughing left the part (and its stock)
    return k;
}

struct ToolCase {
    const char* name;
    lib::Tool tool;
    double f, c; // its shape, mm
};
std::vector<ToolCase> toolCases()
{
    return {{"flat 8", ct::endMill(8, 30), 4, 0},
            {"ball 8", ballMill(8), 0, 4},
            {"bull 8 r1", ct::endMill(8, 30, 1), 3, 1}};
}

// The highest point of the envelope of the tool's lower surface above each grid point of a region (mm): the lowest
// the tool reached over it along every feed move.
struct Envelope {
    double x0, y0, cell;
    int nx, ny;
    std::vector<double> z;
    double at(int i, int j) const { return z[static_cast<std::size_t>(j * nx + i)]; }
};
Envelope envelope(const Toolpath& p, double f, double c, double x0, double y0, double x1, double y1, double cell)
{
    Envelope e{x0,
               y0,
               cell,
               static_cast<int>(std::floor((x1 - x0) / cell)) + 1,
               static_cast<int>(std::floor((y1 - y0) / cell)) + 1,
               {}};
    e.z.assign(static_cast<std::size_t>(e.nx * e.ny), std::numeric_limits<double>::infinity());
    const double R = f + c;
    for (const Pos& q : positions(p, 0.02)) {
        if (q.rapid || q.x < x0 - R || q.x > x1 + R || q.y < y0 - R || q.y > y1 + R) {
            continue;
        }
        const int i0 = std::max(0, static_cast<int>(std::floor((q.x - R - x0) / cell)));
        const int i1 = std::min(e.nx - 1, static_cast<int>(std::ceil((q.x + R - x0) / cell)));
        const int j0 = std::max(0, static_cast<int>(std::floor((q.y - R - y0) / cell)));
        const int j1 = std::min(e.ny - 1, static_cast<int>(std::ceil((q.y + R - y0) / cell)));
        for (int j = j0; j <= j1; ++j) {
            for (int i = i0; i <= i1; ++i) {
                const double d = std::hypot(x0 + i * cell - q.x, y0 + j * cell - q.y);
                if (d <= R) {
                    double& z = e.z[static_cast<std::size_t>(j * e.nx + i)];
                    z = std::min(z, q.z + lower(f, c, d));
                }
            }
        }
    }
    return e;
}

// A deterministic pseudo-random sequence (no library distribution: those differ between standard libraries).
struct Lcg {
    std::uint64_t s;
    double next()
    {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<double>(s >> 11) / 9007199254740992.0;
    }
    double in(double a, double b) { return a + (b - a) * next(); }
};

// ---------- A dome on a block (the slope limits, the constant scallop, the leads) ----------
// A block x 0..40, y 0..40, Z -10..0 with a sphere cap of radius 12 about (20, 20, -4) on it: its top at Z 8, its foot
// on the block's top at radius 11.31, where it is 70.5 degrees steep.
constexpr double kDomeR = 12, kDomeCz = -4;

const kernel::Shape& domePart()
{
    static const kernel::Shape part =
        unite(ct::box(Vec3{0, 0, -10}, Vec3{40, 40, 0}), sphereCap(20, 20, kDomeCz, 12, 0));
    return part;
}

// Where a ball of radius rb with its tip at (x, y, z) touches the dome: the slope there (degrees, the angle of the
// sphere's normal through the ball's centre from vertical), or -1 when the ball's centre is not at the dome's radius
// plus its own (within `slack`: the tolerance above the surface) and so does not touch it.
double domeSlope(double x, double y, double z, double rb, double slack = 0.05)
{
    const double dx = x - 20, dy = y - 20, dz = z + rb - kDomeCz;
    const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (std::abs(d - (kDomeR + rb)) > slack) {
        return -1;
    }
    return std::acos(std::clamp(dz / d, -1.0, 1.0)) * 180 / ct::kPi;
}

// The end points of the moves of a role.
std::vector<Vec3> endsOf(const Toolpath& p, MoveRole role)
{
    std::vector<Vec3> out;
    for (const Move& m : p.moves) {
        if (m.role == role) {
            out.push_back(Vec3{toMm(m.x), toMm(m.y), toMm(m.z)});
        }
    }
    return out;
}

// The invariant checker on a finishing toolpath over the dome part, no stock to leave (the tool a named local: see
// README.md, the MSVC C1001 note).
std::vector<invariants::Finding> checkDome(const Toolpath& p, const Operation& op, const ResolvedGeometry& g,
                                           const lib::Tool& tool)
{
    const lib::MachineDef machine = ct::machine();
    const invariants::Claims k = claims(op, g, 0, 0);
    return invariants::check(invariants::CheckInput{p, g, tool, nullptr, &machine, k});
}

// Two toolpaths with the same moves (kind, role, end, centre, feed).
bool sameMoves(const Toolpath& a, const Toolpath& b)
{
    if (a.moves.size() != b.moves.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.moves.size(); ++i) {
        const Move& p = a.moves[i];
        const Move& q = b.moves[i];
        if (p.kind != q.kind || p.role != q.role || p.x != q.x || p.y != q.y || p.z != q.z || p.i != q.i ||
            p.j != q.j || p.k != q.k || p.feedMicronPerMin != q.feedMicronPerMin) {
            return false;
        }
    }
    return true;
}

} // namespace

// ================================== The drop-cutter ==================================

TEST_CASE("drop-cutter: a level plane, its edge, a tilted plane", "[cam][finish3d][dropcutter]")
{
    const Meshed level = meshOf({{Vec3{-50, -50, 2}, Vec3{50, -50, 2}, Vec3{50, 50, 2}},
                                 {Vec3{-50, -50, 2}, Vec3{50, 50, 2}, Vec3{-50, 50, 2}}});
    const s3::DropCutter dl(level.mesh, level.bvh);
    const double m = 0.5;
    const Meshed tilted = meshOf({{Vec3{-50, -50, -50 * m}, Vec3{50, -50, 50 * m}, Vec3{50, 50, 50 * m}},
                                  {Vec3{-50, -50, -50 * m}, Vec3{50, 50, 50 * m}, Vec3{-50, 50, -50 * m}}});
    const s3::DropCutter dt(tilted.mesh, tilted.bvh);
    for (const ToolShape& t : kShapes) {
        INFO(t.name);
        const s3::Cutter cutter{t.f, t.c};
        CHECK(dl.drop(cutter, 0, 0) == 2);
        CHECK(dl.drop(cutter, 49, -3) == 2);
        // Beyond the edge x = 50 by u: the edge holds the tool at 2 less its lower surface at u.
        for (const double u : {0.5, 1.5, 2.5, 2.9}) {
            CHECK(std::abs(dl.drop(cutter, 50 + u, 7) - (2 - lower(t.f, t.c, u))) <= 1e-9);
        }
        CHECK(dl.drop(cutter, 53.5, 0) == s3::kNoContact);
        // z = m x: the tip at m x + m flat + corner (sqrt(1 + m^2) - 1).
        for (const double x : {-10.0, 0.0, 7.3}) {
            const double want = m * x + m * t.f + t.c * (std::sqrt(1 + m * m) - 1);
            CHECK(std::abs(dt.drop(cutter, x, 3) - want) <= 1e-9);
        }
    }
}

TEST_CASE("drop-cutter: a vertex, a level ridge and a sloped edge", "[cam][finish3d][dropcutter]")
{
    // A steep pyramid: only its apex (0, 0, 5) can hold the tool near it.
    const Vec3 apex{0, 0, 5}, b0{-30, -30, -200}, b1{30, -30, -200}, b2{0, 40, -200};
    const Meshed pyramid = meshOf({{apex, b0, b1}, {apex, b1, b2}, {apex, b2, b0}});
    const s3::DropCutter dp(pyramid.mesh, pyramid.bvh);
    // A steep roof with a level ridge along X at Z 3, and one whose ridge rises 0.1 per mm.
    const Meshed ridge = meshOf({{Vec3{-30, 0, 3}, Vec3{30, 0, 3}, Vec3{30, 10, -100}},
                                 {Vec3{-30, 0, 3}, Vec3{30, 10, -100}, Vec3{-30, 10, -100}},
                                 {Vec3{-30, 0, 3}, Vec3{-30, -10, -100}, Vec3{30, -10, -100}},
                                 {Vec3{-30, 0, 3}, Vec3{30, -10, -100}, Vec3{30, 0, 3}}});
    const s3::DropCutter dr(ridge.mesh, ridge.bvh);
    const Meshed sloped = meshOf({{Vec3{-30, 0, -3}, Vec3{30, 0, 3}, Vec3{30, 10, -100}},
                                  {Vec3{-30, 0, -3}, Vec3{30, 10, -100}, Vec3{-30, 10, -100}},
                                  {Vec3{-30, 0, -3}, Vec3{-30, -10, -100}, Vec3{30, -10, -100}},
                                  {Vec3{-30, 0, -3}, Vec3{30, -10, -100}, Vec3{30, 0, 3}}});
    const s3::DropCutter ds(sloped.mesh, sloped.bvh);
    for (const ToolShape& t : kShapes) {
        INFO(t.name);
        const s3::Cutter cutter{t.f, t.c};
        for (const double d : {0.0, 1.0, 2.5}) {
            CHECK(std::abs(dp.drop(cutter, d * 0.6, d * 0.8) - (5 - lower(t.f, t.c, d))) <= 1e-9);
            CHECK(std::abs(dr.drop(cutter, 1.7, d) - (3 - lower(t.f, t.c, d))) <= 1e-9);
        }
    }
    // A ball of radius c against the line through the origin along (1, 0, 0.1): its centre at distance c from the
    // line, so with the axis at (0, e) the centre's height is sqrt(1.01 (c^2 - e^2)).
    const s3::Cutter ball{0, 3};
    for (const double e : {0.0, 1.0, 2.0, 2.9}) {
        const double want = std::sqrt(1.01 * (9 - e * e)) - 3;
        const double got = ds.drop(ball, 0, e);
        CHECK(got >= want - 1e-12);
        CHECK(got <= want + 1e-9);
    }
}

TEST_CASE("drop-cutter: a meshed sphere and cylinder, within the chord below the true contact",
          "[cam][finish3d][dropcutter]")
{
    const double chord = 0.001;
    // A sphere of radius 10 about the origin (the cap above Z -5).
    const Meshed sphere = meshOf(sphereCap(0, 0, 0, 10, -5), chord);
    const s3::DropCutter ds(sphere.mesh, sphere.bvh);
    struct Case {
        s3::Cutter cutter;
        double rho, want;
    };
    const std::vector<Case> cases = {
        {{0, 3}, 0, 10},                        // ball: centre on the sphere of radius 13
        {{0, 3}, 2, std::sqrt(169.0 - 4) - 3},  //
        {{0, 3}, 5, std::sqrt(169.0 - 25) - 3}, //
        {{3, 0}, 5, std::sqrt(100.0 - 4)},      // flat: the rim's nearest point, 2 from the axis
        {{2, 1}, 5, std::sqrt(121.0 - 9) - 1},  // bull: the tube's centre circle 3 from the axis, at 11
    };
    for (const Case& c : cases) {
        for (const double ang : {0.0, 0.7, 2.1, 4.0}) {
            const double got = ds.drop(c.cutter, c.rho * std::cos(ang), c.rho * std::sin(ang));
            INFO("flat " << c.cutter.flat << " corner " << c.cutter.corner << " rho " << c.rho << " angle " << ang);
            CHECK(got <= c.want + 1e-9);
            CHECK(got >= c.want - chord - 1e-6);
        }
    }
    // A cylinder of radius 5 along X, its axis at Z 0.
    auto cyl = kernel::makeCylinder(Vec3{-20, 0, 0}, Vec3{1, 0, 0}, 5, 40);
    REQUIRE(cyl);
    const Meshed cm = meshOf(*cyl, chord);
    const s3::DropCutter dc(cm.mesh, cm.bvh);
    for (const double y : {0.0, 2.0, 4.0, 6.5}) {
        const double ballWant = std::sqrt(64 - y * y) - 3;
        const double ballGot = dc.drop(s3::Cutter{0, 3}, 1.3, y);
        CHECK(ballGot <= ballWant + 1e-9);
        CHECK(ballGot >= ballWant - chord - 1e-6);
    }
    const double flatWant = std::sqrt(25.0 - 1); // flat r 3 at y 4: the rim reaches y 1
    const double flatGot = dc.drop(s3::Cutter{3, 0}, 0.4, 4);
    CHECK(flatGot <= flatWant + 1e-9);
    CHECK(flatGot >= flatWant - chord - 1e-6);
}

TEST_CASE("drop-cutter: random triangles, never below brute force", "[cam][finish3d][dropcutter]")
{
    Lcg rng{12345};
    std::size_t contacts = 0;
    double worstAbove = 0;
    for (int n = 0; n < 300; ++n) {
        std::array<Vec3, 3> tri;
        for (Vec3& v : tri) {
            v = Vec3{rng.in(-5, 5), rng.in(-5, 5), rng.in(-3, 3)};
        }
        const ToolShape& shape = kShapes[static_cast<std::size_t>(n) % kShapes.size()];
        const double scale = rng.in(0.3, 1.5);
        const s3::Cutter cutter{shape.f * scale, shape.c * scale};
        const double R = cutter.radius();
        const double x = rng.in(-4, 4), y = rng.in(-4, 4);
        const double got = s3::triangleContact(cutter, x, y, tri[0], tri[1], tri[2]);
        // Brute force: vertices, 4000 points on each edge, a 150 x 150 barycentric grid.
        double brute = s3::kNoContact;
        const auto at = [&](const Vec3& p) {
            const double d = std::hypot(p.x - x, p.y - y);
            if (d <= R) {
                brute = std::max(brute, p.z - lower(cutter.flat, cutter.corner, d));
            }
        };
        for (int e = 0; e < 3; ++e) {
            const Vec3& a = tri[static_cast<std::size_t>(e)];
            const Vec3& b = tri[static_cast<std::size_t>((e + 1) % 3)];
            for (int k = 0; k <= 4000; ++k) {
                const double s = k / 4000.0;
                at(Vec3{a.x + (b.x - a.x) * s, a.y + (b.y - a.y) * s, a.z + (b.z - a.z) * s});
            }
        }
        for (int i = 0; i <= 150; ++i) {
            for (int j = 0; i + j <= 150; ++j) {
                const double u = i / 150.0, v = j / 150.0, w = 1 - u - v;
                at(Vec3{u * tri[0].x + v * tri[1].x + w * tri[2].x, u * tri[0].y + v * tri[1].y + w * tri[2].y,
                        u * tri[0].z + v * tri[1].z + w * tri[2].z});
            }
        }
        INFO("triangle " << n << " " << shape.name << " got " << got << " brute " << brute);
        if (brute == s3::kNoContact) {
            continue; // nothing sampled within reach (it may still graze an edge between samples)
        }
        ++contacts;
        CHECK(got >= brute - 1e-9);
        CHECK(got <= brute + 0.05);
        worstAbove = std::max(worstAbove, got - brute);
    }
    std::printf("drop-cutter random triangles: %zu contacts, largest excess over brute force %.6f mm\n", contacts,
                worstAbove);
    CHECK(contacts > 150);
}

TEST_CASE("drop-cutter: the BVH walk gives the maximum over every triangle", "[cam][finish3d][dropcutter]")
{
    const Meshed m = meshOf(gougePart(), 0.0025);
    const s3::DropCutter dc(m.mesh, m.bvh);
    Lcg rng{777};
    for (int n = 0; n < 200; ++n) {
        const ToolShape& shape = kShapes[static_cast<std::size_t>(n) % kShapes.size()];
        const s3::Cutter cutter{shape.f, shape.c};
        const double x = rng.in(-5, 65), y = rng.in(-5, 55);
        double all = s3::kNoContact;
        for (const s3::Triangle& t : m.mesh.triangles) {
            all = std::max(all, s3::triangleContact(cutter, x, y, m.mesh.vertices[t.v[0]], m.mesh.vertices[t.v[1]],
                                                    m.mesh.vertices[t.v[2]]));
        }
        // Equal up to the rounding of a pruning bound (a node is skipped when box top - h(distance) is not above the
        // best so far; a contact computed a few ulps above that bound may be skipped, its true value is not above it).
        INFO("at " << x << ", " << y << " " << shape.name);
        const double walk = dc.drop(cutter, x, y);
        CHECK((walk == all || std::abs(walk - all) <= 1e-12));
    }
}

// ================================== The operation types ==================================

TEST_CASE("finish3d: registered with their schemas, and their refusals", "[cam][finish3d]")
{
    OperationRegistry registry;
    registerBuiltinOperationTypes(registry);
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    for (const char* name : {"parallel3d", "waterline3d"}) {
        INFO(name);
        const IOperationType* t = registry.find(name);
        REQUIRE(t != nullptr);
        CHECK(t->paramsSchemaJson() ==
              ct::readText(std::string(RAY_SCHEMA_DIR) + "/ops/" + std::string(name) + ".schema.json"));
        const Operation op = finishOp(name, "{}");
        CHECK(t->validate(GenerateInput{op, ballMill(8), nullptr, m, g}));
        lib::Tool drill = ct::endMill(6);
        drill.type = lib::ToolType::Drill;
        auto st = t->validate(GenerateInput{op, drill, nullptr, m, g});
        REQUIRE_FALSE(st);
        CHECK_THAT(st.error().message, ContainsSubstring("flat, bull nose or ball end mill"));
        ResolvedGeometry ge = g;
        ge.selected = {kernel::SubId{kernel::SubKind::Edge, 0}};
        ge.selectedShapeIndex = {0};
        st = t->validate(GenerateInput{op, ballMill(8), nullptr, m, ge});
        REQUIRE_FALSE(st);
        CHECK_THAT(st.error().message, ContainsSubstring("is not a face"));
        Operation low = op;
        low.heights.retract = -1;
        low.heights.feedPlane = -2;
        st = t->validate(GenerateInput{low, ballMill(8), nullptr, m, g});
        REQUIRE_FALSE(st);
        CHECK_THAT(st.error().message, ContainsSubstring("below the top of the stock"));
    }
}

namespace {

// The checks every finishing toolpath gets (the gouge tests).
void checkFinish(const char* what, const Toolpath& p, const Operation& op, const ResolvedGeometry& g,
                 const ToolCase& tc, double radial, double axial, double seconds)
{
    const lib::MachineDef machine = ct::machine();
    const auto t0 = std::chrono::steady_clock::now();
    const auto found =
        invariants::check(invariants::CheckInput{p, g, tc.tool, nullptr, &machine, claims(op, g, radial, axial)});
    const double checkSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    INFO(invariants::describe(found));
    CHECK(found.empty());
    const Deepest deep = analyticGouge(p, tc.f, tc.c, radial, axial);
    INFO("deepest analytic penetration " << deep.depth << " mm at move " << deep.at.move << " (" << deep.at.x << ", "
                                         << deep.at.y << ", " << deep.at.z << ")");
    CHECK(deep.depth <= 0.002);
    CHECK(rapidsBelow(p, toNm(g.stockBounds.max.z)) == 0);
    std::size_t links = 0, retracts = 0;
    for (const Move& m : p.moves) {
        links += m.role == MoveRole::Link && m.kind != MoveKind::Rapid ? 1 : 0;
        retracts += m.role == MoveRole::Retract && m.kind == MoveKind::Rapid ? 1 : 0;
    }
    std::printf("%s %s stock %.2f/%.2f: %zu moves (%zu arcs), cut %.1f mm, rapid %.1f mm, %zu feed links, %zu rapid "
                "retracts, generate %.2f s, check %.2f s, analytic depth %.4f mm, %zu warnings\n",
                what, tc.name, radial, axial, p.moves.size(),
                countKind(p, MoveKind::ArcCW) + countKind(p, MoveKind::ArcCCW), p.stats.cutLengthMm,
                p.stats.rapidLengthMm, links, retracts, seconds, checkSeconds, deep.depth, p.warnings.size());
    for (const std::string& w : p.warnings) {
        std::printf("  warning: %s\n", w.c_str());
    }
}

} // namespace

TEST_CASE("parallel3d: gouge free on a sphere cap, a drafted boss and a pocket, flat, ball and bull nose",
          "[cam][finish3d][parallel3d][gouge][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const auto type = ops::makeParallel3dOperationType();
    for (const ToolCase& tc : toolCases()) {
        for (const auto& [radial, axial] : {std::pair{0.0, 0.0}, std::pair{0.3, 0.2}}) {
            DYNAMIC_SECTION(tc.name << " stock " << radial << "/" << axial)
            {
                const Operation op = finishOp("parallel3d", R"({"stepover":1,"angle":30,"stockToLeaveRadial":)" +
                                                                std::to_string(radial) + R"(,"stockToLeaveAxial":)" +
                                                                std::to_string(axial) + "}");
                const Run run = generate(*type, op, tc.tool, g);
                CHECK(run.path.moves.size() > 100);
                CHECK(run.path.stats.minZ >= -20 + axial - 1e-9);
                checkFinish("parallel3d", run.path, op, g, tc, radial, axial, run.seconds);
            }
        }
    }
}

TEST_CASE("waterline3d: gouge free on a sphere cap, a drafted boss and a pocket, flat, ball and bull nose",
          "[cam][finish3d][waterline3d][gouge][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const auto type = ops::makeWaterline3dOperationType();
    for (const ToolCase& tc : toolCases()) {
        for (const auto& [radial, axial] : {std::pair{0.0, 0.0}, std::pair{0.3, 0.2}}) {
            DYNAMIC_SECTION(tc.name << " stock " << radial << "/" << axial)
            {
                const Operation op =
                    finishOp("waterline3d", R"({"stepdown":1,"stockToLeaveRadial":)" + std::to_string(radial) +
                                                R"(,"stockToLeaveAxial":)" + std::to_string(axial) + "}");
                const Run run = generate(*type, op, tc.tool, g);
                CHECK(run.path.moves.size() > 100);
                // Every cut is at one height per pass (a contour at a level).
                std::size_t sloped = 0;
                Nm z = run.path.startZ;
                for (const Move& m : run.path.moves) {
                    sloped += m.role == MoveRole::Cut && m.z != z ? 1 : 0;
                    z = m.z;
                }
                CHECK(sloped == 0);
                checkFinish("waterline3d", run.path, op, g, tc, radial, axial, run.seconds);
            }
        }
    }
}

// The quick tier's gouge case (the full ones above, through the invariant checker, are in the slow tier): both types on
// the gouge part at a coarse step, stock to leave above 0, checked by the analytic check sampled coarser (0.1 mm
// along the moves, 8 rings of 32 points), every rapid above the stock top.
TEST_CASE("finish3d: a light gouge check, a ball and a bull nose at a coarse step", "[cam][finish3d][gouge]")
{
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const std::vector<ToolCase> tools = toolCases();
    struct Light {
        const char* what;
        std::unique_ptr<IOperationType> type;
        std::string params;
        const ToolCase& tool;
    };
    std::vector<Light> cases;
    cases.push_back(Light{"parallel3d", ops::makeParallel3dOperationType(),
                          R"({"stepover":2.5,"angle":30,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})", tools[1]});
    cases.push_back(Light{"waterline3d", ops::makeWaterline3dOperationType(),
                          R"({"stepdown":2.5,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})", tools[2]});
    for (const Light& c : cases) {
        INFO(c.what << " " << c.tool.name);
        const Operation op = finishOp(c.what, c.params);
        const Run run = generate(*c.type, op, c.tool.tool, g);
        CHECK(run.path.moves.size() > 50);
        CHECK(run.path.warnings.empty());
        const auto t0 = std::chrono::steady_clock::now();
        const Deepest deep = analyticGouge(run.path, c.tool.f, c.tool.c, 0.3, 0.2, 0.1, 8, 32);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        INFO("deepest analytic penetration " << deep.depth << " mm at move " << deep.at.move << " (" << deep.at.x
                                             << ", " << deep.at.y << ", " << deep.at.z << ")");
        CHECK(deep.depth <= 0.002);
        CHECK(deep.depth > -1); // the tool touches the part somewhere (the check saw it)
        CHECK(rapidsBelow(run.path, toNm(g.stockBounds.max.z)) == 0);
        std::printf("light %s %s: %zu moves, cut %.1f mm, generate %.2f s, check %.2f s, analytic depth %.4f mm\n",
                    c.what, c.tool.name, run.path.moves.size(), run.path.stats.cutLengthMm, run.seconds, seconds,
                    deep.depth);
    }
}

TEST_CASE("parallel3d: the flat top and the sphere cap are finished", "[cam][finish3d][parallel3d][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const auto type = ops::makeParallel3dOperationType();
    const double stepover = 0.5;
    const Operation op = finishOp("parallel3d", R"({"stepover":0.5})");
    for (const ToolCase& tc : toolCases()) {
        SECTION(tc.name)
        {
            const Run run = generate(*type, op, tc.tool, g);
            // The ridge a corner of radius c leaves between passes on a flat face (0 while the flat overlaps).
            const double half = stepover / 2;
            const double ridge = half <= tc.f ? 0 : tc.c - std::sqrt(tc.c * tc.c - (half - tc.f) * (half - tc.f));
            // A strip of the block's top clear of the cap, the boss, the pocket and the edges.
            const Envelope top = envelope(run.path, tc.f, tc.c, 2, 44, 36, 48, 0.1);
            double worstTop = -1e9;
            for (int j = 0; j < top.ny; ++j) {
                for (int i = 0; i < top.nx; ++i) {
                    worstTop = std::max(worstTop, top.at(i, j));
                }
            }
            CHECK(worstTop <= ridge + 0.0101);
            CHECK(worstTop >= -0.0011);
            // The cap within 8 mm of its axis (at most 42 degrees steep), for the round tools: above the sphere by at
            // most the ridge on that slope (spacing stepover / cos a across the passes, the curvature of the tool's
            // corner and of the sphere) measured vertically, plus the tolerance.
            double worstCap = -1e9;
            if (tc.c > 0) {
                const Envelope cap = envelope(run.path, tc.f, tc.c, 10, 17, 26, 33, 0.1);
                for (int j = 0; j < cap.ny; ++j) {
                    for (int i = 0; i < cap.nx; ++i) {
                        const double x = cap.x0 + i * cap.cell, y = cap.y0 + j * cap.cell;
                        const double rho = std::hypot(x - 18, y - 25);
                        if (rho > 8) {
                            continue;
                        }
                        const double surface = 3 + std::sqrt(144 - rho * rho);
                        const double cosA = std::sqrt(144 - rho * rho) / 12;
                        const double spacing = stepover / cosA;
                        const double ridgeHere = spacing * spacing / 8 * (1 / tc.c + 1.0 / 12) / cosA;
                        const double above = cap.at(i, j) - surface;
                        CHECK(above >= -0.0011);
                        CHECK(above <= 1.5 * ridgeHere + 0.0101);
                        worstCap = std::max(worstCap, above - 1.5 * ridgeHere);
                    }
                }
            }
            std::printf("parallel3d finish %s: top strip up to %.4f mm above (ridge %.4f), cap up to %.4f mm above "
                        "1.5 x its ridge\n",
                        tc.name, worstTop, ridge, worstCap);
        }
    }
}

TEST_CASE("waterline3d: the drafted boss's walls are finished at every level", "[cam][finish3d][waterline3d][slow]")
{
    REQUIRE(draftLeansIn());
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const auto type = ops::makeWaterline3dOperationType();
    for (const ToolCase& tc : toolCases()) {
        for (const auto& [radial, axial] : {std::pair{0.0, 0.0}, std::pair{0.3, 0.2}}) {
            DYNAMIC_SECTION(tc.name << " stock " << radial << "/" << axial)
            {
                const Operation op =
                    finishOp("waterline3d", R"({"stepdown":0.5,"stockToLeaveRadial":)" + std::to_string(radial) +
                                                R"(,"stockToLeaveAxial":)" + std::to_string(axial) + "}");
                const Run run = generate(*type, op, tc.tool, g);
                // The wall x = 52 - h tan(10 deg) (y 6..18), its outward normal n = (cos, sin) in XZ: the tool grown by
                // the stock (tube centre circle flat + radial at height tip - axial + c) touches it when its tube
                // centre is c from the plane: (x - flat - radial - 52) cos + (z - axial + c) sin - c = 0.
                const double cs = std::cos(kDraft), sn = std::sin(kDraft);
                const double fg = tc.f + radial;
                std::map<Nm, std::pair<double, double>> perLevel; // level: smallest and largest distance
                for (const Pos& q : positions(run.path, 0.05)) {
                    if (q.rapid || q.y < 9 || q.y > 15 || q.x < 52 || q.x > 52 + fg + tc.c + 1) {
                        continue;
                    }
                    const Move& m = run.path.moves[q.move];
                    if (m.role != MoveRole::Cut) {
                        continue;
                    }
                    const double contactZ = q.z - axial + tc.c - tc.c * sn;
                    if (contactZ < 0.2 || contactZ > 7.8 || q.z - axial < 0.05) {
                        continue;
                    }
                    const double dist = (q.x - fg - 52) * cs + (q.z - axial + tc.c) * sn - tc.c;
                    auto it = perLevel.find(m.z);
                    if (it == perLevel.end()) {
                        perLevel[m.z] = {dist, dist};
                    } else {
                        it->second.first = std::min(it->second.first, dist);
                        it->second.second = std::max(it->second.second, dist);
                    }
                }
                // Levels every 0.5 mm whose contact lies on the wall: at least a handful, each one finished.
                CHECK(perLevel.size() >= 4);
                double lo = 1e9, hi = -1e9;
                for (const auto& [z, d] : perLevel) {
                    INFO("level Z" << toMm(z) << ": distance " << d.first << " .. " << d.second);
                    CHECK(d.first >= -0.0011);
                    CHECK(d.second <= 0.0151);
                    lo = std::min(lo, d.first);
                    hi = std::max(hi, d.second);
                }
                std::printf(
                    "waterline3d boss wall %s stock %.1f/%.1f: %zu levels on the wall, distance %.4f .. %.4f mm\n",
                    tc.name, radial, axial, perLevel.size(), lo, hi);
            }
        }
    }
}

// ================================== Paths the gouge part does not reach ==================================

namespace {

// A plate x 0..40, y 0..30, Z -5..0 with a pillar x 18..22, y 13..17 up to Z 30: taller than the tools' flutes.
const kernel::Shape& pillarPart()
{
    static const kernel::Shape s =
        unite(ct::box(Vec3{0, 0, -5}, Vec3{40, 30, 0}), ct::box(Vec3{18, 13, 0}, Vec3{22, 17, 30}));
    return s;
}

// The invariant checker with the tool's real body (and holder when given): gouges, the shank and the holder against
// the part and the fixtures, rapids.
std::vector<invariants::Finding> checkWith(const Toolpath& p, const Operation& op, const ResolvedGeometry& g,
                                           const lib::Tool& tool, const lib::Holder* holder, double radial = 0,
                                           double axial = 0)
{
    const lib::MachineDef machine = ct::machine();
    return invariants::check(invariants::CheckInput{p, g, tool, holder, &machine, claims(op, g, radial, axial)});
}

bool warns(const Toolpath& p, const std::string& text)
{
    return std::any_of(p.warnings.begin(), p.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

// The sum of the angles the feed moves of role Cut turn through about (cx, cy), for those between radius r0 and r1 of
// it (radians; positive: counter-clockwise).
double windingAbout(const Toolpath& p, double cx, double cy, double r0, double r1)
{
    double sum = 0;
    const std::vector<Pos> pos = positions(p, 0.2);
    for (std::size_t i = 1; i < pos.size(); ++i) {
        const Pos& a = pos[i - 1];
        const Pos& b = pos[i];
        if (a.move != b.move || p.moves[b.move].role != MoveRole::Cut) {
            continue;
        }
        const double ra = std::hypot(a.x - cx, a.y - cy), rb = std::hypot(b.x - cx, b.y - cy);
        if (ra < r0 || ra > r1 || rb < r0 || rb > r1) {
            continue;
        }
        double d = std::atan2(b.y - cy, b.x - cx) - std::atan2(a.y - cy, a.x - cx);
        while (d > ct::kPi) {
            d -= 2 * ct::kPi;
        }
        while (d < -ct::kPi) {
            d += 2 * ct::kPi;
        }
        sum += d;
    }
    return sum;
}

std::vector<kernel::SubId> sphereFaces(const kernel::Shape& part)
{
    std::vector<kernel::SubId> out;
    const std::uint32_t n = part.count(kernel::SubKind::Face);
    for (std::uint32_t i = 0; i < n; ++i) {
        const kernel::SubId f{kernel::SubKind::Face, i};
        const auto info = kernel::surfaceInfo(part, f);
        if (info && info->type == kernel::SurfaceType::Sphere) {
            out.push_back(f);
        }
    }
    return out;
}

} // namespace

TEST_CASE("finish3d: the part above the flutes, a neck, a shank or a holder is left with a warning, never hit",
          "[cam][finish3d][reach]")
{
    const ResolvedGeometry g = ct::geometryOn(pillarPart(), {}, 2);
    struct Reach {
        const char* name;
        lib::Tool tool;
        double stickOut;
        bool holder;
        const char* word;
    };
    lib::Tool flutes = ballMill(6, 10); // flutes 10 long beside a pillar 30 high
    lib::Tool neck = ct::endMill(6, 10);
    neck.neckDiameter = 10; // wider than the cut, from the flutes to 25 above the tip
    neck.neckLength = 25;
    neck.shankDiameter = 10;
    neck.shoulderLength = 25;
    lib::Tool shank = ballMill(4, 8);
    shank.shankDiameter = 6; // wider than the cut, from 8 above the tip
    const lib::Tool longFlutes = ct::endMill(6, 40);
    const lib::Holder holder{{}, "ER32", "", {lib::HolderSegment{30, 30, 30}}, 60, "", ""};
    const std::vector<Reach> cases = {{"flutes", flutes, 60, false, "flutes"},
                                      {"neck", neck, 60, false, "neck"},
                                      {"shank", shank, 60, false, "shank"},
                                      {"holder", longFlutes, 25, true, "holder"}};
    for (const Reach& rc : cases) {
        for (const char* typeName : {"parallel3d", "waterline3d"}) {
            DYNAMIC_SECTION(rc.name << " " << typeName)
            {
                const bool parallel = std::string(typeName) == "parallel3d";
                const auto type = parallel ? ops::makeParallel3dOperationType() : ops::makeWaterline3dOperationType();
                Operation op = finishOp(typeName, parallel ? R"({"stepover":1})" : R"({"stepdown":2})");
                op.tool.stickOut = rc.stickOut;
                const Run run = generate(*type, op, rc.tool, g, rc.holder ? &holder : nullptr);
                INFO(run.path.warnings.size()
                     << " warnings; first: " << (run.path.warnings.empty() ? "" : run.path.warnings[0]));
                CHECK(run.path.moves.size() > 20);
                // The waterline round the pillar meets the flutes first (zones are tested in order); the parallel
                // passes beside it meet each zone named.
                CHECK(warns(run.path, std::string("reaches the tool's ") + (parallel ? rc.word : "")));
                const auto found = checkWith(run.path, op, g, rc.tool, rc.holder ? &holder : nullptr);
                INFO(invariants::describe(found));
                CHECK(found.empty());
                std::printf("reach %s %s: %zu moves, cut %.1f mm, generate %.2f s, %zu warnings\n", rc.name, typeName,
                            run.path.moves.size(), run.path.stats.cutLengthMm, run.seconds, run.path.warnings.size());
            }
        }
    }
}

TEST_CASE("finish3d: a fixture above the retract height, then above the clearance height", "[cam][finish3d][reach]")
{
    // Two plates with a stop block between them, standing 4 mm from each (beyond the 6 mm tool's reach): the passes
    // across both cannot link over it below the retract height (stock top Z 2 + 5).
    const kernel::Shape a = ct::box(Vec3{0, 0, -5}, Vec3{25, 30, 0});
    const kernel::Shape b = ct::box(Vec3{35, 0, -5}, Vec3{60, 30, 0});
    const lib::Tool tool = ballMill(6, 40);
    for (const double top : {12.0, 25.0}) {
        DYNAMIC_SECTION("fixture top Z" << top)
        {
            ResolvedGeometry g;
            g.wcsFromModel = Xform::identity();
            g.partShapes = {a, b};
            g.fixtureShapes = {ct::box(Vec3{29, -5, -5}, Vec3{31, 35, top})};
            g.stockBounds = Box3{Vec3{-2, -2, -5}, Vec3{62, 32, 2}};
            for (const char* typeName : {"parallel3d", "waterline3d"}) {
                INFO(typeName);
                const bool parallel = std::string(typeName) == "parallel3d";
                const auto type = parallel ? ops::makeParallel3dOperationType() : ops::makeWaterline3dOperationType();
                const Operation op =
                    finishOp(typeName, parallel ? R"({"stepover":3,"direction":"oneWay"})"
                                                : R"({"stepdown":2,"boundaryOffset":3.05})"); // round the outer walls
                const Run run = generate(*type, op, tool, g);
                CHECK(run.path.moves.size() > 10);
                // Rapids across the stop block, at the clearance height (Z 17) when it is below that.
                std::size_t across = 0;
                double highest = -1e9;
                Nm x = run.path.startX;
                for (const Move& m : run.path.moves) {
                    if (m.kind == MoveKind::Rapid && std::min(x, m.x) < toNm(29.0) && std::max(x, m.x) > toNm(31.0)) {
                        ++across;
                        highest = std::max(highest, toMm(m.z));
                    }
                    x = m.x;
                }
                CHECK(across > 0);
                if (top < 17) {
                    CHECK(highest == 17.0);
                    CHECK_FALSE(warns(run.path, "above the clearance height"));
                } else {
                    CHECK(highest > top);
                    CHECK(warns(run.path, "above the clearance height"));
                }
                // Never along the stop block (finishing.h FIXTURES): no cut with the tool within its radius of the
                // block's sides below its top.
                std::size_t along = 0;
                for (const Pos& q : positions(run.path, 0.1)) {
                    if (q.rapid || run.path.moves[q.move].role != MoveRole::Cut || q.z >= top) {
                        continue;
                    }
                    const double dx = std::max({29 - q.x, q.x - 31, 0.0}), dy = std::max({-5 - q.y, q.y - 35, 0.0});
                    along += std::hypot(dx, dy) <= 3.01 ? 1 : 0;
                }
                CHECK(along == 0);
                const auto found = checkWith(run.path, op, g, tool, nullptr);
                INFO(invariants::describe(found));
                CHECK(found.empty());
            }
        }
    }
}

TEST_CASE("finish3d: no faces picked: over the part only, not down a through hole or round the outer walls",
          "[cam][finish3d]")
{
    // A plate x 0..40, y 0..30, Z -10..0 with a through hole r 6 at (14, 15) and a boss r 4 at (30, 15) up to Z 6.
    kernel::Shape s = ct::box(Vec3{0, 0, -10}, Vec3{40, 30, 0});
    s = ct::cut(s, ct::prism({ct::circleLoop(14, 15, 6)}, -11, 1));
    s = unite(s, ct::prism({ct::circleLoop(30, 15, 4)}, 0, 6));
    const ResolvedGeometry g = ct::geometryOn(s, {}, 2);
    const lib::Tool tool = ballMill(6, 30);
    // The lowest tool position over the plate (its top Z 0) of every feed move, and of those in the hole.
    const auto lowest = [](const Toolpath& p, bool inHole) {
        double low = 1e9;
        for (const Pos& q : positions(p, 0.2)) {
            if (q.rapid || (inHole && std::hypot(q.x - 14, q.y - 15) > 6)) {
                continue;
            }
            low = std::min(low, q.z);
        }
        return low;
    };
    SECTION("parallel3d")
    {
        const Operation op = finishOp("parallel3d", R"({"stepover":1})");
        const Run run = generate(*ops::makeParallel3dOperationType(), op, tool, g);
        CHECK(run.path.moves.size() > 20);
        CHECK(lowest(run.path, false) >= -1e-3); // never below the plate's top: not into the hole
        const auto found = checkWith(run.path, op, g, tool, nullptr);
        INFO(invariants::describe(found));
        CHECK(found.empty());
    }
    SECTION("waterline3d")
    {
        const Operation op = finishOp("waterline3d", R"({"stepdown":1})");
        const Run run = generate(*ops::makeWaterline3dOperationType(), op, tool, g);
        CHECK(run.path.moves.size() > 20);       // round the boss
        CHECK(lowest(run.path, false) >= -1e-3); // not round the plate's walls below its top
        CHECK(lowest(run.path, true) == 1e9);    // nothing in the hole
        const auto found = checkWith(run.path, op, g, tool, nullptr);
        INFO(invariants::describe(found));
        CHECK(found.empty());
        // The boundary offset brings the outer walls back.
        const Operation round = finishOp("waterline3d", R"({"stepdown":1,"boundaryOffset":3.05})");
        const Run outer = generate(*ops::makeWaterline3dOperationType(), round, tool, g);
        CHECK(lowest(outer.path, false) < -9);
    }
}

TEST_CASE("finish3d: directions: waterline conventional, parallel one way, and the cross pass", "[cam][finish3d]")
{
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const ToolCase tc = toolCases()[1]; // ball 8
    SECTION("waterline3d climbs round the cap clockwise, conventional counter-clockwise")
    {
        const auto type = ops::makeWaterline3dOperationType();
        double winding[2] = {0, 0};
        for (const int conventional : {0, 1}) {
            const Operation op =
                finishOp("waterline3d",
                         conventional != 0 ? R"({"stepdown":2.5,"direction":"conventional"})" : R"({"stepdown":2.5})");
            const Run run = generate(*type, op, tc.tool, g);
            CHECK(run.path.moves.size() > 50);
            const Deepest deep = analyticGouge(run.path, tc.f, tc.c, 0, 0, 0.2, 6, 24);
            INFO("conventional " << conventional << ": deepest " << deep.depth << " at move " << deep.at.move);
            CHECK(deep.depth <= 0.002);
            winding[conventional] = windingAbout(run.path, 18, 25, 12, 17);
        }
        INFO("winding climb " << winding[0] << ", conventional " << winding[1]);
        CHECK(winding[0] < -2 * ct::kPi);
        CHECK(winding[1] > 2 * ct::kPi);
    }
    SECTION("parallel3d one way: every pass along +X, a retract between them")
    {
        const auto type = ops::makeParallel3dOperationType();
        const Operation op = finishOp("parallel3d", R"({"stepover":2.5,"direction":"oneWay"})");
        const Run run = generate(*type, op, tc.tool, g);
        std::size_t back = 0, forward = 0;
        Nm x = run.path.startX;
        for (const Move& m : run.path.moves) {
            if (m.role == MoveRole::Cut && m.x != x) {
                (m.x > x ? forward : back) += 1;
            }
            x = m.x;
        }
        CHECK(forward > 100);
        CHECK(back == 0);
        CHECK(countKind(run.path, MoveKind::Rapid) > 20);
        const Deepest deep = analyticGouge(run.path, tc.f, tc.c, 0, 0, 0.2, 6, 24);
        CHECK(deep.depth <= 0.002);
    }
    SECTION("parallel3d cross pass: passes along X, then along Y")
    {
        const auto type = ops::makeParallel3dOperationType();
        const Operation op = finishOp("parallel3d", R"({"stepover":2.5,"crossPass":true})");
        const Run run = generate(*type, op, tc.tool, g);
        std::size_t alongX = 0, alongY = 0;
        Nm x = run.path.startX, y = run.path.startY;
        for (const Move& m : run.path.moves) {
            if (m.role == MoveRole::Cut) {
                alongX += m.y == y && m.x != x ? 1 : 0;
                alongY += m.x == x && m.y != y ? 1 : 0;
            }
            x = m.x;
            y = m.y;
        }
        CHECK(alongX > 50);
        CHECK(alongY > 50);
        const Deepest deep = analyticGouge(run.path, tc.f, tc.c, 0, 0, 0.2, 6, 24);
        CHECK(deep.depth <= 0.002);
    }
}

TEST_CASE("finish3d: picked faces with a boundary offset", "[cam][finish3d]")
{
    const std::vector<kernel::SubId> cap = sphereFaces(gougePart());
    REQUIRE(!cap.empty());
    const ResolvedGeometry g = ct::geometryOn(gougePart(), cap, 3);
    const ToolCase tc = toolCases()[1]; // ball 8
    // The cap's outline seen from above: its equator, radius 12 about (18, 25).
    const auto farthest = [](const Toolpath& p) {
        double far = 0;
        for (const Pos& q : positions(p, 0.1)) {
            if (!q.rapid && p.moves[q.move].role == MoveRole::Cut) {
                far = std::max(far, std::hypot(q.x - 18, q.y - 25));
            }
        }
        return far;
    };
    for (const double offset : {2.0, -3.0}) {
        DYNAMIC_SECTION("parallel3d offset " << offset)
        {
            const Operation op =
                finishOp("parallel3d", R"({"stepover":1,"boundaryOffset":)" + std::to_string(offset) + "}");
            const Run run = generate(*ops::makeParallel3dOperationType(), op, tc.tool, g);
            CHECK(run.path.moves.size() > 20);
            const double far = farthest(run.path);
            INFO("farthest cut " << far);
            CHECK(far <= 12 + offset + 0.01);
            CHECK(far >= 12 + offset - 1.5); // the last pass is within a stepover of the edge
            CHECK(analyticGouge(run.path, tc.f, tc.c, 0, 0, 0.2, 6, 24).depth <= 0.002);
        }
    }
    for (const double offset : {1.0, -2.0}) {
        DYNAMIC_SECTION("waterline3d offset " << offset)
        {
            const Operation op =
                finishOp("waterline3d", R"({"stepdown":1.5,"boundaryOffset":)" + std::to_string(offset) + "}");
            const Run run = generate(*ops::makeWaterline3dOperationType(), op, tc.tool, g);
            CHECK(run.path.moves.size() > 20);
            const double far = farthest(run.path);
            INFO("farthest cut " << far);
            // B: the outline grown by the tool's radius, the reach margin and the offset (op.h THE BOUNDARY).
            CHECK(far <= 12 + 4 + 0.05 + offset + 0.01);
            CHECK(analyticGouge(run.path, tc.f, tc.c, 0, 0, 0.2, 6, 24).depth <= 0.002);
        }
    }
}

TEST_CASE("waterline3d: chords pushed out, and stretches with no free way left out with a warning",
          "[cam][finish3d][waterline3d]")
{
    // Two pins 1.5 mm apart (the free area round them has a notch the grid's chords cut across) and two walls 6.2 mm
    // apart (a free strip 0.2 mm wide for a 6 mm tool, narrower than the 1 mm grid), on a plate. At a 1 mm sample step
    // the arcs are refused, chords are pushed out, and some find no free way: left out with a warning. Every move is
    // still free (the checker).
    kernel::Shape s = ct::box(Vec3{0, 0, -5}, Vec3{40, 30, 0});
    for (const double cx : {15.0, 19.5}) {
        auto c = kernel::makeCylinder(Vec3{cx, 15, -1}, Vec3{0, 0, 1}, 1.5, 11);
        REQUIRE(c);
        s = unite(s, *c);
    }
    s = unite(s, ct::box(Vec3{28, 5, 0}, Vec3{30, 25, 8}));
    s = unite(s, ct::box(Vec3{36.2, 5, 0}, Vec3{38, 25, 8}));
    const ResolvedGeometry g = ct::geometryOn(s, {}, 2);
    const lib::MachineDef m = ct::machine();
    const lib::Tool tool = ballMill(6, 30);
    const Operation op = finishOp("waterline3d", R"({"stepdown":1,"sampleStep":1})");
    JobContext ctx;
    auto plan = ops::planWaterline3d(GenerateInput{op, tool, nullptr, m, g}, ctx);
    REQUIRE(plan);
    std::printf("waterline3d pins and strip at a 1 mm step: %zu pushed, %zu fitted, %zu refused, %zu passes\n",
                plan->pushed, plan->arcsFitted, plan->arcsRefused, plan->passes.size());
    CHECK(plan->pushed > 100);
    CHECK(plan->arcsRefused > 0);
    REQUIRE_FALSE(plan->warnings.empty());
    CHECK_THAT(plan->warnings.back(), ContainsSubstring("short stretches of contour left out"));
    const Run run = generate(*ops::makeWaterline3dOperationType(), op, tool, g);
    CHECK(run.path.moves.size() > 100);
    const auto found = checkWith(run.path, op, g, tool, nullptr);
    INFO(invariants::describe(found));
    CHECK(found.empty());
}

TEST_CASE("finish3d: a 100 x 100 mm part at a 0.2 mm stepover", "[cam][finish3d][.measure]")
{
    kernel::Shape s = ct::box(Vec3{0, 0, -30}, Vec3{100, 100, 0});
    s = unite(s, sphereCap(35, 50, -10, 30, 0));
    s = unite(s, drafted({ct::roundedRect(70, 15, 90, 45, 0)}, 0, 15, 8 * ct::kPi / 180));
    s = ct::cut(s, ct::prism({ct::roundedRect(65, 60, 92, 90, 4)}, -12, 1));
    const ResolvedGeometry g = ct::geometryOn(s, {}, 5);
    const lib::Tool tool = ballMill(10, 40);
    const lib::MachineDef m = ct::machine();
    {
        const Operation op = finishOp("parallel3d", R"({"stepover":0.2})");
        JobContext ctx;
        const auto t0 = std::chrono::steady_clock::now();
        auto plan = ops::planParallel3d(GenerateInput{op, tool, nullptr, m, g}, ctx);
        REQUIRE(plan);
        auto path = s3::linkFinishing(plan->passes, plan->setup, *plan->surface, plan->warnings, ctx);
        REQUIRE(path);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("parallel3d 100 x 100 at 0.2 mm, 10 mm ball: %zu lines, %zu drops, %zu staircases, %zu mesh "
                    "triangles, %zu moves, cut %.1f mm, %.2f s, %zu warnings\n",
                    plan->lines, plan->drops, plan->staircases, plan->surface->triangleCount(), path->moves.size(),
                    path->stats.cutLengthMm, seconds, path->warnings.size());
        CHECK(seconds < 120);
    }
    {
        const Operation op = finishOp("waterline3d", R"({"stepdown":0.2})");
        JobContext ctx;
        const auto t0 = std::chrono::steady_clock::now();
        auto plan = ops::planWaterline3d(GenerateInput{op, tool, nullptr, m, g}, ctx);
        REQUIRE(plan);
        auto path = s3::linkFinishing(plan->passes, plan->setup, *plan->surface, plan->warnings, ctx);
        REQUIRE(path);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("waterline3d 100 x 100 at 0.2 mm, 10 mm ball: %zu levels, %zu grid nodes, %zu drops, %zu pushed, "
                    "%zu fitted, %zu refused, %zu moves, cut %.1f mm, %.2f s, %zu warnings\n",
                    plan->levels.size(), plan->gridNodes, plan->drops, plan->pushed, plan->arcsFitted,
                    plan->arcsRefused, path->moves.size(), path->stats.cutLengthMm, seconds, path->warnings.size());
        CHECK(seconds < 120);
    }
}

// ================================== parallel3d: slope limits ==================================

namespace {

// parallel3d over the dome part with a 6 mm ball, a 1 mm stepover and the given extra parameters.
Run domeParallel(const std::string& extra)
{
    const ResolvedGeometry g = ct::geometryOn(domePart(), {}, 3);
    const auto type = ops::makeParallel3dOperationType();
    const Operation op = finishOp("parallel3d", R"({"stepover":1,"sampleStep":0.2)" + extra + "}");
    return generate(*type, op, ballMill(6), g);
}

// Cut end points on the dome (the ball touching the sphere above the block's top: in the corner at the dome's foot the
// ball touches the block's top too, and the slope there is that face's), and on the block's top away from the dome.
struct SlopeSeen {
    double domeMin = 1e9, domeMax = -1;
    std::size_t dome = 0, flat = 0;
};
SlopeSeen slopesOf(const Toolpath& p)
{
    SlopeSeen s;
    for (const Vec3& q : endsOf(p, MoveRole::Cut)) {
        const double a = domeSlope(q.x, q.y, q.z, 3);
        if (a >= 0 && q.z >= 0.05) {
            ++s.dome;
            s.domeMin = std::min(s.domeMin, a);
            s.domeMax = std::max(s.domeMax, a);
        } else if (q.z < 0.05 && std::hypot(q.x - 20, q.y - 20) > 16) {
            ++s.flat;
        }
    }
    return s;
}

} // namespace

TEST_CASE("parallel3d: slope limits keep the flats and the dome's top, or its flanks", "[cam][finish3d][parallel3d]")
{
    // The slope is the contact triangle's (finishing.h SLOPE): within the mesh's chord angle of the sphere's (a few
    // degrees at most at this tolerance), so the analytic slope is allowed 3 degrees past each limit.
    const SlopeSeen all = slopesOf(domeParallel("").path);
    INFO("no limits: dome " << all.dome << " points, " << all.domeMin << " to " << all.domeMax << " degrees; flat "
                            << all.flat);
    CHECK(all.domeMax > 50);
    CHECK(all.domeMin < 10);
    CHECK(all.flat > 20);
    SECTION("at most 30 degrees: the steep flanks left")
    {
        const SlopeSeen s = slopesOf(domeParallel(R"(,"maxSlope":30)").path);
        INFO("dome " << s.dome << " points, " << s.domeMin << " to " << s.domeMax << " degrees; flat " << s.flat);
        CHECK(s.domeMax <= 33);
        CHECK(s.domeMin < 10);
        CHECK(s.flat > 20);
    }
    SECTION("at least 30 degrees: the flats and the dome's top left")
    {
        const SlopeSeen s = slopesOf(domeParallel(R"(,"minSlope":30)").path);
        INFO("dome " << s.dome << " points, " << s.domeMin << " to " << s.domeMax << " degrees; flat " << s.flat);
        CHECK(s.dome > 20);
        CHECK(s.domeMin >= 27);
        CHECK(s.domeMax > 50);
        CHECK(s.flat == 0);
    }
    SECTION("the limits the wrong way round are refused; the defaults store nothing")
    {
        const ResolvedGeometry g = ct::geometryOn(domePart(), {}, 3);
        const auto type = ops::makeParallel3dOperationType();
        const lib::MachineDef m = ct::machine();
        const lib::Tool tool = ballMill(6);
        const Operation op = finishOp("parallel3d", R"({"minSlope":40,"maxSlope":30})");
        const Status st = type->validate(GenerateInput{op, tool, nullptr, m, g});
        REQUIRE_FALSE(st);
        CHECK_THAT(st.error().message, ContainsSubstring("lowest slope"));
        // Explicit defaults give the toolpath of no limits.
        CHECK(sameMoves(domeParallel(R"(,"minSlope":0,"maxSlope":90)").path, domeParallel("").path));
    }
}

TEST_CASE("parallel3d: slope limits through the invariant checker", "[cam][finish3d][parallel3d][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(domePart(), {}, 3);
    const lib::Tool tool = ballMill(6);
    for (const char* extra : {R"(,"maxSlope":30)", R"(,"minSlope":30)"}) {
        DYNAMIC_SECTION(extra)
        {
            const Operation op = finishOp("parallel3d", R"({"stepover":1,"sampleStep":0.2)" + std::string(extra) + "}");
            const Run run = domeParallel(extra);
            const auto found = checkDome(run.path, op, g, tool);
            INFO(invariants::describe(found));
            CHECK(found.empty());
        }
    }
}

// ================================== waterline3d: constant scallop ==================================

namespace {

// waterline3d over the dome part with a 6 mm ball and the given extra parameters.
Run domeWaterline(const std::string& extra)
{
    const ResolvedGeometry g = ct::geometryOn(domePart(), {}, 3);
    const auto type = ops::makeWaterline3dOperationType();
    const Operation op = finishOp("waterline3d", R"({"stepdown":1,"sampleStep":0.25)" + extra + "}");
    return generate(*type, op, ballMill(6), g);
}

// The levels that cut the dome, top down: Z and the mean slope (degrees) of their cut end points on it.
std::vector<std::pair<double, double>> domeLevels(const Toolpath& p)
{
    std::map<double, std::pair<double, int>> byZ;
    for (const Vec3& q : endsOf(p, MoveRole::Cut)) {
        const double a = domeSlope(q.x, q.y, q.z, 3);
        if (a >= 0) {
            auto& [sum, n] = byZ[q.z];
            sum += a;
            ++n;
        }
    }
    std::vector<std::pair<double, double>> out;
    for (auto it = byZ.rbegin(); it != byZ.rend(); ++it) {
        out.emplace_back(it->first, it->second.first / it->second.second);
    }
    return out;
}

// The scallop a ball of radius rb leaves on a sphere of radius R between two of its positions whose centres (at R + rb
// from the sphere's centre) are `dphi` radians apart: how far the point where the two balls' surfaces meet lies above
// the sphere (exact for the sphere; the plane's formula, which the operation uses, is never smaller on a dome).
double sphereCusp(double R, double rb, double dphi)
{
    const double rho = R + rb, half = dphi / 2;
    const double across = rho * std::sin(half);
    return rho * std::cos(half) - std::sqrt(std::max(0.0, rb * rb - across * across)) - R;
}

} // namespace

TEST_CASE("waterline3d: constant scallop levels on a dome", "[cam][finish3d][waterline3d]")
{
    const double h = 0.01;
    const Run scallop = domeWaterline(R"(,"stepdownMode":"scallop","scallopHeight":0.01)");
    const auto levels = domeLevels(scallop.path);
    REQUIRE(levels.size() >= 10);
    double worst = 0, dzSteep = 0, dzShallow = 1e9;
    std::size_t pairs = 0;
    for (std::size_t k = 0; k + 1 < levels.size(); ++k) {
        const auto [z1, a1] = levels[k];
        const auto [z2, a2] = levels[k + 1];
        INFO("levels Z " << z1 << " (" << a1 << " degrees) and Z " << z2 << " (" << a2 << " degrees)");
        CHECK(a2 > a1); // down the dome, steeper
        if (a1 < 30) {
            continue; // the upper level is not within the slope limit: its scallop is not set (op.h LEVELS, SCALLOP)
        }
        ++pairs;
        const double cusp = sphereCusp(kDomeR, 3, (a2 - a1) * ct::kPi / 180);
        CHECK(cusp <= h + 0.001);
        worst = std::max(worst, cusp);
        if (a1 < 40) {
            dzShallow = std::min(dzShallow, z1 - z2);
        }
        if (a1 > 50) {
            dzSteep = std::max(dzSteep, z1 - z2);
        }
    }
    INFO(levels.size() << " levels on the dome, " << pairs << " pairs within the slope limit; worst scallop " << worst
                       << " mm; step " << dzShallow << " mm near 30 degrees, " << dzSteep << " mm above 50");
    CHECK(pairs >= 8);
    CHECK(worst > 0.5 * h);           // not needlessly dense
    CHECK(dzSteep > 1.3 * dzShallow); // the step follows the slope
    // The constant stepdown (the default) is unchanged by the new parameters at their defaults, and its 1 mm levels
    // leave far more on the dome.
    const Run constant = domeWaterline("");
    CHECK(sameMoves(constant.path, domeWaterline(R"(,"stepdownMode":"constant","scallopHeight":0.005)").path));
    const auto coarse = domeLevels(constant.path);
    REQUIRE(coarse.size() >= 2);
    CHECK(coarse.size() < levels.size());
}

TEST_CASE("waterline3d: constant scallop levels through the invariant checker", "[cam][finish3d][waterline3d][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(domePart(), {}, 3);
    const lib::Tool tool = ballMill(6);
    const std::string extra = R"(,"stepdownMode":"scallop","scallopHeight":0.01)";
    const Operation op = finishOp("waterline3d", R"({"stepdown":1,"sampleStep":0.25)" + extra + "}");
    const Run run = domeWaterline(extra);
    const auto found = checkDome(run.path, op, g, tool);
    INFO(invariants::describe(found));
    CHECK(found.empty());
}

// ================================== Leads (finishing.h LEADS) ==================================

namespace {

// The dome part's highest material over (x, y), from its definition; -inf: none.
double domeTop(double x, double y)
{
    double top = x >= 0 && x <= 40 && y >= 0 && y <= 40 ? 0 : -std::numeric_limits<double>::infinity();
    const double rho = std::hypot(x - 20, y - 20);
    if (rho <= kDomeR) {
        top = std::max(top, kDomeCz + std::sqrt(kDomeR * kDomeR - rho * rho));
    }
    return top;
}

// The deepest a ball of radius rb on the lead moves (LeadIn, LeadOut) reaches into a part given by its top heights:
// mm, > 0 is a gouge (every 0.02 mm along the moves, 12 rings of 36 points round the axis).
double leadDepth(const Toolpath& p, double rb, const std::function<double(double, double)>& top)
{
    double worst = -1e9;
    for (const Pos& q : positions(p, 0.02)) {
        const MoveRole role = p.moves[q.move].role;
        if (role != MoveRole::LeadIn && role != MoveRole::LeadOut) {
            continue;
        }
        for (int i = 0; i <= 12; ++i) {
            const double d = rb * i / 12;
            for (int a = 0; a < (i == 0 ? 1 : 36); ++a) {
                const double ang = 2 * ct::kPi * a / 36;
                worst =
                    std::max(worst, top(q.x + d * std::cos(ang), q.y + d * std::sin(ang)) - (q.z + lower(0, rb, d)));
            }
        }
    }
    return worst;
}

// Per pass end, whether a lead is there: the cut ends (the last Cut move of each run of Cut moves) and whether the
// move after is a LeadOut, with the slope of the dome there (-1: not on it).
struct PassEnd {
    Vec3 at;
    bool lead = false;
};
std::vector<PassEnd> passEnds(const Toolpath& p)
{
    std::vector<PassEnd> out;
    for (std::size_t i = 0; i + 1 < p.moves.size(); ++i) {
        if (p.moves[i].role == MoveRole::Cut && p.moves[i + 1].role != MoveRole::Cut) {
            out.push_back(PassEnd{Vec3{toMm(p.moves[i].x), toMm(p.moves[i].y), toMm(p.moves[i].z)},
                                  p.moves[i + 1].role == MoveRole::LeadOut});
        }
    }
    return out;
}

} // namespace

TEST_CASE("parallel3d: leads where there is room, none into the dome's flank", "[cam][finish3d][parallel3d][leads]")
{
    // The passes at most 30 degrees steep over the block's top end beside the dome's foot (the next point would ride
    // its 60 degree flank: no room for a lead, it would run into the flank) and at the block's edges (room).
    for (const char* kind : {"arc", "line", "vertical"}) {
        DYNAMIC_SECTION(kind)
        {
            const Run run = domeParallel(R"(,"maxSlope":30,"leads":")" + std::string(kind) + R"(","leadRadius":2)");
            const Toolpath& p = run.path;
            std::size_t ins = 0, outs = 0, atFoot = 0, ledAtFoot = 0, atEdge = 0, ledAtEdge = 0;
            for (const Move& m : p.moves) {
                ins += m.role == MoveRole::LeadIn ? 1 : 0;
                outs += m.role == MoveRole::LeadOut ? 1 : 0;
            }
            for (const PassEnd& e : passEnds(p)) {
                // The ball's centre within 0.6 mm of touching the sphere, its tip on the block's top.
                const double centre = std::sqrt((e.at.x - 20) * (e.at.x - 20) + (e.at.y - 20) * (e.at.y - 20) +
                                                (e.at.z + 3 - kDomeCz) * (e.at.z + 3 - kDomeCz));
                if (e.at.z < 0.05 && centre < kDomeR + 3 + 0.6) {
                    ++atFoot;
                    ledAtFoot += e.lead ? 1 : 0;
                } else if (e.at.x < 0.5 || e.at.x > 39.5) {
                    ++atEdge;
                    ledAtEdge += e.lead ? 1 : 0;
                }
            }
            INFO(ins << " lead-in moves, " << outs << " lead-out moves; pass ends at the dome's foot " << atFoot << " ("
                     << ledAtFoot << " with a lead), at the block's edges " << atEdge << " (" << ledAtEdge << ")");
            CHECK(ins > 0);
            CHECK(outs > 0);
            CHECK(atFoot > 10);
            CHECK(ledAtFoot == 0);
            CHECK(atEdge > 10);
            CHECK(ledAtEdge == atEdge);
            CHECK(leadDepth(p, 3, domeTop) <= 0.002);
            CHECK(p.warnings.empty());
        }
    }
}

TEST_CASE("waterline3d: leads round the cap, none inside the round pocket", "[cam][finish3d][waterline3d][leads]")
{
    // A 4 mm arc does not fit in the round pocket's contours (the free area there is a circle of radius 3 for the 6 mm
    // ball), so they keep the plain descent; round the sphere cap the free side is open.
    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const auto type = ops::makeWaterline3dOperationType();
    const Operation op = finishOp("waterline3d", R"({"stepdown":2,"leads":"arc","leadRadius":4})");
    const Run run = generate(*type, op, ballMill(6), g);
    std::size_t capLeads = 0, pocketLeads = 0, pocketCuts = 0;
    for (const Move& m : run.path.moves) {
        const double x = toMm(m.x), y = toMm(m.y);
        if (m.role == MoveRole::LeadIn) {
            capLeads += std::hypot(x - 18, y - 25) < 20 ? 1 : 0;
            pocketLeads += std::hypot(x - 46, y - 37) < 6 ? 1 : 0;
        }
        if (m.role == MoveRole::Cut && std::hypot(x - 46, y - 37) < 6 && toMm(m.z) < -0.5) {
            ++pocketCuts;
        }
    }
    INFO(capLeads << " lead-ins round the cap, " << pocketLeads << " in the pocket; " << pocketCuts
                  << " cuts in the pocket");
    CHECK(capLeads > 3);
    CHECK(pocketCuts > 3);
    CHECK(pocketLeads == 0);
    CHECK(leadDepth(run.path, 3, partTop) <= 0.002);
}

TEST_CASE("finish3d: leads through the invariant checker", "[cam][finish3d][leads][slow]")
{
    const lib::Tool tool = ballMill(6);
    {
        const ResolvedGeometry g = ct::geometryOn(domePart(), {}, 3);
        const std::string extra = R"(,"maxSlope":30,"leads":"arc","leadRadius":2)";
        const Operation op = finishOp("parallel3d", R"({"stepover":1,"sampleStep":0.2)" + extra + "}");
        const auto found = checkDome(domeParallel(extra).path, op, g, tool);
        INFO("parallel3d: " << invariants::describe(found));
        CHECK(found.empty());
    }
    {
        const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
        const auto type = ops::makeWaterline3dOperationType();
        const Operation op = finishOp("waterline3d", R"({"stepdown":2,"leads":"vertical","leadRadius":2})");
        const Run run = generate(*type, op, tool, g);
        const lib::MachineDef machine = ct::machine();
        const invariants::Claims k = claims(op, g, 0, 0);
        const auto found = invariants::check(invariants::CheckInput{run.path, g, tool, nullptr, &machine, k});
        INFO("waterline3d: " << invariants::describe(found));
        CHECK(found.empty());
    }
}

} // namespace ray::cam
