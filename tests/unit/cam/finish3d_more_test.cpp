// More 3D finishing (gap B3): scallop3d, pencil3d and flatarea3d, and what they stand on beyond the drop-cutter
// (src/cam/ops/surface3d/cl_grid.h: the surface on a grid, contours, the distance along it; drape.h: a pass laid on the
// surface with every move proven). The part: a block with a 25 degree ramp up to a plateau, a round boss with a
// concave fillet of radius 2 at its base (smaller than the 4 mm radius of the tools), a sphere cap and a rounded
// pocket; flat faces at four heights. Each type runs with flat, ball and bull nose end mills as it allows, stock to
// leave 0 and above 0, through the independent invariant checker (tests/unit/cam/invariants: the tool as a solid of
// revolution against the part meshed at 1 um, every feed move and rapid; in the slow tier) and through a second check
// written here: the tool's lower surface sampled along every move against the part's analytic top heights. Then: no
// rapid below the stock top, and whether the type did its job (scallop: the scallop height on the ramp; pencil: the
// tool resting where it touches both sides of the boss's fillet, the pocket's corner, the ramp's foot; flat area: the
// flat faces covered, nothing cut off their heights, a face under an overhang reported). Hidden
// ("[.measure]"): a 100 x 100 mm part's generation time.
#include "pocket2d_test_util.h"

#include "cam/ops/flatarea3d/op.h"
#include "cam/ops/pencil3d/op.h"
#include "cam/ops/scallop3d/op.h"
#include "cam/ops/surface3d/cl_grid.h"
#include "cam/ops/surface3d/drape.h"
#include "cam/ops/surface3d/finishing.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace ray::cam {
namespace {

namespace ct = test;
namespace s3 = surface3d;
using Catch::Matchers::ContainsSubstring;

// ---------- The part ----------
// A block x 0..80, y 0..60, Z -10..0;
// a ramp y 5..30 rising at 25 degrees from x 5 (Z 0) to a plateau at Z 10 (x 26.445..45), a vertical wall at x 45;
// a round boss r 6 at (60, 20) up to Z 8, with a concave fillet of radius 2 at its base (footprint r 8);
// a sphere cap of radius 10 about (20, 45, -4) (top Z 6, base radius 9.165 at Z 0);
// a pocket x 50..75, y 38..55, corner radius 3, down to Z -5.
constexpr double kRampDeg = 25;
const double kTanRamp = std::tan(kRampDeg * ct::kPi / 180);
const double kPlateauX = 5 + 10 / kTanRamp;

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

kernel::Shape filletedBoss(double cx, double cy, double r, double fillet, double height)
{
    kernel::ProfileLoop loop;
    loop.curves = {
        ct::lineC({0, 0}, {r + fillet, 0}), ct::arcC({r, fillet}, {r + fillet, 0}, {r + fillet, fillet}, fillet),
        ct::lineC({r, fillet}, {r, height}), ct::lineC({r, height}, {0, height}), ct::lineC({0, height}, {0, 0})};
    const kernel::Profile p{kernel::Plane{Vec3{cx, cy, 0}, Vec3{0, -1, 0}, Vec3{1, 0, 0}}, {loop}};
    JobContext ctx;
    auto s = kernel::revolve(p, Vec3{cx, cy, 0}, Vec3{0, 0, 1}, 2 * ct::kPi, ctx);
    if (!s) {
        FAIL("revolve failed: " << s.error().message);
    }
    return s->op.shape;
}

kernel::Shape ramp()
{
    kernel::ProfileLoop loop;
    loop.curves = {ct::lineC({5, 0}, {45, 0}), ct::lineC({45, 0}, {45, 10}), ct::lineC({45, 10}, {kPlateauX, 10}),
                   ct::lineC({kPlateauX, 10}, {5, 0})};
    const kernel::Profile p{kernel::Plane{Vec3{0, 30, 0}, Vec3{0, -1, 0}, Vec3{1, 0, 0}}, {loop}};
    JobContext ctx;
    auto s = kernel::extrude(p, 25, 0, ctx);
    if (!s) {
        FAIL("extrude failed: " << s.error().message);
    }
    return s->op.shape;
}

const kernel::Shape& morePart()
{
    static const kernel::Shape part = [] {
        kernel::Shape s = ct::box(Vec3{0, 0, -10}, Vec3{80, 60, 0});
        s = unite(s, ramp());
        s = unite(s, filletedBoss(60, 20, 6, 2, 8));
        s = unite(s, sphereCap(20, 45, -4, 10, 0));
        s = ct::cut(s, ct::prism({ct::roundedRect(50, 38, 75, 55, 3)}, -5, 1));
        return s;
    }();
    return part;
}

bool inRoundedRect(double x, double y, double x0, double y0, double x1, double y1, double r)
{
    if (x < x0 || x > x1 || y < y0 || y > y1) {
        return false;
    }
    const double cx = std::clamp(x, x0 + r, x1 - r), cy = std::clamp(y, y0 + r, y1 - r);
    return std::hypot(x - cx, y - cy) <= r;
}

// The highest material over (x, y) of the part, from its definition (not from any mesh); -inf: none.
double partTop(double x, double y)
{
    double top = -std::numeric_limits<double>::infinity();
    if (x >= 0 && x <= 80 && y >= 0 && y <= 60) {
        top = inRoundedRect(x, y, 50, 38, 75, 55, 3) ? -5 : 0;
    }
    if (y >= 5 && y <= 30 && x >= 5 && x <= 45) {
        top = std::max(top, std::min(10.0, (x - 5) * kTanRamp));
    }
    const double rb = std::hypot(x - 60, y - 20);
    if (rb <= 6) {
        top = std::max(top, 8.0);
    } else if (rb <= 8) {
        top = std::max(top, 2 - std::sqrt(std::max(0.0, 4 - (rb - 8) * (rb - 8))));
    }
    const double rs = std::hypot(x - 20, y - 45);
    if (rs <= 10) {
        top = std::max(top, -4 + std::sqrt(100 - rs * rs));
    }
    return top;
}

// The lower surface of a tool (flat radius f, corner c) at distance d from its axis (a disc, then a quarter circle).
double lower(double f, double c, double d)
{
    if (d <= f) {
        return 0;
    }
    const double w = std::min(d - f, c);
    return c - std::sqrt(std::max(0.0, c * c - w * w));
}

lib::Tool ballMill(double d, double flutes = 30)
{
    lib::Tool t = ct::endMill(d, flutes);
    t.type = lib::ToolType::BallEndMill;
    t.cornerRadius = d / 2;
    return t;
}

struct ToolCase {
    const char* name;
    lib::Tool tool;
    double f, c; // its shape, mm
};
ToolCase flat8()
{
    return {"flat 8", ct::endMill(8, 30), 4, 0};
}
ToolCase ball8()
{
    return {"ball 8", ballMill(8), 0, 4};
}
ToolCase bull8()
{
    return {"bull 8 r1", ct::endMill(8, 30, 1), 3, 1};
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
            const double a1 = std::atan2(ey - iy, ex - ix);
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

// The second, independent gouge check (as finish3d_test.cpp's): at tool positions every `step` mm along every move,
// the tool grown by the stock to leave against the part's analytic top heights on a polar grid round the axis.
// Returns the deepest penetration (mm, > 0 is a gouge) and where.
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

std::size_t countKind(const Toolpath& p, MoveKind k)
{
    return static_cast<std::size_t>(
        std::count_if(p.moves.begin(), p.moves.end(), [&](const Move& m) { return m.kind == k; }));
}

// The checks every toolpath gets in the gouge tests: the invariant checker when `checker`, the analytic check, the
// rapids. Prints the numbers.
void checkFinish(const char* what, const Toolpath& p, const Operation& op, const ResolvedGeometry& g,
                 const ToolCase& tc, double radial, double axial, double seconds, bool checker, double step = 0.05,
                 int rings = 16, int spokes = 48)
{
    double checkSeconds = 0;
    if (checker) {
        const lib::MachineDef machine = ct::machine();
        const auto t0 = std::chrono::steady_clock::now();
        const auto found =
            invariants::check(invariants::CheckInput{p, g, tc.tool, nullptr, &machine, claims(op, g, radial, axial)});
        checkSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        INFO(invariants::describe(found));
        CHECK(found.empty());
    }
    const Deepest deep = analyticGouge(p, tc.f, tc.c, radial, axial, step, rings, spokes);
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

// The highest point of the envelope of the tool's lower surface above each grid point of a rectangle (mm): the
// lowest the tool reached over it along every feed move (infinity: never over it).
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

bool warns(const Toolpath& p, const std::string& text)
{
    return std::any_of(p.warnings.begin(), p.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

// A grid by hand (cl_grid.h) for the unit cases: nx x ny nodes `step` mm apart from the origin, D from `height`.
template <class F>
s3::ClGrid gridOf(std::int64_t nx, std::int64_t ny, double step, F&& height)
{
    s3::ClGrid g;
    g.step = toNm(step);
    g.nx = nx;
    g.ny = ny;
    for (std::int64_t j = 0; j < ny; ++j) {
        for (std::int64_t i = 0; i < nx; ++i) {
            g.d.push_back(toNm(height(i * step, j * step)));
            g.tri.push_back(s3::kNoHint);
            g.inB.push_back(1);
        }
    }
    return g;
}

} // namespace

// ================================== The geometry helpers ==================================

TEST_CASE("cl_grid: Douglas-Peucker keeps corners and drops what lies within the tolerance",
          "[cam][finish3d_more][unit]")
{
    using geom2d::Pt;
    // A line with wobbles of 0.4 um either side: two points at 1 um, every point at 0.1 um.
    std::vector<Pt> wobbly;
    for (int k = 0; k <= 100; ++k) {
        wobbly.push_back(Pt{k * 100'000, (k % 2) == 0 ? 400 : -400});
    }
    CHECK(s3::simplifyPolyline(wobbly, false, 1'000).size() == 2);
    CHECK(s3::simplifyPolyline(wobbly, false, 100).size() == wobbly.size());
    // A square sampled every 1 mm, closed: its four corners.
    std::vector<Pt> square;
    for (int k = 0; k < 10; ++k) {
        square.push_back(Pt{k * 1'000'000, 0});
    }
    for (int k = 0; k < 10; ++k) {
        square.push_back(Pt{10'000'000, k * 1'000'000});
    }
    for (int k = 0; k < 10; ++k) {
        square.push_back(Pt{10'000'000 - k * 1'000'000, 10'000'000});
    }
    for (int k = 0; k < 10; ++k) {
        square.push_back(Pt{0, 10'000'000 - k * 1'000'000});
    }
    const std::vector<Pt> corners = s3::simplifyPolyline(square, true, 1'000);
    CHECK(corners == std::vector<Pt>{Pt{0, 0}, Pt{10'000'000, 0}, Pt{10'000'000, 10'000'000}, Pt{0, 10'000'000}});
}

TEST_CASE("cl_grid: the distance to a boundary", "[cam][finish3d_more][unit]")
{
    JobContext ctx;
    auto square = geom2d::regionsFromLoops(std::vector<kernel::ProfileLoop>{ct::roundedRect(0, 0, 10, 10, 0)}, ctx);
    REQUIRE(square);
    const s3::BoundaryDistance d(*square, 1'000'000);
    CHECK(std::abs(d.at(geom2d::Pt{5'000'000, 1'000'000}, 2'000'000) - 1'000'000) < 1);
    CHECK(std::abs(d.at(geom2d::Pt{-300'000, -400'000}, 2'000'000) - 500'000) < 1); // beyond a corner
    CHECK(std::isinf(d.at(geom2d::Pt{5'000'000, 5'000'000}, 2'000'000)));           // nothing within reach
}

TEST_CASE("cl_grid: contours of a cone are circles, the higher side on their left", "[cam][finish3d_more][unit]")
{
    // f = 6 - distance to (10, 10), nodes 0.5 apart: the contour at 1 is the circle of radius 5.
    const s3::ClGrid g = gridOf(41, 41, 0.5, [](double, double) { return 0.0; });
    std::vector<double> f(g.size());
    for (std::size_t k = 0; k < g.size(); ++k) {
        const geom2d::Pt q = g.nodeAt(k);
        f[k] = 6e6 - std::hypot(static_cast<double>(q.x) - 10e6, static_cast<double>(q.y) - 10e6);
    }
    const auto loops = s3::contourField(g, f, 1e6);
    REQUIRE(loops.size() == 1);
    CHECK(loops[0].closed);
    double worst = 0, area = 0;
    const auto& pts = loops[0].pts;
    for (std::size_t k = 0; k < pts.size(); ++k) {
        const double r = std::hypot(toMm(pts[k].x) - 10, toMm(pts[k].y) - 10);
        worst = std::max(worst, std::abs(r - 5));
        const geom2d::Pt& a = pts[k];
        const geom2d::Pt& b = pts[(k + 1) % pts.size()];
        area += (toMm(a.x) * toMm(b.y) - toMm(b.x) * toMm(a.y)) / 2;
    }
    INFO("worst radius error " << worst << ", area " << area);
    CHECK(worst < 0.02); // linear interpolation of the cone along the grid edges
    CHECK(area > 0);     // counter-clockwise: the higher side (inside) on the left
    CHECK(std::abs(area - ct::kPi * 25) < 0.5);
    // Each point lies on the grid edge it names.
    for (std::size_t k = 0; k < pts.size(); ++k) {
        const auto [na, nb] = g.edgeNodes(loops[0].edge[k]);
        const geom2d::Pt a = g.nodeAt(na), b = g.nodeAt(nb);
        CHECK(pts[k].x >= std::min(a.x, b.x));
        CHECK(pts[k].x <= std::max(a.x, b.x));
        CHECK(pts[k].y >= std::min(a.y, b.y));
        CHECK(pts[k].y <= std::max(a.y, b.y));
    }
}

TEST_CASE("cl_grid: the distance along the surface on planes", "[cam][finish3d_more][unit]")
{
    JobContext ctx;
    // A plane rising 0.5 per mm along X, seeds along x = 0: the distance is x sqrt(1.25), never less, within 2.7 %.
    const s3::ClGrid tilted = gridOf(81, 41, 0.25, [](double x, double) { return 0.5 * x; });
    std::vector<s3::Seed> seeds;
    for (std::int64_t j = 0; j < tilted.ny; ++j) {
        seeds.push_back(s3::Seed{tilted.index(0, j), 0, 0});
    }
    std::vector<double> dist;
    std::vector<std::int32_t> source;
    REQUIRE(s3::geodesicField(tilted, tilted.inB, seeds, dist, source, ctx));
    double lo = 1e9, hi = 0;
    for (std::size_t k = 0; k < tilted.size(); ++k) {
        const double x = toMm(tilted.nodeAt(k).x);
        if (x > 1) {
            const double ratio = dist[k] / (x * 1e6 * std::sqrt(1.25));
            lo = std::min(lo, ratio);
            hi = std::max(hi, ratio);
        }
    }
    INFO("ratio " << lo << " .. " << hi);
    CHECK(lo >= 1 - 1e-12);
    CHECK(hi <= 1 + 1e-9); // along the grid's axis: exact
    // A level plane from one seed: every direction within 2.7 % of the straight distance, never less.
    const s3::ClGrid level = gridOf(61, 61, 0.25, [](double, double) { return 0.0; });
    const std::vector<s3::Seed> one{s3::Seed{level.index(30, 30), 0, 7}};
    REQUIRE(s3::geodesicField(level, level.inB, one, dist, source, ctx));
    lo = 1e9;
    hi = 0;
    for (std::size_t k = 0; k < level.size(); ++k) {
        const geom2d::Pt q = level.nodeAt(k);
        const double e = std::hypot(toMm(q.x) - 7.5, toMm(q.y) - 7.5) * 1e6;
        CHECK(source[k] == 7);
        if (e > 2e6) {
            lo = std::min(lo, dist[k] / e);
            hi = std::max(hi, dist[k] / e);
        }
    }
    INFO("ratio " << lo << " .. " << hi);
    CHECK(lo >= 1 - 1e-12);
    CHECK(hi <= 1.0275);
}

TEST_CASE("drape: every move laid on the part is proven against the drop-cutter", "[cam][finish3d_more][unit]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    for (const ToolCase& tc : {ball8(), bull8(), flat8()}) {
        DYNAMIC_SECTION(tc.name)
        {
            const Operation op = finishOp("scallop3d", "{}");
            const GenerateInput in{op, tc.tool, nullptr, m, g};
            s3::FinishParams fp;
            fp.radial = 0.2;
            fp.axial = 0.1;
            auto setup = s3::checkFinishing(in, fp, "test");
            REQUIRE(setup);
            JobContext ctx;
            auto surface = s3::FinishSurface::build(in, *setup, ctx);
            REQUIRE(surface);
            s3::Drape drape(**surface, *setup, 100'000, 5'000);
            std::vector<s3::FinishPass> passes;
            // Across the ramp's wall, the boss and its fillet, the pocket and the sphere; one closed.
            const std::vector<geom2d::Pt> line{geom2d::toPt({2, 12}), geom2d::toPt({70, 25}), geom2d::toPt({62, 50}),
                                               geom2d::toPt({10, 45})};
            drape.lay(line, passes);
            std::vector<geom2d::Pt> loop = line;
            loop.push_back(line.front());
            drape.lay(loop, passes);
            REQUIRE(!passes.empty());
            CHECK(drape.staircases() > 0); // the ramp's and the pocket's vertical walls
            // Every chord, every 5 um: D at most the chord plus the raise's epsilon and the rounding.
            double worst = -1e9;
            std::size_t moves = 0;
            for (const s3::FinishPass& p : passes) {
                link::Pt3 a = p.start;
                for (const Move& mv : p.moves) {
                    ++moves;
                    const double dx = static_cast<double>(mv.x - a.x), dy = static_cast<double>(mv.y - a.y);
                    const double len = std::hypot(dx, dy);
                    const int n = std::max(1, static_cast<int>(std::ceil(len / 5'000)));
                    for (int k = 0; k <= n; ++k) {
                        const double f = static_cast<double>(k) / n;
                        const geom2d::Pt q{a.x + static_cast<Nm>(std::llround(dx * f)),
                                           a.y + static_cast<Nm>(std::llround(dy * f))};
                        const double chord = static_cast<double>(a.z) + static_cast<double>(mv.z - a.z) * f;
                        if (len == 0) {
                            // A vertical move: D at its XY at most its lower end.
                            worst = std::max(worst, static_cast<double>((*surface)->tipAt(q) - std::min(a.z, mv.z)));
                            break;
                        }
                        worst = std::max(worst, static_cast<double>((*surface)->tipAt(q)) - chord);
                    }
                    a = link::Pt3{mv.x, mv.y, mv.z};
                }
            }
            std::printf("drape %s: %zu passes, %zu moves, %zu drops, %zu staircases, D above the chords by at most "
                        "%.0f nm\n",
                        tc.name, passes.size(), moves, drape.drops(), drape.staircases(), worst);
            // Proven at the check points to the raise's epsilon (1 um); between them (5 um apart here) a little more
            // (drape.h NOT PROVEN), but never the whole raise: the tool never reaches the mesh.
            CHECK(worst < static_cast<double>(setup->raise));
        }
    }
}

// ================================== scallop3d ==================================

TEST_CASE("scallop3d: registered with its schema, and its refusals", "[cam][finish3d_more][scallop3d]")
{
    OperationRegistry registry;
    registerBuiltinOperationTypes(registry);
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    const IOperationType* t = registry.find("scallop3d");
    REQUIRE(t != nullptr);
    CHECK(t->paramsSchemaJson() == ct::readText(std::string(RAY_SCHEMA_DIR) + "/ops/scallop3d.schema.json"));
    const Operation op = finishOp("scallop3d", "{}");
    CHECK(t->validate(GenerateInput{op, ballMill(8), nullptr, m, g}));
    lib::Tool drill = ct::endMill(6);
    drill.type = lib::ToolType::Drill;
    auto st = t->validate(GenerateInput{op, drill, nullptr, m, g});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("flat, bull nose or ball end mill"));
    const Operation byScallop = finishOp("scallop3d", R"({"stepoverMode":"scallop","scallopHeight":0.01})");
    st = t->validate(GenerateInput{byScallop, ct::endMill(8), nullptr, m, g});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("no corner"));
    CHECK(t->validate(GenerateInput{byScallop, ballMill(8), nullptr, m, g}));
    const Operation tooHigh = finishOp("scallop3d", R"({"stepoverMode":"scallop","scallopHeight":1.5})");
    st = t->validate(GenerateInput{tooHigh, ct::endMill(8, 30, 1), nullptr, m, g});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("smaller than the tool's corner radius"));
    // The stepover from a scallop height: 2 sqrt(h (2 c - h)) = 2 sqrt(0.01 * 7.99) = 0.565332 mm for a 4 mm corner.
    JobContext ctx;
    auto plan =
        ops::planScallop3d(GenerateInput{byScallop, ballMill(8), nullptr, m, g}, ctx, ops::Scallop3dStage::Checks);
    REQUIRE(plan);
    CHECK(plan->stepover == toNm(2 * std::sqrt(0.01 * 7.99)));
}

// The quick tier's gouge case: ball and bull nose at a coarse stepover with stock to leave, the analytic check
// sampled coarser; the invariant checker runs on the slow tier's cases.
TEST_CASE("scallop3d: a light gouge check, a ball and a bull nose at a coarse stepover",
          "[cam][finish3d_more][scallop3d][gouge]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const auto type = ops::makeScallop3dOperationType();
    for (const ToolCase& tc : {ball8(), bull8()}) {
        INFO(tc.name);
        const Operation op = finishOp(
            "scallop3d", R"({"stepover":2.5,"gridStep":0.5,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})");
        const Run run = generate(*type, op, tc.tool, g);
        CHECK(run.path.moves.size() > 50);
        CHECK(run.path.warnings.empty());
        checkFinish("light scallop3d", run.path, op, g, tc, 0.3, 0.2, run.seconds, false, 0.1, 8, 32);
    }
}

TEST_CASE("scallop3d: gouge free with flat, ball and bull nose, stock to leave 0 and above 0",
          "[cam][finish3d_more][scallop3d][gouge][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const auto type = ops::makeScallop3dOperationType();
    for (const ToolCase& tc : {flat8(), ball8(), bull8()}) {
        for (const auto& [radial, axial] : {std::pair{0.0, 0.0}, std::pair{0.3, 0.2}}) {
            DYNAMIC_SECTION(tc.name << " stock " << radial << "/" << axial)
            {
                const Operation op =
                    finishOp("scallop3d", R"({"stepover":1,"stockToLeaveRadial":)" + std::to_string(radial) +
                                              R"(,"stockToLeaveAxial":)" + std::to_string(axial) + "}");
                const Run run = generate(*type, op, tc.tool, g);
                CHECK(run.path.moves.size() > 100);
                CHECK(run.path.stats.minZ >= -10 + axial - 1e-9);
                checkFinish("scallop3d", run.path, op, g, tc, radial, axial, run.seconds, true);
            }
        }
    }
}

// Did it do its job: on the 25 degree ramp a ball's passes are a constant stepover apart along the slope, so the
// scallop measured square to the slope is the flat-face value r - sqrt(r^2 - s^2 / 4) (plus the tolerance), as on
// the block's level top; parallel3d at the same stepover seen from above leaves more on the slope.
TEST_CASE("scallop3d: the scallop height on the ramp and on the level top", "[cam][finish3d_more][scallop3d]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const ToolCase tc = ball8();
    const double s = 1.2, r = 4;
    const double target = r - std::sqrt(r * r - s * s / 4);
    const Operation op = finishOp("scallop3d", R"({"stepover":1.2})");
    const Run run = generate(*ops::makeScallop3dOperationType(), op, tc.tool, g);
    // The ramp away from its edges (its foot at x 5, the plateau from x 26.4, its sides y 5 and 30).
    const Envelope e = envelope(run.path, tc.f, tc.c, 8, 9, 23, 26, 0.05);
    const double cosA = std::cos(kRampDeg * ct::kPi / 180);
    double worst = -1e9, low = 1e9;
    std::size_t over = 0, cells = 0;
    for (int j = 0; j < e.ny; ++j) {
        for (int i = 0; i < e.nx; ++i) {
            const double x = e.x0 + i * e.cell;
            const double normal = (e.at(i, j) - (x - 5) * kTanRamp) * cosA;
            worst = std::max(worst, normal);
            low = std::min(low, normal);
            ++cells;
            over += normal > target + 0.01 ? 1 : 0;
        }
    }
    // The block's level top more than a tool radius from the boss, the pocket and the block's edge.
    const Envelope top = envelope(run.path, tc.f, tc.c, 68, 30, 76, 36, 0.05);
    double worstTop = -1e9;
    for (const double z : top.z) {
        worstTop = std::max(worstTop, z);
    }
    std::printf("scallop3d stepover %.1f ball 8: %zu moves, %.2f s; target scallop %.4f mm; on the ramp %.4f .. "
                "%.4f mm square to it (%zu of %zu cells above target + tolerance); level top up to %.4f mm\n",
                s, run.path.moves.size(), run.seconds, target, low, worst, over, cells, worstTop);
    CHECK(low >= -0.0011);
    CHECK(worst <= target + 0.0101);
    CHECK(worstTop <= target + 0.0101);
}

// ================================== pencil3d ==================================

namespace {

// Whether a cut of the toolpath passes the tool's tip within `xy` mm of (x, y) (seen from above) and `dz` mm of z.
bool visits(const Toolpath& p, double x, double y, double z, double xy = 0.05, double dz = 0.012)
{
    for (const Pos& q : positions(p, 0.02)) {
        if (!q.rapid && p.moves[q.move].role == MoveRole::Cut && std::hypot(q.x - x, q.y - y) <= xy &&
            std::abs(q.z - z) <= dz) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("pencil3d: registered with its schema, and its refusals", "[cam][finish3d_more][pencil3d]")
{
    OperationRegistry registry;
    registerBuiltinOperationTypes(registry);
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    const IOperationType* t = registry.find("pencil3d");
    REQUIRE(t != nullptr);
    CHECK(t->paramsSchemaJson() == ct::readText(std::string(RAY_SCHEMA_DIR) + "/ops/pencil3d.schema.json"));
    const Operation op = finishOp("pencil3d", "{}");
    CHECK(t->validate(GenerateInput{op, ballMill(8), nullptr, m, g}));
    CHECK(t->validate(GenerateInput{op, ct::endMill(8, 30, 1), nullptr, m, g}));
    auto st = t->validate(GenerateInput{op, ct::endMill(8), nullptr, m, g});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("ball or bull nose end mill"));
    lib::Tool drill = ct::endMill(6);
    drill.type = lib::ToolType::Drill;
    st = t->validate(GenerateInput{op, drill, nullptr, m, g});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("flat, bull nose or ball end mill"));
}

// Did it do its job: the tool runs where it touches both sides of each corner sharper than the angle. A ball of
// radius 4 beside the boss (a wall of radius 6 standing 8 high, its fillet of radius 2 smaller than the ball) rests on
// the floor and against the wall with its axis 10 from the boss's axis and its tip on the floor (Z 0); a bull nose
// (flat 3, corner 1) in the pocket rests on its floor (Z -5) and against its wall y = 38 with its axis at y = 42; the
// ball at the 25 degree ramp's foot rests on the floor and the ramp with its axis at x = 5 + 4 (cos 25 - 1) / sin 25
// = 4.113, found with a corner angle of 20 degrees, not with 30.
TEST_CASE("pencil3d: the tool runs where it touches both sides of the corners", "[cam][finish3d_more][pencil3d]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    const auto type = ops::makePencil3dOperationType();
    SECTION("ball 8: the boss's fillet, all round; the ramp's foot only at 20 degrees")
    {
        const ToolCase tc = ball8();
        for (const double angle : {30.0, 20.0}) {
            const Operation op = finishOp("pencil3d", R"({"minAngle":)" + std::to_string(angle) + "}");
            JobContext ctx;
            auto plan = ops::planPencil3d(GenerateInput{op, tc.tool, nullptr, m, g}, ctx);
            REQUIRE(plan);
            const Run run = generate(*type, op, tc.tool, g);
            std::size_t round = 0;
            for (int k = 0; k < 36; ++k) {
                const double a = k * 10 * ct::kPi / 180;
                round += visits(run.path, 60 + 10 * std::cos(a), 20 + 10 * std::sin(a), 0) ? 1 : 0;
            }
            std::size_t foot = 0;
            for (int k = 0; k <= 16; ++k) {
                foot += visits(run.path, 4.113, 9 + k, 0) ? 1 : 0;
            }
            std::printf("pencil3d ball 8 at %.0f degrees: %zu crossings, %zu corner points, %zu chains, %zu moves, cut "
                        "%.1f mm, %.2f s; the boss's corner visited at %zu of 36 angles, the ramp's foot at %zu of 17 "
                        "points\n",
                        angle, plan->crossings, plan->corners, plan->chains.size(), run.path.moves.size(),
                        run.path.stats.cutLengthMm, run.seconds, round, foot);
            CHECK(round == 36);
            if (angle < 25) {
                CHECK(foot == 17);
            } else {
                CHECK(foot == 0);
            }
            checkFinish("pencil3d", run.path, op, g, tc, 0, 0, run.seconds, false, 0.1, 8, 32);
        }
    }
    SECTION("bull 8 r1: the pocket's floor and wall")
    {
        const ToolCase tc = bull8();
        const Operation op = finishOp("pencil3d", "{}");
        const Run run = generate(*type, op, tc.tool, g);
        std::size_t along = 0;
        for (int k = 0; k <= 13; ++k) {
            along += visits(run.path, 56 + k, 42, -5) ? 1 : 0;
        }
        std::printf("pencil3d bull 8 r1: %zu moves, cut %.1f mm, %.2f s; the pocket's corner visited at %zu of 14 "
                    "points\n",
                    run.path.moves.size(), run.path.stats.cutLengthMm, run.seconds, along);
        CHECK(along == 14);
        checkFinish("pencil3d", run.path, op, g, tc, 0, 0, run.seconds, false, 0.1, 8, 32);
    }
}

TEST_CASE("pencil3d: offset passes either side, a light gouge check with stock to leave",
          "[cam][finish3d_more][pencil3d][gouge]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    const auto type = ops::makePencil3dOperationType();
    for (const ToolCase& tc : {ball8(), bull8()}) {
        INFO(tc.name);
        const Operation op =
            finishOp("pencil3d", R"({"passes":2,"stepover":0.6,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})");
        JobContext ctx;
        auto plan = ops::planPencil3d(GenerateInput{op, tc.tool, nullptr, m, g}, ctx);
        REQUIRE(plan);
        CHECK(plan->offsetRuns > 0);
        const Run run = generate(*type, op, tc.tool, g);
        CHECK(run.path.moves.size() > 50);
        CHECK(run.path.warnings.empty());
        checkFinish("light pencil3d", run.path, op, g, tc, 0.3, 0.2, run.seconds, false, 0.1, 8, 32);
    }
}

TEST_CASE("pencil3d: gouge free with ball and bull nose, offset passes, stock to leave 0 and above 0",
          "[cam][finish3d_more][pencil3d][gouge][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const auto type = ops::makePencil3dOperationType();
    for (const ToolCase& tc : {ball8(), bull8()}) {
        for (const auto& [radial, axial] : {std::pair{0.0, 0.0}, std::pair{0.3, 0.2}}) {
            DYNAMIC_SECTION(tc.name << " stock " << radial << "/" << axial)
            {
                const Operation op = finishOp("pencil3d", R"({"passes":2,"stepover":0.5,"minAngle":20,)"
                                                          R"("stockToLeaveRadial":)" +
                                                              std::to_string(radial) + R"(,"stockToLeaveAxial":)" +
                                                              std::to_string(axial) + "}");
                const Run run = generate(*type, op, tc.tool, g);
                CHECK(run.path.moves.size() > 100);
                checkFinish("pencil3d", run.path, op, g, tc, radial, axial, run.seconds, true);
            }
        }
    }
}

// ================================== flatarea3d ==================================

namespace {

// The faces of `part` that are planes square to Z looking up at height z (within 1 um), by the kernel's own surface.
std::vector<kernel::SubId> upFacesAt(const kernel::Shape& part, double z)
{
    return ct::upFaces(part, z);
}

// The highest point of the envelope of a flat-bottomed tool's lower surface over the points of a region (a predicate)
// sampled every `cell` mm in the box [x0, x1] x [y0, y1], and the lowest.
struct Cover {
    double highest = -1e9, lowest = 1e9;
    std::size_t points = 0, missed = 0;
};
Cover cover(const Toolpath& p, const ToolCase& tc, double x0, double y0, double x1, double y1,
            const std::function<bool(double, double)>& inside)
{
    const Envelope e = envelope(p, tc.f, tc.c, x0, y0, x1, y1, 0.1);
    Cover c;
    for (int j = 0; j < e.ny; ++j) {
        for (int i = 0; i < e.nx; ++i) {
            const double x = e.x0 + i * e.cell, y = e.y0 + j * e.cell;
            if (!inside(x, y)) {
                continue;
            }
            ++c.points;
            const double z = e.at(i, j);
            if (!std::isfinite(z)) {
                ++c.missed;
                continue;
            }
            c.highest = std::max(c.highest, z);
            c.lowest = std::min(c.lowest, z);
        }
    }
    return c;
}

} // namespace

TEST_CASE("flatarea3d: registered with its schema, and its refusals", "[cam][finish3d_more][flatarea3d]")
{
    OperationRegistry registry;
    registerBuiltinOperationTypes(registry);
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    const IOperationType* t = registry.find("flatarea3d");
    REQUIRE(t != nullptr);
    CHECK(t->paramsSchemaJson() == ct::readText(std::string(RAY_SCHEMA_DIR) + "/ops/flatarea3d.schema.json"));
    const Operation op = finishOp("flatarea3d", "{}");
    CHECK(t->validate(GenerateInput{op, ct::endMill(8), nullptr, m, g}));
    CHECK(t->validate(GenerateInput{op, ct::endMill(8, 30, 1), nullptr, m, g}));
    auto st = t->validate(GenerateInput{op, ballMill(8), nullptr, m, g});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("flat or bull nose end mill"));
    // A bull nose 8 r1 has a flat 6 mm wide: 80 % (6.4 mm) is too wide.
    st = t->validate(GenerateInput{finishOp("flatarea3d", R"({"stepover":80})"), ct::endMill(8, 30, 1), nullptr, m, g});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("wider than the tool's flat"));
    // A pick that is not a flat face looking up: the sphere cap.
    ResolvedGeometry onSphere = g;
    const std::uint32_t faces = morePart().count(kernel::SubKind::Face);
    for (std::uint32_t i = 0; i < faces; ++i) {
        const auto info = kernel::surfaceInfo(morePart(), kernel::SubId{kernel::SubKind::Face, i});
        if (info && info->type == kernel::SurfaceType::Sphere) {
            onSphere.selected = {kernel::SubId{kernel::SubKind::Face, i}};
            onSphere.selectedShapeIndex = {0};
        }
    }
    REQUIRE(onSphere.selected.size() == 1);
    st = t->validate(GenerateInput{op, ct::endMill(8), nullptr, m, onSphere});
    REQUIRE_FALSE(st);
    CHECK_THAT(st.error().message, ContainsSubstring("is not a flat face looking up"));
}

// Did it do its job: the flat faces (the plateau Z 10, the boss's top Z 8, the block's top Z 0 and the pocket's floor
// Z -5) are covered by the tool's flat, every cut runs at a face's height (plus the raise, within the tolerance), and
// the envelope of the tool never dips below a face.
namespace {

// The flat faces of the part covered by `tc` at their heights (the test case below).
void checkFlatFaces(const ToolCase& tc)
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    const auto type = ops::makeFlatarea3dOperationType();
    const Operation op = finishOp("flatarea3d", "{}");
    JobContext ctx;
    auto plan = ops::planFlatarea3d(GenerateInput{op, tc.tool, nullptr, m, g}, ctx);
    REQUIRE(plan);
    const Run run = generate(*type, op, tc.tool, g);
    const std::string firstWarning = run.path.warnings.empty() ? std::string() : run.path.warnings[0];
    INFO("warnings: " << run.path.warnings.size() << "; first: " << firstWarning);
    // The one warning: the block's top between the ramp's side (y 30) and the sphere's foot (y 35.8 at x 20) is
    // narrower than the tool.
    CHECK(run.path.warnings.size() == 1);
    CHECK(warns(run.path, "the tool cannot reach (the first near X20"));
    // Every cut at a face's height.
    const std::vector<double> heights{10, 8, 0, -5};
    std::size_t off = 0, cuts = 0;
    for (const Move& mv : run.path.moves) {
        if (mv.role != MoveRole::Cut) {
            continue;
        }
        ++cuts;
        const double z = toMm(mv.z);
        bool at = false;
        for (const double h : heights) {
            at = at || (z >= h && z <= h + 0.012);
        }
        off += at ? 0 : 1;
    }
    CHECK(cuts > 20);
    CHECK(off == 0);
    // Covered: the plateau, the boss's top, the block's top away from the features, the pocket's floor more than the
    // tool's radius from its walls.
    const auto all = [](double, double) {
        return true;
    };
    const auto onBoss = [](double x, double y) {
        return std::hypot(x - 60, y - 20) < 5.95;
    };
    const Cover plateau = cover(run.path, tc, kPlateauX + 0.05, 5.05, 44.95, 29.95, all);
    const Cover boss = cover(run.path, tc, 54, 14, 66, 26, onBoss);
    const Cover top = cover(run.path, tc, 66, 2, 78, 12, all);
    const Cover pocket = cover(run.path, tc, 54.1, 42.1, 70.9, 50.9, all);
    std::printf("flatarea3d %s: %zu levels, %zu moves, cut %.1f mm, %.2f s; above the faces: plateau %.4f .. %.4f, "
                "boss %.4f .. %.4f, top %.4f .. %.4f, pocket %.4f .. %.4f mm; %zu points missed\n",
                tc.name, plan->levels.size(), run.path.moves.size(), run.path.stats.cutLengthMm, run.seconds,
                plateau.lowest - 10, plateau.highest - 10, boss.lowest - 8, boss.highest - 8, top.lowest, top.highest,
                pocket.lowest + 5, pocket.highest + 5, plateau.missed + boss.missed + top.missed + pocket.missed);
    for (const ops::Flatarea3dLevel& lv : plan->levels) {
        std::printf("  level Z%.3f cut at Z%.4f: %zu faces, %.1f mm2, %zu rings (%zu half), %zu failed, left %.3f "
                    "mm2, unreached %.3f mm2\n",
                    toMm(lv.face), toMm(lv.z), lv.faces, lv.faceArea, lv.rings, lv.halfRings, lv.failed, lv.leftArea,
                    lv.unreachedArea);
    }
    CHECK(plan->levels.size() == 4);
    CHECK(plateau.points > 100);
    CHECK(boss.points > 100);
    CHECK(top.points > 100);
    CHECK(pocket.points > 100);
    CHECK(plateau.missed + boss.missed + top.missed + pocket.missed == 0);
    CHECK(plateau.highest <= 10.012);
    CHECK(plateau.lowest >= 10 - 1e-6);
    CHECK(boss.highest <= 8.012);
    CHECK(boss.lowest >= 8 - 1e-6);
    CHECK(top.highest <= 0.012);
    CHECK(top.lowest >= -1e-6);
    CHECK(pocket.highest <= -5 + 0.012);
    CHECK(pocket.lowest >= -5 - 1e-6);
    checkFinish("flatarea3d", run.path, op, g, tc, 0, 0, run.seconds, false, 0.1, 8, 32);
}

} // namespace

TEST_CASE("flatarea3d: the flat faces covered at their heights, nothing else cut", "[cam][finish3d_more][flatarea3d]")
{
    SECTION("flat 8")
    {
        checkFlatFaces(flat8());
    }
    SECTION("bull 8 r1")
    {
        checkFlatFaces(bull8());
    }
}

TEST_CASE("flatarea3d: picked faces only, conventional, and a face under an overhang reported",
          "[cam][finish3d_more][flatarea3d]")
{
    const lib::MachineDef m = ct::machine();
    const auto type = ops::makeFlatarea3dOperationType();
    SECTION("the pocket's floor alone")
    {
        const std::vector<kernel::SubId> floor = upFacesAt(morePart(), -5);
        REQUIRE(floor.size() == 1);
        const ResolvedGeometry g = ct::geometryOn(morePart(), floor, 3);
        const Run run = generate(*type, finishOp("flatarea3d", R"({"direction":"conventional"})"), ct::endMill(8), g);
        std::size_t cuts = 0, elsewhere = 0;
        for (const Move& mv : run.path.moves) {
            if (mv.role == MoveRole::Cut) {
                ++cuts;
                elsewhere += toMm(mv.z) > -4.98 ? 1 : 0;
            }
        }
        CHECK(cuts > 4);
        CHECK(elsewhere == 0);
    }
    SECTION("a plate with a bridge over it")
    {
        // A plate Z -5..0, a post x 10..12 y 10..20 up to Z 8 and a bridge from it x 10..30, Z 5..8: the plate's top
        // under the bridge (x 12..30) is out of the tool's reach.
        kernel::Shape s = ct::box(Vec3{0, 0, -5}, Vec3{40, 30, 0});
        s = unite(s, ct::box(Vec3{10, 10, 0}, Vec3{12, 20, 8}));
        s = unite(s, ct::box(Vec3{10, 10, 5}, Vec3{30, 20, 8}));
        const ResolvedGeometry g = ct::geometryOn(s, {}, 2);
        const lib::Tool tool = ct::endMill(6, 30);
        const Operation op = finishOp("flatarea3d", "{}");
        const Run run = generate(*type, op, tool, g);
        const std::string firstWarning = run.path.warnings.empty() ? std::string() : run.path.warnings[0];
        INFO("warnings: " << run.path.warnings.size() << "; first: " << firstWarning);
        CHECK(warns(run.path, "the tool cannot reach"));
        const auto found =
            invariants::check(invariants::CheckInput{run.path, g, tool, nullptr, &m, claims(op, g, 0, 0)});
        INFO(invariants::describe(found));
        CHECK(found.empty());
    }
}

TEST_CASE("flatarea3d: a light gouge check with stock to leave", "[cam][finish3d_more][flatarea3d][gouge]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const auto type = ops::makeFlatarea3dOperationType();
    for (const ToolCase& tc : {flat8(), bull8()}) {
        INFO(tc.name);
        const Operation op = finishOp("flatarea3d", R"({"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})");
        const Run run = generate(*type, op, tc.tool, g);
        CHECK(run.path.moves.size() > 20);
        CHECK(run.path.warnings.size() == 1); // the gap between the ramp and the sphere (above)
        CHECK(warns(run.path, "the tool cannot reach"));
        checkFinish("light flatarea3d", run.path, op, g, tc, 0.3, 0.2, run.seconds, false, 0.1, 8, 32);
    }
}

TEST_CASE("flatarea3d: gouge free with flat and bull nose, stock to leave 0 and above 0",
          "[cam][finish3d_more][flatarea3d][gouge][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    const auto type = ops::makeFlatarea3dOperationType();
    for (const ToolCase& tc : {flat8(), bull8()}) {
        for (const auto& [radial, axial] : {std::pair{0.0, 0.0}, std::pair{0.3, 0.2}}) {
            DYNAMIC_SECTION(tc.name << " stock " << radial << "/" << axial)
            {
                const Operation op =
                    finishOp("flatarea3d", R"({"stepover":30,"stockToLeaveRadial":)" + std::to_string(radial) +
                                               R"(,"stockToLeaveAxial":)" + std::to_string(axial) + "}");
                const Run run = generate(*type, op, tc.tool, g);
                CHECK(run.path.moves.size() > 50);
                checkFinish("flatarea3d", run.path, op, g, tc, radial, axial, run.seconds, true);
            }
        }
    }
}

// ================================== Measured by hand ==================================

TEST_CASE("finish3d_more: a 100 x 100 mm part", "[cam][finish3d_more][.measure]")
{
    kernel::Shape s = ct::box(Vec3{0, 0, -30}, Vec3{100, 100, 0});
    s = unite(s, sphereCap(35, 50, -10, 30, 0));
    s = unite(s, filletedBoss(80, 25, 8, 3, 15));
    s = ct::cut(s, ct::prism({ct::roundedRect(65, 60, 92, 90, 4)}, -12, 1));
    const ResolvedGeometry g = ct::geometryOn(s, {}, 5);
    const lib::Tool tool = ballMill(10, 40);
    const lib::MachineDef m = ct::machine();
    {
        const Operation op = finishOp("scallop3d", R"({"stepover":0.5})");
        JobContext ctx;
        const auto t0 = std::chrono::steady_clock::now();
        auto plan = ops::planScallop3d(GenerateInput{op, tool, nullptr, m, g}, ctx);
        REQUIRE(plan);
        auto path = s3::linkFinishing(plan->passes, plan->setup, *plan->surface, plan->warnings, ctx);
        REQUIRE(path);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("scallop3d 100 x 100 at 0.5 mm, 10 mm ball: %zu grid nodes, %zu levels, %zu runs (%zu half), %zu "
                    "drops, %zu staircases, %zu moves, cut %.1f mm, %.2f s, %zu warnings\n",
                    plan->gridNodes, plan->levels, plan->runs, plan->halfRuns, plan->drops, plan->staircases,
                    path->moves.size(), path->stats.cutLengthMm, seconds, path->warnings.size());
        CHECK(seconds < 120);
    }
    {
        const Operation op = finishOp("pencil3d", R"({"passes":2,"stepover":0.5})");
        JobContext ctx;
        const auto t0 = std::chrono::steady_clock::now();
        auto plan = ops::planPencil3d(GenerateInput{op, tool, nullptr, m, g}, ctx);
        REQUIRE(plan);
        auto path = s3::linkFinishing(plan->passes, plan->setup, *plan->surface, plan->warnings, ctx);
        REQUIRE(path);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("pencil3d 100 x 100, 2 offset passes 0.5 apart, 10 mm ball: %zu grid nodes, %zu crossings, %zu "
                    "corner points, %zu chains, %zu offset runs, %zu drops, %zu moves, cut %.1f mm, %.2f s, %zu "
                    "warnings\n",
                    plan->gridNodes, plan->crossings, plan->corners, plan->chains.size(), plan->offsetRuns, plan->drops,
                    path->moves.size(), path->stats.cutLengthMm, seconds, path->warnings.size());
        CHECK(seconds < 120);
    }
    {
        const Operation op = finishOp("flatarea3d", "{}");
        const lib::Tool flat = ct::endMill(10, 40);
        JobContext ctx;
        const auto t0 = std::chrono::steady_clock::now();
        auto plan = ops::planFlatarea3d(GenerateInput{op, flat, nullptr, m, g}, ctx);
        REQUIRE(plan);
        auto path = s3::linkFinishing(plan->passes, plan->setup, *plan->surface, plan->warnings, ctx);
        REQUIRE(path);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::size_t rings = 0;
        for (const ops::Flatarea3dLevel& lv : plan->levels) {
            rings += lv.rings + lv.halfRings;
        }
        std::printf("flatarea3d 100 x 100 at 50 %%, 10 mm flat end mill: %zu levels, %zu rings, %zu proof drops, %zu "
                    "moves, cut %.1f mm, %.2f s, %zu warnings\n",
                    plan->levels.size(), rings, plan->drops, path->moves.size(), path->stats.cutLengthMm, seconds,
                    path->warnings.size());
        CHECK(seconds < 120);
    }
}

// ================================== Leads (finishing.h LEADS) ==================================

namespace {

std::size_t countRole(const Toolpath& p, MoveRole role)
{
    return static_cast<std::size_t>(
        std::count_if(p.moves.begin(), p.moves.end(), [&](const Move& m) { return m.role == role; }));
}

struct LeadCase {
    const char* type;
    ToolCase tc;
    std::string params;
};
std::vector<LeadCase> leadCases()
{
    return {{"scallop3d", ball8(), R"({"stepover":2.5,"gridStep":0.5,"leads":"arc","leadRadius":2})"},
            {"flatarea3d", flat8(), R"({"leads":"arc","leadRadius":2})"},
            {"pencil3d", ball8(), R"({"passes":2,"stepover":0.6,"leads":"vertical","leadRadius":1})"}};
}

std::unique_ptr<IOperationType> typeNamed(const std::string& name)
{
    if (name == "scallop3d") {
        return ops::makeScallop3dOperationType();
    }
    if (name == "flatarea3d") {
        return ops::makeFlatarea3dOperationType();
    }
    return ops::makePencil3dOperationType();
}

} // namespace

// The leads are added where proven (finishing.h LEADS): the scallop passes and the flat-area rings have room for some
// (along the block's open edges, inside the rings); the pencil passes run in corners, where the tool touches both faces
// at the pass's own end, and get a lead only where the proof's shrinking growth gets it clear (vertical leads rise off
// the pass), else a warning when no pass end has one. Every lead is checked against the part's analytic heights (with
// the rest of the toolpath); "none" adds no lead.
TEST_CASE("scallop3d, flatarea3d, pencil3d: leads where proven, a light gouge check", "[cam][finish3d_more][leads]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    for (const LeadCase& c : leadCases()) {
        DYNAMIC_SECTION(c.type)
        {
            const auto type = typeNamed(c.type);
            const Operation op = finishOp(c.type, c.params);
            const Run run = generate(*type, op, c.tc.tool, g);
            const std::size_t ins = countRole(run.path, MoveRole::LeadIn),
                              outs = countRole(run.path, MoveRole::LeadOut);
            INFO(ins << " lead-in moves, " << outs << " lead-out moves; warnings: " << run.path.warnings.size());
            if (std::string(c.type) == "pencil3d") {
                CHECK((ins + outs > 0 || warns(run.path, "No lead-in or lead-out was proven")));
            } else {
                CHECK(ins > 0);
                CHECK(outs > 0);
                CHECK_FALSE(warns(run.path, "No lead-in or lead-out was proven"));
            }
            checkFinish(c.type, run.path, op, g, c.tc, 0, 0, run.seconds, false, 0.1, 8, 32);
            // No lead asked for: none, and the toolpath of "none".
            std::string none = c.params;
            const std::size_t at = none.find("\"leads\"");
            REQUIRE(at != std::string::npos);
            none.replace(at, none.find(',', at) - at, R"("leads":"none")");
            const Run plain = generate(*type, finishOp(c.type, none), c.tc.tool, g);
            CHECK(countRole(plain.path, MoveRole::LeadIn) + countRole(plain.path, MoveRole::LeadOut) == 0);
        }
    }
}

TEST_CASE("scallop3d, flatarea3d, pencil3d: leads through the invariant checker", "[cam][finish3d_more][leads][slow]")
{
    const ResolvedGeometry g = ct::geometryOn(morePart(), {}, 3);
    for (const LeadCase& c : leadCases()) {
        DYNAMIC_SECTION(c.type)
        {
            const auto type = typeNamed(c.type);
            const Operation op = finishOp(c.type, c.params);
            const Run run = generate(*type, op, c.tc.tool, g);
            checkFinish(c.type, run.path, op, g, c.tc, 0, 0, run.seconds, true);
        }
    }
}

} // namespace ray::cam
