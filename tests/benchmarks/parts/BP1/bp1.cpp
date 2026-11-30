// BP1 fixture plate (PLAN.md 12.3): 6061-T6, saw-cut 6.25 x 4.25 x 0.75 in, finished 6.00 x 4.00 x 0.625 in, on the
// Haas NGC style machine of the shipped library (12.3's suggested assignment). Modelled and programmed through the
// app's actions (bench_part.h); dimensions the plan does not give are chosen here and listed in docs/proving/parts.md.
//
// Model (inch, part frame: origin at the plate's bottom front left corner, top at Z 0.625):
//   the plate 6.00 x 4.00 x 0.625; two closed pockets 2.00 x 1.50 with 0.25 corner radii, 0.375 deep, centred at
//   X 1.75 and 4.25, Y 2.00 (as the adaptive review pack, docs/reports/adaptive.md); four 1/4-20 UNC tapped through
//   holes (hole feature, drilled #7) at X 2.5 and 3.5, Y 0.5 and 3.5; four 0.266 through holes with 0.44 x 0.26
//   counterbores at X 0.5 and 5.5, Y 0.5 and 3.5. The 0.02 edge chamfers are machined but not modelled.
// Stock: 0.125 beyond the plate on every side, 0.03 above its top and 0.095 below its bottom (0.75 in all), so the
//   holes and the perimeter of setup 1 end inside the stock's bottom skin, which setup 2 faces off.
#include "../bench_part.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

namespace ray::bench {

namespace {

constexpr double L = in(6.0), W = in(4.0), T = in(0.625);
constexpr double kTopSkin = in(0.03), kBottomSkin = in(0.095), kMargin = in(0.125);
constexpr double kPocketDepth = in(0.375);
constexpr double kCboreDepth = in(0.26);

const char* const kHaas = "haas-ngc";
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

bool near(double a, double b, double tol = 1e-6)
{
    return std::abs(a - b) < tol;
}

} // namespace

void buildBp1(Part& p)
{
    // ---------- Model ----------
    Sketch plate(p);
    plate.rect(0, 0, L, W);
    p.extrude(p.sketchOnXY(plate), T, "new", false);
    const std::string top = p.datum(T);
    Sketch pockets(p);
    pockets.roundedRect(in(0.75), in(1.25), in(2.75), in(2.75), in(0.25));
    pockets.roundedRect(in(3.25), in(1.25), in(5.25), in(2.75), in(0.25));
    p.extrude(p.sketchOn(top, pockets), kPocketDepth, "cut", true);
    const Vec2 tapped[] = {{in(2.5), in(0.5)}, {in(3.5), in(0.5)}, {in(2.5), in(3.5)}, {in(3.5), in(3.5)}};
    Sketch tappedPoints(p);
    for (const Vec2& h : tapped) {
        tappedPoints.point(h.x, h.y);
    }
    p.hole(R"({"sketch":")" + p.sketchOn(top, tappedPoints) + R"(","target":")" + p.body() +
           R"(","kind":"tapped","end":"through","thread":{"designation":"1/4-20 UNC","standard":"unc",)"
           R"("nominalDiameter":6.35,"tpi":20,"class":"2B","tapDrill":5.1054}})");
    const Vec2 cbores[] = {{in(0.5), in(0.5)}, {in(5.5), in(0.5)}, {in(0.5), in(3.5)}, {in(5.5), in(3.5)}};
    Sketch cborePoints(p);
    for (const Vec2& h : cbores) {
        cborePoints.point(h.x, h.y);
    }
    p.hole(R"({"sketch":")" + p.sketchOn(top, cborePoints) + R"(","target":")" + p.body() +
           R"(","kind":"counterbore","diameter":)" + num(in(0.266)) + R"(,"end":"through","counterbore":{"diameter":)" +
           num(in(0.44)) + R"(,"depth":)" + num(kCboreDepth) + "}}");
    p.build();

    // ---------- Geometry picks ----------
    const double floorZ = T - kPocketDepth;
    std::vector<std::uint32_t> pocketFloors = {
        p.planeFace({0, 0, 1}, {in(1.75), in(2.0), floorZ}, 1e-3, "pocket A floor"),
        p.planeFace({0, 0, 1}, {in(4.25), in(2.0), floorZ}, 1e-3, "pocket B floor")};
    const auto onOutline = [](const kernel::CurveInfo& c, double z) {
        if (c.type != kernel::CurveType::Line || !near(c.start.z, z) || !near(c.end.z, z)) {
            return false;
        }
        const bool x0 = near(c.start.x, 0) && near(c.end.x, 0), x1 = near(c.start.x, L) && near(c.end.x, L);
        const bool y0 = near(c.start.y, 0) && near(c.end.y, 0), y1 = near(c.start.y, W) && near(c.end.y, W);
        return x0 || x1 || y0 || y1;
    };
    const auto topOutline = p.edges([&](const kernel::CurveInfo& c) { return onOutline(c, T); });
    const auto bottomOutline = p.edges([&](const kernel::CurveInfo& c) { return onOutline(c, 0); });
    REQUIRE(topOutline.size() == 4);
    REQUIRE(bottomOutline.size() == 4);
    // The pockets' rims: edges at the top inside the pockets' rectangles.
    const auto rims = p.edges([&](const kernel::CurveInfo& c) {
        const auto inPocket = [](const Vec3& v) {
            return v.y > in(1.25) - 1e-6 && v.y < in(2.75) + 1e-6 &&
                   ((v.x > in(0.75) - 1e-6 && v.x < in(2.75) + 1e-6) ||
                    (v.x > in(3.25) - 1e-6 && v.x < in(5.25) + 1e-6));
        };
        return near(c.start.z, T) && near(c.end.z, T) && inPocket(c.start) && inPocket(c.end);
    });
    REQUIRE(rims.size() == 16);
    std::vector<std::uint32_t> tappedBores, cboreBores, cboreFloors;
    for (const Vec2& h : tapped) {
        const auto c = p.cylindersAt(h.x, h.y);
        REQUIRE(c.size() == 1);
        tappedBores.push_back(c.front());
    }
    for (const Vec2& h : cbores) {
        // The bore (0.266) of each counterbored hole, and the counterbore's floor.
        const auto c = p.faces([&](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Cylinder && near(s.origin.x, h.x, 1e-3) &&
                   near(s.origin.y, h.y, 1e-3) && near(s.radius, in(0.266) / 2, 1e-6);
        });
        REQUIRE(c.size() == 1);
        cboreBores.push_back(c.front());
        cboreFloors.push_back(p.planeFace({0, 0, 1}, {h.x, h.y, T - kCboreDepth}, 1e-3, "counterbore floor"));
    }
    const std::uint32_t bottomFace = p.planeFace({0, 0, -1}, {L / 2, W / 2, 0}, 1e-3, "plate bottom");
    const std::uint32_t originVertex =
        p.vertex([](const Vec3& v) { return near(v.x, 0) && near(v.y, W) && near(v.z, 0); }, "bottom corner X0 Y4");

    // ---------- Tools (CAT40, Haas) ----------
    p.useShippedTool(1, "2 in 45 deg 4-insert face mill", "CAT40 shell mill arbour 3/4 in pilot, 50.8 mm gauge");
    p.useShippedTool(2, "1/2 in 3FL carbide flat end mill", "CAT40 end mill holder 1/2 in, 63.5 mm gauge");
    p.useShippedTool(3, "3/8 in 3FL carbide flat end mill", "CAT40 ER32 collet chuck, 70 mm gauge");
    p.useShippedTool(4, "1/2 in 90 deg carbide spot drill", "CAT40 ER32 collet chuck, 70 mm gauge");
    p.useShippedTool(5, "#7 (0.201 in) HSS-Co jobber drill", "CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge");
    p.useShippedTool(6, "H (0.266 in) HSS-Co jobber drill", "CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge");
    p.useShippedTool(7, "1/4-20 UNC HSS-E spiral point tap", "CAT40 ER32 collet chuck, 70 mm gauge");
    p.useShippedTool(8, "1/4 in 3FL carbide flat end mill", "CAT40 ER16 collet chuck, 70 mm gauge");
    p.useShippedTool(9, "1/2 in 90 deg carbide chamfer mill", "CAT40 ER32 collet chuck, 70 mm gauge");
    p.embedLibrary({kHaas}, {kAl});
    p.note("Stock skins: 0.03 in above the plate's top, 0.095 in below its bottom. The through holes are drilled and "
           "tapped past the stock's bottom: set the parallels clear of the holes (the program comment says so).");
    p.note("The perimeter is roughed adaptively (the area outside the plate's bottom edges) and finished by a contour "
           "to the plate's bottom with four 0.03 in tabs, as section 12.3 asks. The skin under it already holds the "
           "plate, so the tabs hold nothing; they stay as small lumps (the 0.01 in finish allowance) on the walls next "
           "to the machined top in setup 2, where the perimeter chamfer runs over them. Remove them before setup 2.");
    p.note("The counterbores are milled (a 2D pocket on each counterbore floor, 1/4 in end mill, helix entry): "
           "RayCAD has no counterbore tool type or cycle.");
    p.note("The 1/4-20 holes are tapped rigid: the shipped Haas definition lists rigid tapping. The spot drill makes "
           "the 0.28 in edge break on the tapped holes.");

    // ---------- Setup 1: top ----------
    const std::string box = R"({"type":"box","xNeg":)" + num(kMargin) + R"(,"xPos":)" + num(kMargin) + R"(,"yNeg":)" +
                            num(kMargin) + R"(,"yPos":)" + num(kMargin) + R"(,"zNeg":)" + num(kBottomSkin) +
                            R"(,"zPos":)" + num(kTopSkin) + "}";
    const std::string s1 = p.setup("OP1", kHaas, kAl, 1001, "BP1 OP1 TOP - PARALLELS CLEAR OF HOLES", box,
                                   R"({"origin":{"mode":"stockCorner","corner":0},"workOffset":1})");
    const std::string mh = millHeights(), dh = drillHeights();
    {
        const std::string n = "Face top";
        p.op(s1, n, "face", 1,
             p.feeds(s1, n, 1, "face", "", in(1.5), kTopSkin, "stepover three quarters of the cutter; one pass"), mh,
             "", R"({"stepdown":)" + num(in(0.05)) + "}");
    }
    {
        const std::string n = "Rough pockets";
        // From the stock top to the floor: 0.405 in in two equal levels of 0.2025 (0.54 D).
        p.op(s1, n, "adaptive2d", 3,
             p.feeds(s1, n, 3, "adaptive2d", "rough", in(0.375) * 0.15, in(0.2025),
                     "load 15 % of D, two levels of 0.54 D"),
             mh, p.refs(kernel::SubKind::Face, pocketFloors),
             R"({"stepover":15,"stepdown":)" + num(in(0.25)) + R"(,"stockToLeaveWall":)" + num(in(0.01)) +
                 R"(,"stockToLeaveFloor":)" + num(in(0.005)) + R"(,"entry":"helix"})");
    }
    {
        const std::string n = "Finish pockets";
        // One depth at the floor: its rings take the floor stock, then one pass round the walls.
        p.op(s1, n, "pocket2d", 3,
             p.feeds(s1, n, 3, "pocket2d", "finish", in(0.375) * 0.45, in(0.005),
                     "finish preset; rings at 45 % of D take the 0.005 floor stock, then one wall pass"),
             mh, p.refs(kernel::SubKind::Face, pocketFloors),
             R"({"stepover":45,"stepdown":)" + num(in(0.5)) + R"(,"finishWalls":true,"wallAllowance":)" +
                 num(in(0.005)) + "}");
    }
    {
        const std::string n = "Rough perimeter";
        // The area outside the plate's bottom outline (area bounded by edges), down to the plate's bottom: 0.655 in
        // from the stock top in two levels of 0.3275 (0.655 D); 0.01 in left on the wall for the finish contour.
        p.op(s1, n, "adaptive2d", 2,
             p.feeds(s1, n, 2, "adaptive2d", "rough", in(0.5) * 0.15, in(0.655) / 2,
                     "load 15 % of D, two levels of 0.655 D, entered from outside the stock"),
             mh, p.refs(kernel::SubKind::Edge, bottomOutline),
             R"({"area":"outside","bottomOffset":0,"stepover":15,"stepdown":)" + num(in(0.33)) +
                 R"(,"stockToLeaveWall":)" + num(in(0.01)) + "}");
    }
    {
        const std::string n = "Finish perimeter, tabs";
        // One pass at the plate's bottom takes the 0.01 in the roughing left; four tabs.
        p.op(s1, n, "contour2d", 2,
             p.feeds(s1, n, 2, "contour2d", "finish", in(0.05), in(0.655),
                     "finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.1 D) to keep chip thinning low"),
             mh, p.refs(kernel::SubKind::Edge, bottomOutline),
             R"({"side":"outside","direction":"climb","compensation":"computer","leadType":"arc","tabs":true,)"
             R"("tabShape":"rectangular","tabCount":4,"tabWidth":)" +
                 num(in(0.25)) + R"(,"tabHeight":)" + num(in(0.03)) + "}");
    }
    std::vector<std::uint32_t> allBores = tappedBores;
    allBores.insert(allBores.end(), cboreBores.begin(), cboreBores.end());
    {
        const std::string n = "Spot drill";
        p.op(s1, n, "drill", 4, p.feeds(s1, n, 4, "drill", "spot", 0, 0, "spot preset; 0.28 in spot (edge break)"), dh,
             p.refs(kernel::SubKind::Face, allBores), R"({"cycle":"spot","spotDiameter":)" + num(in(0.28)) + "}");
    }
    {
        const std::string n = "Drill #7 for 1/4-20";
        // Through the plate and its 0.095 skin: full diameter 3.5 mm past the plate's bottom.
        p.op(s1, n, "drill", 5, p.feeds(s1, n, 5, "drill", "drill", 0, 0, "drill preset; pecks of 1 D"), dh,
             p.refs(kernel::SubKind::Face, tappedBores),
             R"({"cycle":"peck","peck":)" + num(in(0.2)) + R"(,"breakthrough":3.5})");
    }
    {
        const std::string n = "Drill H through";
        p.op(s1, n, "drill", 6, p.feeds(s1, n, 6, "drill", "drill", 0, 0, "drill preset; pecks of 1 D"), dh,
             p.refs(kernel::SubKind::Face, cboreBores),
             R"({"cycle":"peck","peck":)" + num(in(0.25)) + R"(,"breakthrough":3.5})");
    }
    {
        const std::string n = "Tap 1/4-20";
        p.op(s1, n, "drill", 7, p.feeds(s1, n, 7, "drill", "tap", 0, 0, "tap preset; feed = pitch x rpm"), dh,
             p.refs(kernel::SubKind::Face, tappedBores), R"({"cycle":"tap","breakthrough":1})");
    }
    {
        const std::string n = "Counterbores";
        // 0.29 in from the stock top to each counterbore floor, in five levels; the drilled hole is not known to the
        // operation, so it enters by a small helix in each.
        p.op(s1, n, "pocket2d", 8,
             p.feeds(s1, n, 8, "pocket2d", "slot", in(0.25), in(0.06),
                     "slot preset: the ring in a 0.44 bore cuts nearly full width; levels of 0.24 D"),
             mh, p.refs(kernel::SubKind::Face, cboreFloors),
             R"({"stepover":40,"stepdown":)" + num(in(0.06)) + R"(,"finishWalls":true,"wallAllowance":)" +
                 num(in(0.005)) + R"(,"entry":"helix"})");
    }
    std::vector<std::uint32_t> topEdges = topOutline;
    topEdges.insert(topEdges.end(), rims.begin(), rims.end());
    {
        const std::string n = "Chamfer top edges";
        p.op(s1, n, "chamfer2d", 9,
             p.feeds(s1, n, 9, "chamfer2d", "chamfer", in(0.02), in(0.02) + 0.3, "chamfer preset; 0.02 x 45 deg"), mh,
             p.refs(kernel::SubKind::Edge, topEdges), R"({"width":)" + num(in(0.02)) + R"(,"tipOffset":0.3})");
    }

    // ---------- Setup 2: flipped onto the machined top, X0 Y0 on a machined corner ----------
    const std::string s2 =
        p.setup("OP2", kHaas, kAl, 1002, "BP1 OP2 FLIPPED - X0 Y0 Z0 ON MACHINED CORNER",
                R"({"type":"fromSetup","setup":")" + s1 + R"("})",
                R"({"zFace":)" + p.faceRef(bottomFace) + R"(,"origin":{"mode":"modelPoint"},"originVertex":)" +
                    p.ref(kernel::SubKind::Vertex, originVertex) + R"(,"workOffset":2})");
    {
        const std::string n = "Face to thickness";
        p.op(s2, n, "face", 1,
             p.feeds(s2, n, 1, "face", "", in(1.5), kBottomSkin, "stepover three quarters of the cutter; one pass"), mh,
             "", R"({"stepdown":)" + num(in(0.1)) + "}");
    }
    {
        const std::string n = "Chamfer perimeter";
        p.op(s2, n, "chamfer2d", 9,
             p.feeds(s2, n, 9, "chamfer2d", "chamfer", in(0.02), in(0.02) + 0.3, "chamfer preset; 0.02 x 45 deg"), mh,
             p.refs(kernel::SubKind::Edge, bottomOutline), R"({"width":)" + num(in(0.02)) + R"(,"tipOffset":0.3})");
    }
}

} // namespace ray::bench
