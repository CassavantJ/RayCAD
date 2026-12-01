// The posted-program sweep's part (feature B14, the nearest thing to machine proving RayCAD has): one small metric
// block that carries every operation type RayCAD ships, each cycle of the drilling type, both boring cycles, a repeated
// and a mirrored operation, compensation in the computer and in the control, and an operation on sketch curves. It is
// not a part anyone would make; it exists so that every kind of move every type writes goes through every shipped post
// (parts_test.cpp, "[verifysweep]"). Built through the app's actions like the benchmark parts (bench_part.h).
//
// Model (mm, origin at the block's bottom front left corner, top at Z 15): the block 120 x 80 x 15; a pocket 40 x 30
// with 6 mm corner radii, 8 deep, from (10, 10); a slot 10 wide from (60, 12) to (95, 12), 5 deep; two M8x1.25 tapped
// through holes at (65, 40) and (85, 40); an M12x1.75 tapped through hole at (30, 62); a 20 mm through hole at
// (100, 60); a 6 mm through hole at (80, 65). A sketch on the top (not a feature of the body) holds a 15 x 10
// rectangle from (55, 52) for the sketch-curve contour.
// Setups (from the same box stock, so each program stands alone, but for SW BORE):
//   SW MILL   face, adaptive2d, pocket2d, contour2d (computer, and G41 in the control), slot, chamfer2d, engrave
//             (text; and text repeated three times), helicalbore, threadmill, a sketch-curve contour, a trimmed pocket
//             (gap B16), the G41 outline repeated and mirrored, and a pocket mirrored across X at 60;
//   SW DRILL  spot, drill, peck, chip break, tap, ream;
//   SW BORE   bore, fine bore (G76), back bore (G87), from the stock SW MILL leaves (its helically bored hole);
//   SW 3D     adaptive3d, parallel3d (and a trimmed one), waterline3d, scallop3d, pencil3d and flatarea3d on the
//             pocket's faces.
// Feeds are set by hand (the calculator has no presets for the custom boring bar); the tap's feed is its pitch times
// its speed, as the posts require.
#include "../bench_part.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

namespace ray::bench {

namespace {

constexpr double L = 120, W = 80, T = 15;

bool near(double a, double b, double tol = 1e-6)
{
    return std::abs(a - b) < tol;
}

std::string heights(double clearance = 20, double retract = 5, double feedPlane = 2)
{
    return R"({"clearance":)" + num(clearance) + R"(,"retract":)" + num(retract) + R"(,"feedPlane":)" + num(feedPlane) +
           R"(,"top":0,"bottom":0})";
}

Part::Cutting cut(double rpm, double feed)
{
    Part::Cutting c;
    c.rpm = rpm;
    c.feed = feed;
    c.plunge = feed / 2;
    c.ramp = feed * 0.75;
    return c;
}

} // namespace

void buildSweep(Part& p)
{
    // ---------- Model ----------
    Sketch block(p);
    block.rect(0, 0, L, W);
    p.extrude(p.sketchOnXY(block), T, "new", false);
    const std::string top = p.datum(T);
    Sketch pocket(p);
    pocket.roundedRect(10, 10, 50, 40, 6);
    p.extrude(p.sketchOn(top, pocket), 8.0, "cut", true);
    Sketch slot(p);
    slot.slot(60, 12, 95, 12, 10);
    p.extrude(p.sketchOn(top, slot), 5.0, "cut", true);
    Sketch m8(p);
    m8.point(65, 40);
    m8.point(85, 40);
    p.hole(R"({"sketch":")" + p.sketchOn(top, m8) + R"(","target":")" + p.body() +
           R"(","kind":"tapped","end":"through","thread":{"designation":"M8x1.25","standard":"iso_metric_coarse",)"
           R"("nominalDiameter":8,"pitch":1.25,"class":"6H","tapDrill":6.8}})");
    Sketch m12(p);
    m12.point(30, 62);
    p.hole(R"({"sketch":")" + p.sketchOn(top, m12) + R"(","target":")" + p.body() +
           R"(","kind":"tapped","end":"through","thread":{"designation":"M12x1.75","standard":"iso_metric_coarse",)"
           R"("nominalDiameter":12,"pitch":1.75,"class":"6H","tapDrill":10.2}})");
    Sketch bore(p);
    bore.point(100, 60);
    p.hole(R"({"sketch":")" + p.sketchOn(top, bore) + R"(","target":")" + p.body() +
           R"(","kind":"simple","diameter":20,"end":"through"})");
    Sketch ream(p);
    ream.point(80, 65);
    p.hole(R"({"sketch":")" + p.sketchOn(top, ream) + R"(","target":")" + p.body() +
           R"(","kind":"simple","diameter":6,"end":"through"})");
    // The sketch curves machined without a solid: a rectangle on the top, line by line (their ids are the picks).
    Sketch curves(p);
    const std::string c0 = curves.point(55, 52), c1 = curves.point(70, 52), c2 = curves.point(70, 62),
                      c3 = curves.point(55, 62);
    const std::vector<std::string> sides = {curves.line(c0, c1), curves.line(c1, c2), curves.line(c2, c3),
                                            curves.line(c3, c0)};
    const std::string curvesSketch = p.sketchOn(top, curves);
    p.build();

    // ---------- Picks ----------
    const std::uint32_t pocketFloor = p.planeFace({0, 0, 1}, {30, 25, T - 8}, 1e-3, "pocket floor");
    const auto pocketFaces = p.faces([&](const kernel::SurfaceInfo& s) {
        const Vec3& c = s.centroid;
        return c.x > 10 - 1e-6 && c.x < 50 + 1e-6 && c.y > 10 - 1e-6 && c.y < 40 + 1e-6 && c.z > T - 8 - 1e-6 &&
               c.z < T + 1e-6 && !(s.type == kernel::SurfaceType::Plane && near(c.z, T));
    });
    REQUIRE(pocketFaces.size() >= 9); // the floor, four walls, four corners
    const std::uint32_t slotFloor = p.planeFace({0, 0, 1}, {77.5, 12, T - 5}, 1e-3, "slot floor");
    const auto onOutline = [](const kernel::CurveInfo& c, double z) {
        if (c.type != kernel::CurveType::Line || !near(c.start.z, z) || !near(c.end.z, z))
            return false;
        const bool x0 = near(c.start.x, 0) && near(c.end.x, 0), x1 = near(c.start.x, L) && near(c.end.x, L);
        const bool y0 = near(c.start.y, 0) && near(c.end.y, 0), y1 = near(c.start.y, W) && near(c.end.y, W);
        return x0 || x1 || y0 || y1;
    };
    const auto topOutline = p.edges([&](const kernel::CurveInfo& c) { return onOutline(c, T); });
    const auto bottomOutline = p.edges([&](const kernel::CurveInfo& c) { return onOutline(c, 0); });
    REQUIRE(topOutline.size() == 4);
    REQUIRE(bottomOutline.size() == 4);
    std::vector<std::uint32_t> m8Bores;
    for (const double x : {65.0, 85.0}) {
        const auto c = p.cylindersAt(x, 40);
        REQUIRE(c.size() == 1);
        m8Bores.push_back(c.front());
    }
    const auto m12Bore = p.cylindersAt(30, 62);
    REQUIRE(m12Bore.size() == 1);
    const auto bigBore = p.cylindersAt(100, 60);
    REQUIRE(bigBore.size() == 1);
    const auto reamBore = p.cylindersAt(80, 65);
    REQUIRE(reamBore.size() == 1);

    // ---------- Tools (CAT40) ----------
    const char* const er32 = "CAT40 ER32 collet chuck, 70 mm gauge";
    p.useShippedTool(1, "2 in 45 deg 4-insert face mill", "CAT40 shell mill arbour 3/4 in pilot, 50.8 mm gauge");
    p.useShippedTool(2, "10 mm 4FL carbide flat end mill", er32);
    p.useShippedTool(3, "6 mm 3FL carbide flat end mill", er32);
    p.useShippedTool(4, "10 mm 90 deg carbide spot drill", er32);
    p.useShippedTool(5, "6.8 mm HSS-Co jobber drill", "CAT40 keyless drill chuck 0-1/2 in, 100 mm gauge");
    p.useShippedTool(6, "M8x1.25 HSS-E spiral point tap", er32);
    p.useShippedTool(7, "6 mm H7 carbide reamer", er32);
    p.useShippedTool(8, "6 mm 2FL carbide ball end mill", er32);
    p.useShippedTool(9, "1/4 in 90 deg carbide chamfer mill", er32);
    p.useShippedTool(10, "6 mm single-profile 60 deg carbide thread mill", er32);
    {
        // No boring bar ships: a 16 mm head for the 20 mm hole, made from the 10 mm end mill's record.
        lib::Tool bar = p.shippedTool("10 mm 4FL carbide flat end mill");
        bar.id = ToolId{Uuid::fromString("5a5ee900-0000-4000-8000-000000000016")};
        bar.name = "16 mm boring bar (sweep test)";
        bar.type = lib::ToolType::BoringBar;
        bar.diameter = 16;
        bar.presets.clear();
        p.useTool(11, bar, er32, true, "the sweep's own: no boring bar ships");
    }
    p.embedLibrary({"fanuc"}, {"6061-T6"});

    const std::string stock = R"({"type":"box","xNeg":3,"xPos":3,"yNeg":3,"yPos":3,"zNeg":2,"zPos":1})";
    const std::string wcs = R"({"origin":{"mode":"stockCorner","corner":0},"workOffset":1})";
    const std::string mh = heights(), dh = heights(20, 3, 3);
    const std::string pocketPick = p.faceRef(pocketFloor);

    // ---------- SW MILL ----------
    const std::string s1 = p.setup("SW MILL", "fanuc", "6061-T6", 2001, "SWEEP MILL", stock, wcs);
    p.op(s1, "Face", "face", 1, cut(2500, 1200), mh, "", R"({"stepdown":1})");
    p.op(s1, "Adaptive pocket", "adaptive2d", 2, cut(6000, 1500), mh, pocketPick,
         R"({"stepover":15,"stepdown":4,"stockToLeaveWall":0.2,"stockToLeaveFloor":0.1,"entry":"helix"})");
    p.op(s1, "Finish pocket", "pocket2d", 3, cut(8000, 900), mh, pocketPick,
         R"({"stepover":40,"stepdown":4,"finishWalls":true,"wallAllowance":0.05})");
    p.op(s1, "Outline, computer", "contour2d", 2, cut(6000, 1200), mh, p.refs(kernel::SubKind::Edge, bottomOutline),
         R"({"side":"outside","direction":"climb","compensation":"computer","leadType":"arc","maxStepdown":10})");
    // Compensated in the control: the finish and spring passes cut the whole 16 mm at once (the 22 mm flutes).
    p.op(s1, "Outline, G41", "contour2d", 2, cut(6000, 1200), mh, p.refs(kernel::SubKind::Edge, bottomOutline),
         R"({"side":"outside","direction":"climb","compensation":"control","leadType":"arc","leadLength":3,)"
         R"("maxStepdown":10,"springPass":true})");
    p.op(s1, "Slot", "slot", 2, cut(6000, 800), mh, p.faceRef(slotFloor), R"({"stepDown":2})");
    p.op(s1, "Chamfer top", "chamfer2d", 9, cut(8000, 800), mh, p.refs(kernel::SubKind::Edge, topOutline),
         R"({"width":0.5,"tipOffset":0.3})");
    p.op(s1, "Engrave", "engrave", 9, cut(8000, 600), mh, "",
         R"({"depth":0.2,"text":"SWEEP","textHeight":5,"textX":62,"textY":72})");
    const std::string repeated = p.op(s1, "Engrave, repeated", "engrave", 9, cut(8000, 600), mh, "",
                                      R"({"depth":0.2,"text":"R","textHeight":4,"textX":4,"textY":70})");
    p.invoke("cam.operation.edit",
             R"({"id":")" + repeated + R"(","pattern":{"mode":"linear","countX":3,"pitchX":12,"countY":1}})");
    p.op(s1, "Helical bore", "helicalbore", 2, cut(6000, 900), mh, p.refs(kernel::SubKind::Face, bigBore),
         R"({"pitch":1,"finishPass":true,"breakthrough":3})"); // open through the 2 mm skin, for the back bore
    p.op(s1, "Thread M12", "threadmill", 10, cut(6000, 300), mh, p.refs(kernel::SubKind::Face, m12Bore), "{}");
    {
        // The sketch-curve contour: cam.operation.add with sketchGeometry (Part::op takes model picks only).
        const ToolUse& t = p.toolUse(3);
        std::string ids;
        for (const std::string& s : sides)
            ids += (ids.empty() ? "\"" : ",\"") + s + "\"";
        const Part::Cutting c = cut(8000, 900);
        p.invoke("cam.operation.add",
                 R"({"id":")" + p.id('c', 900) + R"(","setup":")" + s1 +
                     R"(","type":"contour2d","name":"Sketch contour","tool":{"tool":")" + t.tool.id.value.toString() +
                     R"(","number":3,"lengthOffset":3,"diameterOffset":3,"holder":")" + t.holder +
                     R"("},"cutting":{"rpm":)" + num(c.rpm) + R"(,"feedCut":)" + num(c.feed) + R"(,"feedPlunge":)" +
                     num(c.plunge) + R"(,"feedRamp":)" + num(c.ramp) + R"(,"coolant":"flood","clockwise":true},)" +
                     R"("heights":)" + mh + R"(,"params":{"side":"inside"},"sketchGeometry":[{"sketch":")" +
                     curvesSketch + R"(","entities":[)" + ids + "]}]}");
    }
    // Toolpath trimming (gap B16): the pocket again with the cuts in its front left corner removed (a region, WCS mm:
    // the WCS origin is the stock corner, 3 mm out from the block's).
    const std::string trimmedPocket =
        p.op(s1, "Pocket, trimmed", "pocket2d", 3, cut(8000, 900), mh, pocketPick, R"({"stepover":40,"stepdown":4})");
    p.invoke("cam.operation.trim", R"({"id":")" + trimmedPocket +
                                       R"(","edits":[{"kind":"region","polygon":[[0,0],[33,0],[33,28],[0,28]]}]})");
    // Compensation in the control with a repeat and with a mirror: the G41 outline again 130 mm along X, and the G41
    // outline generated on the block reflected across X at 63 in the WCS (its middle: the block is symmetric about it).
    const std::string g41Params =
        R"({"side":"outside","direction":"climb","compensation":"control","leadType":"arc","leadLength":3})";
    const std::string g41Repeat = p.op(s1, "Outline, G41 repeated", "contour2d", 2, cut(6000, 1200), mh,
                                       p.refs(kernel::SubKind::Edge, bottomOutline), g41Params);
    p.invoke("cam.operation.edit",
             R"({"id":")" + g41Repeat + R"(","pattern":{"mode":"linear","countX":2,"pitchX":130,"countY":1}})");
    const std::string g41Mirror = p.op(s1, "Outline, G41 mirrored", "contour2d", 2, cut(6000, 1200), mh,
                                       p.refs(kernel::SubKind::Edge, bottomOutline), g41Params);
    p.invoke("cam.operation.edit", R"({"id":")" + g41Mirror + R"(","pattern":{"mode":"mirror","axis":"x","at":63}})");
    const std::string mirrored =
        p.op(s1, "Pocket, mirrored", "pocket2d", 3, cut(8000, 900), mh, pocketPick, R"({"stepover":40,"stepdown":4})");
    p.invoke("cam.operation.edit", R"({"id":")" + mirrored + R"(","pattern":{"mode":"mirror","axis":"x","at":60}})");

    // ---------- SW DRILL ----------
    const std::string s2 = p.setup("SW DRILL", "fanuc", "6061-T6", 2002, "SWEEP DRILL", stock, wcs);
    std::vector<std::uint32_t> spotted = m8Bores;
    spotted.push_back(reamBore.front());
    p.op(s2, "Spot", "drill", 4, cut(3000, 300), dh, p.refs(kernel::SubKind::Face, spotted),
         R"({"cycle":"spot","spotDiameter":9,"dwell":0.3})");
    p.op(s2, "Drill", "drill", 5, cut(2500, 300), dh, p.refs(kernel::SubKind::Face, {m8Bores[0]}),
         R"({"cycle":"drill","breakthrough":2})");
    p.op(s2, "Peck", "drill", 5, cut(2500, 300), dh, p.refs(kernel::SubKind::Face, {m8Bores[1]}),
         R"({"cycle":"peck","peck":4,"breakthrough":2})");
    p.op(s2, "Chip break", "drill", 5, cut(2500, 300), dh, p.refs(kernel::SubKind::Face, m8Bores),
         R"({"cycle":"chipBreak","peck":3,"breakthrough":2})");
    p.op(s2, "Tap M8", "drill", 6, cut(500, 625), dh, p.refs(kernel::SubKind::Face, m8Bores),
         R"({"cycle":"tap","breakthrough":1})");
    p.op(s2, "Ream", "drill", 7, cut(800, 200), dh, p.refs(kernel::SubKind::Face, reamBore),
         R"({"cycle":"ream","breakthrough":1})");

    // ---------- SW BORE ----------
    // From the stock SW MILL leaves: the 20 mm hole is helically bored there, so the 16 mm bar (and its shifts out
    // of the cut) runs in a hole, as it would on the machine.
    const std::string s3 = p.setup("SW BORE", "fanuc", "6061-T6", 2003, "SWEEP BORE",
                                   R"({"type":"fromSetup","setup":")" + s1 + R"("})", wcs);
    p.op(s3, "Bore", "drill", 11, cut(1200, 120), dh, p.refs(kernel::SubKind::Face, bigBore),
         R"({"cycle":"bore","breakthrough":1})");
    p.op(s3, "Fine bore", "drill", 11, cut(1200, 120), dh, p.refs(kernel::SubKind::Face, bigBore),
         R"({"cycle":"fineBore","shift":0.3,"dwell":0.2,"breakthrough":1})");
    p.op(s3, "Back bore", "drill", 11, cut(1200, 120), dh, p.refs(kernel::SubKind::Face, bigBore),
         R"({"cycle":"backBore","shift":1,"backBoreDepth":4,"backBoreBelow":3})");

    // ---------- SW 3D ----------
    const std::string s4 = p.setup("SW 3D", "fanuc", "6061-T6", 2004, "SWEEP 3D", stock, wcs);
    const std::string faces = p.refs(kernel::SubKind::Face, pocketFaces);
    p.op(s4, "Adaptive 3D", "adaptive3d", 2, cut(6000, 1500), mh, faces, R"({"stepdown":3})");
    p.op(s4, "Parallel", "parallel3d", 8, cut(10000, 1500), mh, faces, "{}");
    // Toolpath trimming of a 3D finish: the parallel passes again, those in the pocket's front left corner removed.
    const std::string trimmedParallel =
        p.op(s4, "Parallel, trimmed", "parallel3d", 8, cut(10000, 1500), mh, faces, "{}");
    p.invoke("cam.operation.trim", R"({"id":")" + trimmedParallel +
                                       R"(","edits":[{"kind":"region","polygon":[[0,0],[33,0],[33,28],[0,28]]}]})");
    p.op(s4, "Waterline", "waterline3d", 8, cut(10000, 1500), mh, faces, "{}");
    p.op(s4, "Scallop", "scallop3d", 8, cut(10000, 1500), mh, faces, "{}");
    p.op(s4, "Pencil", "pencil3d", 8, cut(10000, 1200), mh, faces, "{}");
    p.op(s4, "Flat area", "flatarea3d", 3, cut(8000, 1200), mh, p.faceRef(pocketFloor), "{}");
}

// A 40 x 40 x 15 block with one 20 mm through hole and one back bore (G87) in it: the quick check that the posted
// program's back bore is compared at its cutting position, not where it goes down shifted by its Q.
void buildBackBore(Part& p)
{
    Sketch block(p);
    block.rect(0, 0, 40, 40);
    p.extrude(p.sketchOnXY(block), 15.0, "new", false);
    const std::string top = p.datum(15);
    Sketch hole(p);
    hole.point(20, 20);
    p.hole(R"({"sketch":")" + p.sketchOn(top, hole) + R"(","target":")" + p.body() +
           R"(","kind":"simple","diameter":20,"end":"through"})");
    p.build();
    const auto bore = p.cylindersAt(20, 20);
    REQUIRE(bore.size() == 1);
    lib::Tool bar = p.shippedTool("10 mm 4FL carbide flat end mill");
    bar.id = ToolId{Uuid::fromString("5a5ee900-0000-4000-8000-000000000016")};
    bar.name = "16 mm boring bar (back bore test)";
    bar.type = lib::ToolType::BoringBar;
    bar.diameter = 16;
    bar.presets.clear();
    p.useTool(1, bar, "CAT40 ER32 collet chuck, 70 mm gauge", true, "no boring bar ships");
    p.embedLibrary({"fanuc"}, {"6061-T6"});
    const std::string s = p.setup("BB", "fanuc", "6061-T6", 2101, "BACK BORE",
                                  R"({"type":"box","xNeg":3,"xPos":3,"yNeg":3,"yPos":3,"zNeg":0,"zPos":1})",
                                  R"({"origin":{"mode":"stockCorner","corner":0},"workOffset":1})");
    p.op(s, "Back bore", "drill", 1, cut(1200, 120), heights(20, 3, 3), p.refs(kernel::SubKind::Face, bore),
         R"({"cycle":"backBore","shift":1,"backBoreDepth":4,"backBoreBelow":3})");
}

} // namespace ray::bench
