// Rest machining within a setup (gap A2; src/cam/ops/rest.h): a pocket roughed with a 12 mm end mill, then rested with
// a 3 mm one by pocket2d and adaptive2d, from "a larger tool" (geometry inside the operation) and from the slices the
// engine gives for "earlier operations" (here written by hand: what the 12 mm tool leaves). The rest cuts only near
// the corners, far less than a full re-pocket; the independent checker (invariants/) finds no gouge and finds the
// corners cleared. Nothing left to cut: an empty toolpath with a warning. And the geometry helpers on their own.
#include "adaptive2d_test_util.h"

#include "cam/ops/rest.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using namespace ray;
using namespace ray::cam;
using namespace ray::cam::test;

namespace {

// pocketBlock's 60 x 40 x 15 block with a pocket x 10..50, y 8..32, corner radius 1, down to Z 10.
constexpr double kX0 = 10, kY0 = 8, kX1 = 50, kY1 = 32, kFloor = 10;

const kernel::Shape& part()
{
    static const kernel::Shape s = pocketBlock(kX0, kY0, kX1, kY1, 1, kFloor);
    return s;
}

// Chebyshev distance from (x, y) to the nearest corner of the pocket.
double cornerDistance(double x, double y)
{
    double best = 1e300;
    for (const double cx : {kX0, kX1}) {
        for (const double cy : {kY0, kY1}) {
            best = std::min(best, std::max(std::abs(x - cx), std::abs(y - cy)));
        }
    }
    return best;
}

// The largest corner distance of any cut below the stock top.
double farthestCut(const Toolpath& tp)
{
    double far = 0;
    for (const Move& m : tp.moves) {
        if (m.role == MoveRole::Cut && m.kind != MoveKind::Rapid && m.z < toNm(15.0)) {
            far = std::max(far, cornerDistance(static_cast<double>(m.x) / 1e6, static_cast<double>(m.y) / 1e6));
        }
    }
    return far;
}

// The XY length of the moves of role Cut (lines and arcs), mm.
double cutLength(const Toolpath& tp)
{
    double len = 0;
    Nm x = tp.startX, y = tp.startY;
    for (const Move& m : tp.moves) {
        if (m.role == MoveRole::Cut && m.kind != MoveKind::Rapid) {
            if (m.kind == MoveKind::Linear) {
                len += std::hypot(static_cast<double>(m.x - x), static_cast<double>(m.y - y));
            } else {
                const double r = std::hypot(static_cast<double>(x - m.i), static_cast<double>(y - m.j));
                const double a0 = std::atan2(static_cast<double>(y - m.j), static_cast<double>(x - m.i));
                const double a1 = std::atan2(static_cast<double>(m.y - m.j), static_cast<double>(m.x - m.i));
                double sweep = m.kind == MoveKind::ArcCCW ? a1 - a0 : a0 - a1;
                while (sweep <= 0) {
                    sweep += 2 * kPi;
                }
                len += r * sweep;
            }
        }
        x = m.x;
        y = m.y;
    }
    return len / 1e6;
}

// The corners' squares (2.5 mm a side, inside the pocket) cleared to the floor: what only the small tool reaches.
std::vector<invariants::ClearClaim> corners()
{
    std::vector<invariants::ClearClaim> out;
    for (const double cx : {kX0, kX1 - 2.5}) {
        for (const double cy : {kY0, kY1 - 2.5}) {
            out.push_back(clearClaim({rectPoly(cx, cy, cx + 2.5, cy + 2.5)}, kFloor));
        }
    }
    return out;
}

// What a 12 mm end mill leaves of the stock (the box less the pocket with corners of radius 6), as engine slices: at
// the floor (the material above Z 10) and at the stock top (nothing above it).
std::vector<std::pair<double, std::vector<kernel::ProfileLoop>>> slicesAfterTwelve(const ResolvedGeometry& g)
{
    const Box3& b = g.stockBounds;
    const std::vector<kernel::ProfileLoop> left = {roundedRect(b.min.x, b.min.y, b.max.x, b.max.y, 0),
                                                   roundedRect(kX0, kY0, kX1, kY1, 6)};
    return {{b.min.z, {roundedRect(b.min.x, b.min.y, b.max.x, b.max.y, 0)}}, {kFloor, left}, {b.max.z, {}}};
}

const char* kPocketParams = R"({"stepover":40,"stepdown":2.5)";
const char* kAdaptiveParams = R"({"stepover":20,"stepdown":2.5)";

} // namespace

TEST_CASE("pocket2d rest after a larger tool cuts the corners only, and gouges nothing", "[cam][rest]")
{
    Case c;
    c.tool = endMill(3);
    c.geom = geometryOn(part(), {upFace(part(), kFloor)});
    c.op = pocketOp(std::string(kPocketParams) + "}");
    auto full = c.generate();
    REQUIRE(full);
    for (const bool fromSlices : {false, true}) {
        INFO((fromSlices ? "earlier operations (slices)" : "a larger tool"));
        Case r = c;
        if (fromSlices) {
            r.op = pocketOp(std::string(kPocketParams) + R"(,"restMachining":"previous"})");
            r.geom.stockSlices = slicesAfterTwelve(r.geom);
        } else {
            r.op = pocketOp(std::string(kPocketParams) + R"(,"restMachining":"tool","restToolDiameter":12})");
        }
        r.clears = corners();
        invariants::Claims k = r.claims();
        k.centreCutting = true; // the checker's stock is the box: descents through what the 12 mm tool cleared
        const Toolpath rest = r.path(k);
        INFO("rest " << rest.stats.cutLengthMm << " mm, full " << full->stats.cutLengthMm << " mm; cutting moves "
                     << cutLength(rest) << " mm, full " << cutLength(*full) << " mm");
        CHECK(rest.stats.cutLengthMm > 0);
        CHECK(cutLength(rest) < 0.25 * cutLength(*full));
        if (fromSlices) {
            // ("tool" enters its corners from the stock top, as through material: rest.h, so its feed length is not
            // smaller than the full pocket's.)
            CHECK(rest.stats.cutLengthMm < 0.3 * full->stats.cutLengthMm);
        }
        CHECK(farthestCut(rest) < 9.0); // the 6 mm corners, the tool and the margins
        CHECK(rest.stats.minZ == kFloor);
    }
}

TEST_CASE("adaptive2d rest after a larger tool cuts the corners only, and gouges nothing", "[cam][rest][slow]")
{
    AdaptiveCase c;
    c.tool = endMill(3);
    c.geom = geometryOn(part(), {upFace(part(), kFloor)});
    c.op = adaptiveOp(std::string(kAdaptiveParams) + "}");
    auto full = c.generate();
    REQUIRE(full);
    for (const bool fromSlices : {false, true}) {
        INFO((fromSlices ? "earlier operations (slices)" : "a larger tool"));
        AdaptiveCase r = c;
        if (fromSlices) {
            r.op = adaptiveOp(std::string(kAdaptiveParams) + R"(,"restMachining":"previous"})");
            r.geom.stockSlices = slicesAfterTwelve(r.geom);
        } else {
            r.op = adaptiveOp(std::string(kAdaptiveParams) + R"(,"restMachining":"tool","restToolDiameter":12})");
        }
        r.clears = corners();
        invariants::Claims k = r.claims();
        k.centreCutting = true;
        const Toolpath rest = r.path(k);
        INFO("rest " << rest.stats.cutLengthMm << " mm, full " << full->stats.cutLengthMm << " mm; cutting moves "
                     << cutLength(rest) << " mm, full " << cutLength(*full) << " mm");
        CHECK(rest.stats.cutLengthMm > 0);
        CHECK(cutLength(rest) < 0.25 * cutLength(*full));
        CHECK(rest.stats.cutLengthMm < (fromSlices ? 0.3 : 0.4) * full->stats.cutLengthMm); // "tool": helixes
        CHECK(farthestCut(rest) < 10.0);
    }
}

TEST_CASE("rest after a larger tool that did not go to the floor: nothing rapids or plunges into what it left",
          "[cam][rest][slow]")
{
    // The operation says a 12 mm tool roughed the pocket; the truth: it went only down to Z 12.5 (not the floor at Z
    // 10) and left 0.5 mm on the walls. The checker starts its in-process stock from that true material (the pocket
    // cut only from Z 12.5 up, its walls 0.5 mm in, corners r 6; InitialStock::Part of a part that is that material)
    // and cuts it move by move: a rapid into what is left (rapidStock), or a straight descent into it with a tool that
    // does not cut at its centre (plunge: linking's feed descents through area it was told is free), is a crash
    // through material the rule did not prove gone. ("tool" only says where to cut: rest.h.) Against the real part
    // the toolpath is gouge free as before.
    const kernel::Shape truth = cut(box(Vec3{0, 0, 0}, Vec3{60, 40, 15}),
                                    prism({roundedRect(kX0 + 0.5, kY0 + 0.5, kX1 - 0.5, kY1 - 0.5, 6)}, 12.5, 16));
    const ResolvedGeometry real = geometryOn(part(), {upFace(part(), kFloor)});
    ResolvedGeometry left = real;
    left.partShapes = {truth};
    lib::Tool tool = endMill(3);
    tool.centreCutting = false; // so the type never plunges on purpose
    const lib::MachineDef machine = ray::cam::test::machine();
    for (const bool adaptive : {false, true}) {
        INFO((adaptive ? "adaptive2d" : "pocket2d"));
        Result<Toolpath> tp = tl::unexpected(Error{});
        Operation op;
        if (adaptive) {
            AdaptiveCase a;
            a.tool = tool;
            a.geom = real;
            a.op = adaptiveOp(std::string(kAdaptiveParams) + R"(,"restMachining":"tool","restToolDiameter":12})");
            op = a.op;
            tp = a.generate();
        } else {
            Case c;
            c.tool = tool;
            c.geom = real;
            c.op = pocketOp(std::string(kPocketParams) + R"(,"restMachining":"tool","restToolDiameter":12})");
            op = c.op;
            tp = c.generate();
        }
        if (!tp) {
            FAIL("generate failed: " << tp.error().message);
        }
        CHECK(tp->stats.cutLengthMm > 0);
        invariants::Claims k = invariants::claimsFor(op, left);
        k.wcsInMachine = Vec3{100, 100, -400};
        k.direction = invariants::Direction::Any;
        k.centreCutting = false;
        k.initialStock = invariants::InitialStock::Part;
        const auto found = invariants::check(invariants::CheckInput{*tp, left, tool, nullptr, &machine, k});
        std::vector<invariants::Finding> bad;
        for (const invariants::Finding& f : found) {
            if (f.id == "rapidStock" || f.id == "plunge") {
                bad.push_back(f);
            }
        }
        INFO(invariants::describe(bad));
        CHECK(bad.empty());
        invariants::Claims kr = invariants::claimsFor(op, real);
        kr.wcsInMachine = Vec3{100, 100, -400};
        kr.direction = invariants::Direction::Any;
        kr.centreCutting = true; // the checker's stock is the box: descents through what the 12 mm tool cleared
        kr.maxRampAngleDeg = 2 + 1e-6;
        kr.helixMinDiameter = 3 * ops::kHelixMinFraction - 1e-6;
        const auto foundReal = invariants::check(invariants::CheckInput{*tp, real, tool, nullptr, &machine, kr});
        INFO(invariants::describe(foundReal));
        CHECK(foundReal.empty());
        std::printf("rest after a 12 mm tool that stopped at Z 12.5, %s: %zu moves, cut %.1f mm\n",
                    adaptive ? "adaptive2d" : "pocket2d", tp->moves.size(), tp->stats.cutLengthMm);
    }
}

TEST_CASE("rest with nothing left to cut: an empty toolpath and a warning", "[cam][rest]")
{
    // The earlier tool is this one: it left nothing this one can reach.
    Case c;
    c.tool = endMill(3);
    c.geom = geometryOn(part(), {upFace(part(), kFloor)});
    c.op = pocketOp(std::string(kPocketParams) + R"(,"restMachining":"tool","restToolDiameter":3})");
    auto tp = c.generate();
    REQUIRE(tp);
    CHECK(tp->moves.empty());
    REQUIRE_FALSE(tp->warnings.empty());
    CHECK_THAT(tp->warnings.back(), ContainsSubstring("nothing is left"));
    AdaptiveCase a;
    a.tool = endMill(3);
    a.geom = c.geom;
    a.op = adaptiveOp(std::string(kAdaptiveParams) + R"(,"restMachining":"tool","restToolDiameter":3})");
    auto ta = a.generate();
    REQUIRE(ta);
    CHECK(ta->moves.empty());
    REQUIRE_FALSE(ta->warnings.empty());
    CHECK_THAT(ta->warnings.back(), ContainsSubstring("nothing is left"));
}

TEST_CASE("rest parameters: refusals, and the defaults leave the type as it was", "[cam][rest]")
{
    Case c;
    c.tool = endMill(3);
    c.geom = geometryOn(part(), {upFace(part(), kFloor)});
    c.op = pocketOp(std::string(kPocketParams) + R"(,"restMachining":"tool"})");
    auto r = c.generate();
    REQUIRE_FALSE(r);
    CHECK(r.error().code == ErrorCode::InvalidArgument);
    CHECK_THAT(r.error().message, ContainsSubstring("Earlier tool diameter"));
    c.op = pocketOp(std::string(kPocketParams) +
                    R"(,"restMachining":"tool","restToolDiameter":6,"restToolCornerRadius":4})");
    r = c.generate();
    REQUIRE_FALSE(r);
    CHECK_THAT(r.error().message, ContainsSubstring("corner radius"));
    // "off" written out and "previous" without slices are the type without rest, byte for byte.
    c.op = pocketOp(std::string(kPocketParams) + "}");
    auto plain = c.generate();
    REQUIRE(plain);
    for (const char* extra : {R"(,"restMachining":"off","restToolDiameter":12})", R"(,"restMachining":"previous"})"}) {
        c.op = pocketOp(std::string(kPocketParams) + extra);
        auto same = c.generate();
        REQUIRE(same);
        CHECK(same->serialize() == plain->serialize());
    }
}

TEST_CASE("rest geometry: what a larger tool clears, and the stretches of a ring kept", "[cam][rest]")
{
    using geom2d::Pt;
    JobContext ctx;
    const auto rect = [](Nm x0, Nm y0, Nm x1, Nm y1) {
        geom2d::Path p;
        p.start = Pt{x0, y0};
        p.closed = true;
        for (const Pt& q : {Pt{x1, y0}, Pt{x1, y1}, Pt{x0, y1}, Pt{x0, y0}}) {
            p.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, q, {}, 0});
        }
        return geom2d::canonicalize(p);
    };
    const geom2d::Regions area{geom2d::Region{rect(0, 0, 40'000'000, 24'000'000), {}}};
    ops::rest::Params p;
    p.mode = ops::rest::Mode::Tool;
    p.toolRadius = 6'000'000;
    auto cleared = ops::rest::toolCleared(area, p, 0, ctx);
    REQUIRE(cleared);
    const auto in = [&](Nm x, Nm y) {
        return geom2d::locate(Pt{x, y}, *cleared) != geom2d::Where::Outside;
    };
    CHECK(in(20'000'000, 12'000'000));
    CHECK(in(20'000'000, 100'000));        // 0.1 mm from a straight wall: cut
    CHECK_FALSE(in(20'000'000, 10'000));   // 10 um from it: within the margin, so material
    CHECK_FALSE(in(1'000'000, 1'000'000)); // in the corner the 6 mm radius leaves
    CHECK(in(6'000'000, 100'000));
    // A bull nose of corner radius 2 reaches only its flat (4 mm) at the tip: 1 mm from a wall is material.
    p.toolCornerRadius = 2'000'000;
    auto bull = ops::rest::toolCleared(area, p, 0, ctx);
    REQUIRE(bull);
    CHECK(geom2d::locate(Pt{20'000'000, 1'000'000}, *bull) == geom2d::Where::Outside);
    CHECK(geom2d::locate(Pt{20'000'000, 2'100'000}, *bull) != geom2d::Where::Outside);

    // A 20 mm square ring and a zone round one corner: one open stretch through it, starting and ending outside.
    const geom2d::Path ring = rect(0, 0, 20'000'000, 20'000'000);
    const geom2d::Regions zone{geom2d::Region{rect(-1'000'000, -1'000'000, 3'000'000, 3'000'000), {}}};
    const auto kept = ops::rest::keptStretches(ring, zone);
    REQUIRE(kept.size() == 1);
    CHECK_FALSE(kept[0].closed);
    CHECK(geom2d::locate(kept[0].start, zone) == geom2d::Where::Outside);
    const double len = geom2d::length(kept[0]);
    CHECK(len > 6'000'000);
    CHECK(len < 6'000'000 + 2 * ops::rest::kSampleNm + 1000);
    // Every point inside: the ring itself; none: nothing.
    const geom2d::Regions all{geom2d::Region{rect(-1'000'000, -1'000'000, 21'000'000, 21'000'000), {}}};
    const auto whole = ops::rest::keptStretches(ring, all);
    REQUIRE(whole.size() == 1);
    CHECK(whole[0] == ring);
    const geom2d::Regions away{geom2d::Region{rect(30'000'000, 30'000'000, 31'000'000, 31'000'000), {}}};
    CHECK(ops::rest::keptStretches(ring, away).empty());
}
