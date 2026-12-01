// 3D adaptive roughing (src/cam/ops/adaptive3d/op.h) and the shared 3D base it stands on (src/cam/ops/surface3d): the
// shadow's exactness on a curved face, the BVH against brute force, the ridge height, registration and refusals, and
// the gouge test: a part with a sphere cap that overhangs its base (its equator lies between two levels), a drafted
// boss and a pocket, roughed with a flat, a ball and a bull nose end mill, every move checked by the independent
// invariant checker (tests/unit/cam/invariants: the tool as a solid of revolution against the part meshed at 1 um,
// grown by the stock to leave), with coverage claims where the levels must clear the floor.
#include "pocket2d_test_util.h"

#include "cam/ops/adaptive3d/op.h"
#include "cam/ops/surface3d/part_mesh.h"
#include "cam/ops/surface3d/shadow.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace ray::cam {
namespace {

namespace ct = test;
using Catch::Matchers::ContainsSubstring;

kernel::Shape unite(const kernel::Shape& a, const kernel::Shape& b)
{
    JobContext ctx;
    auto r = kernel::boolean(kernel::BoolOp::Union, a, b, ctx);
    if (!r) {
        FAIL("union failed: " << r.error().message);
    }
    return r->shape;
}

// A sphere of radius R about (cx, cy, cz) above the plane z = z0 (cz may lie above z0: the cap then overhangs its
// base, its equator at cz), revolved from its half-section.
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

// The gouge part: a block x 0..60, y 0..50, Z -20..0; on its top a sphere cap of radius 12 about (18, 25, 3) (top at
// Z 15, base radius 11.62 at Z 0, the equator at Z 3: an overhang), a boss x 40..52, y 6..18 rising 8 mm with a 10
// degree draft (sloped walls), and a round pocket r 6 at (46, 37) down to Z -8.
const kernel::Shape& gougePart()
{
    static const kernel::Shape part = [] {
        kernel::Shape s = ct::box(Vec3{0, 0, -20}, Vec3{60, 50, 0});
        s = unite(s, sphereCap(18, 25, 3, 12, 0));
        s = unite(s, drafted({ct::roundedRect(40, 6, 52, 18, 0)}, 0, 8, 10 * ct::kPi / 180));
        s = ct::cut(s, ct::prism({ct::circleLoop(46, 37, 6)}, -8, 1));
        return s;
    }();
    return part;
}

lib::Tool ballMill(double d, double flutes = 30)
{
    lib::Tool t = ct::endMill(d, flutes);
    t.type = lib::ToolType::BallEndMill;
    t.cornerRadius = d / 2;
    return t;
}

Operation op3d(const std::string& params)
{
    Operation op = ct::pocketOp(params, 8000, 1500);
    op.type = "adaptive3d";
    op.name = "Rough 3D";
    op.tool.stickOut = 60;
    return op;
}

struct Run {
    Toolpath path;
    double seconds = 0;
};

Run generate(const Operation& op, const lib::Tool& tool, const ResolvedGeometry& g)
{
    const lib::MachineDef m = ct::machine();
    JobContext ctx;
    const auto t0 = std::chrono::steady_clock::now();
    auto p = ops::makeAdaptive3dOperationType()->generate(GenerateInput{op, tool, nullptr, m, g}, ctx);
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

double shadowWidthY(const geom2d::Regions& rs)
{
    geom2d::Bounds b;
    for (const auto& r : rs) {
        const auto rb = geom2d::bounds(r);
        if (rb.empty) {
            continue;
        }
        if (b.empty) {
            b = rb;
        } else {
            b.min.y = std::min(b.min.y, rb.min.y);
            b.max.y = std::max(b.max.y, rb.max.y);
        }
    }
    return b.empty ? 0 : static_cast<double>(b.max.y - b.min.y) / kNmPerMm;
}

} // namespace

TEST_CASE("adaptive3d: the shadow of a curved face is exact, not a union of sections", "[cam][adaptive3d]")
{
    // A cylinder of radius 5 lying along X, its axis at Z 0: above Z -3 its shadow is the whole width (the equator,
    // Z 0, lies above), above Z 2 it is 2 sqrt(21) wide. The sections at Z -3 and Z 3 are each 8 wide: a union of
    // those two would miss the equator by 1 mm on each side.
    auto cyl = kernel::makeCylinder(Vec3{0, 0, 0}, Vec3{1, 0, 0}, 5, 20);
    REQUIRE(cyl);
    JobContext ctx;
    const std::vector<kernel::Shape> shapes{*cyl};
    auto mesh = cam::surface3d::meshShapes(shapes, Xform::identity(), ops::kMeshChordMm, ctx);
    REQUIRE(mesh);
    REQUIRE(!mesh->empty());
    cam::surface3d::ShadowBuilder builder(*mesh, {}, 0, 0);
    auto high = builder.lower(toNm(2.0), ctx);
    REQUIRE(high);
    CHECK(std::abs(shadowWidthY(*high) - 2 * std::sqrt(21.0)) <= ops::kMeshChordMm + 1e-6);
    auto low = builder.lower(toNm(-3.0), ctx);
    REQUIRE(low);
    CHECK(std::abs(shadowWidthY(*low) - 10.0) <= ops::kMeshChordMm + 1e-6);
    // Heights only go down.
    auto up = builder.lower(toNm(0.0), ctx);
    REQUIRE_FALSE(up);
    CHECK(up.error().code == ErrorCode::InvalidArgument);
}

TEST_CASE("adaptive3d: the BVH finds what brute force finds", "[cam][adaptive3d]")
{
    auto cyl = kernel::makeCylinder(Vec3{0, 0, 0}, Vec3{1, 0, 0}, 5, 20);
    REQUIRE(cyl);
    JobContext ctx;
    const std::vector<kernel::Shape> shapes{*cyl};
    auto mesh = cam::surface3d::meshShapes(shapes, Xform::identity(), 0.05, ctx);
    REQUIRE(mesh);
    auto bvh = cam::surface3d::Bvh::build(*mesh, ctx);
    REQUIRE(bvh);
    for (const Box3& q : {Box3{Vec3{2, -1, -1}, Vec3{4, 1, 6}}, Box3{Vec3{-1, -6, -6}, Vec3{0.5, 6, 6}},
                          Box3{Vec3{30, 0, 0}, Vec3{31, 1, 1}}, Box3{Vec3{10, 4.9, -0.2}, Vec3{10.5, 5.1, 0.2}}}) {
        std::vector<std::uint32_t> got;
        bvh->visit(q, [&](std::uint32_t t) { got.push_back(t); });
        std::sort(got.begin(), got.end());
        std::vector<std::uint32_t> want;
        for (std::size_t t = 0; t < mesh->triangles.size(); ++t) {
            if (cam::surface3d::Bvh::meets(mesh->boxOf(t), q)) {
                want.push_back(static_cast<std::uint32_t>(t));
            }
        }
        CHECK(got == want);
    }
}

TEST_CASE("adaptive3d: the ridge a round tool leaves between passes", "[cam][adaptive3d]")
{
    CHECK(ops::ridgeHeightNm(4'000'000, 0, 2'000'000) == 0);         // flat
    CHECK(ops::ridgeHeightNm(4'000'000, 1'000'000, 6'000'000) == 0); // bull: the flat overlaps
    // ball r 4, passes 2 apart: 4 - sqrt(16 - 1) = 0.127017 mm
    CHECK(std::abs(static_cast<double>(ops::ridgeHeightNm(4'000'000, 4'000'000, 2'000'000)) - 127'016.6) <= 1.0);
    // bull r 4 cr 1, 7 apart: the corner's sagitta at 0.5 from its centre: 1 - sqrt(0.75) = 0.133975 mm
    CHECK(std::abs(static_cast<double>(ops::ridgeHeightNm(4'000'000, 1'000'000, 7'000'000)) - 133'974.6) <= 1.0);
}

TEST_CASE("adaptive3d: registered with its schema, and its refusals", "[cam][adaptive3d]")
{
    OperationRegistry registry;
    registerBuiltinOperationTypes(registry);
    const IOperationType* t = registry.find("adaptive3d");
    REQUIRE(t != nullptr);
    CHECK(t->paramsSchemaJson() == ct::readText(std::string(RAY_SCHEMA_DIR) + "/ops/adaptive3d.schema.json"));

    const ResolvedGeometry g = ct::geometryOn(gougePart(), {}, 3);
    const lib::MachineDef m = ct::machine();
    const Operation op = op3d("{}");
    SECTION("a drill is refused")
    {
        lib::Tool drill = ct::endMill(6);
        drill.type = lib::ToolType::Drill;
        auto st = t->validate(GenerateInput{op, drill, nullptr, m, g});
        REQUIRE_FALSE(st);
        CHECK_THAT(st.error().message, ContainsSubstring("flat, bull nose or ball end mill"));
    }
    SECTION("an edge is not a face")
    {
        ResolvedGeometry ge = g;
        ge.selected = {kernel::SubId{kernel::SubKind::Edge, 0}};
        ge.selectedShapeIndex = {0};
        auto st = t->validate(GenerateInput{op, ct::endMill(8, 30), nullptr, m, ge});
        REQUIRE_FALSE(st);
        CHECK_THAT(st.error().message, ContainsSubstring("is not a face"));
    }
    SECTION("a stepdown beyond the flutes")
    {
        auto st = t->validate(GenerateInput{op3d(R"({"stepdown":12})"), ct::endMill(8, 10), nullptr, m, g});
        REQUIRE_FALSE(st);
        CHECK_THAT(st.error().message, ContainsSubstring("longer than the tool's flutes"));
    }
    SECTION("the defaults validate")
    {
        CHECK(t->validate(GenerateInput{op, ct::endMill(8, 30), nullptr, m, g}));
    }
}

TEST_CASE("adaptive3d: gouge free on a sphere cap, a drafted boss and a pocket, flat, ball and bull nose",
          "[cam][adaptive3d][gouge][slow]")
{
    const kernel::Shape& part = gougePart();
    const ResolvedGeometry g = ct::geometryOn(part, {}, 3); // stock x -3..63, y -3..53, Z -20..18
    const double radial = 0.3, axial = 0.2;
    const Operation op = op3d(R"({"stepdown":3,"stepover":15,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})");
    const lib::MachineDef machine = ct::machine();

    struct ToolCase {
        const char* name;
        lib::Tool tool;
        bool coverage;
        double allowed;
    };
    lib::Tool bull = ct::endMill(8, 30, 1);
    const std::vector<ToolCase> tools = {
        {"flat 8", ct::endMill(8, 30), true, 0.02}, {"ball 8", ballMill(8), false, 0}, {"bull 8 r1", bull, true, 1.02}};
    for (const ToolCase& tc : tools) {
        SECTION(tc.name)
        {
            JobContext ctx;
            auto plan = ops::planAdaptive3d(GenerateInput{op, tc.tool, nullptr, machine, g}, ctx);
            REQUIRE(plan);
            // Levels: the steps from the stock top (Z 18) to the part's bottom plus the axial stock, and the flat
            // faces' levels: the block's top (Z 0.2), the boss's top (Z 8.2), the pocket's floor (Z -7.8).
            std::vector<Nm> flats;
            for (const auto& lv : plan->levels) {
                if (lv.flat) {
                    flats.push_back(lv.z);
                }
            }
            CHECK(std::find(flats.begin(), flats.end(), Nm{200'000}) != flats.end());
            CHECK(std::find(flats.begin(), flats.end(), Nm{8'200'000}) != flats.end());
            CHECK(std::find(flats.begin(), flats.end(), Nm{-7'800'000}) != flats.end());
            CHECK(plan->bottom == Nm{-19'800'000});

            const Run run = generate(op, tc.tool, g);
            const Toolpath& p = run.path;
            invariants::Claims k = invariants::claimsFor(op, g);
            k.wcsInMachine = Vec3{100, 100, -400};
            k.stockToLeaveWall = radial;
            k.stockToLeaveFloor = axial;
            k.direction = invariants::Direction::Any;
            k.maxRampAngleDeg = 2 + 1e-6;
            k.helixMinDiameter = tc.tool.diameter * 0.30 - 1e-5;
            if (tc.coverage) {
                // The bottom round the block (vertical walls), a strip of the block's top away from the slopes, and
                // the pocket's floor.
                k.clears = {ct::clearClaim({ct::rectPoly(-3, -3, 63, 53)}, -19.8, tc.allowed),
                            ct::clearClaim({ct::rectPoly(2, 45, 58, 49)}, 0.2, tc.allowed),
                            ct::clearClaim({ct::circlePoly(46, 37, 5.9)}, -7.8, tc.allowed)};
            }
            const auto t0 = std::chrono::steady_clock::now();
            const std::vector<invariants::Finding> found =
                invariants::check(invariants::CheckInput{p, g, tc.tool, nullptr, &machine, k});
            const double checkSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            INFO(invariants::describe(found));
            CHECK(found.empty());
            std::size_t cutLevels = 0;
            for (const auto& lv : plan->levels) {
                cutLevels += lv.cut ? 1 : 0;
            }
            std::printf("adaptive3d %s: %zu moves (%zu arcs), cut %.1f mm, rapid %.1f mm, %zu levels cut, %zu engine "
                        "runs, %zu mesh triangles, generate %.2f s, check %.2f s, %zu warnings\n",
                        tc.name, p.moves.size(), countKind(p, MoveKind::ArcCW) + countKind(p, MoveKind::ArcCCW),
                        p.stats.cutLengthMm, p.stats.rapidLengthMm, cutLevels, plan->engineCalls, plan->meshTriangles,
                        run.seconds, checkSeconds, p.warnings.size());
            for (const std::string& w : p.warnings) {
                std::printf("  warning: %s\n", w.c_str());
            }
            CHECK(p.moves.size() > 100);
            CHECK(countKind(p, MoveKind::ArcCW) + countKind(p, MoveKind::ArcCCW) > 0);
            CHECK(p.stats.minZ >= -19.8 - 1e-9);

            // The checker sees gouges on this part: the same toolpath 0.5 mm lower gouges the cap and the boss.
            if (tc.tool.type == lib::ToolType::BallEndMill) {
                Toolpath lower = p;
                for (Move& mv : lower.moves) {
                    mv.z -= 500'000;
                    mv.k -= 500'000;
                }
                const auto bad = invariants::check(invariants::CheckInput{lower, g, tc.tool, nullptr, &machine, k});
                CHECK(
                    std::any_of(bad.begin(), bad.end(), [](const invariants::Finding& f) { return f.id == "gouge"; }));
            }
        }
    }
}

TEST_CASE("adaptive3d: picked faces bound the area", "[cam][adaptive3d][gouge]")
{
    // Only the sphere cap's face: the tool stays within a tool diameter or so of its outline.
    const kernel::Shape& part = gougePart();
    std::vector<kernel::SubId> capFaces;
    const std::uint32_t n = part.count(kernel::SubKind::Face);
    for (std::uint32_t i = 0; i < n; ++i) {
        const kernel::SubId f{kernel::SubKind::Face, i};
        const auto info = kernel::surfaceInfo(part, f);
        if (info && info->type == kernel::SurfaceType::Sphere) {
            capFaces.push_back(f);
        }
    }
    REQUIRE(!capFaces.empty());
    ResolvedGeometry g = ct::geometryOn(part, capFaces, 3);
    const Operation op = op3d(R"({"stepdown":3,"stepover":15,"stockToLeaveRadial":0.3,"stockToLeaveAxial":0.2})");
    const lib::Tool tool = ct::endMill(8, 30);
    const lib::MachineDef machine = ct::machine();
    const Run run = generate(op, tool, g);
    invariants::Claims k = invariants::claimsFor(op, g);
    k.wcsInMachine = Vec3{100, 100, -400};
    k.stockToLeaveWall = 0.3;
    k.stockToLeaveFloor = 0.2;
    k.direction = invariants::Direction::Any;
    k.maxRampAngleDeg = 2 + 1e-6;
    k.helixMinDiameter = 8 * 0.30 - 1e-5;
    // The tool's centre within the cap's outline (radius 12 at the equator) grown by r + stock + margins + allowance.
    invariants::ContainClaim contain;
    contain.region = invariants::Region::of({ct::circlePoly(18, 25, 12 + 4 + 0.3 + 0.2)});
    contain.tolerance = 0.01;
    k.containment = contain;
    const auto found = invariants::check(invariants::CheckInput{run.path, g, tool, nullptr, &machine, k});
    INFO(invariants::describe(found));
    CHECK(found.empty());
    CHECK(run.path.stats.minZ >= 0.2 - 1e-9); // the cap's lowest point (its base at Z 0) plus the axial stock
    std::printf("adaptive3d picked cap: %zu moves, cut %.1f mm, generate %.2f s\n", run.path.moves.size(),
                run.path.stats.cutLengthMm, run.seconds);
}

TEST_CASE("adaptive3d: a closed pocket with no room for a helix or a ramp is left with a warning, never plunged",
          "[cam][adaptive3d][gouge]")
{
    // A block x 0..40, y 0..30, Z -12..0 with two closed pockets down to Z -6: a round one of radius 4.6 (the 8 mm
    // tool's centre has 0.6 mm of room: no helix of the smallest diameter, 2.4 mm, and no ramp as long as the tool) and
    // a square one x 22..36, y 8..22 (room for a helix). The stock is the block: both pockets are closed.
    kernel::Shape part = ct::box(Vec3{0, 0, -12}, Vec3{40, 30, 0});
    part = ct::cut(part, ct::prism({ct::circleLoop(11, 15, 4.6)}, -6, 1));
    part = ct::cut(part, ct::prism({ct::roundedRect(22, 8, 36, 22, 2)}, -6, 1));
    const ResolvedGeometry g = ct::geometryOn(part, {}, 0);
    const Operation op = op3d(R"({"stepdown":3,"stepover":15,"stockToLeaveRadial":0,"stockToLeaveAxial":0})");
    const lib::MachineDef machine = ct::machine();
    for (const bool centre : {false, true}) {
        DYNAMIC_SECTION((centre ? "centre cutting" : "not centre cutting"))
        {
            lib::Tool tool = ct::endMill(8, 30);
            tool.centreCutting = centre;
            const Run run = generate(op, tool, g);
            const Toolpath& p = run.path;
            for (const std::string& w : p.warnings) {
                std::printf("  warning: %s\n", w.c_str());
            }
            // Below the top, inside the round pocket: nothing (not centre cutting) or a plunge (centre cutting).
            std::size_t inRound = 0, inSquare = 0, plungesInRound = 0;
            Nm x = p.startX, y = p.startY, z = p.startZ;
            for (const Move& m : p.moves) {
                const bool round = std::hypot(toMm(m.x) - 11, toMm(m.y) - 15) < 4.6;
                const bool square = toMm(m.x) > 22 && toMm(m.x) < 36 && toMm(m.y) > 8 && toMm(m.y) < 22;
                if (m.kind != MoveKind::Rapid && m.z < 0) {
                    inRound += round ? 1 : 0;
                    inSquare += square ? 1 : 0;
                    plungesInRound += round && m.x == x && m.y == y && m.z < z ? 1 : 0;
                }
                x = m.x;
                y = m.y;
                z = m.z;
            }
            INFO("moves in the round pocket " << inRound << " (plunges " << plungesInRound << "), in the square one "
                                              << inSquare);
            CHECK(inSquare > 10);
            if (centre) {
                CHECK(plungesInRound > 0);
            } else {
                CHECK(inRound == 0);
                CHECK(std::any_of(p.warnings.begin(), p.warnings.end(), [](const std::string& w) {
                    return w.find("entered") != std::string::npos || w.find("enter") != std::string::npos;
                }));
            }
            invariants::Claims k = invariants::claimsFor(op, g);
            k.wcsInMachine = Vec3{100, 100, -400};
            k.direction = invariants::Direction::Any;
            k.maxRampAngleDeg = 2 + 1e-6;
            k.helixMinDiameter = 8 * 0.30 - 1e-5;
            const auto found = invariants::check(invariants::CheckInput{p, g, tool, nullptr, &machine, k});
            INFO(invariants::describe(found));
            CHECK(found.empty());
            std::printf("adaptive3d no helix room (%s): %zu moves, cut %.1f mm, generate %.2f s, %zu warnings\n",
                        centre ? "centre cutting" : "not centre cutting", p.moves.size(), p.stats.cutLengthMm,
                        run.seconds, p.warnings.size());
        }
    }
}

TEST_CASE("adaptive3d: a 100 x 100 mm part in seconds", "[cam][adaptive3d][.measure]")
{
    kernel::Shape s = ct::box(Vec3{0, 0, -30}, Vec3{100, 100, 0});
    s = unite(s, sphereCap(35, 50, -10, 30, 0));
    s = unite(s, drafted({ct::roundedRect(70, 15, 90, 45, 0)}, 0, 15, 8 * ct::kPi / 180));
    s = ct::cut(s, ct::prism({ct::roundedRect(65, 60, 92, 90, 4)}, -12, 1));
    const ResolvedGeometry g = ct::geometryOn(s, {}, 5);
    const Operation op = op3d(R"({"stepdown":3,"stepover":15})");
    const Run run = generate(op, ct::endMill(10, 40), g);
    std::printf("adaptive3d 100 x 100: %zu moves, cut %.1f mm, generate %.2f s, %zu warnings\n", run.path.moves.size(),
                run.path.stats.cutLengthMm, run.seconds, run.path.warnings.size());
    CHECK(run.seconds < 120);
}

} // namespace ray::cam
