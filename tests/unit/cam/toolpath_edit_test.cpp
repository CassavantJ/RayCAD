// Toolpath trimming and pass deletion (feature gap B16, src/cam/toolpath_edit.h): a pass and a region removed from a
// pocket2d, a contour2d and a parallel3d toolpath, each result through the independent invariant checker
// (tests/unit/cam/invariants) with the stock model in which the removed cuts are NOT made (the checker simulates the
// trimmed toolpath itself from the stock box, or from the part for the finishing type, and no coverage is claimed),
// with a tool that does not cut at its centre for the 2D types (so every entry into material must ramp); an edit that
// no longer matches after a parameter change is reported and removes nothing; edits apply again, the same, after a
// regeneration; canned cycles are left alone.
#include "cam/pattern.h" // src/cam's private headers
#include "cam/toolpath_edit.h"

#include "checker.h"

#include <ray/cam.h>
#include <ray/kernel.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;

namespace {

// ---------- Parts, tools, operations ----------

kernel::Shape box(Vec3 a, Vec3 b)
{
    auto s = kernel::makeBox(a, b);
    REQUIRE(s);
    return *s;
}
kernel::Shape boolean(kernel::BoolOp op, const kernel::Shape& a, const kernel::Shape& b)
{
    JobContext ctx;
    auto r = kernel::boolean(op, a, b, ctx);
    REQUIRE(r);
    return r->shape;
}
kernel::ProfileCurve lineC(Vec2 a, Vec2 b)
{
    return kernel::ProfileCurve{kernel::ProfileCurve::Kind::Line, {a, b}, 0, false, 0};
}
kernel::ProfileCurve arcC(Vec2 a, Vec2 b, Vec2 c, double r)
{
    return kernel::ProfileCurve{kernel::ProfileCurve::Kind::Arc, {a, b, c}, r, true, 0};
}
kernel::ProfileLoop roundedRect(double x0, double y0, double x1, double y1, double r)
{
    kernel::ProfileLoop l;
    l.curves = {lineC({x0 + r, y0}, {x1 - r, y0}), arcC({x1 - r, y0}, {x1, y0 + r}, {x1 - r, y0 + r}, r),
                lineC({x1, y0 + r}, {x1, y1 - r}), arcC({x1, y1 - r}, {x1 - r, y1}, {x1 - r, y1 - r}, r),
                lineC({x1 - r, y1}, {x0 + r, y1}), arcC({x0 + r, y1}, {x0, y1 - r}, {x0 + r, y1 - r}, r),
                lineC({x0, y1 - r}, {x0, y0 + r}), arcC({x0, y0 + r}, {x0 + r, y0}, {x0 + r, y0 + r}, r)};
    return l;
}
kernel::Shape prism(std::vector<kernel::ProfileLoop> loops, double z0, double z1)
{
    const kernel::Profile p{kernel::Plane{Vec3{0, 0, z0}, Vec3{0, 0, 1}, Vec3{1, 0, 0}}, std::move(loops)};
    JobContext ctx;
    auto r = kernel::extrude(p, z1 - z0, 0, ctx);
    REQUIRE(r);
    return r->op.shape;
}
kernel::SubId upFace(const kernel::Shape& s, double z)
{
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Face); ++i) {
        const kernel::SubId f{kernel::SubKind::Face, i};
        const auto info = kernel::surfaceInfo(s, f);
        const auto sample = kernel::faceSample(s, f);
        if (info && sample && info->type == kernel::SurfaceType::Plane && sample->normal.z > 0.999 &&
            std::abs(info->bounds.max.z - z) < 1e-6 && std::abs(info->bounds.min.z - z) < 1e-6)
            return f;
    }
    FAIL("no up-facing face at Z " << z);
    return {};
}

lib::Tool endMill(double d, double flutes, bool centreCutting, lib::ToolType type = lib::ToolType::FlatEndMill)
{
    lib::Tool t;
    t.type = type;
    t.flutes = 3;
    t.diameter = d;
    t.shankDiameter = d;
    t.fluteLength = flutes;
    t.shoulderLength = flutes;
    t.overallLength = flutes + 40;
    if (type == lib::ToolType::BallEndMill)
        t.cornerRadius = d / 2;
    t.centreCutting = centreCutting;
    return t;
}

lib::MachineDef machine()
{
    lib::MachineDef m;
    m.kind = lib::MachineDef::Kind::Mill3Axis;
    m.axes = {lib::AxisDef{'X', -100, 762, 25400, 16500, 5000}, lib::AxisDef{'Y', -100, 406, 25400, 16500, 5000},
              lib::AxisDef{'Z', -508, 100, 25400, 16500, 5000}};
    m.maxRpm = 12000;
    return m;
}

Operation operation(const std::string& type, const std::string& params, double bottom = 0)
{
    Operation op;
    op.type = type;
    op.name = type;
    op.paramsJson = params;
    op.cutting.spindleRpm = 8000;
    op.cutting.feedCut = 900;
    op.cutting.feedPlunge = 300;
    op.cutting.feedRamp = 600;
    op.cutting.feedLeadIn = 900;
    op.cutting.feedLeadOut = 900;
    op.heights.clearance = 15;
    op.heights.retract = 5;
    op.heights.feedPlane = 2;
    op.heights.top = 0;
    op.heights.bottom = bottom;
    op.tool.stickOut = 45;
    return op;
}

ResolvedGeometry geometryOn(const kernel::Shape& part, std::vector<kernel::SubId> picks, double grow = 0)
{
    ResolvedGeometry g;
    g.wcsFromModel = Xform::identity();
    g.partShapes = {part};
    g.stockBounds = kernel::bounds(part);
    g.stockBounds.min.x -= grow;
    g.stockBounds.min.y -= grow;
    g.stockBounds.max.x += grow;
    g.stockBounds.max.y += grow;
    for (const kernel::SubId& s : picks) {
        g.selected.push_back(s);
        g.selectedShapeIndex.push_back(0);
    }
    return g;
}

const OperationRegistry& registry()
{
    static const std::shared_ptr<OperationRegistry> r = [] {
        auto reg = std::make_shared<OperationRegistry>();
        registerBuiltinOperationTypes(*reg);
        return reg;
    }();
    return *r;
}

struct Case {
    Operation op;
    lib::Tool tool;
    ResolvedGeometry geom;
    lib::MachineDef mill = machine();
    bool part = false; // finishing: the checker starts from the part

    Toolpath generate() const
    {
        const IOperationType* t = registry().find(op.type);
        REQUIRE(t != nullptr);
        JobContext ctx;
        auto p = t->generate(GenerateInput{op, tool, nullptr, mill, geom}, ctx);
        if (!p)
            FAIL("generate failed: " << p.error().message);
        return *p;
    }
    Toolpath apply(const Toolpath& p, const Operation& withEdits) const
    {
        JobContext ctx;
        auto r = trim::applyOperationEdits(p, trim::Context{withEdits, tool, geom}, ctx);
        if (!r)
            FAIL("applying the edits failed: " << r.error().message);
        return *r;
    }
    // The checker, claiming only what holds whatever was removed: no coverage, no direction (a ramp along a piece
    // runs both ways along it).
    std::vector<invariants::Finding> check(const Toolpath& p) const
    {
        invariants::Claims k = invariants::claimsFor(op, geom);
        k.wcsInMachine = Vec3{100, 100, -400};
        k.direction = invariants::Direction::Any;
        if (part)
            k.initialStock = invariants::InitialStock::Part;
        return invariants::check(invariants::CheckInput{p, geom, tool, nullptr, &mill, k});
    }
};

Operation withEdits(Operation op, const std::string& editsJson)
{
    op.extraJson = R"({"toolpathEdits":)" + editsJson + "}";
    return op;
}

std::string passEdit(const Toolpath& p, std::size_t pass)
{
    const auto passes = trim::passesOf(p);
    REQUIRE(pass < passes.size());
    const std::size_t mid = (passes[pass].first + passes[pass].last) / 2;
    const Vec3 at = trim::pickPoint(p, passes[pass], mid);
    return R"({"kind":"pass","x":)" + std::to_string(at.x) + R"(,"y":)" + std::to_string(at.y) + R"(,"z":)" +
           std::to_string(at.z) + R"(,"pass":)" + std::to_string(pass) + R"(,"moves":)" +
           std::to_string(passes[pass].last - passes[pass].first + 1) + "}";
}

std::size_t cuttingMoves(const Toolpath& p)
{
    return static_cast<std::size_t>(std::count_if(p.moves.begin(), p.moves.end(), trim::isCutting));
}

// The length of the Cut moves of `p` (mm): what is cut, without entries and links.
double cutMm(const Toolpath& p)
{
    double total = 0;
    for (std::size_t i = 0; i < p.moves.size(); ++i) {
        if (p.moves[i].role != MoveRole::Cut || !trim::isCutting(p.moves[i]))
            continue;
        const Vec3 s = trim::startOfMove(p, i);
        const Vec3 m = trim::middleOfMove(p, i);
        const Move& e = p.moves[i];
        total += std::hypot(m.x - s.x / 1e6, m.y - s.y / 1e6, m.z - s.z / 1e6) +
                 std::hypot(toMm(e.x) - m.x, toMm(e.y) - m.y, toMm(e.z) - m.z);
    }
    return total;
}

// Whether a cutting move of `p` passes within `tol` mm of `at` (sampled at its ends and middle).
bool cutsNear(const Toolpath& p, Vec3 at, double tol)
{
    for (std::size_t i = 0; i < p.moves.size(); ++i) {
        if (!trim::isCutting(p.moves[i]))
            continue;
        const Vec3 s = trim::startOfMove(p, i);
        const Vec3 m = trim::middleOfMove(p, i);
        const Move& e = p.moves[i];
        for (const Vec3& q : {Vec3{s.x / 1e6, s.y / 1e6, s.z / 1e6}, m, Vec3{toMm(e.x), toMm(e.y), toMm(e.z)}}) {
            if (std::hypot(q.x - at.x, q.y - at.y, q.z - at.z) < tol)
                return true;
        }
    }
    return false;
}

// The highest X of any point (end, middle) of a cutting move of `p`.
double maxCutX(const Toolpath& p, double belowY = 1e9)
{
    double x = -1e9;
    for (std::size_t i = 0; i < p.moves.size(); ++i) {
        if (!trim::isCutting(p.moves[i]))
            continue;
        const Vec3 m = trim::middleOfMove(p, i);
        if (m.y < belowY)
            x = std::max(x, m.x);
        if (toMm(p.moves[i].y) < belowY)
            x = std::max(x, toMm(p.moves[i].x));
    }
    return x;
}

bool hasWarning(const Toolpath& p, const std::string& text)
{
    return std::any_of(p.warnings.begin(), p.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

// ---------- The cases ----------

// A 60 x 40 x 15 block with a closed pocket 10..50 x 8..32 (corners r 4) down to Z 9: three levels of 2 mm; an 8 mm
// end mill that does not cut at its centre.
Case pocketCase(const std::string& params = R"({"stepdown":2})")
{
    const kernel::Shape part = boolean(kernel::BoolOp::Cut, box(Vec3{0, 0, 0}, Vec3{60, 40, 15}),
                                       prism({roundedRect(10, 8, 50, 32, 4)}, 9, 16));
    Case c;
    c.op = operation("pocket2d", params);
    c.tool = endMill(8, 25, false);
    c.geom = geometryOn(part, {upFace(part, 9)});
    return c;
}

// A plate 0..60 x 0..40 x 0..10, contoured outside from its top face down to Z 0 in steps of at most 3 mm, the stock
// 10 mm wider each way; a 6 mm end mill that does not cut at its centre.
Case contourCase()
{
    const kernel::Shape part = box(Vec3{0, 0, 0}, Vec3{60, 40, 10});
    Case c;
    c.op = operation("contour2d", R"({"maxStepdown":3})", -10);
    c.tool = endMill(6, 30, false);
    c.geom = geometryOn(part, {upFace(part, 10)}, 10);
    return c;
}

// A block 0..40 x 0..40 x -10..0 with a boss 12..28 x 12..28 up to Z 6, finished with parallel passes 2 mm apart by a
// 6 mm ball end mill.
Case parallelCase()
{
    const kernel::Shape part =
        boolean(kernel::BoolOp::Union, box(Vec3{0, 0, -10}, Vec3{40, 40, 0}), box(Vec3{12, 12, 0}, Vec3{28, 28, 6}));
    Case c;
    c.op = operation("parallel3d", R"({"stepover":2})");
    c.op.tool.stickOut = 60;
    c.tool = endMill(6, 30, true, lib::ToolType::BallEndMill);
    c.geom = geometryOn(part, {});
    c.part = true;
    return c;
}

void checkTrimmed(const Case& c, const Toolpath& before, const Toolpath& after)
{
    if (std::getenv("RAY_TRIM_VERBOSE") != nullptr) {
        std::printf("%s: %zu moves (%zu before), cut %.3f mm (%.3f before)\n", c.op.type.c_str(), after.moves.size(),
                    before.moves.size(), cutMm(after), cutMm(before));
        for (const std::string& w : after.warnings)
            std::printf("  %s\n", w.c_str());
    }
    CHECK(cutMm(after) < cutMm(before));
    const auto found = c.check(after);
    INFO(invariants::describe(found));
    CHECK(found.empty());
    // The same edits, the same bytes (deterministic).
    CHECK(after.hash() == c.apply(before, c.op).hash());
}

} // namespace

TEST_CASE("toolpath edits: passes are the runs of cutting moves", "[cam][trim]")
{
    Toolpath t;
    t.startZ = toNm(10);
    const auto mv = [&](MoveKind k, MoveRole r, double x, double y, double z) {
        Move m{};
        m.kind = k;
        m.role = r;
        m.feedMicronPerMin = k == MoveKind::Rapid ? 0 : 500'000;
        m.x = toNm(x), m.y = toNm(y), m.z = toNm(z);
        t.moves.push_back(m);
    };
    mv(MoveKind::Rapid, MoveRole::Approach, 0, 0, 2);
    mv(MoveKind::Linear, MoveRole::Approach, 0, 0, 0);
    mv(MoveKind::Linear, MoveRole::Ramp, 5, 0, -1);
    mv(MoveKind::Linear, MoveRole::Cut, 10, 0, -1);
    mv(MoveKind::Linear, MoveRole::LeadOut, 12, 0, -1);
    mv(MoveKind::Linear, MoveRole::Link, 12, 5, -1);
    mv(MoveKind::Linear, MoveRole::Cut, 0, 5, -1);
    mv(MoveKind::Rapid, MoveRole::Retract, 0, 5, 10);
    const auto passes = trim::passesOf(t);
    REQUIRE(passes.size() == 2);
    CHECK(passes[0].first == 2);
    CHECK(passes[0].last == 4);
    CHECK(passes[1].first == 6);
    CHECK(passes[1].last == 6);
    CHECK(trim::passOfMove(passes, 3) == std::optional<std::size_t>(0));
    CHECK(trim::passOfMove(passes, 5) == std::nullopt);
    CHECK(trim::passOfMove(passes, 6) == std::optional<std::size_t>(1));
    const Vec3 m = trim::middleOfMove(t, 3);
    CHECK(std::abs(m.x - 7.5) < 1e-9);
    // Stored edits read back; a bad one is reported, the good ones kept.
    Operation op;
    op.extraJson =
        R"({"other":1,"toolpathEdits":[{"kind":"pass","x":1,"y":2,"z":3},{"kind":"region","polygon":[[0,0],[1,0]]},)"
        R"({"kind":"region","polygon":[[0,0],[1,0],[1,1]],"zMin":-2}]})";
    const trim::Stored s = trim::editsOf(op);
    CHECK(s.edits.size() == 2);
    REQUIRE(s.problems.size() == 1);
    CHECK_THAT(s.problems[0], ContainsSubstring("Toolpath edit 2"));
    CHECK_FALSE(trim::editsHashText(op).empty());
    op.extraJson = R"({"other":1})";
    CHECK(trim::editsHashText(op).empty());
}

TEST_CASE("toolpath edits: a pocket2d pass and a region removed, the rest re-entered safely", "[cam][trim][pocket2d]")
{
    const Case c = pocketCase();
    const Toolpath before = c.generate();
    {
        const auto found = c.check(before);
        INFO(invariants::describe(found));
        REQUIRE(found.empty());
    }
    const auto passes = trim::passesOf(before);
    REQUIRE(passes.size() >= 2);

    SECTION("the first pass: everything after it is entered again with the material it left")
    {
        const std::string edit = passEdit(before, 0);
        Case e = c;
        e.op = withEdits(c.op, "[" + edit + "]");
        const Toolpath after = e.apply(before, e.op);
        INFO(edit);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        CHECK(cuttingMoves(after) < cuttingMoves(before));
        CHECK_FALSE(cutsNear(after, trim::pickPoint(before, passes[0], (passes[0].first + passes[0].last) / 2), 0.001));
        checkTrimmed(e, before, after);
    }
    SECTION("a middle pass")
    {
        const std::size_t k = passes.size() / 2;
        Case e = c;
        e.op = withEdits(c.op, "[" + passEdit(before, k) + "]");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        CHECK(cuttingMoves(after) < cuttingMoves(before));
        checkTrimmed(e, before, after);
        // Everything before the removed pass is as it was.
        for (std::size_t i = 0; i <= passes[k - 1].last; ++i)
            CHECK(std::memcmp(&after.moves[i], &before.moves[i], sizeof(Move)) == 0);
    }
    SECTION("a region: the right half of the pocket, at every level")
    {
        Case e = c;
        e.op = withEdits(c.op, R"([{"kind":"region","polygon":[[30,-10],[70,-10],[70,50],[30,50]]}])");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        CHECK(maxCutX(before) > 40);
        CHECK(maxCutX(after) <= 30.001);
        checkTrimmed(e, before, after);
    }
    SECTION("a region limited in Z: the right half of the deepest level only")
    {
        Case e = c;
        e.op =
            withEdits(c.op, R"([{"kind":"region","polygon":[[30,-10],[70,-10],[70,50],[30,50]],"zMin":8,"zMax":9.5}])");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        CHECK(maxCutX(after) > 40); // the levels above still cut there
        checkTrimmed(e, before, after);
    }
}

TEST_CASE("toolpath edits: a contour2d depth and a corner removed", "[cam][trim][contour2d]")
{
    const Case c = contourCase();
    const Toolpath before = c.generate();
    {
        const auto found = c.check(before);
        INFO(invariants::describe(found));
        REQUIRE(found.empty());
    }
    const auto passes = trim::passesOf(before);
    REQUIRE(passes.size() >= 3);

    SECTION("the first depth: the next one meets the full material and ramps in")
    {
        Case e = c;
        e.op = withEdits(c.op, "[" + passEdit(before, 0) + "]");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        CHECK(cuttingMoves(after) < cuttingMoves(before));
        checkTrimmed(e, before, after);
    }
    SECTION("a corner region: each depth split into pieces, each entered on its own")
    {
        Case e = c;
        e.op = withEdits(c.op, R"([{"kind":"region","polygon":[[45,25],[80,25],[80,60],[45,60]]}])");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        // No cut is left in the corner.
        for (std::size_t i = 0; i < after.moves.size(); ++i) {
            if (!trim::isCutting(after.moves[i]))
                continue;
            const Vec3 m = trim::middleOfMove(after, i);
            CHECK_FALSE((m.x > 45.001 && m.y > 25.001));
        }
        checkTrimmed(e, before, after);
    }
}

TEST_CASE("toolpath edits: a parallel3d pass and a band across the boss removed", "[cam][trim][parallel3d]")
{
    const Case c = parallelCase();
    const Toolpath before = c.generate();
    {
        const auto found = c.check(before);
        INFO(invariants::describe(found));
        REQUIRE(found.empty());
    }
    const auto passes = trim::passesOf(before);
    REQUIRE(passes.size() >= 4);

    SECTION("a pass in the middle")
    {
        Case e = c;
        e.op = withEdits(c.op, "[" + passEdit(before, passes.size() / 2) + "]");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        CHECK(cuttingMoves(after) < cuttingMoves(before));
        checkTrimmed(e, before, after);
    }
    SECTION("a band across the boss: every pass over it cut in two")
    {
        Case e = c;
        e.op = withEdits(c.op, R"([{"kind":"region","polygon":[[16,-5],[24,-5],[24,45],[16,45]]}])");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        for (std::size_t i = 0; i < after.moves.size(); ++i) {
            if (!trim::isCutting(after.moves[i]))
                continue;
            const Vec3 m = trim::middleOfMove(after, i);
            CHECK_FALSE((m.x > 16.001 && m.x < 23.999));
        }
        checkTrimmed(e, before, after);
    }
}

TEST_CASE("toolpath edits: compensation in the control keeps whole passes only", "[cam][trim][contour2d]")
{
    // The stock the part's box: every lead starts outside it, in air (a compensated pass is entered only there).
    Case c = contourCase();
    const kernel::Shape plate = box(Vec3{0, 0, 0}, Vec3{60, 40, 10});
    c.geom = geometryOn(plate, {upFace(plate, 10)});
    c.op.paramsJson = R"({"maxStepdown":3,"compensation":"control","leadLength":4})";
    const Toolpath before = c.generate();
    REQUIRE(std::any_of(before.moves.begin(), before.moves.end(), [](const Move& m) { return m.compensation != 0; }));
    const auto passes = trim::passesOf(before);
    REQUIRE(passes.size() >= 3);
    const auto compensationFindings = [&](const Toolpath& p) {
        std::vector<invariants::Finding> out;
        for (const invariants::Finding& f : c.check(p))
            if (f.id == "compensation")
                out.push_back(f);
        return out;
    };
    REQUIRE(compensationFindings(before).empty());

    // A whole pass removed: the others are kept whole, compensation switched on and off on their own leads.
    Case e = c;
    e.op = withEdits(c.op, "[" + passEdit(before, 1) + "]");
    const Toolpath after = e.apply(before, e.op);
    for (const std::string& w : after.warnings)
        UNSCOPED_INFO(w);
    CHECK(cuttingMoves(after) < cuttingMoves(before));
    {
        const auto found = compensationFindings(after);
        INFO(invariants::describe(found));
        CHECK(found.empty());
    }
    // Every compensated move of the result is one of the original's, in a pass kept whole.
    std::size_t compensated = 0;
    for (const Move& m : after.moves) {
        if (m.compensation == 0)
            continue;
        ++compensated;
        CHECK(std::any_of(before.moves.begin(), before.moves.end(),
                          [&](const Move& o) { return std::memcmp(&o, &m, sizeof(Move)) == 0; }));
    }
    // Every other pass kept whole: they start outside the stock, in air.
    std::size_t total = 0, removed = 0;
    for (std::size_t i = 0; i < before.moves.size(); ++i) {
        if (before.moves[i].compensation == 0)
            continue;
        ++total;
        removed += i >= passes[1].first && i <= passes[1].last ? 1 : 0;
    }
    CHECK(removed > 0);
    CHECK(compensated == total - removed);

    // A region through every depth: no compensated pass is kept in part (each is left out, said in a warning).
    Case r = c;
    r.op = withEdits(c.op, R"([{"kind":"region","polygon":[[45,25],[80,25],[80,60],[45,60]]}])");
    const Toolpath cut = r.apply(before, r.op);
    for (const std::string& w : cut.warnings)
        UNSCOPED_INFO(w);
    CHECK(compensationFindings(cut).empty());
    CHECK(hasWarning(cut, "cutter compensation in the control"));
}

TEST_CASE("toolpath edits: an edit that no longer matches is reported, never applied elsewhere", "[cam][trim]")
{
    const Case c = pocketCase();
    const Toolpath before = c.generate();
    const auto passes = trim::passesOf(before);
    REQUIRE(passes.size() >= 2);
    // The pass of the middle level (Z 11).
    std::optional<std::size_t> middle;
    for (std::size_t k = 0; k < passes.size(); ++k)
        if (before.moves[passes[k].last].z == toNm(11))
            middle = k;
    REQUIRE(middle);
    const std::string edits = "[" + passEdit(before, *middle) + "]";

    // Another stepdown: four levels of 1.5 mm (13.5, 12, 10.5, 9), none at 11.
    Case other = pocketCase(R"({"stepdown":1.5})");
    other.op = withEdits(other.op, edits);
    const Toolpath regenerated = other.generate();
    const Toolpath after = other.apply(regenerated, other.op);
    INFO(edits);
    for (const std::string& w : after.warnings)
        UNSCOPED_INFO(w);
    CHECK(hasWarning(after, "no longer matches"));
    CHECK(after.moves.size() == regenerated.moves.size());
    CHECK(after.hash() == regenerated.hash());

    // A change that leaves the pass where it was (the feed): the edit still removes it.
    Case faster = c;
    faster.op.cutting.feedCut = 700;
    faster.op = withEdits(faster.op, edits);
    const Toolpath again = faster.generate();
    const Toolpath trimmed = faster.apply(again, faster.op);
    CHECK_FALSE(hasWarning(trimmed, "no longer matches"));
    CHECK(cuttingMoves(trimmed) < cuttingMoves(again));
    CHECK_FALSE(cutsNear(
        trimmed, trim::pickPoint(before, passes[*middle], (passes[*middle].first + passes[*middle].last) / 2), 0.001));

    // A region that holds no cut is reported too.
    Case empty = c;
    empty.op = withEdits(c.op, R"([{"kind":"region","polygon":[[100,100],[110,100],[110,110]]}])");
    const Toolpath none = empty.apply(before, empty.op);
    CHECK(hasWarning(none, "removes nothing"));
    CHECK(none.hash() == before.hash());
}

TEST_CASE("toolpath edits: canned cycles are left alone", "[cam][trim]")
{
    Toolpath t;
    t.startX = toNm(5);
    t.startY = toNm(5);
    t.startZ = toNm(20);
    Move m{};
    m.kind = MoveKind::CycleDrill;
    m.role = MoveRole::Cut;
    m.feedMicronPerMin = 200'000;
    m.x = toNm(5);
    m.y = toNm(5);
    m.z = toNm(-10);
    m.cycleTop = 0;
    m.cycleRetract = toNm(2);
    m.cycleClearance = toNm(20);
    t.moves.push_back(m);
    const Case c = pocketCase();
    Operation op = withEdits(c.op, R"([{"kind":"pass","x":5,"y":5,"z":-5}])");
    const Toolpath after = c.apply(t, op);
    CHECK(after.hash() == t.hash());
    CHECK(hasWarning(after, "canned cycles"));
}

// ---------- Patterns (gap row 2.10, cam/pattern.h) ----------
namespace {

// The up-facing face at Z `z` wholly left of X `xMax`.
kernel::SubId upFaceLeftOf(const kernel::Shape& s, double z, double xMax)
{
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Face); ++i) {
        const kernel::SubId f{kernel::SubKind::Face, i};
        const auto info = kernel::surfaceInfo(s, f);
        const auto sample = kernel::faceSample(s, f);
        if (info && sample && info->type == kernel::SurfaceType::Plane && sample->normal.z > 0.999 &&
            std::abs(info->bounds.max.z - z) < 1e-6 && info->bounds.max.x < xMax)
            return f;
    }
    FAIL("no up-facing face at Z " << z << " left of X " << xMax);
    return {};
}

// A 120 x 40 x 15 block with two closed pockets 10..50 and 70..110 x 8..32 (corners r 4) down to Z 9: where a linear
// pattern of two at a pitch of 60 mm puts the copy of the first, and where a mirror in X = 60 reflects it. The type
// cuts the first (its floor picked); the copy is the pattern's.
Case twinPocketCase()
{
    kernel::Shape part = boolean(kernel::BoolOp::Cut, box(Vec3{0, 0, 0}, Vec3{120, 40, 15}),
                                 prism({roundedRect(10, 8, 50, 32, 4)}, 9, 16));
    part = boolean(kernel::BoolOp::Cut, part, prism({roundedRect(70, 8, 110, 32, 4)}, 9, 16));
    Case c;
    c.op = operation("pocket2d", R"({"stepdown":2})");
    c.tool = endMill(8, 25, false);
    c.geom = geometryOn(part, {upFaceLeftOf(part, 9, 60)});
    return c;
}

// The toolpath the engine makes before the edits (engine.cpp runGenerator): the type's, then the pattern's copies, or
// the type again on the reflected geometry joined after it.
Toolpath patterned(const Case& c)
{
    REQUIRE(c.op.pattern);
    const Toolpath first = c.generate();
    if (c.op.pattern->mode == OpPattern::Mode::Mirror) {
        auto g = mirroredGeometry(c.geom, *c.op.pattern);
        REQUIRE(g);
        Case m = c;
        m.geom = *g;
        return joinMirrored(first, m.generate());
    }
    auto r = applyPattern(first, *c.op.pattern);
    REQUIRE(r);
    return *r;
}

} // namespace

// The edits apply to the whole toolpath after the pattern, in the setup's WCS: a pass edit holds a point of the pass
// picked, so it removes that pass of the copy the user picked and no other copy's; a region removes what lies under it,
// whichever copy that is (docs/operation_types.md, "Trimming a toolpath").
TEST_CASE("toolpath edits on a pattern: a pass of the copy picked, a region over one copy", "[cam][trim][pattern]")
{
    const Case base = twinPocketCase();
    const std::size_t perCopy = trim::passesOf(base.generate()).size();
    REQUIRE(perCopy >= 2);
    for (const bool mirror : {false, true}) {
        Case c = base;
        OpPattern p;
        if (mirror) {
            p.mode = OpPattern::Mode::Mirror;
            p.mirrorAxis = OpPattern::Axis::X;
            p.mirrorAt = 60;
        } else {
            p.countX = 2;
            p.pitchX = 60;
        }
        c.op.pattern = p;
        INFO((mirror ? "mirror" : "linear"));
        const Toolpath before = patterned(c);
        {
            const auto found = c.check(before);
            INFO(invariants::describe(found));
            REQUIRE(found.empty());
        }
        const auto passes = trim::passesOf(before);
        REQUIRE(passes.size() == 2 * perCopy);
        const std::size_t firstCopyEnd = passes[perCopy - 1].last;         // the first copy's last cutting move
        for (std::size_t i = passes.front().first; i <= firstCopyEnd; ++i) // the first copy's passes come first
            CHECK(toMm(before.moves[i].x) < 60);

        // A middle pass of the second copy.
        const std::size_t k = perCopy + perCopy / 2;
        const std::size_t mid = (passes[k].first + passes[k].last) / 2;
        const Vec3 picked = trim::pickPoint(before, passes[k], mid);
        CHECK(picked.x > 60);
        Case e = c;
        e.op = withEdits(c.op, "[" + passEdit(before, k) + "]");
        const Toolpath after = e.apply(before, e.op);
        for (const std::string& w : after.warnings)
            UNSCOPED_INFO(w);
        CHECK(hasWarning(after, "1 pass removed"));
        CHECK_FALSE(cutsNear(after, picked, 0.001));
        // The first copy is as it was, move for move, and still cuts the level the edit took from the second.
        REQUIRE(after.moves.size() > firstCopyEnd);
        for (std::size_t i = 0; i <= firstCopyEnd; ++i)
            CHECK(std::memcmp(&after.moves[i], &before.moves[i], sizeof(Move)) == 0);
        if (!mirror)
            CHECK(cutsNear(after, Vec3{picked.x - 60, picked.y, picked.z}, 0.001));
        checkTrimmed(e, before, after);

        // A region over the right half of the second copy, at every level: the first copy keeps everything.
        Case r = c;
        r.op = withEdits(c.op, R"([{"kind":"region","polygon":[[90,-10],[130,-10],[130,50],[90,50]]}])");
        const Toolpath cut = r.apply(before, r.op);
        for (const std::string& w : cut.warnings)
            UNSCOPED_INFO(w);
        CHECK(maxCutX(before) > 100);
        CHECK(maxCutX(cut) <= 90.001);
        for (std::size_t i = 0; i <= firstCopyEnd; ++i)
            CHECK(std::memcmp(&cut.moves[i], &before.moves[i], sizeof(Move)) == 0);
        checkTrimmed(r, before, cut);
    }
}
