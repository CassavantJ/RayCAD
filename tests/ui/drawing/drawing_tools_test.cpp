// The dimension and annotation tools in the window (feature-gaps.md 2.4; Drawings, src/ui/drawing/drawing_annotate.cpp)
// that drawing_view_test.cpp does not place, each started from its toolbar button and placed with the mouse on a part
// with a 30 degree corner cut and two 6 mm holes (an inch document: ASME, three decimals):
//   - Angle Dimension between the top edge and the corner cut (30 degrees), Ordinate Dimensions from the corner to the
//     holes' centres, Baseline Dimensions from the left edge over the holes to the right edge, Chain Dimensions along
//     the right view, Radius Dimension of a hole, Surface Finish (its roughness typed and process chosen in the tool's
//     panel), Datum Feature (its letter typed), Feature Control Frame (its form filled: characteristic, tolerance,
//     diameter zone, modifier, datums), Centre Mark and a hand Centre Line through the two holes: each one's model
//     fields, values written as the drawing writes them, the kind it is placed as on the sheet, and its undo step;
//     then Smart Dimension twice on one edge with the text clicked on the part: each placed clear of the views, the
//     other annotations and the title block, the second further out (the first previewed where it goes).
//   - Tolerances edited in the selected dimension's panel with the mouse and keyboard: symmetric, its decimals and the
//     tolerance's own chosen in their lists and set back to the style's, deviation, limits and a fit class, then
//     prefix, suffix and the value override; the text composed on the sheet after each, one undo step each, undone
//     and redone.
//   - A section view made with its tool (the front view cut level), then a Horizontal Dimension between two of its cut
//     lines and a Diameter Dimension of a hole's circle on the cut, picked with the mouse: references to the cut
//     (GeomRef::section); the holes made larger, the diameter follows.
// Windows go on RAY_TEST_SCREEN (tests/ui/screen). Screenshots: build/shots/drawing_tools*.png.
#include "drawing_window.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <numbers>

using namespace ray;
using namespace ray::drawtest;
using Catch::Approx;
using ray::ui::DrawingModel;

namespace {

const double kChamferX = 40 - 10 * std::sqrt(3.0); // the top edge's end: a 30 degree cut down to (40, 20)

std::string number(double v)
{
    return QString::number(v, 'g', 17).toStdString();
}

std::string pointJson(int n, double x, double y)
{
    return R"({"id":"e0000000-0000-4000-8000-0000000000)" + std::to_string(20 + n) + R"(","type":"point","x":)" +
           number(x) + R"(,"y":)" + number(y) + "}";
}
std::string lineJson(int n, int a, int b)
{
    return R"({"id":"e0000000-0000-4000-8000-0000000000)" + std::to_string(20 + n) +
           R"(","type":"line","a":"e0000000-0000-4000-8000-0000000000)" + std::to_string(20 + a) +
           R"(","b":"e0000000-0000-4000-8000-0000000000)" + std::to_string(20 + b) + R"("})";
}

// A 40 x 30 profile with its corner at (40, 30) cut at 30 degrees, extruded 10 mm, and two 6 mm holes through it at
// (10, 10) and (25, 10) (one hole feature).
void makeCutPart(const Window& w)
{
    w.host->files()->newPart();
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->hasDocument(); }, kTimeoutMs));
    const std::string profile = pointJson(1, 0, 0) + "," + pointJson(2, 40, 0) + "," + pointJson(3, 40, 20) + "," +
                                pointJson(4, kChamferX, 30) + "," + pointJson(5, 0, 30) + "," + lineJson(6, 1, 2) +
                                "," + lineJson(7, 2, 3) + "," + lineJson(8, 3, 4) + "," + lineJson(9, 4, 5) + "," +
                                lineJson(10, 5, 1);
    w.invoke("feature.sketch.add", R"({"id":")" + kSketch +
                                       R"(","props":{"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" +
                                       profile + R"(],"constraints":[]}}})");
    w.invoke("feature.extrude.add",
             R"({"id":")" + kExtrude + R"(","props":{"sketch":")" + kSketch +
                 R"(","distance":"10 mm","operation":"new","target":"b0000000-0000-4000-8000-000000000001"}})");
    w.invoke("feature.sketch.add",
             R"({"id":")" + kHoleSketch + R"(","props":{"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" +
                 pointJson(11, 10, 10) + "," + pointJson(12, 25, 10) + R"(],"constraints":[]}}})");
    w.invoke("feature.hole.add", R"({"id":")" + kHole + R"(","props":{"sketch":")" + kHoleSketch +
                                     R"(","target":"b0000000-0000-4000-8000-000000000001","kind":"simple",)"
                                     R"("flip":true,"diameter":"6 mm","end":"through"}})");
    REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 1; }, kTimeoutMs));
}

// The sheet and the mouse on it, for one test.
struct SheetDriver {
    const Window& w;
    DrawingModel* drawings;
    ui::SheetItem* sheet = nullptr;
    double px = 0; // one pixel in sheet mm

    SheetDriver(const Window& window, DrawingModel* d) : w(window), drawings(d)
    {
        REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
        REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
        sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
        REQUIRE(sheet != nullptr);
        REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
        REQUIRE(ray::test::focusWindow(w.window()));
        px = 1.0 / sheet->zoom();
    }
    bool idle() const { return !drawings->toolBusy() && !drawings->busy(); }
    // The pointer moved there: from a pixel away first, as a mouse moves (coming onto the sheet from a button is an
    // enter, not a move).
    void hover(Vec2 at) const
    {
        QTest::mouseMove(w.window(), screen(sheet, at) + QPoint(1, 1));
        QTest::mouseMove(w.window(), screen(sheet, at));
        QTest::qWait(30);
    }
    void click(Vec2 at) const
    {
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, screen(sheet, at));
        REQUIRE(QTest::qWaitFor([&] { return idle(); }, kTimeoutMs));
    }
    // Hovered until the tool offers a snap of this shape near `near` (any shape: nullopt), then clicked there.
    void pick(Vec2 at, std::optional<api::drawing::PickCandidate::Shape> shape, std::optional<Vec2> snapAt = {}) const
    {
        hover(at);
        const bool snapped = QTest::qWaitFor(
            [&] {
                const auto& s = drawings->snap();
                return s && (!shape || s->shape == *shape) &&
                       (!snapAt || std::hypot(s->at.x - snapAt->x, s->at.y - snapAt->y) < 0.01);
            },
            10000);
        INFO("no snap at " << at.x << ", " << at.y << " for tool " << drawings->tool().toStdString());
        if (const auto& got = drawings->snap())
            UNSCOPED_INFO("the snap: shape " << static_cast<int>(got->shape) << " at " << got->at.x << ", " << got->at.y
                                             << ", point " << static_cast<int>(got->point));
        else
            UNSCOPED_INFO("no snap offered");
        REQUIRE(snapped);
        click(at);
    }
    // The tool started from its toolbar button.
    void tool(const char* id) const
    {
        clickItem(w, QStringLiteral("drawingTool.") + QLatin1String(id));
        REQUIRE(QTest::qWaitFor([&] { return drawings->tool() == QLatin1String(id); }, 5000));
    }
    // The sheet holds `count` annotations, the newest resolved: it is returned.
    drawing::Annotation added(std::size_t count) const
    {
        const bool ok = QTest::qWaitFor(
            [&] {
                const auto all = sheetAnnotations(drawings);
                if (all.size() != count || !idle())
                    return false;
                const drawing::PlacedAnnotation* p = placedAnnotation(drawings, all.back().id);
                return p != nullptr && p->status == drawing::AnnotationStatus::Ok;
            },
            kTimeoutMs);
        INFO("annotations " << sheetAnnotations(drawings).size() << ", wanted " << count);
        REQUIRE(ok);
        return sheetAnnotations(drawings).back();
    }
    // A length (mm) or angle (radians) as the drawing writes it.
    QString len(double mm) const
    {
        const drawing::Drawing* d = drawings->drawing();
        return QString::fromStdString(drawing::formatLength(mm, d->style, d->units));
    }
    QString angle(double radians) const
    {
        return QString::fromStdString(drawing::formatAngle(radians, drawings->drawing()->style));
    }
    drawing::PlacedView view(const char* name) const
    {
        const drawing::PlacedView* v = placed(drawings, name);
        REQUIRE(v != nullptr);
        return *v;
    }
};

// Kind of the placed annotation, which must be resolved.
void checkPlaced(const DrawingModel* m, const drawing::Annotation& a)
{
    const drawing::PlacedAnnotation* p = placedAnnotation(m, a.id);
    REQUIRE(p != nullptr);
    CHECK(p->kind == a.kind);
    CHECK(p->status == drawing::AnnotationStatus::Ok);
    CHECK(p->box.min.x <= p->box.max.x);
}

} // namespace

TEST_CASE("the placement tools with the mouse: angle, ordinate, baseline, chain, radius, surface finish, datum, "
          "feature control frame, centre mark and centre line",
          "[drawing][tools]")
{
    Window w;
    makeCutPart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    const SheetDriver s(w, drawings);
    REQUIRE(drawings->drawing()->units == UnitSystem::Inch); // the test profile's documents
    const drawing::PlacedView top = s.view("Top"), front = s.view("Front"), right = s.view("Right");
    using Shape = api::drawing::PickCandidate::Shape;
    const double rim = 3 * 0.7071067811865476; // a hole's rim at 45 degrees from its centre
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));

    // ---- Angle Dimension: the top edge and the corner cut in the top view; the text in the 30 degree sector ----
    s.tool("angular");
    s.pick(onSheet(top, {8, 30}), Shape::Line);
    s.pick(onSheet(top, {40 - 0.25 * (40 - kChamferX), 22.5}), Shape::Line);
    s.click(onSheet(top, {kChamferX + 14.49, 26.1}));
    {
        const drawing::Annotation a = s.added(1);
        CHECK(a.kind == drawing::AnnotationKind::Angular);
        CHECK(a.refs.size() == 2);
        CHECK(texts(drawings, a.id) == QStringList{s.angle(std::numbers::pi / 6)});
        CHECK(texts(drawings, a.id).front() == QStringLiteral("30°"));
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Dimension 30°")));
    }

    // ---- Ordinate Dimensions: the corner, then each hole's centre, then a click below the part places them ----
    s.tool("ordinate");
    s.pick({onSheet(top, {0, 0}).x + s.px, onSheet(top, {0, 0}).y + s.px}, Shape::Point, onSheet(top, {0, 0}));
    s.pick(onSheet(top, {10, 10}), Shape::Point, onSheet(top, {10, 10}));
    s.pick(onSheet(top, {25, 10}), Shape::Point, onSheet(top, {25, 10}));
    s.click(onSheet(top, {5, -6}));
    {
        const drawing::Annotation a = s.added(2);
        CHECK(a.kind == drawing::AnnotationKind::Ordinate);
        CHECK(a.dir == drawing::LinearDir::Horizontal);
        CHECK(a.refs.size() == 3);
        // The origin is "0" (never ".000"), the others to the style's three decimals.
        CHECK(texts(drawings, a.id) == QStringList{QStringLiteral("0"), s.len(10), s.len(25)});
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Ordinate Dimensions")));
    }

    // ---- Baseline Dimensions: the left edge, the holes' centres, the bottom right corner; a click above the part ----
    s.tool("baseline");
    s.pick(onSheet(top, {0, 22}), Shape::Line);
    s.pick(onSheet(top, {10, 10}), Shape::Point, onSheet(top, {10, 10}));
    s.pick(onSheet(top, {25, 10}), Shape::Point, onSheet(top, {25, 10}));
    s.pick({onSheet(top, {40, 0}).x - s.px, onSheet(top, {40, 0}).y + s.px}, Shape::Point, onSheet(top, {40, 0}));
    s.click(onSheet(top, {5, 36}));
    {
        const drawing::Annotation a = s.added(3);
        CHECK(a.kind == drawing::AnnotationKind::Linear);
        CHECK(a.arrangement == drawing::Arrangement::Baseline);
        CHECK(a.dir == drawing::LinearDir::Horizontal);
        CHECK(a.refs.size() == 4);
        CHECK(texts(drawings, a.id) == QStringList{s.len(10), s.len(25), s.len(40)});
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Baseline Dimensions")));
    }

    // ---- Chain Dimensions: along the right view's bottom corners (model y 0, 20 and 30); Enter places them ----
    s.tool("chain");
    for (const double y : {0.0, 20.0, 30.0})
        s.pick({onSheet(right, {y, 0}).x + s.px, onSheet(right, {y, 0}).y + s.px}, Shape::Point,
               onSheet(right, {y, 0}));
    s.hover(onSheet(right, {10, -6}));
    QTest::keyClick(w.window(), Qt::Key_Return);
    {
        const drawing::Annotation a = s.added(4);
        CHECK(a.kind == drawing::AnnotationKind::Linear);
        CHECK(a.arrangement == drawing::Arrangement::Chain);
        CHECK(a.dir == drawing::LinearDir::Horizontal);
        CHECK(a.view == right.id);
        CHECK(texts(drawings, a.id) == QStringList{s.len(20), s.len(10)});
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Chain Dimensions")));
    }

    // ---- Radius Dimension: the second hole's rim ----
    s.tool("radius");
    s.pick(onSheet(top, {25 + rim, 10 + rim}), Shape::Circle);
    s.click(onSheet(top, {33, 4}));
    {
        const drawing::Annotation a = s.added(5);
        CHECK(a.kind == drawing::AnnotationKind::Radius);
        CHECK(texts(drawings, a.id) == QStringList{QStringLiteral("R") + s.len(3)});
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Dimension R") + s.len(3)));
    }

    // ---- Surface Finish: roughness typed and process chosen in its panel, a leader to the front's bottom edge ----
    s.tool("surfaceFinish");
    clickAndType(w, QStringLiteral("drawingToolRoughness"), QStringLiteral("1.6"));
    chooseInCombo(w, QStringLiteral("drawingToolProcess"), 2);
    REQUIRE(QTest::qWaitFor(
        [&] {
            return std::abs(drawings->toolOptions().value(QStringLiteral("roughness")).toDouble() - 1.6) < 1e-9 &&
                   drawings->toolOptions().value(QStringLiteral("process")).toString() == QStringLiteral("prohibited");
        },
        5000));
    s.pick(onSheet(front, {30, 0}), Shape::Line);
    s.click(onSheet(front, {30, -8}));
    {
        const drawing::Annotation a = s.added(6);
        CHECK(a.kind == drawing::AnnotationKind::SurfaceFinish);
        CHECK(a.refs.size() == 1);
        CHECK(a.roughness == Approx(1.6));
        CHECK(a.process == drawing::FinishProcess::RemovalProhibited);
        CHECK(texts(drawings, a.id) == QStringList{QStringLiteral("63")}); // 1.6 um is 63 microinches
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Surface Finish")));
    }

    // ---- Datum Feature: its letter typed, on the front view's left edge ----
    s.tool("datum");
    CHECK(drawings->toolOptions().value(QStringLiteral("label")).toString() == QStringLiteral("A")); // the next free
    clickAndType(w, QStringLiteral("drawingToolDatum"), QStringLiteral("d"));
    s.pick(onSheet(front, {0, 6.5}), Shape::Line);
    s.click(onSheet(front, {-8, 6.5}));
    {
        const drawing::Annotation a = s.added(7);
        CHECK(a.kind == drawing::AnnotationKind::Datum);
        CHECK(a.label == "D"); // upper case
        CHECK(texts(drawings, a.id) == QStringList{QStringLiteral("D")});
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Datum D")));
    }

    // ---- Feature Control Frame: its form filled with the mouse and keyboard, a leader to the front's right edge ----
    s.tool("featureControl");
    chooseInCombo(w, QStringLiteral("drawingToolCharacteristic"), 6); // perpendicularity
    clickAndType(w, QStringLiteral("drawingToolTolerance"), QStringLiteral(".002"));
    clickItem(w, QStringLiteral("drawingToolDiameterZone"));    // on by default: off
    chooseInCombo(w, QStringLiteral("drawingToolModifier"), 2); // least material
    clickAndType(w, QStringLiteral("drawingToolDatum0"), QStringLiteral("a"));
    clickAndType(w, QStringLiteral("drawingToolDatum1"), QStringLiteral("d"));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const QVariantMap o = drawings->toolOptions();
            return o.value(QStringLiteral("characteristic")).toInt() == 6 &&
                   std::abs(o.value(QStringLiteral("tolValue")).toDouble() - 0.002) < 1e-9 &&
                   !o.value(QStringLiteral("diameterZone")).toBool() &&
                   o.value(QStringLiteral("modifier")).toString() == QStringLiteral("lmc") &&
                   o.value(QStringLiteral("datum1")).toString() == QStringLiteral("d");
        },
        5000));
    s.pick(onSheet(front, {40, 5}), Shape::Point, onSheet(front, {40, 5})); // the right edge's midpoint
    s.click(onSheet(front, {47, 15}));
    {
        const drawing::Annotation a = s.added(8);
        CHECK(a.kind == drawing::AnnotationKind::FeatureControl);
        CHECK(a.characteristic == drawing::Gdt::Perpendicularity);
        CHECK(a.tolValue == Approx(0.002 * 25.4));
        CHECK_FALSE(a.diameterZone);
        CHECK(a.modifier == drawing::MaterialModifier::Lmc);
        CHECK(a.datums == std::vector<std::string>{"A", "D"});
        const QStringList t = texts(drawings, a.id);
        INFO(t.join(QStringLiteral(" | ")).toStdString());
        CHECK(t.contains(s.len(0.002 * 25.4)));
        CHECK(t.contains(QStringLiteral("L")));
        CHECK(t.contains(QStringLiteral("A")));
        CHECK(t.contains(QStringLiteral("D")));
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Feature Control Frame")));
    }

    // ---- Centre Mark: a click on the first hole's rim adds it ----
    s.tool("centreMark");
    s.pick(onSheet(top, {10 + rim, 10 - rim}), Shape::Circle);
    {
        const drawing::Annotation a = s.added(9);
        CHECK(a.kind == drawing::AnnotationKind::CentreMark);
        CHECK(a.refs.size() == 1);
        CHECK(texts(drawings, a.id).isEmpty());
        int lines = 0;
        for (const drawing::Prim& p : drawings->graphics()->prims)
            lines += p.annotation == std::optional<drawing::AnnotationId>(a.id) && p.pen == drawing::Pen::Centre;
        CHECK(lines >= 2);
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Centre Mark")));
    }

    // ---- Centre Line: through the two holes, picked on their rims ----
    s.tool("centreLine");
    s.pick(onSheet(top, {10 - rim, 10 + rim}), Shape::Circle);
    s.pick(onSheet(top, {25 - rim, 10 - rim}), Shape::Circle);
    {
        const drawing::Annotation a = s.added(10);
        CHECK(a.kind == drawing::AnnotationKind::CentreLine);
        CHECK(a.refs.size() == 2);
        int lines = 0;
        for (const drawing::Prim& p : drawings->graphics()->prims)
            lines += p.annotation == std::optional<drawing::AnnotationId>(a.id) && p.pen == drawing::Pen::Centre;
        CHECK(lines >= 1);
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Centre Line")));
    }

    // ---- Smart Dimension clicked on the part: its text placed clear, outward on the side clicked ----
    // The right view's right edge (model y 30, its two ends) twice, each time the text clicked on the part's right
    // half: the first
    // goes right of the view (previewed there while the pointer is on the part), the second further out, clear of it.
    s.tool("smart");
    const auto clearOfAll = [&](const drawing::AnnotationId& id) {
        const drawing::PlacedAnnotation* p = placedAnnotation(drawings, id);
        REQUIRE(p != nullptr);
        for (const drawing::PlacedView& v : drawings->graphics()->views) {
            INFO("view " << v.name);
            CHECK((p->box.max.x <= v.box.min.x || p->box.min.x >= v.box.max.x || p->box.max.y <= v.box.min.y ||
                   p->box.min.y >= v.box.max.y));
        }
        for (const drawing::PlacedAnnotation& o : drawings->graphics()->annotations) {
            if (o.id == id || o.box.min.x > o.box.max.x)
                continue;
            CHECK((p->box.max.x <= o.box.min.x || p->box.min.x >= o.box.max.x || p->box.max.y <= o.box.min.y ||
                   p->box.min.y >= o.box.max.y));
        }
        for (const drawing::PlacedTitleCell& c : drawings->graphics()->titleCells)
            CHECK((p->box.max.x <= c.box.min.x || p->box.min.x >= c.box.max.x || p->box.max.y <= c.box.min.y ||
                   p->box.min.y >= c.box.max.y));
    };
    double lastRight = right.box.max.x;
    for (std::size_t n = 11; n <= 12; ++n) {
        // Its two ends (a short edge: its middle and ends are all within the snap of any point on it).
        s.pick({onSheet(right, {30, 0}).x - s.px, onSheet(right, {30, 0}).y + s.px}, Shape::Point,
               onSheet(right, {30, 0}));
        s.pick({onSheet(right, {30, 10}).x - s.px, onSheet(right, {30, 10}).y - s.px}, Shape::Point,
               onSheet(right, {30, 10}));
        const Vec2 onPart = onSheet(right, {n == 11 ? 25.0 : 27.0, n == 11 ? 6.0 : 3.0});
        s.hover(onPart);
        if (n == 11) {
            // The preview is where it will go: right of the view, not under the pointer.
            REQUIRE(QTest::qWaitFor(
                [&] {
                    const auto p = drawings->preview();
                    return p && !p->annotations.empty() && p->annotations.front().box.min.x > right.box.max.x;
                },
                10000));
        }
        s.click(onPart);
        const drawing::Annotation a = s.added(n);
        CHECK(a.kind == drawing::AnnotationKind::Linear);
        CHECK(a.dir == drawing::LinearDir::Vertical);
        CHECK(texts(drawings, a.id) == QStringList{s.len(10)});
        const drawing::PlacedAnnotation* p = placedAnnotation(drawings, a.id);
        REQUIRE(p != nullptr);
        CHECK(p->box.min.x > lastRight); // right of the view, then right of the first
        clearOfAll(a.id);
        lastRight = p->box.max.x;
        CHECK(undoIs(w, QStringLiteral("Add Dimension ") + s.len(10)));
    }
    QTest::keyClick(w.window(), Qt::Key_Escape);
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool().isEmpty(); }, 5000));
    CHECK(drawings->brokenCount() == 0);
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_tools.png"));

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("tolerances, decimals, prefix, suffix and the value override edited in the dimension's panel",
          "[drawing][tools]")
{
    Window w;
    makePart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    const SheetDriver s(w, drawings);
    api::OpenDocument* od = w.host->app()->active();
    REQUIRE(od != nullptr);

    // A horizontal dimension of the front view's width (40 mm), from its toolbar button.
    const drawing::PlacedView front = s.view("Front");
    s.tool("horizontal");
    using Shape = api::drawing::PickCandidate::Shape;
    s.pick({onSheet(front, {0, 10}).x + s.px, onSheet(front, {0, 10}).y - s.px}, Shape::Point, onSheet(front, {0, 10}));
    s.pick({onSheet(front, {40, 10}).x - s.px, onSheet(front, {40, 10}).y - s.px}, Shape::Point,
           onSheet(front, {40, 10}));
    s.click(onSheet(front, {20, 16}));
    const drawing::Annotation placedDim = s.added(1);
    QTest::keyClick(w.window(), Qt::Key_Escape);
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool().isEmpty(); }, 5000));

    // Selected with a click on its text: its panel opens.
    const drawing::PlacedAnnotation* p = placedAnnotation(drawings, placedDim.id);
    REQUIRE(p != nullptr);
    s.click({(p->box.min.x + p->box.max.x) / 2, (p->box.min.y + p->box.max.y) / 2});
    REQUIRE(QTest::qWaitFor(
        [&] {
            return drawings->selectedAnnotations() ==
                   QStringList{QString::fromStdString(placedDim.id.value.toString())};
        },
        5000));
    shownItem(w, QStringLiteral("drawingAnnotationTolerance"));

    const auto stored = [&] {
        const drawing::Annotation* a = drawing::findAnnotation(*drawings->sheet(), placedDim.id);
        REQUIRE(a != nullptr);
        return *a;
    };
    // The text the sheet should show for the dimension as stored: its 40 mm written per the drawing's style.
    const auto expected = [&] {
        const drawing::Drawing* d = drawings->drawing();
        const drawing::ValueText v = drawing::valueText(stored(), 40.0, false, d->style, d->units);
        QStringList out;
        if (!v.limits)
            out << QString::fromStdString(v.text);
        if (!v.upper.empty())
            out << QString::fromStdString(v.upper);
        if (!v.lower.empty())
            out << QString::fromStdString(v.lower);
        return out;
    };
    // The texts drawn (in any order: a deviation's are stacked after the value).
    const auto sorted = [](QStringList l) {
        l.sort();
        return l;
    };
    const auto shows = [&](const QStringList& want) {
        const bool ok = QTest::qWaitFor(
            [&] { return s.idle() && sorted(texts(drawings, placedDim.id)) == sorted(want); }, kTimeoutMs);
        if (!ok)
            UNSCOPED_INFO("sheet shows " << texts(drawings, placedDim.id).join(QStringLiteral(" | ")).toStdString()
                                         << ", wanted " << want.join(QStringLiteral(" | ")).toStdString());
        return ok;
    };
    const auto steps = [&] {
        return od->document->undoCount();
    };
    const QString width = s.len(40);
    REQUIRE(shows({width}));

    // ---- Symmetric: chosen in the list, the tolerance typed ----
    std::size_t before = steps();
    chooseInCombo(w, QStringLiteral("drawingAnnotationTolerance"), 1);
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.kind == drawing::Tolerance::Kind::Symmetric; }, 10000));
    CHECK(undoIs(w, QStringLiteral("Edit Dimension ") + width));
    clickAndType(w, QStringLiteral("drawingAnnotationUpper"), QStringLiteral(".002"));
    REQUIRE(QTest::qWaitFor([&] { return std::abs(stored().tolerance.upper - 0.002 * 25.4) < 1e-9; }, 10000));
    CHECK(shows(expected()));
    CHECK(texts(drawings, placedDim.id) == QStringList{QStringLiteral("%1 ±%2").arg(width, s.len(0.002 * 25.4))});
    CHECK(steps() == before + 2);
    // Undo takes the tolerance back to 0, redo brings it again.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.upper == 0 && s.idle(); }, kTimeoutMs));
    CHECK(shows(expected()));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.redo")));
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.upper != 0 && s.idle(); }, kTimeoutMs));

    // ---- Decimals: its own (4 places: the tolerance follows), the tolerance's own (3), the style's again ----
    before = steps();
    chooseInCombo(w, QStringLiteral("drawingAnnotationDecimals"), 5);
    REQUIRE(QTest::qWaitFor([&] { return stored().decimals == 4; }, 10000));
    CHECK(undoIs(w, QStringLiteral("Edit Dimension %1 ±%2").arg(width, s.len(0.002 * 25.4))));
    const QString four = QString::fromStdString(drawing::formatNumber(40 / 25.4, 4, false, true));
    CHECK(shows({QStringLiteral("%1 ±.0020").arg(four)}));
    chooseInCombo(w, QStringLiteral("drawingAnnotationTolDecimals"), 4);
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.decimals == 3; }, 10000));
    CHECK(shows({QStringLiteral("%1 ±.002").arg(four)}));
    chooseInCombo(w, QStringLiteral("drawingAnnotationDecimals"), 0);
    REQUIRE(QTest::qWaitFor([&] { return !stored().decimals.has_value(); }, 10000));
    CHECK(shows({QStringLiteral("%1 ±.002").arg(width)}));
    CHECK(shows(expected()));
    CHECK(steps() == before + 3);

    // ---- Deviation: the upper kept, the lower typed; stacked after the value ----
    before = steps();
    chooseInCombo(w, QStringLiteral("drawingAnnotationTolerance"), 2);
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.kind == drawing::Tolerance::Kind::Deviation; }, 10000));
    clickAndType(w, QStringLiteral("drawingAnnotationLower"), QStringLiteral("-.001"));
    REQUIRE(QTest::qWaitFor([&] { return std::abs(stored().tolerance.lower + 0.001 * 25.4) < 1e-9; }, 10000));
    CHECK(shows(expected()));
    CHECK(texts(drawings, placedDim.id).size() == 3);
    CHECK(steps() == before + 2);

    // ---- Limits: the value replaced by its upper and lower limits ----
    chooseInCombo(w, QStringLiteral("drawingAnnotationTolerance"), 3);
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.kind == drawing::Tolerance::Kind::Limits; }, 10000));
    CHECK(shows(expected()));
    CHECK(sorted(texts(drawings, placedDim.id)) == sorted({s.len(40 + 0.002 * 25.4), s.len(40 - 0.001 * 25.4)}));

    // ---- Fit class: typed ----
    chooseInCombo(w, QStringLiteral("drawingAnnotationTolerance"), 4);
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.kind == drawing::Tolerance::Kind::Fit; }, 10000));
    clickAndType(w, QStringLiteral("drawingAnnotationFit"), QStringLiteral("H7/g6"));
    REQUIRE(QTest::qWaitFor([&] { return stored().tolerance.fit == "H7/g6"; }, 10000));
    CHECK(shows({width + QStringLiteral(" H7/g6")}));

    // ---- Prefix, suffix and the value override ("<>" stands for the measured value) ----
    before = steps();
    clickAndType(w, QStringLiteral("drawingAnnotationPrefix"), QStringLiteral("2X "));
    REQUIRE(QTest::qWaitFor([&] { return stored().prefix == "2X "; }, 10000));
    clickAndType(w, QStringLiteral("drawingAnnotationSuffix"), QStringLiteral(" TYP"));
    const bool suffixed = QTest::qWaitFor([&] { return stored().suffix == " TYP"; }, 10000);
    INFO("suffix field \""
         << w.find(QStringLiteral("drawingAnnotationSuffix"))->property("text").toString().toStdString()
         << "\", stored \"" << stored().suffix << "\", message " << w.host->context()->message().toStdString());
    REQUIRE(suffixed);
    clickAndType(w, QStringLiteral("drawingAnnotationValue"), QStringLiteral("<> REF"));
    REQUIRE(QTest::qWaitFor([&] { return stored().text == "<> REF"; }, 10000));
    CHECK(shows({QStringLiteral("2X %1 REF H7/g6 TYP").arg(width)}));
    CHECK(shows(expected()));
    CHECK(steps() == before + 3);
    // The composed text is in the panel too.
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* shown = w.find(QStringLiteral("drawingAnnotationText"));
            return shown != nullptr &&
                   shown->property("text").toString() == QStringLiteral("2X %1 REF H7/g6 TYP").arg(width);
        },
        kTimeoutMs));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_tools_tolerance.png"));

    // ---- Undone one step at a time: the override, the suffix, the prefix ----
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    CHECK(shows({QStringLiteral("2X %1 H7/g6 TYP").arg(width)}));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    CHECK(shows({QStringLiteral("2X %1 H7/g6").arg(width)}));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    CHECK(shows({width + QStringLiteral(" H7/g6")}));
    CHECK(stored().prefix.empty());

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("dimensions placed with the mouse on a section view's cut lines and on a hole the cut shows",
          "[drawing][tools][section]")
{
    Window w;
    makeCutPart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    const SheetDriver s(w, drawings);
    using Shape = api::drawing::PickCandidate::Shape;
    // 2:1: the part larger on the screen than the snap radius around its points.
    REQUIRE(drawings->setSheetScale(QStringLiteral("2:1")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return viewsReady(drawings, 4) && f != nullptr && std::abs(f->scale - 2) < 1e-9;
        },
        kTimeoutMs));
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));

    // ---- Section View: the front view cut level through its middle (z = 5), placed below it ----
    const drawing::PlacedView front = s.view("Front");
    s.tool("section");
    s.click(onSheet(front, {20, 3}));
    REQUIRE(drawings->toolStage() == 1);
    const Vec2 leftMid = onSheet(front, {0, 5});
    s.pick({leftMid.x - s.px, leftMid.y + s.px}, std::nullopt, leftMid);
    REQUIRE(drawings->toolStage() == 2);
    s.hover(onSheet(front, {45, 5}));
    s.click(onSheet(front, {45, 5}));
    REQUIRE(drawings->toolStage() == 3);
    const Vec2 sectionAt{front.position.x, front.box.min.y - 45};
    s.hover(sectionAt);
    REQUIRE(QTest::qWaitFor([&] { return drawings->preview() && !drawings->preview()->prims.empty(); }, 10000));
    s.click(sectionAt);
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 5) && drawings->tool().isEmpty(); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Add View Section A-A")));
    const drawing::PlacedView section = s.view("Section A-A");
    for (const drawing::PlacedView& v : drawings->graphics()->views) {
        INFO("view " << v.name);
        CHECK((v.id == section.id || v.box.max.x < section.box.min.x || v.box.min.x > section.box.max.x ||
               v.box.max.y < section.box.min.y || v.box.min.y > section.box.max.y));
    }
    // A model point (mm) on the sheet in the section view, by the section's frame (it looks down or up as placed).
    auto frames = drawing::viewFrames(*drawings->sheet());
    REQUIRE(frames);
    const drawing::ViewFrame frame = frames->at(section.id);
    const auto at = [&](Vec3 p) {
        const Vec3 r = frame.right();
        return onSheet(section,
                       {p.x * r.x + p.y * r.y + p.z * r.z, p.x * frame.up.x + p.y * frame.up.y + p.z * frame.up.z});
    };

    // ---- Horizontal Dimension: the cut's left line (x = 0) and the second hole's centre on the cut (x = 25), the
    // text beside the part ----
    s.tool("horizontal");
    s.pick(at({0, 22, 5}), Shape::Line);
    s.pick(at({25, 10, 5}), Shape::Point, at({25, 10, 5}));
    s.click(at({20, -8, 5}));
    {
        const drawing::Annotation a = s.added(1);
        CHECK(a.kind == drawing::AnnotationKind::Linear);
        CHECK(a.view == section.id);
        REQUIRE(a.refs.size() == 2);
        // Both are the cut's: a line and a circle's centre, referred to by the faces they were cut from.
        for (const drawing::GeomRef& g : a.refs) {
            REQUIRE(g.section);
            CHECK_FALSE(g.topo);
            CHECK(g.section->kind == kernel::SubKind::Edge);
            CHECK(g.section->faces.size() == 1);
        }
        CHECK(a.refs[0].point == drawing::RefPoint::Edge);
        CHECK(a.refs[1].point == drawing::RefPoint::Centre);
        CHECK(texts(drawings, a.id) == QStringList{s.len(25)});
        checkPlaced(drawings, a);
        CHECK(undoIs(w, QStringLiteral("Add Dimension ") + s.len(25)));
    }

    // ---- Diameter Dimension: the second hole's circle on the cut ----
    const double rim = 3 * 0.7071067811865476;
    s.tool("diameter");
    s.pick(at({25 + rim, 10 + rim, 5}), Shape::Circle);
    s.click(at({36, 26, 5}));
    {
        const drawing::Annotation a = s.added(2);
        CHECK(a.kind == drawing::AnnotationKind::Diameter);
        REQUIRE(a.refs.size() == 1);
        REQUIRE(a.refs[0].section);
        CHECK(a.refs[0].section->kind == kernel::SubKind::Edge);
        REQUIRE(texts(drawings, a.id).size() == 1);
        CHECK(texts(drawings, a.id).front().endsWith(s.len(6)));
        checkPlaced(drawings, a);
    }
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_tools_section.png"));

    // ---- The holes made 8 mm across: the diameter on the cut follows, the distance stays ----
    w.invoke("feature.edit", R"({"id":")" + kHole + R"(","props":{"sketch":")" + kHoleSketch +
                                 R"(","target":"b0000000-0000-4000-8000-000000000001","kind":"simple",)"
                                 R"("flip":true,"diameter":"8 mm","end":"through"}})");
    const drawing::AnnotationId diameter = sheetAnnotations(drawings).back().id;
    const bool followed = QTest::qWaitFor(
        [&] {
            const QStringList t = texts(drawings, diameter);
            return s.idle() && viewsReady(drawings, 5) && t.size() == 1 && t.front().endsWith(s.len(8));
        },
        kTimeoutMs);
    INFO("the diameter shows " << texts(drawings, diameter).join(QLatin1Char('|')).toStdString());
    CHECK(followed);
    CHECK(texts(drawings, sheetAnnotations(drawings).front().id) == QStringList{s.len(25)});

    // ---- DXF: the dimensions exploded (the default), then as DIMENSION entities, chosen in the DXF button's menu ----
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    CHECK_FALSE(drawings->dxfDimensionEntities());
    const QString exploded = dir.filePath(QStringLiteral("exploded.dxf"));
    REQUIRE(drawings->exportDxf(exploded));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    const QByteArray lines = readFile(exploded);
    CHECK(lines.count("\n  0\nDIMENSION\n") == 0);
    CHECK(dxfTexts(lines, QStringLiteral("DIMENSION")).contains(s.len(25)));
    clickItem(w, QStringLiteral("drawingExportDxf"));
    {
        // The menu item says what it is, unticked, with a tooltip saying the entities are unchecked elsewhere.
        QQuickItem* item = shownItem(w, QStringLiteral("drawingDxf.entities"));
        CHECK(item->property("text").toString() == QStringLiteral("Editable dimensions (DIMENSION entities)"));
        CHECK_FALSE(item->property("marked").toBool());
        CHECK(item->property("tip").toString().contains(QStringLiteral("not been checked in other CAD programs")));
    }
    clickItem(w, QStringLiteral("drawingDxf.entities"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->dxfDimensionEntities(); }, 5000));
    const QString withEntities = dir.filePath(QStringLiteral("entities.dxf"));
    REQUIRE(drawings->exportDxf(withEntities));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    const QByteArray entities = readFile(withEntities);
    CHECK(entities.count("\n  0\nDIMENSION\n") == 2);
    CHECK(entities.contains("\n  2\n*D2\n"));
    drawings->setDxfDimensionEntities(false);

    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

int main(int argc, char** argv)
{
    // The real user profile is never touched.
    QTemporaryDir profile;
    qputenv("RAYCAD_USER_DATA_DIR", QDir::toNativeSeparators(profile.path()).toUtf8());
    QGuiApplication app(argc, argv);
    QGuiApplication::setQuitOnLastWindowClosed(false);
    return Catch::Session().run(argc, argv);
}
