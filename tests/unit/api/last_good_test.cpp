// The last good values of broken dimensions, kept by the app in the step that broke them (ray_api/drawing.h "The last
// good value of a broken dimension", src/api/last_good.cpp): a scripted model edit that breaks dimensions on a sheet
// no view shows and in a second drawing keeps their values without an undo step of its own; one undo restores
// everything, redo brings it back; a crash recovery replays to the same state; a save and reopen keep it; a model edit
// that leaves the dimensions measuring, and opening or recovering a document, add nothing.
#include "api_test_util.h"

#include "json.h"

#include <ray_api/drawing.h>
#include <ray_drawing/model.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <vector>

using ray::api::Caller;
using ray::api::OpenDocument;
using ray::test::kWait;
using ray::test::makeTestApp;
namespace json = ray::api::json;
namespace dr = ray::drawing;

namespace {

std::string id(char kind, int n)
{
    char tail[13];
    std::snprintf(tail, sizeof tail, "%012x", n);
    return std::string(1, kind) + "0000000-0000-4000-8000-" + tail;
}

std::string invoke(ray::api::HeadlessApp& app, const std::string& action, const std::string& args,
                   Caller caller = Caller::User)
{
    auto done = app.wait(app.actions().invoke(action, args, caller), kWait);
    if (!done) {
        FAIL(action << " failed: " << done.error().message);
    }
    return done->resultJson;
}

// A 40 x 20 rectangle with a circle of radius 4 at (30, 10): a plate with a through hole once extruded.
std::string plateSketch()
{
    auto pt = [](int n, double x, double y) {
        return R"({"id":")" + id('e', n) + R"(","type":"point","x":)" + std::to_string(x) + R"(,"y":)" +
               std::to_string(y) + "}";
    };
    auto line = [](int n, int a, int b) {
        return R"({"id":")" + id('e', n) + R"(","type":"line","a":")" + id('e', a) + R"(","b":")" + id('e', b) +
               R"("})";
    };
    return R"({"entities":[)" + pt(1, 0, 0) + "," + pt(2, 40, 0) + "," + pt(3, 40, 20) + "," + pt(4, 0, 20) + "," +
           line(5, 1, 2) + "," + line(6, 2, 3) + "," + line(7, 3, 4) + "," + line(8, 4, 1) + "," + pt(9, 30, 10) +
           R"(,{"id":")" + id('e', 10) + R"(","type":"circle","center":")" + id('e', 9) +
           R"(","radius":4}],"constraints":[]})";
}

bool at(ray::Vec3 a, ray::Vec3 b)
{
    return std::abs(a.x - b.x) < 1e-9 && std::abs(a.y - b.y) < 1e-9 && std::abs(a.z - b.z) < 1e-9;
}

dr::AnnotationId annotationId(int n)
{
    return dr::AnnotationId{ray::Uuid::fromString(id('7', n))};
}

// The plate, in an app whose user data folder keeps recovery journals.
struct Plate {
    std::unique_ptr<ray::api::HeadlessApp> app;
    OpenDocument* od = nullptr;
    std::string body = id('b', 1);

    explicit Plate(const std::string& userData)
    {
        app = makeTestApp(userData);
        invoke(*app, "file.new", "{}");
        invoke(*app, "feature.sketch.add",
               R"({"id":")" + id('f', 1) + R"(","props":{"plane":{"principal":"xy"},"sketch":)" + plateSketch() + "}}");
        invoke(*app, "feature.extrude.add",
               R"({"id":")" + id('f', 2) + R"(","props":{"sketch":")" + id('f', 1) +
                   R"(","distance":"10 mm","operation":"new","target":")" + body + R"("}})");
        od = app->active();
        REQUIRE(od != nullptr);
        REQUIRE(app->waitForBuild(*od, kWait));
    }
    const ray::kernel::Shape& shape() const { return od->document->build()->bodies.begin()->second.shape; }
    // The persistent reference of the first edge `pick` accepts.
    dr::GeomRef edge(const std::function<bool(const ray::kernel::CurveInfo&)>& pick) const
    {
        std::optional<std::uint32_t> found;
        for (std::uint32_t i = 0; i < shape().count(ray::kernel::SubKind::Edge) && !found; ++i) {
            auto c = ray::kernel::curveInfo(shape(), ray::kernel::SubId{ray::kernel::SubKind::Edge, i});
            if (c && pick(*c)) {
                found = i;
            }
        }
        REQUIRE(found.has_value());
        auto made = json::parse(
            invoke(*app, "model.reference",
                   R"({"body":")" + body + R"(","kind":"edge","index":)" + std::to_string(found.value_or(0)) + "}"));
        REQUIRE(made);
        auto ref = ray::naming::topoRefFromJson(json::write(*made->find("ref")));
        REQUIRE(ref);
        dr::GeomRef g;
        g.topo = *ref;
        return g;
    }
    void run(const ray::doc::Command& c) const { invoke(*app, c.name, c.argsJson); }
};

std::string hashOf(const OpenDocument& od)
{
    return od.document->state()->stateHash().hex();
}

// The last good value of annotation `n` of the open document, wherever it is; nullopt when there is no such one.
std::optional<std::vector<std::string>> lastGood(const OpenDocument& od, int n)
{
    const ray::doc::DocStatePtr state = od.document->state();
    if (!state->drawings) {
        return std::nullopt;
    }
    for (const dr::Drawing& d : state->drawings->drawings) {
        for (const dr::Sheet& s : d.sheets) {
            if (const dr::Annotation* a = dr::findAnnotation(s, annotationId(n))) {
                return a->lastGood;
            }
        }
    }
    return std::nullopt;
}

// The rebuild of the document finished, and a moment for what it sets off (a job that finds nothing to keep) to run.
void settle(ray::api::HeadlessApp& app, OpenDocument& od)
{
    REQUIRE(app.waitForBuild(od, kWait));
    app.runUntil([] { return false; }, std::chrono::milliseconds(1500));
    REQUIRE(app.waitForBuild(od, kWait));
}

} // namespace

TEST_CASE("a scripted edit that breaks dimensions keeps their last values in its own undo step, every drawing and "
          "sheet, through undo, redo, recovery and a save",
          "[api][drawing][lastgood]")
{
    ray::test::TempDir dir;
    const std::string userData = dir.file("user");
    const std::string path = dir.file("plate.raycad");
    std::string keptHash, beforeBreakHash;
    std::size_t steps = 0;
    {
        Plate p(userData);
        const dr::GeomRef hole = p.edge([](const ray::kernel::CurveInfo& c) {
            return c.type == ray::kernel::CurveType::Circle && at(c.center, {30, 10, 10});
        });
        const dr::GeomRef length = p.edge([](const ray::kernel::CurveInfo& c) {
            return c.type == ray::kernel::CurveType::Line && ((at(c.start, {0, 0, 10}) && at(c.end, {40, 0, 10})) ||
                                                              (at(c.start, {40, 0, 10}) && at(c.end, {0, 0, 10})));
        });

        // Drawing 1: an empty cover sheet first (the sheet a drawing view shows), the part's views on its second.
        ray::api::drawing::NewDrawingOptions o;
        o.name = "Plate";
        o.seed = ray::Uuid::fromString(id('9', 1));
        auto first = ray::api::drawing::newDrawing(*p.od->document->state(), *p.od->document->build(), o);
        REQUIRE(first);
        dr::Sheet cover;
        cover.id = dr::SheetId{ray::Uuid::fromString(id('5', 1))};
        cover.name = "Cover";
        cover.size = first->sheets[0].size;
        cover.orientation = first->sheets[0].orientation;
        cover.scale = first->sheets[0].scale;
        first->sheets.insert(first->sheets.begin(), cover);
        p.run(ray::api::drawing::addCommand(*first, "New Drawing"));
        // Drawing 2: the part's views on its one sheet.
        o.name = "Plate copy";
        o.seed = ray::Uuid::fromString(id('9', 2));
        auto second = ray::api::drawing::newDrawing(*p.od->document->state(), *p.od->document->build(), o);
        REQUIRE(second);
        p.run(ray::api::drawing::addCommand(*second, "New Drawing"));
        const auto add = [&](const dr::Drawing& d, std::size_t sheet, int n, dr::AnnotationKind kind,
                             const dr::GeomRef& ref) {
            dr::Annotation a;
            a.id = annotationId(n);
            a.view = d.sheets[sheet].views[1].id; // the view from the top
            a.kind = kind;
            a.refs = {ref};
            a.textPos = {30, 30};
            p.run(ray::api::drawing::annotationAddCommand(d.id, d.sheets[sheet].id, a));
        };
        add(*first, 1, 1, dr::AnnotationKind::Diameter, hole);
        add(*first, 1, 3, dr::AnnotationKind::Linear, length);
        add(*second, 0, 2, dr::AnnotationKind::Diameter, hole);
        settle(*p.app, *p.od);
        steps = p.od->document->undoCount();
        CHECK(steps == 7); // the sketch, the extrude, two drawings and three dimensions: nothing more
        for (int n : {1, 2, 3}) {
            INFO("dimension " << n);
            REQUIRE(lastGood(*p.od, n));
            CHECK(lastGood(*p.od, n)->empty());
        }
        REQUIRE(p.app->wait(p.app->save(*p.od, path), kWait));
        CHECK_FALSE(p.od->document->dirty());

        // A model edit that leaves every dimension measuring: its own step only, and undo is clean again.
        invoke(*p.app, "feature.extrude.edit", R"({"id":")" + id('f', 2) + R"(","props":{"distance":"12 mm"}})");
        const std::string edited = hashOf(*p.od);
        settle(*p.app, *p.od);
        CHECK(hashOf(*p.od) == edited);
        CHECK(p.od->document->undoCount() == steps + 1);
        for (int n : {1, 2, 3}) {
            CHECK(lastGood(*p.od, n)->empty());
        }
        REQUIRE(p.app->wait(p.app->actions().invoke("edit.undo", "", Caller::User), kWait));
        CHECK_FALSE(p.od->document->dirty());
        REQUIRE(p.app->wait(p.app->actions().invoke("edit.redo", "", Caller::User), kWait));
        settle(*p.app, *p.od);
        CHECK(hashOf(*p.od) == edited);
        CHECK(p.od->document->undoCount() == steps + 1);
        beforeBreakHash = edited;

        // A script deletes the hole: the two diameters break (on the sheet no view shows first, and in the second
        // drawing). Once the rebuild shows it, their values are folded into the script's step.
        invoke(*p.app, "sketch.entity.remove",
               R"({"id":")" + id('f', 1) + R"(","entities":[")" + id('e', 10) + R"("]})", Caller::Script);
        const std::string removed = hashOf(*p.od);
        const std::string label = p.od->document->undoCommand()->label;
        REQUIRE(p.app->runUntil(
            [&] {
                const auto a = lastGood(*p.od, 1);
                const auto b = lastGood(*p.od, 2);
                return a && b && !a->empty() && !b->empty();
            },
            kWait));
        CHECK(*lastGood(*p.od, 1) == std::vector<std::string>{"Ø8"});
        CHECK(*lastGood(*p.od, 2) == std::vector<std::string>{"Ø8"});
        CHECK(lastGood(*p.od, 3)->empty()); // still measures
        CHECK(p.od->document->undoCount() == steps + 2);
        CHECK(p.od->document->undoCommand()->label == label);
        keptHash = hashOf(*p.od);
        CHECK(keptHash != removed);
        settle(*p.app, *p.od);
        CHECK(hashOf(*p.od) == keptHash); // nothing more after that

        // One undo: the hole and no kept values; redo: the kept values again, and nothing added.
        REQUIRE(p.app->wait(p.app->actions().invoke("edit.undo", "", Caller::User), kWait));
        CHECK(hashOf(*p.od) == beforeBreakHash);
        CHECK(lastGood(*p.od, 1)->empty());
        CHECK(lastGood(*p.od, 2)->empty());
        settle(*p.app, *p.od);
        CHECK(hashOf(*p.od) == beforeBreakHash);
        REQUIRE(p.app->wait(p.app->actions().invoke("edit.redo", "", Caller::User), kWait));
        CHECK(hashOf(*p.od) == keptHash);
        settle(*p.app, *p.od);
        CHECK(hashOf(*p.od) == keptHash);
        CHECK(p.od->document->undoCount() == steps + 2);
        CHECK(p.od->document->redoCount() == 0);
        // The app ends here without a save: its journal is kept for the next start (a crash).
    }

    {
        auto app = makeTestApp(userData);
        auto pending = app->pendingRecoveries();
        REQUIRE(pending.size() == 1);
        auto recovered = app->wait(app->recover(pending[0]), kWait);
        REQUIRE(recovered);
        OpenDocument& od = **recovered;
        CHECK(hashOf(od) == keptHash);
        settle(*app, od);
        CHECK(hashOf(od) == keptHash); // recovering adds nothing
        CHECK(*lastGood(od, 1) == std::vector<std::string>{"Ø8"});
        // The replayed history: one undo back to before the edit, as before the crash.
        REQUIRE(app->wait(app->actions().invoke("edit.undo", "", Caller::User), kWait));
        CHECK(hashOf(od) == beforeBreakHash);
        REQUIRE(app->wait(app->actions().invoke("edit.redo", "", Caller::User), kWait));
        CHECK(hashOf(od) == keptHash);
        REQUIRE(app->wait(app->save(od), kWait));
        CHECK_FALSE(od.document->dirty());
        REQUIRE(app->close(od));
        CHECK(app->pendingRecoveries().empty());
    }

    {
        // Reopened: the kept values with it; opening adds nothing and leaves it clean.
        auto app = makeTestApp(userData);
        auto opened = app->wait(app->open(path), kWait);
        REQUIRE(opened);
        OpenDocument& od = **opened;
        settle(*app, od);
        CHECK(hashOf(od) == keptHash);
        CHECK_FALSE(od.document->dirty());
        CHECK(od.document->undoCount() == 0);
        CHECK(*lastGood(od, 1) == std::vector<std::string>{"Ø8"});
        CHECK(*lastGood(od, 2) == std::vector<std::string>{"Ø8"});
    }
}

TEST_CASE("documents without drawings keep their state hashes: nothing is folded into their steps",
          "[api][drawing][lastgood]")
{
    Plate p("");
    settle(*p.app, *p.od);
    const std::string built = hashOf(*p.od);
    invoke(*p.app, "feature.extrude.edit", R"({"id":")" + id('f', 2) + R"(","props":{"distance":"12 mm"}})");
    const std::string edited = hashOf(*p.od);
    settle(*p.app, *p.od);
    CHECK(hashOf(*p.od) == edited);
    CHECK(p.od->document->undoCount() == 3);
    CHECK(p.od->document->state()->drawings == nullptr);
    REQUIRE(p.app->wait(p.app->actions().invoke("edit.undo", "", Caller::User), kWait));
    CHECK(hashOf(*p.od) == built);
}
