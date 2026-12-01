// Combinations nobody had tested together (CAM testing pass), on a small plate built through the app's actions as the
// benchmark parts are (bench_part.h), each posted, verified and simulated through the same api calls the app makes:
//   [combos][parts]    a setup on two work offsets: posted with subprograms by every shipped post, each program read
//                      back through its subprogram calls, compared and simulated (cam_verify_post); and the colour map
//                      (SimSession::deviation) of the simulated stock of both parts.
//   [combos][partless] a setup with no part body (the plate is its stock) machined from sketch curves and a sketch
//                      point, posted and verified.
//   [combos][stl]      an STL box imported as a solid body and used as a setup's stock, simulated, then carried to a
//                      second setup, simulated from the carried stock, with the colour map at its end.
#include "bench_part.h"

#include <ray/api.h>
#include <ray/cam.h>
#include <ray_api/cam_post.h>
#include <ray_api/cam_sim_session.h>
#include <ray_api/cam_sketch.h>
#include <ray_api/cam_verify_post.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace ray;
using namespace ray::bench;

namespace {

namespace fs = std::filesystem;

const std::string kSource = RAY_SOURCE_DIR;
const char* const kPosts[] = {"fanuc", "generic-iso", "haas-classic", "haas-ngc", "mazak-matrix", "mazak-smooth"};
const char* const kHaas = "haas-ngc";
const char* const kAl = "6061-T6";
constexpr double kL = 100, kW = 60, kT = 10;

std::string utf8(const fs::path& p)
{
    const std::u8string s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
}

class TempDir {
public:
    TempDir()
    {
        path_ = fs::temp_directory_path() / "raycad-bench-combos" / Uuid::generate().toString();
        fs::create_directories(path_);
    }
    ~TempDir()
    {
        std::error_code ec;
        fs::remove_all(path_, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    std::string file(const std::string& name) const { return utf8(path_ / name); }

private:
    fs::path path_;
};

bool near(double a, double b, double tol = 1e-6)
{
    return std::abs(a - b) < tol;
}

std::string heights()
{
    return R"({"clearance":20,"retract":5,"feedPlane":2,"top":0,"bottom":0})";
}

// The plate (100 x 60 x 10, its top at Z 10) with a sketch on its top: a 40 x 30 rectangle and a standalone point.
struct Plate {
    TempDir dir;
    std::unique_ptr<api::HeadlessApp> app;
    std::unique_ptr<Part> part;
    std::string topSketch;
    std::vector<std::uint32_t> bottomOutline;

    Plate()
    {
        api::AppOptions options;
        options.workerThreads = 4;
        options.userDataDir = dir.file("user");
        options.builtinLibraryDir = kSource + "/resources/library";
        app = api::makeHeadlessApp(std::move(options));
        REQUIRE(app != nullptr);
        part = std::make_unique<Part>(*app, 4, "C4");
        Part& p = *part;
        p.invoke("file.new", "{}");
        Sketch plate(p);
        plate.rect(0, 0, kL, kW);
        p.extrude(p.sketchOnXY(plate), kT, "new", false);
        const std::string top = p.datum(kT);
        Sketch marks(p);
        marks.rect(20, 15, 60, 45);
        marks.point(80, 30);
        topSketch = p.sketchOn(top, marks);
        p.build();
        bottomOutline = p.edges([](const kernel::CurveInfo& c) {
            if (c.type != kernel::CurveType::Line || !near(c.start.z, 0) || !near(c.end.z, 0))
                return false;
            const bool x0 = near(c.start.x, 0) && near(c.end.x, 0), x1 = near(c.start.x, kL) && near(c.end.x, kL);
            const bool y0 = near(c.start.y, 0) && near(c.end.y, 0), y1 = near(c.start.y, kW) && near(c.end.y, kW);
            return x0 || x1 || y0 || y1;
        });
        REQUIRE(bottomOutline.size() == 4);
        p.useShippedTool(2, "1/2 in 3FL carbide flat end mill", "CAT40 end mill holder 1/2 in, 63.5 mm gauge");
        p.useShippedTool(4, "1/2 in 90 deg carbide spot drill", "CAT40 ER32 collet chuck, 70 mm gauge");
        p.useShippedTool(1, "2 in 45 deg 4-insert face mill", "CAT40 shell mill arbour 3/4 in pilot, 50.8 mm gauge");
        p.embedLibrary({kHaas}, {kAl});
    }

    doc::DocStatePtr state() const { return part->document().document->state(); }
    doc::BuildResultPtr build() const { return part->document().document->build(); }

    // The finishing contour round the plate's bottom outline, the 1/2 in end mill (it takes the stock's side margin).
    std::string perimeter(const std::string& setup)
    {
        const std::string n = "Perimeter " + setup.substr(0, 4);
        return part->op(setup, n, "contour2d", 2,
                        part->feeds(setup, n, 2, "contour2d", "finish", 3, kT, "the stock's 3 mm side margin"),
                        heights(), part->refs(kernel::SubKind::Edge, bottomOutline),
                        R"({"side":"outside","direction":"climb","compensation":"computer","leadType":"arc"})");
    }

    // The sketch's curves and points (gap B7), by entity id.
    void sketchCurves(std::vector<std::string>* curves, std::vector<std::string>* points) const
    {
        for (const api::cam_sketch::SketchInfo& s : api::cam_sketch::sketchesOf(*state())) {
            if (s.id.value.toString() != topSketch)
                continue;
            for (const Uuid& c : s.curves)
                curves->push_back("\"" + c.toString() + "\"");
            for (const Uuid& pt : s.points)
                points->push_back("\"" + pt.toString() + "\"");
        }
    }

    // Every operation of the setup generated (in its order) and up to date.
    std::vector<std::shared_ptr<const cam::Toolpath>> generate(const std::string& setupId)
    {
        const doc::DocStatePtr st = state();
        const doc::BuildResultPtr b = build();
        const cam::Setup* setup = nullptr;
        for (const cam::Setup& s : st->cam->setups) {
            if (s.id.value.toString() == setupId)
                setup = &s;
        }
        REQUIRE(setup != nullptr);
        std::vector<std::shared_ptr<const cam::Toolpath>> out;
        for (const OperationId& op : setup->operations) {
            auto r = app->wait(app->cam()->generate(st, b, op), kWait);
            if (!r)
                FAIL(st->cam->operations.at(op).name << ": " << r.error().message);
            out.push_back(*r);
        }
        app->runUntil(
            [&] {
                const auto now = app->cam()->status(st, b);
                return std::all_of(setup->operations.begin(), setup->operations.end(), [&](const OperationId& op) {
                    const auto it = now.find(op);
                    return it != now.end() && it->second.status == cam::OpStatus::UpToDate;
                });
            },
            kWait);
        return out;
    }

    Result<api::cam_post::Posted> post(const std::string& setupId, const std::string& postId, bool subprograms)
    {
        api::cam_post::Inputs in;
        in.setup = SetupId{Uuid::fromString(setupId)};
        in.state = state();
        in.build = build();
        in.statuses = app->cam()->status(in.state, in.build);
        for (const lib::LibraryStack::RootInfo& r : app->libraries()->roots())
            in.libraryRoots.push_back(r.dir);
        in.documentName = "C4";
        api::cam_post::Settings s;
        s.postId = postId;
        if (subprograms)
            s.properties["subprograms"] = "true";
        JobContext ctx;
        return api::cam_post::run(in, s, ctx);
    }

    api::cam_verify_post::Report verify(const api::cam_post::Posted& posted,
                                        std::shared_ptr<const cam::CarriedStock> start = nullptr)
    {
        api::cam_verify_post::Options o;
        o.startStock = std::move(start);
        JobContext ctx;
        auto report = api::cam_verify_post::verify(posted, state(), build(), o, app->jobs(), ctx);
        if (!report)
            FAIL("verify: " << report.error().message);
        INFO(api::cam_verify_post::reportText(*report, o.toleranceMm));
        CHECK(report->matches(o.toleranceMm));
        CHECK(report->unrecognisedLines.empty());
        CHECK(report->simulated);
        CHECK(report->newEvents == 0);
        return *report;
    }

    // The setup simulated (cell 0.5 mm) and compared with the design (tolerance 0.05 mm).
    struct Simulated {
        std::shared_ptr<api::cam_sim::RunResult> run;
        std::optional<api::cam_sim::SimSession::Deviation> deviation;
    };
    Simulated simulate(const std::string& setupId, const std::vector<std::shared_ptr<const cam::Toolpath>>& paths,
                       std::shared_ptr<const cam::CarriedStock> start = nullptr)
    {
        api::cam_sim::SimSession session(app->jobs());
        api::cam_sim::RunRequest r;
        r.state = state();
        r.build = build();
        r.setup = SetupId{Uuid::fromString(setupId)};
        r.toolpaths = paths;
        r.toolNumbers.assign(paths.size(), 0);
        r.startStock = std::move(start);
        r.cellMm = 0.5;
        r.mesh.budget = 400'000;
        JobContext ctx;
        auto run = session.run(r, ctx);
        if (!run)
            FAIL("simulate: " << run.error().message);
        Simulated out;
        out.run = *run;
        auto d = session.deviation(0.05, 2.0, ctx);
        if (d)
            out.deviation = std::move(*d);
        else
            UNSCOPED_INFO("deviation: " << d.error().message);
        return out;
    }
};

int errors(const api::cam_sim::RunResult& run)
{
    int n = 0;
    for (const sim::SimEvent& e : run.events) {
        if (e.severity == sim::Severity::Error) {
            UNSCOPED_INFO("error event: " << e.message);
            ++n;
        }
    }
    return n;
}

std::string boxStock(double side)
{
    return R"({"type":"box","xNeg":)" + num(side) + R"(,"xPos":)" + num(side) + R"(,"yNeg":)" + num(side) +
           R"(,"yPos":)" + num(side) + R"(,"zNeg":0,"zPos":0})";
}

const char* const kWcs = R"({"origin":{"mode":"stockCorner","corner":0},"workOffset":1})";

} // namespace

TEST_CASE("two work offsets: subprograms by every post, read back, compared and simulated; the colour map of both",
          "[bench][combos][parts]")
{
    Plate plate;
    Part& p = *plate.part;
    const std::string s = p.setup("TWO", kHaas, kAl, 2001, "TWO PARTS", boxStock(3), kWcs);
    plate.perimeter(s);
    p.invoke("cam.setup.edit",
             R"({"id":")" + s +
                 R"(","parts":{"mode":"offsets","order":"byTool","copies":[{"workOffset":2,"x":150,"y":0}]}})");
    p.build();
    const auto paths = plate.generate(s);
    for (const char* post : kPosts) {
        INFO("post " << post);
        auto posted = plate.post(s, post, true);
        if (!posted)
            FAIL("post: " << posted.error().message);
        const std::string& text = posted->output.text;
        CHECK((text.find("M98 P") != std::string::npos || text.find("M97 P") != std::string::npos));
        const auto report = plate.verify(*posted);
        CHECK(report.partsSimulated == 2);
    }
    // The colour map: both parts' stock against their own part, so nothing reads as far from the design.
    const auto sim = plate.simulate(s, paths);
    CHECK(errors(*sim.run) == 0);
    REQUIRE(sim.deviation.has_value());
    INFO("stock left up to " << sim.deviation->maxLeftover << " mm, gouges up to " << sim.deviation->maxGouge);
    CHECK(sim.deviation->maxLeftover < 1.0); // the second part compared with the first would read the 2 mm clamp
    CHECK(sim.deviation->maxGouge < 0.5);
    CHECK(sim.deviation->left != nullptr);
}

TEST_CASE("a setup with no part body, machined from sketch curves and a point, posted and verified",
          "[bench][combos][partless]")
{
    Plate plate;
    Part& p = *plate.part;
    const std::string s = p.setup("PLATE", kHaas, kAl, 2002, "PLATE FROM SKETCH", boxStock(0), kWcs);
    p.invoke("cam.setup.edit",
             R"({"id":")" + s + R"(","partBodies":[],"stock":{"type":"solid","body":")" + p.body() + R"("}})");
    std::vector<std::string> curves, points;
    plate.sketchCurves(&curves, &points);
    REQUIRE(curves.size() == 4);
    REQUIRE(points.size() == 1);
    const auto join = [](const std::vector<std::string>& v) {
        std::string out;
        for (const std::string& x : v)
            out += (out.empty() ? "" : ",") + x;
        return out;
    };
    const std::string pocket =
        p.op(s, "Sketch pocket", "pocket2d", 2,
             p.feeds(s, "Sketch pocket", 2, "pocket2d", "rough", 5, 2, "a 2 mm pocket inside the sketch rectangle"),
             heights(), "", R"({"area":"outside","bottomOffset":-2,"stepdown":2})");
    p.invoke("cam.operation.edit", R"({"id":")" + pocket + R"(","sketchGeometry":[{"sketch":")" + plate.topSketch +
                                       R"(","entities":[)" + join(curves) + "]}]}");
    const std::string spot =
        p.op(s, "Sketch spot", "drill", 4, p.feeds(s, "Sketch spot", 4, "drill", "spot", 0, 0, "spot at the point"),
             heights(), "", R"({"cycle":"spot","spotDiameter":4})");
    p.invoke("cam.operation.edit", R"({"id":")" + spot + R"(","sketchGeometry":[{"sketch":")" + plate.topSketch +
                                       R"(","entities":[)" + join(points) + "]}]}");
    p.build();
    REQUIRE(plate.state()->cam->setups.back().partBodies.empty());
    const auto paths = plate.generate(s);
    REQUIRE(paths.size() == 2);
    for (const char* post : {"fanuc", "haas-ngc", "mazak-smooth"}) {
        INFO("post " << post);
        auto posted = plate.post(s, post, false);
        if (!posted)
            FAIL("post: " << posted.error().message);
        plate.verify(*posted);
    }
    const auto sim = plate.simulate(s, paths);
    CHECK(errors(*sim.run) == 0);
    // No part: nothing to compare with, said so (not a crash).
    CHECK_FALSE(sim.deviation.has_value());
}

TEST_CASE("an STL box as a setup's solid stock, simulated and carried to the next setup", "[bench][combos][stl]")
{
    Plate plate;
    Part& p = *plate.part;
    // A closed box 110 x 70 x 14 round the plate (5 mm beyond its sides, 4 mm above its top), as ASCII STL.
    const double x0 = -5, y0 = -5, z0 = 0, x1 = kL + 5, y1 = kW + 5, z1 = kT + 4;
    const double v[8][3] = {{x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0},
                            {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}};
    const int tris[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4},
                             {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
    std::string stl = "solid STL stock\n";
    for (const auto& t : tris) {
        stl += "facet normal 0 0 0\nouter loop\n";
        for (const int k : t)
            stl += "vertex " + num(v[k][0]) + " " + num(v[k][1]) + " " + num(v[k][2]) + "\n";
        stl += "endloop\nendfacet\n";
    }
    stl += "endsolid\n";
    const std::string path = plate.dir.file("stock.stl");
    std::ofstream(fs::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())), std::ios::binary)
        << stl;
    p.invoke("file.import", R"({"path":)" + jsonString(path) + R"(,"units":"mm","name":"STL stock"})");
    p.build();
    std::string stock;
    for (const doc::Body& b : plate.state()->bodies) {
        UNSCOPED_INFO("body '" << b.name << "' " << b.extraJson);
        if (b.extraJson.find("\"mesh\"") != std::string::npos)
            stock = b.id.value.toString();
    }
    REQUIRE_FALSE(stock.empty());
    REQUIRE(plate.build()->bodies.at(BodyId{Uuid::fromString(stock)}).shape.count(kernel::SubKind::Solid) == 1);

    // Setup 1: the STL box is the stock; the perimeter takes its sides off.
    const std::string s1 = p.setup("STL", kHaas, kAl, 2003, "STL STOCK", boxStock(0), kWcs);
    p.invoke("cam.setup.edit", R"({"id":")" + s1 + R"(","stock":{"type":"solid","body":")" + stock + R"("}})");
    plate.perimeter(s1);
    p.build();
    const auto paths1 = plate.generate(s1);
    const auto sim1 = plate.simulate(s1, paths1);
    CHECK(errors(*sim1.run) == 0);
    REQUIRE(sim1.deviation.has_value());
    // The 4 mm above the plate is still there: past the comparison's 2 mm range ("or more").
    CHECK(sim1.deviation->maxLeftover >= sim1.deviation->clampMm - 1e-9);

    // Setup 2: from setup 1's stock, faced down to the plate's top.
    const std::string s2 =
        p.setup("CARRIED", kHaas, kAl, 2004, "CARRIED", R"({"type":"fromSetup","setup":")" + s1 + "\"}", kWcs);
    p.op(s2, "Face", "face", 1, p.feeds(s2, "Face", 1, "face", "", 38, 4, "the 4 mm above the plate"), heights(), "",
         R"({"stepdown":2})");
    p.build();
    const auto paths2 = plate.generate(s2);
    auto carried = plate.app->wait(
        plate.app->cam()->carriedStock(plate.state(), plate.build(), SetupId{Uuid::fromString(s2)}), kWait);
    if (!carried)
        FAIL("carried stock: " << carried.error().message);
    const auto sim2 = plate.simulate(s2, paths2, *carried);
    CHECK(errors(*sim2.run) == 0);
    REQUIRE(sim2.deviation.has_value());
    INFO("stock left up to " << sim2.deviation->maxLeftover << " mm");
    CHECK(sim2.deviation->maxLeftover < 1.0); // sides and top taken off: the plate is left
    // And its program posts and verifies from the carried stock.
    auto posted = plate.post(s2, "haas-ngc", false);
    if (!posted)
        FAIL("post: " << posted.error().message);
    plate.verify(*posted, *carried);
}
