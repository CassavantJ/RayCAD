// BP2 manifold block (PLAN.md 12.3): 6061-T6, 3.25 x 3.25 x 2.1 in, finished 3.00 x 3.00 x 2.000 in, on the Mazak
// MAZATROL Smooth (EIA/ISO) machine of the shipped library (12.3's suggested assignment). Modelled and programmed
// through the app's actions (bench_part.h); dimensions the plan does not give are chosen here and listed in
// docs/proving/parts.md.
//
// Model (inch, part frame: origin at the block's bottom front left corner, top at Z 2.000):
//   the block 3.00 x 3.00 x 2.000; an open step along the whole front edge, 0.50 wide and 0.5 deep (as the adaptive
//   review pack); a circular pocket 1.500 across and 0.75 deep centred at X 1.25, Y 1.75; four M6x1 tapped blind holes
//   (thread 0.5 deep, drilled 5.0 mm 0.65 deep) at X 0.375 and 2.625, Y 0.875 and 2.625; one 0.500 hole drilled 1.15
//   deep (31/64, 135 deg point) and reamed 1.00 deep at X 2.5, Y 1.75; on the bottom, two 3/8-16 UNC holes (thread
//   0.6 deep, drilled 5/16 0.8 deep) at X 0.75 and 2.25, Y 1.5. The engraved part number is machined, not modelled.
// Stock: 0.125 beyond the block on every side, 0.05 above and below (2.1 in all).
#include "../bench_part.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

namespace ray::bench {

namespace {

constexpr double S = in(3.0), H = in(2.0);
constexpr double kSkin = in(0.05), kMargin = in(0.125);
constexpr double kStepDepth = in(0.5), kStepWidth = in(0.5);
constexpr double kCircleDepth = in(0.75);
constexpr double kOutside1 = in(1.25);            // the outside's depth from the top in setup 1
constexpr double kOutside2 = in(0.75 + 0.02);     // and from the bottom in setup 2, 0.02 into setup 1's
constexpr double kDrillPoint = 2.356194490192345; // 135 deg in radians, the jobber drills' point

const char* const kMazak = "mazak-smooth";
const char* const kAl = "6061-T6";

std::string millHeights()
{
    return R"({"clearance":)" + num(in(1.0)) + R"(,"retract":)" + num(in(0.2)) + R"(,"feedPlane":)" + num(in(0.1)) +
           R"(,"top":0,"bottom":0})";
}

std::string drillHeights()
{
    return R"({"clearance":)" + num(in(1.0)) + R"(,"retract":)" + num(in(0.1)) + R"(,"feedPlane":)" + num(in(0.1)) +
           R"(,"top":0,"bottom":0})";
}

std::string contourHeights(double bottomMm)
{
    return R"({"clearance":)" + num(in(1.0)) + R"(,"retract":)" + num(in(0.2)) + R"(,"feedPlane":)" + num(in(0.1)) +
           R"(,"top":0,"bottom":)" + num(bottomMm) + "}";
}

bool near(double a, double b, double tol = 1e-6)
{
    return std::abs(a - b) < tol;
}

// A copy of a shipped tool with a new id, name and diameter (lengths kept), for a size the library does not ship.
lib::Tool resized(lib::Tool t, const std::string& id, const std::string& name, double diameterMm)
{
    t.id = ToolId{Uuid::fromString(id)};
    t.name = name;
    t.diameter = diameterMm;
    t.shankDiameter = diameterMm;
    t.comment = "Defined in the BP2 benchmark document (tests/benchmarks/parts/BP2): a copy of the shipped tool it "
                "was made from, with this diameter; its cutting data are that tool's presets, not checked against "
                "any table.";
    return t;
}

} // namespace

void buildBp2(Part& p)
{
    // ---------- Model ----------
    Sketch block(p);
    block.rect(0, 0, S, S);
    p.extrude(p.sketchOnXY(block), H, "new", false);
    const std::string top = p.datum(H);
    Sketch step(p);
    step.rect(in(-0.25), in(-0.25), in(3.25), kStepWidth);
    p.extrude(p.sketchOn(top, step), kStepDepth, "cut", true);
    Sketch circle(p);
    circle.circle(in(1.25), in(1.75), in(0.75));
    p.extrude(p.sketchOn(top, circle), kCircleDepth, "cut", true);
    const Vec2 m6[] = {{in(0.375), in(0.875)}, {in(2.625), in(0.875)}, {in(0.375), in(2.625)}, {in(2.625), in(2.625)}};
    Sketch m6Points(p);
    for (const Vec2& h : m6) {
        m6Points.point(h.x, h.y);
    }
    p.hole(R"({"sketch":")" + p.sketchOn(top, m6Points) + R"(","target":")" + p.body() +
           R"(","kind":"tapped","end":"blind","depth":)" + num(in(0.65)) + R"(,"bottom":"angle","tipAngle":)" +
           num(kDrillPoint) +
           R"(,"thread":{"designation":"M6x1","standard":"iso_metric_coarse","nominalDiameter":6,"pitch":1,)"
           R"("class":"6H","tapDrill":5,"depth":)" +
           num(in(0.5)) + "}}");
    const Vec2 reamed{in(2.5), in(1.75)};
    Sketch reamPoint(p);
    reamPoint.point(reamed.x, reamed.y);
    p.hole(R"({"sketch":")" + p.sketchOn(top, reamPoint) + R"(","target":")" + p.body() +
           R"(","kind":"simple","diameter":)" + num(in(0.5)) + R"(,"end":"blind","depth":)" + num(in(1.15)) +
           R"(,"bottom":"angle","tipAngle":)" + num(kDrillPoint) + "}");
    const Vec2 threads[] = {{in(0.75), in(1.5)}, {in(2.25), in(1.5)}};
    Sketch threadPoints(p);
    for (const Vec2& h : threads) {
        threadPoints.point(h.x, h.y);
    }
    // On the bottom: the sketch on the XY plane looks up, so the holes go along its normal (flip), into the block.
    p.hole(R"({"sketch":")" + p.sketchOnXY(threadPoints) + R"(","target":")" + p.body() +
           R"(","flip":true,"kind":"tapped","end":"blind","depth":)" + num(in(0.8)) +
           R"(,"bottom":"angle","tipAngle":)" + num(kDrillPoint) +
           R"(,"thread":{"designation":"3/8-16 UNC","standard":"unc","nominalDiameter":9.525,"tpi":16,)"
           R"("class":"2B","tapDrill":7.9375,"depth":)" +
           num(in(0.6)) + "}}");
    p.build();

    // ---------- Geometry picks ----------
    const auto outline = p.edges([](const kernel::CurveInfo& c) {
        if (c.type != kernel::CurveType::Line || !near(c.start.z, 0) || !near(c.end.z, 0)) {
            return false;
        }
        return (near(c.start.x, 0) && near(c.end.x, 0)) || (near(c.start.x, S) && near(c.end.x, S)) ||
               (near(c.start.y, 0) && near(c.end.y, 0)) || (near(c.start.y, S) && near(c.end.y, S));
    });
    REQUIRE(outline.size() == 4);
    const std::uint32_t stepFloor = p.planeFace({0, 0, 1}, {S / 2, kStepWidth / 2, H - kStepDepth}, 1e-3, "step floor");
    const std::uint32_t circleFloor =
        p.planeFace({0, 0, 1}, {in(1.25), in(1.75), H - kCircleDepth}, 1e-3, "circular pocket floor");
    const auto circleFloorEdge = p.edges([&](const kernel::CurveInfo& c) {
        return c.type == kernel::CurveType::Circle && near(c.center.z, H - kCircleDepth) &&
               near(c.radius, in(0.75), 1e-6);
    });
    REQUIRE(circleFloorEdge.size() == 1);
    const auto bore = [&](const Vec2& h, double diameter) {
        const auto c = p.faces([&](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Cylinder && near(s.origin.x, h.x, 1e-3) &&
                   near(s.origin.y, h.y, 1e-3) && near(s.radius, diameter / 2, 1e-6);
        });
        REQUIRE(c.size() == 1);
        return c.front();
    };
    std::vector<std::uint32_t> m6Bores, threadBores;
    for (const Vec2& h : m6) {
        m6Bores.push_back(bore(h, 5.0));
    }
    const std::uint32_t reamBore = bore(reamed, in(0.5));
    for (const Vec2& h : threads) {
        threadBores.push_back(bore(h, 7.9375));
    }
    const std::uint32_t bottomFace = p.planeFace({0, 0, -1}, {S / 2, S / 2, 0}, 1e-3, "block bottom");
    const std::uint32_t originVertex =
        p.vertex([](const Vec3& v) { return near(v.x, 0) && near(v.y, S) && near(v.z, 0); }, "bottom corner X0 Y3");

    // ---------- Tools (CAT40) ----------
    const lib::Tool drill3164 = resized(p.shippedTool("1/2 in HSS-Co jobber drill"), p.id('d', 1),
                                        "31/64 in HSS-Co jobber drill", in(31.0 / 64));
    lib::Tool reamer =
        resized(p.shippedTool("10 mm H7 carbide reamer"), p.id('d', 2), "1/2 in carbide reamer", in(0.5));
    // Chucking-reamer proportions: the 10 mm reamer's 26 mm flutes cannot reach the 1.00 in reamed depth.
    reamer.fluteLength = in(1.5);
    reamer.shoulderLength = in(1.5);
    reamer.overallLength = in(6.0);
    p.useShippedTool(1, "2 in 45 deg 4-insert face mill", "CAT40 shell mill arbour 3/4 in pilot, 50.8 mm gauge");
    p.useShippedTool(2, "3/4 in 3FL carbide flat end mill", "CAT40 end mill holder 3/4 in, 63.5 mm gauge");
    p.useShippedTool(3, "1/2 in 3FL carbide flat end mill", "CAT40 end mill holder 1/2 in, 63.5 mm gauge");
    p.useShippedTool(4, "1/2 in 90 deg carbide spot drill", "CAT40 ER32 collet chuck, 70 mm gauge");
    p.useShippedTool(5, "5 mm HSS-Co jobber drill", "CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge");
    p.useShippedTool(6, "M6x1 HSS-E spiral point tap", "CAT40 ER32 collet chuck, 70 mm gauge");
    p.useTool(7, drill3164, "CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge", true,
              "not shipped; a copy of the 1/2 in jobber drill at 31/64 in, with its presets");
    p.useTool(8, reamer, "CAT40 ER32 collet chuck, 70 mm gauge", true,
              "not shipped; a copy of the 10 mm H7 reamer at 1/2 in, with its presets");
    p.useShippedTool(9, "1/4 in 90 deg carbide spot drill", "CAT40 ER16 collet chuck, 70 mm gauge");
    p.useShippedTool(10, "5/16 in HSS-Co jobber drill", "CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge");
    p.useShippedTool(11, "6 mm single-profile 60 deg carbide thread mill", "CAT40 ER16 collet chuck, 70 mm gauge");
    p.embedLibrary({kMazak}, {kAl});
    p.note("The outside is roughed adaptively in both setups, the area bounded by the block's bottom edges (it has no "
           "floor face), and finished by a contour at full depth.");
    p.note("The 0.500 hole is drilled 31/64 to 1.15 in and reamed 1.00 in deep. The 31/64 drill and the 1/2 in "
           "reamer are not in the shipped library: they are defined in this document (Tools below).");
    p.note("The shipped Mazak definition does not list rigid tapping: the M6 taps need a floating (tension and "
           "compression) holder, and the posts warn so.");
    p.note("The part number BP2 is engraved 0.010 in deep with the 1/4 in spot drill (no engraving cutter is "
           "shipped), on the top between the step and the circular pocket.");
    p.note("The 3/8-16 threads are milled with the shipped 6 mm single-profile thread mill in two radial passes.");

    // ---------- Setup 1: top ----------
    const std::string box = R"({"type":"box","xNeg":)" + num(kMargin) + R"(,"xPos":)" + num(kMargin) + R"(,"yNeg":)" +
                            num(kMargin) + R"(,"yPos":)" + num(kMargin) + R"(,"zNeg":)" + num(kSkin) + R"(,"zPos":)" +
                            num(kSkin) + "}";
    const std::string s1 = p.setup("OP1", kMazak, kAl, 2001, "BP2 OP1 TOP", box,
                                   R"({"origin":{"mode":"stockCorner","corner":0},"workOffset":1})");
    const std::string mh = millHeights(), dh = drillHeights();
    {
        const std::string n = "Face top";
        p.op(s1, n, "face", 1,
             p.feeds(s1, n, 1, "face", "", in(1.5), kSkin, "stepover three quarters of the cutter; one pass"), mh, "",
             R"({"stepdown":)" + num(in(0.1)) + "}");
    }
    {
        const std::string n = "Rough outside, 1.25 deep";
        // The area outside the block's bottom outline (area bounded by edges), its floor 0.75 in above those edges:
        // 1.30 in from the stock top in three levels of 0.433 (0.58 D); 0.01 in left on the wall.
        p.op(s1, n, "adaptive2d", 2,
             p.feeds(s1, n, 2, "adaptive2d", "rough", in(0.75) * 0.15, in(1.3) / 3,
                     "load 15 % of D, three levels of 0.58 D, entered from outside the stock"),
             mh, p.refs(kernel::SubKind::Edge, outline),
             R"({"area":"outside","bottomOffset":)" + num(H - kOutside1) + R"(,"stepover":15,"stepdown":)" +
                 num(in(0.45)) + R"(,"stockToLeaveWall":)" + num(in(0.01)) + "}");
    }
    {
        const std::string n = "Finish outside, 1.25 deep";
        p.op(s1, n, "contour2d", 2,
             p.feeds(s1, n, 2, "contour2d", "finish", in(0.05), in(1.3),
                     "finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.07 D) to keep chip thinning low"),
             contourHeights(H - kOutside1), p.refs(kernel::SubKind::Edge, outline),
             R"({"side":"outside","direction":"climb","compensation":"computer","leadType":"arc"})");
    }
    {
        const std::string n = "Open step";
        p.op(s1, n, "adaptive2d", 3,
             p.feeds(s1, n, 3, "adaptive2d", "rough", in(0.5) * 0.15, in(0.55) / 2,
                     "load 15 % of D, two levels of 0.55 D"),
             mh, p.faceRef(stepFloor), R"({"stepover":15,"stepdown":)" + num(in(0.3)) + "}");
    }
    {
        const std::string n = "Rough circular pocket";
        p.op(s1, n, "adaptive2d", 3,
             p.feeds(s1, n, 3, "adaptive2d", "rough", in(0.5) * 0.15, in(0.8) / 3,
                     "load 15 % of D, three levels of 0.53 D, helix entry"),
             mh, p.faceRef(circleFloor),
             R"({"stepover":15,"stepdown":)" + num(in(0.3)) + R"(,"stockToLeaveWall":)" + num(in(0.01)) +
                 R"(,"entry":"helix"})");
    }
    {
        const std::string n = "Finish circular pocket wall";
        p.op(s1, n, "contour2d", 3,
             p.feeds(s1, n, 3, "contour2d", "finish", in(0.05), in(0.8),
                     "finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.1 D) to keep chip thinning low"),
             mh, p.ref(kernel::SubKind::Edge, circleFloorEdge.front()),
             R"({"side":"inside","direction":"climb","compensation":"computer","leadType":"arc"})");
    }
    std::vector<std::uint32_t> topBores = m6Bores;
    topBores.push_back(reamBore);
    {
        const std::string n = "Spot drill";
        p.op(s1, n, "drill", 4, p.feeds(s1, n, 4, "drill", "spot", 0, 0, "spot preset; 0.27 in spot"), dh,
             p.refs(kernel::SubKind::Face, topBores), R"({"cycle":"spot","spotDiameter":)" + num(in(0.27)) + "}");
    }
    {
        const std::string n = "Drill 5.0 mm for M6";
        p.op(s1, n, "drill", 5, p.feeds(s1, n, 5, "drill", "drill", 0, 0, "drill preset; pecks of 1 D"), dh,
             p.refs(kernel::SubKind::Face, m6Bores), R"({"cycle":"peck","peck":5})");
    }
    {
        const std::string n = "Tap M6x1";
        p.op(s1, n, "drill", 6, p.feeds(s1, n, 6, "drill", "tap", 0, 0, "tap preset; feed = pitch x rpm"), dh,
             p.refs(kernel::SubKind::Face, m6Bores), R"({"cycle":"tap"})");
    }
    {
        const std::string n = "Drill 31/64 for ream";
        p.op(s1, n, "drill", 7, p.feeds(s1, n, 7, "drill", "drill", 0, 0, "drill preset; pecks of 1 D"), dh,
             p.faceRef(reamBore), R"({"cycle":"peck","peck":)" + num(in(0.5)) + "}");
    }
    {
        const std::string n = "Ream 0.500";
        // The reamed length is 1.00 of the 1.15 drilled: the reamer stops 0.15 above the drill's full diameter.
        p.op(s1, n, "drill", 8, p.feeds(s1, n, 8, "drill", "ream", 0, 0, "ream preset"), dh, p.faceRef(reamBore),
             R"({"cycle":"ream","depthFrom":"value","depth":)" + num(in(1.0)) + "}");
    }
    {
        const std::string n = "Engrave part number";
        // On the top face between the step and the circular pocket; the WCS has Z 0 at the stock's top, so the
        // finished top is at -0.05 in.
        const double plane = -kSkin;
        p.op(s1, n, "engrave", 9, p.feeds(s1, n, 9, "engrave", "spot", 0, 0, "spot preset; 0.010 in deep"),
             R"({"clearance":)" + num(in(1.0)) + R"(,"retract":)" + num(in(0.2)) + R"(,"feedPlane":)" +
                 num(plane + in(0.05)) + R"(,"top":)" + num(plane) + R"(,"bottom":)" + num(plane) + "}",
             "",
             R"({"depth":)" + num(in(0.01)) + R"(,"text":"BP2","textHeight":)" + num(in(0.15)) + R"(,"textX":)" +
                 num(kMargin + in(0.65)) + R"(,"textY":)" + num(kMargin + in(0.62)) + "}");
    }

    // ---------- Setup 2: flipped onto the finished square, X0 Y0 Z0 on a machined corner ----------
    const std::string s2 =
        p.setup("OP2", kMazak, kAl, 2002, "BP2 OP2 FLIPPED - X0 Y0 Z0 ON MACHINED CORNER",
                R"({"type":"fromSetup","setup":")" + s1 + R"("})",
                R"({"zFace":)" + p.faceRef(bottomFace) + R"(,"origin":{"mode":"modelPoint"},"originVertex":)" +
                    p.ref(kernel::SubKind::Vertex, originVertex) + R"(,"workOffset":2})");
    {
        const std::string n = "Face to 2.000";
        p.op(s2, n, "face", 1,
             p.feeds(s2, n, 1, "face", "", in(1.5), kSkin, "stepover three quarters of the cutter; one pass"), mh, "",
             R"({"stepdown":)" + num(in(0.1)) + "}");
    }
    {
        const std::string n = "Rough outside, remaining 0.75";
        // The same edges, now on top: the floor 0.77 in below them (0.02 into setup 1's wall); with the stock carried
        // from setup 1 only the ring it left is cut. 0.82 in from the stock top in two levels of 0.41 (0.55 D).
        p.op(s2, n, "adaptive2d", 2,
             p.feeds(s2, n, 2, "adaptive2d", "rough", in(0.75) * 0.15, in(0.82) / 2,
                     "load 15 % of D, two levels of 0.55 D, entered from outside the stock"),
             mh, p.refs(kernel::SubKind::Edge, outline),
             R"({"area":"outside","bottomOffset":)" + num(-kOutside2) + R"(,"stepover":15,"stepdown":)" +
                 num(in(0.42)) + R"(,"stockToLeaveWall":)" + num(in(0.01)) + "}");
    }
    {
        const std::string n = "Finish outside, remaining 0.75";
        p.op(s2, n, "contour2d", 2,
             p.feeds(s2, n, 2, "contour2d", "finish", in(0.05), in(0.82),
                     "finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.07 D) to keep chip thinning low"),
             contourHeights(-kOutside2), p.refs(kernel::SubKind::Edge, outline),
             R"({"side":"outside","direction":"climb","compensation":"computer","leadType":"arc"})");
    }
    {
        const std::string n = "Spot 3/8-16";
        p.op(s2, n, "drill", 4, p.feeds(s2, n, 4, "drill", "spot", 0, 0, "spot preset; 0.40 in spot (edge break)"), dh,
             p.refs(kernel::SubKind::Face, threadBores), R"({"cycle":"spot","spotDiameter":)" + num(in(0.4)) + "}");
    }
    {
        const std::string n = "Drill 5/16 for 3/8-16";
        p.op(s2, n, "drill", 10, p.feeds(s2, n, 10, "drill", "drill", 0, 0, "drill preset; pecks of 1 D"), dh,
             p.refs(kernel::SubKind::Face, threadBores), R"({"cycle":"peck","peck":)" + num(in(0.3)) + "}");
    }
    {
        const std::string n = "Thread mill 3/8-16";
        p.op(s2, n, "threadmill", 11,
             p.feeds(s2, n, 11, "threadmill", "thread", 0, 0, "thread preset; two radial passes"), mh,
             p.refs(kernel::SubKind::Face, threadBores),
             R"({"location":"internal","form":"single","radialPasses":2,"direction":"climb"})");
    }
}

} // namespace ray::bench
