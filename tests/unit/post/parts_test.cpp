// Several parts per setup (gap 6): every shipped post on a two-tool program run at two work offsets (by tool and by
// part) and on a pattern of two parts at one offset. Checks what a machinist must be able to rely on: between parts at
// different offsets the tool goes up (the retract of a tool change) and the spindle stops before the new G5x, and
// every mode is restated after it (units, G90, the new offset, plane, S and M3, G43 with H) as after a tool change; no
// tool change happens between the parts of one tool; a pattern moves the program and changes no offset.
// To write the programs out (for docs/post_review): set RAYCAD_PARTS_PRODUCED=<dir> and run "[parts]".
#include "engine.h"
#include "post_test_util.h"
#include "setupsheet.h"
#include "shipped_matrix.h"

#include <ray/cam.h>
#include <ray/post.h>
#include <ray_gcode/reader.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace ray;
using namespace ray::post;
using namespace ray::post::test;
using namespace ray::post::test::shipped;

namespace {

// Face with T1, then a contour with T2, each one short toolpath.
Program twoTools()
{
    Program p = titled(3001, "Two parts");
    {
        cam::Toolpath& t =
            millSection(p, "Face top", 1, makeTool("50 mm face mill", lib::ToolType::FaceMill, 50, 5), 2500);
        t.moves.push_back(rapid(-mm(30), mm(12), mm(25)));
        t.moves.push_back(rapid(-mm(30), mm(12), mm(2)));
        t.moves.push_back(linear(-mm(30), mm(12), 0, mmPerMin(400), MoveRole::Plunge));
        t.moves.push_back(linear(mm(80), mm(12), 0, mmPerMin(1200)));
        t.moves.push_back(rapid(mm(80), mm(12), mm(25)));
    }
    {
        cam::Toolpath& t = millSection(p, "Contour", 2, endMill(10, "10 mm end mill"), 6000);
        t.moves.push_back(rapid(-mm(10), -mm(10), mm(25)));
        t.moves.push_back(rapid(-mm(10), -mm(10), mm(2)));
        t.moves.push_back(linear(-mm(10), -mm(10), -mm(5), mmPerMin(300), MoveRole::Plunge));
        t.moves.push_back(linear(mm(60), -mm(10), -mm(5), mmPerMin(900)));
        t.moves.push_back(rapid(mm(60), -mm(10), mm(25)));
    }
    return p;
}

// The job of `p` laid out over `parts` as cam_parts::layout lays it out for posting.
struct Laid {
    PostJob job;
    std::vector<cam::Toolpath> moved; // stable: reserved before use
};
void layOut(const Program& p, Laid& out)
{
    out.job = p.job();
    const std::vector<PostSection> one = out.job.sections;
    out.job.sections.clear();
    const std::vector<cam::PartInstance> parts = cam::partInstances(p.setup);
    std::vector<int> numbers;
    for (const PostSection& s : one)
        numbers.push_back(s.op->tool.toolNumber);
    const auto order = cam::programOrder(p.setup.parts.order, numbers, parts.size());
    out.moved.reserve(order.size());
    for (const auto& [op, part] : order) {
        PostSection s = one[op];
        if (parts[part].translated) {
            out.moved.push_back(cam::translatedToolpath(*s.toolpath, parts[part].dx, parts[part].dy));
            s.toolpath = &out.moved.back();
        }
        if (parts.size() > 1) {
            s.workOffset = parts[part].workOffset;
            s.part = static_cast<int>(part) + 1;
            s.partCount = static_cast<int>(parts.size());
        }
        out.job.sections.push_back(s);
    }
}

std::string run(const std::string& post, const Program& p, const std::string& file,
                const std::map<std::string, std::string>& properties = {})
{
    Laid laid;
    layOut(p, laid);
    laid.job.documentName = "parts";
    for (const auto& [k, v] : properties)
        laid.job.properties[k] = v;
    QuickJsPostEngine engine;
    JobContext ctx;
    auto out = engine.run(shippedPost(post), laid.job, ctx);
    if (!out) {
        FAIL(post << ": " << out.error().message);
    }
    if (const char* dir = std::getenv("RAYCAD_PARTS_PRODUCED")) {
        std::filesystem::create_directories(std::filesystem::path(dir) / post);
        std::ofstream(std::filesystem::path(dir) / post / file, std::ios::binary) << out->text;
    }
    return out->text;
}

// The first line from `from` on with `text` outside a comment (a block; comments are whole lines here, or follow it).
std::size_t lineWith(const std::vector<std::string>& lines, const std::string& text, std::size_t from = 0)
{
    for (std::size_t i = from; i < lines.size(); ++i) {
        const std::string block = lines[i].substr(0, lines[i].find('('));
        if (block.find(text) != std::string::npos)
            return i;
    }
    return lines.size();
}
std::size_t commentWith(const std::vector<std::string>& lines, const std::string& text)
{
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (lines[i].find('(') != std::string::npos && lines[i].find(text) != std::string::npos)
            return i;
    }
    return lines.size();
}

bool hasWord(const std::string& line, const std::string& word)
{
    const auto at = line.find(word);
    if (at == std::string::npos)
        return false;
    const std::size_t end = at + word.size();
    return end == line.size() || line[end] == ' ' || line[end] == '(';
}

} // namespace

TEST_CASE("several work offsets: each tool on every part, retracted and restated at each offset change",
          "[post][parts]")
{
    for (const std::string& post : allPosts()) {
        INFO(post);
        Program p = twoTools();
        p.machine = machineFor(post);
        p.setup.wcs.workOffset = 1;
        p.setup.parts.mode = cam::PartInstances::Mode::Offsets;
        p.setup.parts.order = cam::PartInstances::Order::ByTool;
        p.setup.parts.copies = {cam::PartCopy{2, 120, 0}};
        const auto l = lines(run(post, p, "offsets_bytool.nc"));
        // The second part of T1: the offset change, after Z went up and the spindle stopped, with no tool change.
        const std::size_t part2 =
            commentWith(l, "PART 2 OF 2") < l.size() ? commentWith(l, "PART 2 OF 2") : commentWith(l, "part 2 of 2");
        REQUIRE(part2 < l.size());
        const std::size_t firstTool = lineWith(l, "M6") < l.size() ? lineWith(l, "M6") : lineWith(l, "M06");
        REQUIRE(firstTool < part2);
        bool retracted = false, stopped = false, changed = false;
        for (std::size_t i = firstTool + 1; i < part2; ++i) {
            retracted = retracted || l[i].find("G28") != std::string::npos || l[i].find("G53") != std::string::npos;
            stopped = stopped || hasWord(l[i], "M5") || hasWord(l[i], "M05");
            changed = changed || l[i].find("M6") != std::string::npos || l[i].find("M06") != std::string::npos;
        }
        CHECK(retracted);
        CHECK(stopped);
        CHECK_FALSE(changed);
        // After it: G55 with G90 and the first X Y, the spindle, then G43 with H before any feed move.
        const std::size_t g55 = lineWith(l, "G55", part2);
        REQUIRE(g55 < l.size());
        CHECK(l[g55].find("G90") != std::string::npos);
        CHECK(l[g55].find("X") != std::string::npos);
        const std::size_t g43 = lineWith(l, "G43", g55);
        REQUIRE(g43 < l.size());
        const std::size_t spindle = lineWith(l, "S2500", g55);
        CHECK(spindle < g43);
        for (std::size_t i = g55; i < g43; ++i) {
            INFO(l[i]);
            CHECK_FALSE((hasWord(l[i], "G1") || hasWord(l[i], "G01"))); // no feed move before the length offset
        }
        // Back to G54 for T2's first part, after the tool change.
        const std::size_t secondTool = lineWith(l, "T2", g55);
        REQUIRE(secondTool < l.size());
        CHECK(lineWith(l, "G54", secondTool) < l.size());
    }
}

TEST_CASE("several work offsets, whole program per part; a pattern moves the program at one offset", "[post][parts]")
{
    for (const std::string& post : allPosts()) {
        INFO(post);
        {
            Program p = twoTools();
            p.machine = machineFor(post);
            p.setup.parts.mode = cam::PartInstances::Mode::Offsets;
            p.setup.parts.order = cam::PartInstances::Order::ByPart;
            p.setup.parts.copies = {cam::PartCopy{2, 0, 0}};
            const std::string text = run(post, p, "offsets_bypart.nc");
            // T1, T2 on G54, then T1, T2 on G55: four tool changes.
            std::size_t changes = 0;
            for (const std::string& line : lines(text))
                changes += line.find("M6") != std::string::npos || line.find("M06") != std::string::npos ? 1 : 0;
            CHECK(changes == 4);
            CHECK(text.find("G55") != std::string::npos);
        }
        {
            Program p = twoTools();
            p.machine = machineFor(post);
            p.setup.parts.mode = cam::PartInstances::Mode::Pattern;
            p.setup.parts.order = cam::PartInstances::Order::ByTool;
            p.setup.parts.countX = 2;
            p.setup.parts.pitchX = 100;
            const std::string text = run(post, p, "pattern_bytool.nc");
            CHECK(text.find("G55") == std::string::npos);
            CHECK(text.find("X180.") != std::string::npos); // the face pass's end, 80 mm, moved by 100 mm
            std::size_t changes = 0;
            for (const std::string& line : lines(text))
                changes += line.find("M6") != std::string::npos || line.find("M06") != std::string::npos ? 1 : 0;
            CHECK(changes == 2);
        }
    }
}

TEST_CASE("the setup sheet writes work offsets as the setup's post does", "[post][parts]")
{
    CHECK(sheet::workOffsetCode(2) == "G55");
    CHECK(sheet::workOffsetCode(8) == "G54.1 P2"); // no post known: FANUC's form, as before
    CHECK(sheet::workOffsetCode(8, "fanuc") == "G54.1 P2");
    CHECK(sheet::workOffsetCode(8, "mazak-smooth") == "G54.1 P2");
    CHECK(sheet::workOffsetCode(7, "haas-ngc") == "G110");
    CHECK(sheet::workOffsetCode(26, "haas-classic") == "G129");
    CHECK(sheet::workOffsetCode(27, "haas-ngc") == "G154 P21");
    CHECK(sheet::workOffsetCode(9, "generic-iso") == "G59.3");
}

TEST_CASE("the program order of several parts", "[post][parts]")
{
    const std::vector<int> tools{1, 1, 2, 3};
    using O = cam::PartInstances::Order;
    using P = std::pair<std::size_t, std::size_t>;
    CHECK(cam::programOrder(O::ByTool, tools, 1) == std::vector<P>{{0, 0}, {1, 0}, {2, 0}, {3, 0}});
    CHECK(cam::programOrder(O::ByPart, tools, 2) ==
          std::vector<P>{{0, 0}, {1, 0}, {2, 0}, {3, 0}, {0, 1}, {1, 1}, {2, 1}, {3, 1}});
    CHECK(cam::programOrder(O::ByTool, tools, 2) ==
          std::vector<P>{{0, 0}, {1, 0}, {0, 1}, {1, 1}, {2, 0}, {2, 1}, {3, 0}, {3, 1}});
    cam::Setup s;
    s.wcs.workOffset = 3;
    CHECK(cam::partInstances(s).size() == 1);
    s.parts.mode = cam::PartInstances::Mode::Pattern;
    s.parts.countX = 3;
    s.parts.countY = 2;
    s.parts.pitchX = 50;
    s.parts.pitchY = -40;
    const auto parts = cam::partInstances(s);
    REQUIRE(parts.size() == 6);
    CHECK(parts[0].translated);
    CHECK(parts[5].dx == mm(100));
    CHECK(parts[5].dy == -mm(40));
    CHECK(parts[5].workOffset == 3);
}

// Feature B14 item 2: with the host property "subprograms" the operation repeated at the second work offset is written
// once and called (M98 P / O..M99; Haas M97 P / N..M99) for each part, and the program moves the tool exactly as the
// program written out in full (read back by the product's G-code reader, which expands the calls).
TEST_CASE("several work offsets with subprograms: written once, called per part, the same motion", "[post][parts]")
{
    for (const std::string& post : allPosts()) {
        INFO(post);
        Program p = twoTools();
        p.machine = machineFor(post);
        p.setup.wcs.workOffset = 1;
        p.setup.parts.mode = cam::PartInstances::Mode::Offsets;
        p.setup.parts.order = cam::PartInstances::Order::ByTool;
        p.setup.parts.copies = {cam::PartCopy{2, 120, 0}};
        const std::string full = run(post, p, "offsets_full.nc");
        const std::string subs = run(post, p, "offsets_subprograms.nc", {{"subprograms", "true"}});
        const bool haas = post.rfind("haas", 0) == 0;
        const std::string call = haas ? "M97 P9000" : "M98 P";
        CHECK(full.find(call) == std::string::npos);
        INFO(subs);
        CHECK(subs.find(call) != std::string::npos);
        CHECK(subs.find("M99") != std::string::npos);
        CHECK(subs.find("M99") > subs.find(haas ? "M30" : "M30"));
        gcode::ReadOptions o;
        o.dialect = haas ? gcode::Dialect::Haas : gcode::Dialect::FanucLike;
        auto a = gcode::read(full, o);
        auto b = gcode::read(subs, o);
        REQUIRE(a);
        REQUIRE(b);
        CHECK(b->summary.errors == 0);
        CHECK(b->summary.unrecognisedLines.empty());
        REQUIRE(a->motions.size() == b->motions.size());
        for (std::size_t k = 0; k < a->motions.size(); ++k) {
            INFO("motion " << k);
            CHECK(a->motions[k].to.x == b->motions[k].to.x);
            CHECK(a->motions[k].to.y == b->motions[k].to.y);
            CHECK(a->motions[k].to.z == b->motions[k].to.z);
        }
        // Calls were made: some motions run inside a subprogram, attributed to their call's line.
        CHECK(std::any_of(b->motions.begin(), b->motions.end(),
                          [](const gcode::Motion& m) { return m.callLine != gcode::kNoMotion; }));
    }
}
