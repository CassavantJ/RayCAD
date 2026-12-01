// The product's G-code reader (src/gcode, feature gap 9): small programs and what each must read as.
#include <ray_gcode/reader.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace ray;
using namespace ray::gcode;
using Catch::Approx;

namespace {

Program readOk(std::string_view text, ReadOptions options = {})
{
    auto r = gcode::read(text, options);
    REQUIRE(r.has_value());
    return std::move(*r);
}

bool hasIssue(const Program& p, std::uint32_t line, Severity s, std::string_view part)
{
    for (const Issue& i : p.issues)
        if (i.line == line && i.severity == s && i.message.find(part) != std::string::npos)
            return true;
    return false;
}

void checkPoint(const Vec3& v, double x, double y, double z)
{
    CHECK(v.x == Approx(x).margin(1e-9));
    CHECK(v.y == Approx(y).margin(1e-9));
    CHECK(v.z == Approx(z).margin(1e-9));
}

} // namespace

TEST_CASE("Straight moves, absolute and incremental, mm and inch", "[gcode]")
{
    const Program p = readOk("G21 G90\nG0 X10. Y20. Z5.\nG1 Z-1. F100.\nG91 X5.\nG90 G20\nG0 X1.\nM30\n");
    REQUIRE(p.motions.size() == 4);
    CHECK(p.motions[0].kind == MotionKind::Rapid);
    checkPoint(p.motions[0].to, 10, 20, 5);
    CHECK(p.motions[1].kind == MotionKind::Linear);
    CHECK(p.motions[1].feed == Approx(100));
    CHECK(p.motions[1].seconds == Approx(6.0 / 100 * 60));
    checkPoint(p.motions[2].to, 15, 20, -1);
    checkPoint(p.motions[3].to, 25.4, 20, -1);
    CHECK(p.summary.units == Units::Mm);
    CHECK(p.summary.unitsGiven);
    CHECK(p.lineFirstMotion[1] == 0);
    CHECK(p.lineFirstMotion[0] == kNoMotion);
    CHECK(p.summary.limits.min.z == Approx(-1));
    CHECK(p.summary.limits.max.x == Approx(25.4));
    CHECK(p.summary.errors == 0);
}

TEST_CASE("Arcs: I J K and R, the three planes, full circles and helices", "[gcode]")
{
    SECTION("G17 quarter circle by IJ and by R")
    {
        const Program p = readOk("G21 G17 G90\nG0 X10. Y0. Z0.\nG3 X0. Y10. I-10. J0. F200.\nG2 X10. Y0. R10.\nM30\n");
        REQUIRE(p.motions.size() == 3);
        CHECK(p.motions[1].kind == MotionKind::ArcCCW);
        checkPoint(p.motions[1].centre, 0, 0, 0);
        CHECK(p.motions[2].kind == MotionKind::ArcCW);
        checkPoint(p.motions[2].centre, 0, 0, 0);
        // A quarter of a 10 mm circle at 200 mm/min.
        CHECK(p.motions[1].seconds == Approx(3.14159265358979 * 5 / 200 * 60).epsilon(1e-9));
        CHECK(p.summary.limits.max.y == Approx(10));
    }
    SECTION("Negative R is the long way round")
    {
        const Program p = readOk("G21 G17\nG0 X10. Y0. Z0.\nG2 X0. Y10. R-10. F100.\nM30\n");
        REQUIRE(p.motions.size() == 2);
        checkPoint(p.motions[1].centre, 0, 0, 0);
        // 270 degrees clockwise from (10, 0) to (0, 10) passes (0, -10) and (-10, 0).
        CHECK(p.summary.limits.min.y == Approx(-10));
        CHECK(p.summary.limits.min.x == Approx(-10));
    }
    SECTION("Full circle with I alone, helical")
    {
        const Program p = readOk("G21 G17\nG0 X5. Y0. Z0.\nG2 X5. Y0. Z-2. I-5. F100.\nM30\n");
        REQUIRE(p.motions.size() == 2);
        checkPoint(p.motions[1].centre, 0, 0, 0);
        CHECK(p.summary.limits.min.x == Approx(-5));
        CHECK(p.summary.cutLengthMm == Approx(std::sqrt(std::pow(2 * 3.14159265358979 * 5, 2) + 4)));
    }
    SECTION("G18 and G19 use K and the other centre word")
    {
        const Program p =
            readOk("G21\nG0 X0. Y0. Z10.\nG18 G2 X10. Z0. I10. K0. F100.\nG19 G3 Y10. Z10. J0. K10.\nM30\n");
        REQUIRE(p.motions.size() == 3);
        CHECK(p.motions[1].plane == Plane::ZX);
        checkPoint(p.motions[1].centre, 10, 0, 10);
        CHECK(p.motions[2].plane == Plane::YZ);
        checkPoint(p.motions[2].centre, 10, 0, 10);
    }
    SECTION("A radius that does not match is a warning")
    {
        const Program p = readOk("G21\nG0 X10. Y0. Z0.\nG3 X0. Y10.5 I-10. J0. F100.\nM30\n");
        CHECK(hasIssue(p, 2, Severity::Warning, "radius"));
    }
}

TEST_CASE("Canned cycles expand as the control runs them", "[gcode]")
{
    SECTION("G81 with G99 then G98")
    {
        const Program p = readOk("G21 G90\nG0 X0. Y0. Z50.\nG99 G81 X10. Y0. Z-5. R2. F100.\nG98 X20.\nG80\nM30\n");
        // Hole 1: XY rapid, down to R, feed to Z, rapid to R (G99). Hole 2: XY at R, feed, rapid to the initial 50.
        REQUIRE(p.motions.size() == 1 + 4 + 3);
        checkPoint(p.motions[1].to, 10, 0, 50);
        checkPoint(p.motions[2].to, 10, 0, 2);
        CHECK(p.motions[3].kind == MotionKind::Linear);
        checkPoint(p.motions[3].to, 10, 0, -5);
        checkPoint(p.motions[4].to, 10, 0, 2);
        checkPoint(p.motions[7].to, 20, 0, 50);
        CHECK(p.motions[3].cycle);
    }
    SECTION("G83 pecks back to R and re-enters")
    {
        ReadOptions o;
        o.peckClearanceMm = 0.5;
        const Program p = readOk("G21\nG0 X0. Y0. Z10.\nG98 G83 Z-6. R1. Q3. F100.\nG80\nM30\n", o);
        // R = 1, pecks to -2, -5, -6.
        std::vector<double> feeds;
        for (const Motion& m : p.motions)
            if (m.kind == MotionKind::Linear)
                feeds.push_back(m.to.z);
        REQUIRE(feeds.size() == 3);
        CHECK(feeds[0] == Approx(-2));
        CHECK(feeds[1] == Approx(-5));
        CHECK(feeds[2] == Approx(-6));
        checkPoint(p.motions.back().to, 0, 0, 10);
    }
    SECTION("G84 feeds out; G91 R and Z are measured from the initial level and R")
    {
        const Program p = readOk("G21\nG0 X0. Y0. Z10.\nG91 G98 G84 Z-8. R-8. F125.\nG90 G80\nM30\n");
        // R = 10 - 8 = 2, Z = 2 - 8 = -6.
        bool feedOut = false;
        for (const Motion& m : p.motions)
            if (m.kind == MotionKind::Linear && m.from.z == Approx(-6) && m.to.z == Approx(2))
                feedOut = true;
        CHECK(feedOut);
    }
    SECTION("G76 shifts along +X and says so; K repeats in G91")
    {
        const Program p = readOk("G21\nG0 X0. Y0. Z10.\nG98 G76 Z-5. R1. Q0.2 P500 F50.\nG91 X10. K2\nG90 G80\nM30\n");
        CHECK(hasIssue(p, 2, Severity::Note, "+X"));
        double maxX = 0;
        for (const Motion& m : p.motions)
            maxX = std::max(maxX, m.to.x);
        CHECK(maxX == Approx(20.2));
    }
    SECTION("Fanuc G87 back bore starts below and cuts upward")
    {
        const Program p = readOk("G21\nG0 X0. Y0. Z20.\nG98 G87 Z-2. R-12. Q0.5 F80.\nG80\nM30\n");
        bool upward = false;
        for (const Motion& m : p.motions)
            if (m.kind == MotionKind::Linear && m.from.z == Approx(-12) && m.to.z == Approx(-2))
                upward = true;
        CHECK(upward);
        checkPoint(p.motions.back().to, 0, 0, 20);
    }
    SECTION("Haas G77 is the back bore; FanucLike rejects it")
    {
        ReadOptions haas;
        haas.dialect = Dialect::Haas;
        const Program h = readOk("G20\nG0 X0. Y0. Z1.\nG98 G77 Z-0.1 R-0.5 Q0.02 F4.\nG80\nM30\n", haas);
        CHECK(h.summary.errors == 0);
        const Program f = readOk("G20\nG0 X0. Y0. Z1.\nG98 G77 Z-0.1 R-0.5 Q0.02 F4.\nG80\nM30\n");
        CHECK(hasIssue(f, 2, Severity::Error, "G77"));
    }
}

TEST_CASE("Unknown words never move the tool, and are listed", "[gcode]")
{
    const Program p = readOk("G21\nG0 X0. Y0. Z5.\nG12 I5. F100.\nG1 X10. A90. F100.\nM123\n#1=5\nG1 X1. F100.\nM30\n");
    REQUIRE(p.motions.size() == 2);
    checkPoint(p.motions[1].to, 1, 0, 5);
    CHECK(hasIssue(p, 2, Severity::Error, "G12"));
    CHECK(hasIssue(p, 3, Severity::Error, "A word"));
    CHECK(hasIssue(p, 4, Severity::Warning, "M123"));
    CHECK(hasIssue(p, 5, Severity::Error, "Macro"));
    CHECK(p.summary.unrecognisedLines == std::vector<std::uint32_t>{2, 3, 4, 5});
}

TEST_CASE("Positions not known are drawn at the next known value", "[gcode]")
{
    const Program p = readOk("G20\nG91 G28 Z0.\nG90 G0 G54 X1. Y2.\nG43 H1 Z1.\nM30\n");
    REQUIRE(p.motions.size() == 2);
    checkPoint(p.motions[0].to, 25.4, 50.8, 25.4); // Z unknown after G28: drawn at the next Z, 1 in
    CHECK(hasIssue(p, 1, Severity::Note, "G28"));
    CHECK(p.summary.workOffsets == std::vector<std::string>{"G54"});
}

TEST_CASE("Tools, spindle, dwell, block delete, comments and the estimate", "[gcode]")
{
    ReadOptions o;
    o.rapidMmPerMin = 6000;
    o.toolChangeSeconds = 4;
    const Program p =
        readOk("%\nO1000 (TEST)\nN10 G21 G90 G94 (MM)\nT3 M6\nT5\nG0 X0. Y0. Z10.\nG1 Z0. F60. ; no spindle\n"
               "S1000 M3\nG4 P1500\n/G1 X10.\nM6\nG4 P2.\nM30\n%\n",
               o);
    CHECK(p.summary.tools == std::vector<int>{3, 5});
    CHECK(p.summary.toolChanges == 2);
    CHECK(p.summary.toolChangeSeconds == Approx(8));
    CHECK(hasIssue(p, 6, Severity::Warning, "spindle"));
    CHECK(p.summary.dwellSeconds == Approx(3.5));
    CHECK(hasIssue(p, 9, Severity::Note, "Block delete"));
    // The only rapid is the first move, whose start is not known: it is drawn from its own end, with no length.
    CHECK(p.summary.rapidSeconds == Approx(0));
    CHECK(p.summary.feedSeconds == Approx(10.0 + 10.0)); // 10 mm at 60 mm/min, twice
}

TEST_CASE("Subprograms in the same file are expanded; others are reported", "[gcode]")
{
    const Program p = readOk("O1\nG21 G90\nG0 X0. Y0. Z5.\nM98 P1000 L2\nM98 P2000\nM30\nO1000\nG91 G0 X1.\nM99\n");
    // Two calls of O1000 move X by 1 each.
    REQUIRE(p.motions.size() == 3);
    checkPoint(p.motions[2].to, 2, 0, 5);
    CHECK(p.motions[1].line == 7);
    CHECK(hasIssue(p, 4, Severity::Error, "O2000"));
}

TEST_CASE("A number without a decimal point is read as written, with a warning", "[gcode]")
{
    const Program p = readOk("G21\nG0 X100 Y0 Z0\nM30\n");
    checkPoint(p.motions[0].to, 100, 0, 0);
    CHECK(hasIssue(p, 1, Severity::Warning, "decimal point"));
    ReadOptions o;
    o.integerAsLeastIncrement = true;
    const Program q = readOk("G21\nG0 X100 Y0 Z0\nM30\n", o);
    checkPoint(q.motions[0].to, 0.1, 0, 0);
}

TEST_CASE("Line starts match the reader's lines", "[gcode]")
{
    CHECK(lineStarts("a\r\nb\rc\n") == std::vector<std::size_t>{0, 3, 5});
    const Program p = readOk("G21\r\nG0 X1. Y0. Z0.\rM30\n");
    CHECK(p.lineFirstMotion.size() == 3);
    CHECK(p.lineFirstMotion[1] == 0);
}
