// Feature B14: the posted program's cutter compensation as the simulation applies it (ray_api/cam_verify_post.h).
#include <ray_api/cam_verify_post.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>

using namespace ray;
using Catch::Approx;

TEST_CASE("cutter compensation of a read program: G41 left, G42 right, arcs, the corner joined", "[api][verifypost]")
{
    gcode::ReadOptions o;
    o.defaultUnits = gcode::Units::Mm;
    // A square side and a corner, compensated left by 2 mm (5 mm tool radius would be 2.5: here 2).
    auto read =
        gcode::read("G21 G90 G17\nG0 X0. Y-10. Z0.\nG41 D1 G1 X0. Y0. F100.\nX10.\nY10.\nG40 X10. Y20.\nM30\n", o);
    REQUIRE(read);
    REQUIRE(read->motions.size() == 5);
    CHECK(read->motions[1].comp == 1);
    CHECK(read->motions[1].dRegister == 1);
    CHECK(read->motions[4].comp == 0);
    const auto c = api::cam_verify_post::compensated(read->motions, 2.0);
    // Switched on along +Y: left of travel is -X, so the move ends at (-2, 0).
    CHECK(c[1].to.x == Approx(-2));
    CHECK(c[1].to.y == Approx(0));
    // Then along +X: left is +Y; the outside corner from (-2, 0) to (0, 2) is joined; the inside corner before the
    // turn up X10 stops both offset lines where they cross, at (8, 2), as a control does (no overcut).
    bool along = false, up = false;
    for (const gcode::Motion& m : c) {
        if (m.from.x == Approx(0) && m.from.y == Approx(2) && m.to.x == Approx(8) && m.to.y == Approx(2))
            along = true;
        if (m.from.x == Approx(8) && m.from.y == Approx(2) && m.to.x == Approx(8) && m.to.y == Approx(10))
            up = true;
        CHECK(m.to.x <= 10.0 + 1e-9); // never past the wall X10 less the radius on the right
    }
    CHECK(along);
    CHECK(up);
    // A counter-clockwise arc with G41 (left is inside): its radius shrinks by the tool's.
    auto arc = gcode::read("G21 G90 G17\nG0 X10. Y0. Z0.\nG41 D1 G1 X10. Y0. F100.\nG3 X0. Y10. I-10. J0.\nM30\n", o);
    REQUIRE(arc);
    const auto ca = api::cam_verify_post::compensated(arc->motions, 1.0);
    const gcode::Motion& last = ca.back();
    CHECK(last.kind == gcode::MotionKind::ArcCCW);
    CHECK(std::hypot(last.to.x, last.to.y) == Approx(9.0));
}
