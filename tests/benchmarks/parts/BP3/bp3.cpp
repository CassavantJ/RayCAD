// BP3 steel bracket (PLAN.md 12.3): 4140 pre-hard (28-32 HRC), 4.25 x 2.25 x 1.0 in, finished 0.875 thick, on the
// Fanuc ROBODRILL class machine of the shipped library (12.3's suggested assignment). Modelled and programmed through
// the app's actions (bench_part.h); dimensions the plan does not give are chosen here and listed in
// docs/proving/parts.md.
//
// Model (inch, part frame: origin at the bracket's bottom front left corner, top at Z 0.875):
//   a stepped profile 4.00 x 2.00 whose last 1.50 narrows to 1.25 wide, inside corners 0.3125 radius (as the adaptive
//   review pack); a 0.375 wide through slot 1.50 long with round ends, centred at X 1.25, Y 1.00; two #10-32 UNF
//   through holes (drilled #21, tapped 0.5 deep) at X 1.25, Y 0.4 and 1.6; on the back face a pocket 0.90 x 0.75 with
//   0.15 corner radii, 0.25 deep, centred at X 3.25, Y 1.00. Edge chamfers are machined, not modelled.
// Stock: 0.125 beyond the profile's box on every side, 0.03 above its top and 0.095 below its bottom (1.0 in all).
#include "../bench_part.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>

namespace ray::bench {

namespace {

constexpr double T = in(0.875);
constexpr double kTopSkin = in(0.03), kBottomSkin = in(0.095), kMargin = in(0.125);
constexpr double kFr = in(0.3125);
constexpr double kSlot1 = in(0.48);                // the slot's depth from the top in setup 1
constexpr double kSlot2 = in(0.875 - 0.48 + 0.02); // and from the back in setup 2, 0.02 into setup 1's

const char* const kFanuc = "fanuc";
const char* const kSteel = "4140PH (pre-hardened, 28-32 HRC)";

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

// Inside the slot's footprint (x 0.5..2.0, y 0.8125..1.1875), a little grown.
bool inSlot(const Vec3& v)
{
    return v.x > in(0.5) - 1e-6 && v.x < in(2.0) + 1e-6 && v.y > in(0.8125) - 1e-6 && v.y < in(1.1875) + 1e-6;
}

} // namespace

void buildBp3(Part& p)
{
    // ---------- Model ----------
    Sketch profile(p);
    profile.outline({{0, 0},
                     {in(2.5), 0},
                     {in(2.5), in(0.0625), Vec2{in(2.8125), in(0.0625)}, false},
                     {in(2.8125), in(0.375)},
                     {in(4.0), in(0.375)},
                     {in(4.0), in(1.625)},
                     {in(2.8125), in(1.625), Vec2{in(2.8125), in(1.9375)}, false},
                     {in(2.5), in(1.9375)},
                     {in(2.5), in(2.0)},
                     {0, in(2.0)}});
    p.extrude(p.sketchOnXY(profile), T, "new", false);
    const std::string top = p.datum(T);
    Sketch slot(p);
    slot.slot(in(0.6875), in(1.0), in(1.8125), in(1.0), in(0.375));
    p.extrude(p.sketchOn(top, slot), std::nullopt, "cut", true);
    const Vec2 tapped[] = {{in(1.25), in(0.4)}, {in(1.25), in(1.6)}};
    Sketch tapPoints(p);
    for (const Vec2& h : tapped) {
        tapPoints.point(h.x, h.y);
    }
    p.hole(R"({"sketch":")" + p.sketchOn(top, tapPoints) + R"(","target":")" + p.body() +
           R"(","kind":"tapped","end":"through","thread":{"designation":"#10-32 UNF","standard":"unf",)"
           R"("nominalDiameter":4.826,"tpi":32,"class":"2B","tapDrill":4.0386,"depth":)" +
           num(in(0.5)) + "}}");
    Sketch back(p);
    back.roundedRect(in(2.8), in(0.625), in(3.7), in(1.375), in(0.15));
    p.extrude(p.sketchOnXY(back), in(0.25), "cut", false);
    p.build();

    // ---------- Geometry picks ----------
    const auto onProfile = [](const Vec3& v) {
        return near(v.x, 0) || near(v.y, 0) || near(v.y, in(2.0)) || near(v.x, in(4.0)) || near(v.y, in(0.375)) ||
               near(v.y, in(1.625)) || (near(v.x, in(2.5)) && (v.y < in(0.07) || v.y > in(1.93)));
    };
    const auto outlineAt = [&](double z) {
        return p.edges([&](const kernel::CurveInfo& c) {
            if (!near(c.start.z, z) || !near(c.end.z, z)) {
                return false;
            }
            if (c.type == kernel::CurveType::Circle) {
                return near(c.radius, kFr, 1e-6); // the inside corners
            }
            return c.type == kernel::CurveType::Line && onProfile(c.start) && onProfile(c.end) &&
                   onProfile(Vec3{(c.start.x + c.end.x) / 2, (c.start.y + c.end.y) / 2, z});
        });
    };
    const auto topOutline = outlineAt(T);
    const auto bottomOutline = outlineAt(0);
    REQUIRE(topOutline.size() == 10);
    REQUIRE(bottomOutline.size() == 10);
    const auto slotAt = [&](double z) {
        return p.edges([&](const kernel::CurveInfo& c) {
            return near(c.start.z, z) && near(c.end.z, z) && inSlot(c.start) && inSlot(c.end);
        });
    };
    const auto slotTop = slotAt(T);
    const auto slotBottom = slotAt(0);
    REQUIRE(slotTop.size() == 4);
    REQUIRE(slotBottom.size() == 4);
    const auto pocketRim = p.edges([](const kernel::CurveInfo& c) {
        const auto inPocket = [](const Vec3& v) {
            return v.x > in(2.8) - 1e-6 && v.x < in(3.7) + 1e-6 && v.y > in(0.625) - 1e-6 && v.y < in(1.375) + 1e-6;
        };
        return near(c.start.z, 0) && near(c.end.z, 0) && inPocket(c.start) && inPocket(c.end);
    });
    REQUIRE(pocketRim.size() == 8);
    const std::uint32_t pocketFloor = p.planeFace({0, 0, -1}, {in(3.25), in(1.0), in(0.25)}, 1e-3, "back pocket floor");
    std::vector<std::uint32_t> tappedBores;
    for (const Vec2& h : tapped) {
        const auto c = p.cylindersAt(h.x, h.y);
        REQUIRE(c.size() == 1);
        tappedBores.push_back(c.front());
    }
    const std::uint32_t bottomFace = p.planeFace({0, 0, -1}, {in(1.5), in(1.0), 0}, in(1.0), "bracket bottom");
    const std::uint32_t originVertex = p.vertex(
        [](const Vec3& v) { return near(v.x, 0) && near(v.y, in(2.0)) && near(v.z, 0); }, "bottom corner X0 Y2");

    // ---------- Tools (BT30 ER20) ----------
    const char* const er20 = "BT30 ER20 collet chuck, 60 mm gauge";
    p.useShippedTool(1, "1/2 in 4FL carbide flat end mill", er20);
    p.useShippedTool(2, "1/2 in 4FL carbide flat end mill", er20);
    p.useShippedTool(3, "1/4 in 3FL carbide flat end mill", er20);
    p.useShippedTool(4, "1/4 in 90 deg carbide spot drill", er20);
    p.useShippedTool(5, "#21 (0.159 in) HSS-Co jobber drill", er20);
    p.useShippedTool(6, "#10-32 UNF HSS-E spiral point tap", er20);
    p.useShippedTool(7, "1/4 in 90 deg carbide chamfer mill", er20);
    p.setStickOut(7, in(0.75)); // its 0.125 in shoulder is too short to reach past the carried stock's skin
    p.embedLibrary({kFanuc}, {kSteel});
    p.note("T1 and T2 are the same 1/2 in 4FL end mill: T1 roughs and faces, T2 only finishes the profile, so the "
           "finishing edge stays sharp.");
    p.note(
        "The through slot is roughed adaptively (the area inside its outline) and finished by a contour, half from "
        "each side (0.51 in from setup 1, 0.415 in from setup 2, 0.02 in overlapping): the 1/4 in end mill's 0.75 in "
        "flutes are shorter than the slot's 0.905 in from the stock top.");
    p.note("The #10-32 holes are drilled through and tapped 0.5 in deep: the tap's 0.875 in flutes cannot tap the "
           "whole 0.875 in plus its lead.");
    p.note("The profile's finish pass is programmed on the contour with G41 (cutter compensation in the control), "
           "with a spring pass; the control's D register must hold the tool's radius (or its wear).");
    p.note("The shipped Fanuc definition gives no spindle power or rigid tapping: no power limit was applied to the "
           "feeds, and the taps need a floating holder.");

    // ---------- Setup 1: top ----------
    const std::string box = R"({"type":"box","xNeg":)" + num(kMargin) + R"(,"xPos":)" + num(kMargin) + R"(,"yNeg":)" +
                            num(kMargin) + R"(,"yPos":)" + num(kMargin) + R"(,"zNeg":)" + num(kBottomSkin) +
                            R"(,"zPos":)" + num(kTopSkin) + "}";
    const std::string s1 = p.setup("OP1", kFanuc, kSteel, 3001, "BP3 OP1 TOP - PARALLELS CLEAR OF HOLES", box,
                                   R"({"origin":{"mode":"stockCorner","corner":0},"workOffset":1})");
    const std::string mh = millHeights(), dh = drillHeights();
    {
        const std::string n = "Face top";
        p.op(s1, n, "face", 1,
             p.feeds(s1, n, 1, "face", "rough", in(0.375), kTopSkin,
                     "end mill facing: stepover three quarters of D, one pass of 0.03"),
             mh, "", R"({"stepdown":)" + num(in(0.05)) + "}");
    }
    {
        const std::string n = "Rough profile";
        // The area outside the profile's bottom outline (area bounded by edges), down to the bracket's bottom: 0.905
        // in from the stock top in two levels of 0.4525 (0.9 D); 0.01 in left for the finish contour.
        p.op(s1, n, "adaptive2d", 1,
             p.feeds(s1, n, 1, "adaptive2d", "rough", in(0.5) * 0.08, in(0.905) / 2,
                     "load 8 % of D (the steel preset's most), two levels of 0.9 D, entered from outside the stock"),
             mh, p.refs(kernel::SubKind::Edge, bottomOutline),
             R"({"area":"outside","bottomOffset":0,"stepover":8,"stepdown":)" + num(in(0.46)) +
                 R"(,"stockToLeaveWall":)" + num(in(0.01)) + R"(,"rampAngle":2})");
    }
    {
        const std::string n = "Rough slot from the top";
        // Half the slot from each side: the area inside the slot's top outline, 0.48 below it (0.51 from the stock
        // top, inside the 1/4 in cutter's 0.75 flutes) in three levels of 0.17 (0.68 D); 0.005 left on the walls.
        p.op(s1, n, "adaptive2d", 3,
             p.feeds(s1, n, 3, "adaptive2d", "rough", in(0.25) * 0.08, in(0.51) / 3,
                     "load 8 % of D, three levels of 0.68 D in steel"),
             mh, p.refs(kernel::SubKind::Edge, slotTop),
             R"({"area":"outside","bottomOffset":)" + num(-kSlot1) + R"(,"stepover":8,"stepdown":)" + num(in(0.25)) +
                 R"(,"stockToLeaveWall":)" + num(in(0.005)) + R"(,"rampAngle":2})");
    }
    {
        const std::string n = "Finish slot from the top";
        p.op(s1, n, "contour2d", 3,
             p.feeds(s1, n, 3, "contour2d", "finish", in(0.025), in(0.51),
                     "finish preset; cuts 0.005 in at full depth, fed as for 0.025 (0.1 D)"),
             contourHeights(-kSlot1), p.refs(kernel::SubKind::Edge, slotTop),
             R"({"side":"inside","direction":"climb","compensation":"computer","leadType":"none","rampAngle":2})");
    }
    {
        const std::string n = "Finish profile, G41 with spring pass";
        p.op(s1, n, "contour2d", 2,
             p.feeds(s1, n, 2, "contour2d", "finish", in(0.05), in(0.905),
                     "finish preset; cuts 0.01 in at full depth, fed as for 0.05 (0.1 D) to keep chip thinning low"),
             mh, p.refs(kernel::SubKind::Edge, bottomOutline),
             R"({"side":"outside","direction":"climb","compensation":"control","springPass":true,)"
             R"("leadType":"arc","leadLength":)" +
                 num(in(0.1)) + "}");
    }
    {
        const std::string n = "Spot drill";
        p.op(s1, n, "drill", 4, p.feeds(s1, n, 4, "drill", "spot", 0, 0, "spot preset; 0.21 in spot (edge break)"), dh,
             p.refs(kernel::SubKind::Face, tappedBores), R"({"cycle":"spot","spotDiameter":)" + num(in(0.21)) + "}");
    }
    {
        const std::string n = "Peck drill #21";
        p.op(s1, n, "drill", 5, p.feeds(s1, n, 5, "drill", "drill", 0, 0, "drill preset; pecks of 0.5 D in steel"), dh,
             p.refs(kernel::SubKind::Face, tappedBores),
             R"({"cycle":"peck","peck":)" + num(in(0.08)) + R"(,"breakthrough":3.5})");
    }
    {
        const std::string n = "Tap #10-32";
        p.op(s1, n, "drill", 6, p.feeds(s1, n, 6, "drill", "tap", 0, 0, "tap preset; feed = pitch x rpm"), dh,
             p.refs(kernel::SubKind::Face, tappedBores), R"({"cycle":"tap","breakthrough":1})");
    }
    std::vector<std::uint32_t> topEdges = topOutline;
    topEdges.insert(topEdges.end(), slotTop.begin(), slotTop.end());
    {
        const std::string n = "Chamfer top edges";
        p.op(s1, n, "chamfer2d", 7,
             p.feeds(s1, n, 7, "chamfer2d", "chamfer", in(0.03), in(0.03) + 0.2, "chamfer preset; 0.03 x 45 deg"), mh,
             p.refs(kernel::SubKind::Edge, topEdges), R"({"width":)" + num(in(0.03)) + R"(,"tipOffset":0.2})");
    }

    // ---------- Setup 2: flipped, X0 Y0 Z0 on a machined corner ----------
    const std::string s2 =
        p.setup("OP2", kFanuc, kSteel, 3002, "BP3 OP2 FLIPPED - X0 Y0 Z0 ON MACHINED CORNER",
                R"({"type":"fromSetup","setup":")" + s1 + R"("})",
                R"({"zFace":)" + p.faceRef(bottomFace) + R"(,"origin":{"mode":"modelPoint"},"originVertex":)" +
                    p.ref(kernel::SubKind::Vertex, originVertex) + R"(,"workOffset":2})");
    {
        const std::string n = "Face to 0.875";
        p.op(s2, n, "face", 1,
             p.feeds(s2, n, 1, "face", "rough", in(0.375), kBottomSkin,
                     "end mill facing: stepover three quarters of D, one pass of 0.095"),
             mh, "", R"({"stepdown":)" + num(in(0.1)) + "}");
    }
    {
        const std::string n = "Rough slot from the back";
        // The area inside the slot's back outline (now on top), 0.415 below it, 0.02 into setup 1's: with the stock
        // carried from setup 1 only what is left is cut. 0.51 from the stock top in three levels of 0.17 (0.68 D).
        p.op(s2, n, "adaptive2d", 3,
             p.feeds(s2, n, 3, "adaptive2d", "rough", in(0.25) * 0.08, in(0.51) / 3,
                     "load 8 % of D, three levels of 0.68 D in steel"),
             mh, p.refs(kernel::SubKind::Edge, slotBottom),
             R"({"area":"outside","bottomOffset":)" + num(-kSlot2) + R"(,"stepover":8,"stepdown":)" + num(in(0.25)) +
                 R"(,"stockToLeaveWall":)" + num(in(0.005)) + R"(,"rampAngle":2})");
    }
    {
        const std::string n = "Finish slot from the back";
        p.op(s2, n, "contour2d", 3,
             p.feeds(s2, n, 3, "contour2d", "finish", in(0.025), in(0.51),
                     "finish preset; cuts 0.005 in at full depth, fed as for 0.025 (0.1 D)"),
             contourHeights(-kSlot2), p.refs(kernel::SubKind::Edge, slotBottom),
             R"({"side":"inside","direction":"climb","compensation":"computer","leadType":"none","rampAngle":2})");
    }
    {
        const std::string n = "Back pocket";
        p.op(s2, n, "pocket2d", 3,
             p.feeds(s2, n, 3, "pocket2d", "rough", in(0.25) * 0.4, in(0.05),
                     "rough preset; rings at 40 % of D, levels of 0.2 D in steel"),
             mh, p.faceRef(pocketFloor),
             R"({"stepover":40,"stepdown":)" + num(in(0.05)) + R"(,"finishWalls":true,"wallAllowance":)" +
                 num(in(0.005)) + R"(,"finishFloor":true,"floorAllowance":)" + num(in(0.005)) +
                 R"(,"entry":"helix","rampAngle":2})");
    }
    std::vector<std::uint32_t> backEdges = bottomOutline;
    backEdges.insert(backEdges.end(), slotBottom.begin(), slotBottom.end());
    backEdges.insert(backEdges.end(), pocketRim.begin(), pocketRim.end());
    {
        const std::string n = "Deburr back edges";
        p.op(s2, n, "chamfer2d", 7,
             p.feeds(s2, n, 7, "chamfer2d", "chamfer", in(0.015), in(0.015) + 0.2, "chamfer preset; 0.015 deburr"), mh,
             p.refs(kernel::SubKind::Edge, backEdges), R"({"width":)" + num(in(0.015)) + R"(,"tipOffset":0.2})");
    }
}

} // namespace ray::bench
