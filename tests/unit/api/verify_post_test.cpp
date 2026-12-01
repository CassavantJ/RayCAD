// Feature B14: how a control runs a toolpath, as the posted-program check and its simulation model it
// (ray_api/cam_control_motion.h): cutter compensation G41/G42 with each corner style, and dogleg rapids.
#include <ray_api/cam_control_motion.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ray;
using namespace ray::api::cam_control;
using Catch::Approx;

namespace {

cam::Move line(double x, double y, std::uint8_t comp, cam::MoveKind kind = cam::MoveKind::Linear)
{
    cam::Move m{};
    m.kind = kind;
    m.role = cam::MoveRole::Cut;
    m.plane = cam::ArcPlane::XY;
    m.compensation = comp;
    m.feedMicronPerMin = kind == cam::MoveKind::Rapid ? 0 : 500'000;
    m.x = toNm(x);
    m.y = toNm(y);
    return m;
}

cam::Move arc(double x, double y, double cx, double cy, bool ccw, std::uint8_t comp)
{
    cam::Move m = line(x, y, comp, ccw ? cam::MoveKind::ArcCCW : cam::MoveKind::ArcCW);
    m.i = toNm(cx);
    m.j = toNm(cy);
    return m;
}

cam::Toolpath pathOf(double sx, double sy, std::vector<cam::Move> moves)
{
    cam::Toolpath tp;
    tp.startX = toNm(sx);
    tp.startY = toNm(sy);
    tp.moves = std::move(moves);
    return tp;
}

bool at(const cam::Move& m, double x, double y)
{
    return std::abs(toMm(m.x) - x) < 1e-6 && std::abs(toMm(m.y) - y) < 1e-6;
}

} // namespace

TEST_CASE("cutter compensation: start-up, inside corners, outside corners in each style, arcs", "[api][verifypost]")
{
    const double r = 2;
    // Counter-clockwise round a 10 mm square from (0, -5): up to (0, 0) switching G42 on (right of travel, outside),
    // then the square, then G40 out.
    const auto square = [](std::uint8_t comp) {
        return pathOf(0, -5,
                      {line(0, 0, comp), line(10, 0, comp), line(10, 10, comp), line(0, 10, comp), line(0, 0, comp),
                       line(-5, 0, 0)});
    };
    SECTION("start-up type A: the switching move ends beside the next move's start")
    {
        const cam::Toolpath c = compensate(square(2), r, CornerStyle::Fanuc);
        // The next move runs along +X; right of it is -Y.
        CHECK(at(c.moves[0], 0, -2));
    }
    SECTION("outside corners, FANUC style: a turn of 90 degrees meets where the shifted lines cross")
    {
        const cam::Toolpath c = compensate(square(2), r, CornerStyle::Fanuc);
        REQUIRE(c.moves.size() == 6); // no moves added
        CHECK(at(c.moves[1], 12, -2));
        CHECK(at(c.moves[2], 12, 12));
        CHECK(at(c.moves[3], -2, 12));
        CHECK(at(c.moves[5], -5, 0)); // switched off: the programmed end
    }
    SECTION("outside corners, arc style: an arc of the tool's radius about the corner")
    {
        const cam::Toolpath c = compensate(square(2), r, CornerStyle::Arc);
        // Each of the three corners after the start-up gets an arc: 6 moves + 3.
        REQUIRE(c.moves.size() == 9);
        CHECK(at(c.moves[1], 10, -2));
        CHECK(c.moves[2].kind == cam::MoveKind::ArcCCW); // G42 goes round an outside corner counter-clockwise
        CHECK(at(c.moves[2], 12, 0));
        CHECK(toMm(c.moves[2].i) == Approx(10));
        CHECK(toMm(c.moves[2].j) == Approx(0));
    }
    SECTION("inside corners: both moves stop where their shifted lines cross")
    {
        const cam::Toolpath c = compensate(square(1), r, CornerStyle::Arc); // G41: left of travel, inside
        REQUIRE(c.moves.size() == 6);
        CHECK(at(c.moves[0], 0, 2));
        CHECK(at(c.moves[1], 8, 2));
        CHECK(at(c.moves[2], 8, 8));
        CHECK(at(c.moves[3], 2, 8));
    }
    SECTION("a sharp outside corner, FANUC style: on by the radius along each move, joined straight")
    {
        // Along +X to (10, 0), then back at 135 degrees to (0, 10): with G42 the corner is outside and sharp.
        const cam::Toolpath c =
            compensate(pathOf(-5, 0, {line(0, 0, 2), line(10, 0, 2), line(0, 10, 2)}), r, CornerStyle::Fanuc);
        REQUIRE(c.moves.size() == 6);
        CHECK(at(c.moves[1], 10, -2));
        CHECK(at(c.moves[2], 12, -2)); // on along +X by the radius
        const double s = std::sqrt(0.5);
        // The second line's shifted start (right of the direction (-s, s) is (s, s)) less the radius along it.
        CHECK(at(c.moves[3], 10 + 2 * s + 2 * s, 2 * s - 2 * s));
        CHECK(at(c.moves[4], 10 + 2 * s, 2 * s));
    }
    SECTION("arcs keep their centre and change their radius; left of a counter-clockwise arc is inside")
    {
        const cam::Toolpath c = compensate(pathOf(10, -5, {line(10, 0, 1), arc(0, 10, 0, 0, true, 1), line(-5, 10, 0)}),
                                           1.0, CornerStyle::Fanuc);
        const cam::Move& a = c.moves[1];
        CHECK(a.kind == cam::MoveKind::ArcCCW);
        CHECK(std::hypot(toMm(a.x), toMm(a.y)) == Approx(9.0));
        CHECK(at(c.moves[0], 9, 0)); // the start-up ends where the shifted arc starts
    }
    SECTION("nothing to do")
    {
        const cam::Toolpath plain = square(0);
        CHECK(compensate(plain, r, CornerStyle::Fanuc).moves.size() == plain.moves.size());
        CHECK(compensate(square(2), 0, CornerStyle::Fanuc).moves[1].x == toNm(10));
    }
    CHECK(cornerStyleOf("generic-iso") == CornerStyle::Arc);
    CHECK(cornerStyleOf("fanuc") == CornerStyle::Fanuc);
    CHECK(cornerStyleOf("haas-ngc") == CornerStyle::Fanuc);
    CHECK(cornerStyleOf("mazak-smooth") == CornerStyle::Fanuc);
}

TEST_CASE("rapids: dogleg at each axis's rate, or straight", "[api][verifypost]")
{
    lib::MachineDef m;
    bool known = true;
    CHECK(rapidModeOf(m, &known) == RapidMode::Dogleg);
    CHECK_FALSE(known);
    m.rapidMode = "straight";
    CHECK(rapidModeOf(m, &known) == RapidMode::Straight);
    CHECK(known);
    // No rates known: all axes alike, so a move of (10, 5, 0) bends at (5, 5).
    auto p = rapidPath({0, 0, 0}, {10, 5, 0}, m, RapidMode::Dogleg);
    REQUIRE(p.size() == 3);
    CHECK(p[1][0] == Approx(5));
    CHECK(p[1][1] == Approx(5));
    // Z twice as fast as X: a move of (10, 0, -10) bends where Z arrives, at X 5.
    m.axes = {lib::AxisDef{'X', 0, 0, 10000, 0, 0}, lib::AxisDef{'Z', 0, 0, 20000, 0, 0}};
    p = rapidPath({0, 0, 0}, {10, 0, -10}, m, RapidMode::Dogleg);
    REQUIRE(p.size() == 3);
    CHECK(p[1][0] == Approx(5));
    CHECK(p[1][2] == Approx(-10));
    CHECK(rapidPath({0, 0, 0}, {10, 0, -10}, m, RapidMode::Straight).size() == 2);
    // A toolpath's rapids split at their bends; feeds untouched.
    cam::Toolpath tp = pathOf(0, 0, {line(10, 5, 0, cam::MoveKind::Rapid), line(20, 5, 0)});
    m.axes.clear();
    const cam::Toolpath e = expandRapids(tp, m, RapidMode::Dogleg);
    REQUIRE(e.moves.size() == 3);
    CHECK(at(e.moves[0], 5, 5));
    CHECK(at(e.moves[1], 10, 5));
    CHECK(expandRapids(tp, m, RapidMode::Straight).moves.size() == 2);
}
