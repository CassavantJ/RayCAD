// Auxiliary and broken views in the window (drawing/drawing_views.cpp, the auxiliary view and break tools; sheet.h
// alignment and ViewMap) on the real Qt Quick window with the real application session:
//   - a block whose corner is cut off at 45 degrees (the top view sees the inclined face edge on), New Drawing from
//     Part; Auxiliary View: the top view clicked, the inclined edge clicked (snapped to the edge, referenced), the view
//     placed with the mouse up and to the right of it: it looks at the face from outside the part (third angle), shows
//     it at its true size, sits on the line through the top view square to the edge, is labelled "VIEW A" and the top
//     view shows its arrow and letter; one undo step "Add View Auxiliary View A";
//   - the view dragged with the mouse: it slides along the edge's normal only; the top view moved: it goes along;
//   - the model changed (the cut made steeper): its edge follows in the same undo step; Undo puts both back;
//   - Shift+F looks from the other side;
//   - a bar 200 mm long: Broken View on its front view, two clicks for the break lines (upright, from the view's
//     shape): the middle taken out, one undo step "Add Break to Front"; a horizontal dimension across the break by its
//     end corners (picked where the sheet shows them) writes the model's length; the break's second line dragged by its
//     grip, one step; the lines made straight; PDF and DXF exported.
// Windows go on RAY_TEST_SCREEN (tests/ui/screen); run with it set to keep the primary screen free. Screenshots:
// build/shots/drawing_auxiliary*.png, drawing_broken*.png.
#include "drawing_window.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <sstream>

using namespace ray;
using namespace ray::drawtest;
using Catch::Approx;
using ray::ui::DrawingModel;

namespace {

const std::string kBody = "b0000000-0000-4000-8000-000000000001";

std::string entity(int n)
{
    return "e0000000-0000-4000-8000-0000000000" + std::string(n < 10 ? "0" : "") + std::to_string(n);
}

// A sketch's props: a closed polygon on XY.
std::string polygonProps(const std::vector<Vec2>& pts)
{
    const int n = static_cast<int>(pts.size());
    std::string entities;
    for (int i = 0; i < n; ++i) {
        std::ostringstream p;
        p << R"({"id":")" << entity(i + 1) << R"(","type":"point","x":)" << pts[static_cast<std::size_t>(i)].x
          << R"(,"y":)" << pts[static_cast<std::size_t>(i)].y << "}";
        entities += (i == 0 ? "" : ",") + p.str();
    }
    for (int i = 0; i < n; ++i) {
        entities += R"(,{"id":")" + entity(n + i + 1) + R"(","type":"line","a":")" + entity(i + 1) + R"(","b":")" +
                    entity((i + 1) % n + 1) + R"("})";
    }
    return R"({"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" + entities + R"(],"constraints":[]}})";
}

// A 40 x 30 profile with its corner cut from (40, 10) to (cornerX, 30).
std::string profileProps(double cornerX)
{
    return polygonProps({{0, 0}, {40, 0}, {40, 10}, {cornerX, 30}, {0, 30}});
}

// A new part: the sketch `props` extruded `height` mm.
void makeBody(const Window& w, const std::string& props, const std::string& height)
{
    w.host->files()->newPart();
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->hasDocument(); }, kTimeoutMs));
    w.invoke("feature.sketch.add", R"({"id":")" + kSketch + R"(","props":)" + props + "}");
    w.invoke("feature.extrude.add", R"({"id":")" + kExtrude + R"(","props":{"sketch":")" + kSketch +
                                        R"(","distance":")" + height + R"(","operation":"new","target":")" + kBody +
                                        R"("}})");
    REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 1; }, kTimeoutMs));
}

// The block 15 mm high.
void makeBlock(const Window& w)
{
    makeBody(w, profileProps(20), "15 mm");
}

double dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}

} // namespace

TEST_CASE("an auxiliary view placed with the mouse, slid along its normal, following the model", "[drawing][auxiliary]")
{
    Window w;
    makeBlock(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    REQUIRE(ray::test::focusWindow(w.window()));
    auto* session = w.host->session();
    const auto idle = [&] {
        return !drawings->toolBusy() && !drawings->busy();
    };
    const auto hover = [&](Vec2 at) {
        QTest::mouseMove(w.window(), screen(sheet, at));
        QTest::qWait(30);
    };
    const auto click = [&](Vec2 at) {
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, screen(sheet, at));
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    const auto drag = [&](Vec2 from, Vec2 to) {
        const QPoint a = screen(sheet, from), b = screen(sheet, to);
        QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, a);
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(w.window(), a + (b - a) * i / 10, 10);
        QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, b, 10);
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    const double s = std::sqrt(0.5);
    const Vec2 n{s, s}, t{-s, s}; // on the top view: the face's outward normal, and along its edge

    // ---- Auxiliary View: the top view, its inclined edge, placed up and to the right ----
    const drawing::PlacedView topAt = *placed(drawings, "Top");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.auxiliary")));
    CHECK(drawings->tool() == QStringLiteral("auxiliary"));
    CHECK(drawings->toolStage() == 0);
    click(onSheet(topAt, {10, 10}));
    REQUIRE(drawings->toolStage() == 1);
    // On the edge, away from its middle and ends: the edge is taken (not a point of it).
    const Vec2 onEdge = onSheet(topAt, {34, 16});
    hover(onEdge);
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->snap() && drawings->snap()->shape == api::drawing::PickCandidate::Shape::Line; },
        10000));
    click(onEdge);
    REQUIRE(drawings->toolStage() == 3);
    const double away = 75;
    const Vec2 placeAt{topAt.position.x + away * n.x, topAt.position.y + away * n.y};
    hover(placeAt);
    REQUIRE(QTest::qWaitFor([&] { return drawings->preview() && !drawings->preview()->prims.empty(); }, 10000));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_auxiliary_placing.png"));
    click(placeAt);
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 5) && drawings->tool().isEmpty(); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Add View Auxiliary View A")));
    const drawing::View* aux = viewNamed(drawings, "Auxiliary View A");
    REQUIRE(aux != nullptr);
    const drawing::ViewId auxId = aux->id;
    CHECK(aux->kind == drawing::ViewKind::Auxiliary);
    CHECK(aux->label == "A");
    CHECK(aux->parent == topAt.id);
    REQUIRE(aux->edgeRef.has_value());
    // The edge's ends, either way round, and it looks from outside the part (third angle: the side it is on).
    const Vec2 ea = aux->edgeA, eb = aux->edgeB;
    const bool forward = std::abs(ea.x - 40) < 1e-6;
    CHECK((forward ? ea : eb).x == Approx(40).margin(1e-6));
    CHECK((forward ? ea : eb).y == Approx(10).margin(1e-6));
    CHECK((forward ? eb : ea).x == Approx(20).margin(1e-6));
    CHECK((forward ? eb : ea).y == Approx(30).margin(1e-6));
    const Vec2 look = drawing::auxiliaryLook(aux->edgeA, aux->edgeB, aux->flip);
    CHECK(dot(look, n) == Approx(1));
    // Its lines: the face's edges level at their true length.
    {
        const drawing::PlacedView* pv = placed(drawings, "Auxiliary View A");
        REQUIRE(pv != nullptr);
        CHECK(sheetShows(drawings, "VIEW A"));
        bool trueLength = false, letter = false;
        for (const drawing::Prim& p : drawings->graphics()->prims) {
            if (p.view == std::optional<drawing::ViewId>(auxId) && p.kind == drawing::Prim::Kind::Line &&
                p.pen == drawing::Pen::Visible) {
                const double dx = (p.pts[1].x - p.pts[0].x) / pv->scale, dy = (p.pts[1].y - p.pts[0].y) / pv->scale;
                trueLength = trueLength || (std::abs(dy) < 1e-6 && std::abs(std::abs(dx) - std::sqrt(800.0)) < 1e-6);
            }
            letter = letter || (p.view == std::optional<drawing::ViewId>(topAt.id) &&
                                p.kind == drawing::Prim::Kind::Text && p.text == "A");
        }
        CHECK(trueLength);
        CHECK(letter);
        // On the line through the top view square to the edge, about where it was clicked (a click lands on a whole
        // pixel).
        CHECK(dot({pv->position.x - placeAt.x, pv->position.y - placeAt.y}, n) == Approx(0).margin(2 / sheet->zoom()));
        CHECK(std::abs(dot({pv->position.x - topAt.position.x, pv->position.y - topAt.position.y}, t)) < 2);
    }
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_auxiliary.png"));
    // The panel says what it is, and how it lines up.
    REQUIRE(QTest::qWaitFor([&] { return drawings->selectedView() == QString::fromStdString(auxId.value.toString()); },
                            10000));
    CHECK(drawings->selected().value(QStringLiteral("axis")).toString() == QStringLiteral("along"));
    CHECK(drawings->selected().value(QStringLiteral("kind")).toString() == QStringLiteral("auxiliary"));
    CHECK(drawings->selected().value(QStringLiteral("brokenRef")).toString().isEmpty());

    // ---- Dragged to the right with the mouse: it slides along its normal only ----
    const drawing::PlacedView auxAt = *placed(drawings, "Auxiliary View A");
    const Vec2 grab{(auxAt.box.min.x + auxAt.box.max.x) / 2, (auxAt.box.min.y + auxAt.box.max.y) / 2};
    drag(grab, {grab.x + 20, grab.y});
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* pv = placed(drawings, "Auxiliary View A");
            return pv != nullptr && std::abs(pv->position.x - auxAt.position.x - 10) < 0.2 && viewsReady(drawings, 5);
        },
        kTimeoutMs));
    {
        const drawing::PlacedView* pv = placed(drawings, "Auxiliary View A");
        CHECK(dot({pv->position.x - auxAt.position.x, pv->position.y - auxAt.position.y}, t) == Approx(0).margin(1e-6));
        CHECK(pv->position.y - auxAt.position.y == Approx(pv->position.x - auxAt.position.x).margin(1e-6));
    }
    CHECK(undoIs(w, QStringLiteral("Move View Auxiliary View A")));

    // ---- The top view moved up: the auxiliary view goes along, across its line ----
    const drawing::PlacedView beforeMove = *placed(drawings, "Auxiliary View A");
    REQUIRE(
        drawings->moveView(QString::fromStdString(topAt.id.value.toString()), topAt.position.x, topAt.position.y + 10));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* pv = placed(drawings, "Top");
            return pv != nullptr && std::abs(pv->position.y - topAt.position.y - 10) < 1e-6 && viewsReady(drawings, 5);
        },
        kTimeoutMs));
    {
        const drawing::PlacedView* pv = placed(drawings, "Auxiliary View A");
        CHECK(pv->position.x - beforeMove.position.x == Approx(-5).margin(1e-6));
        CHECK(pv->position.y - beforeMove.position.y == Approx(5).margin(1e-6));
    }

    // ---- The model changed (the corner cut to (25, 30)): its edge follows in the same step; Undo puts both back ----
    REQUIRE(undoIs(w, QStringLiteral("Move View Top")));
    w.invoke("feature.edit", R"({"id":")" + kSketch + R"(","props":)" + profileProps(25) + "}");
    REQUIRE(QTest::qWaitFor([&] { return session->undoText() != QStringLiteral("Move View Top"); }, 10000));
    const QString editStep = session->undoText();
    const auto edgeAt = [&](double x) {
        const drawing::View* v = drawing::findView(*drawings->sheet(), auxId);
        return v != nullptr && std::abs((std::abs(v->edgeA.x - 40) < 1e-6 ? v->edgeB : v->edgeA).x - x) < 1e-6;
    };
    const bool followed = QTest::qWaitFor([&] { return edgeAt(25) && viewsReady(drawings, 5) && idle(); }, kTimeoutMs);
    if (!followed) {
        const drawing::View* v = drawing::findView(*drawings->sheet(), auxId);
        UNSCOPED_INFO("edge " << v->edgeA.x << ", " << v->edgeA.y << " to " << v->edgeB.x << ", " << v->edgeB.y);
    }
    REQUIRE(followed);
    CHECK(session->undoText().toStdString() == editStep.toStdString()); // folded into the model's step
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor([&] { return edgeAt(20) && viewsReady(drawings, 5) && idle(); }, kTimeoutMs));

    // ---- Shift+F: it looks from the other side ----
    drawings->setSelectedView(QString::fromStdString(auxId.value.toString()));
    sheet->forceActiveFocus();
    QTest::keyClick(w.window(), Qt::Key_F, Qt::ShiftModifier);
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::View* v = drawing::findView(*drawings->sheet(), auxId);
            return v != nullptr && dot(drawing::auxiliaryLook(v->edgeA, v->edgeB, v->flip), n) < -0.99 &&
                   viewsReady(drawings, 5);
        },
        kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Flip Auxiliary View A")));

    // The drawing view's QML ran without a warning.
    for (const QString& warning : w.host->warnings())
        UNSCOPED_INFO(warning.toStdString());
    CHECK(w.host->warnings().isEmpty());
}

TEST_CASE("a broken view: the break tool, a dimension across the break, its grip, exports", "[drawing][broken]")
{
    Window w;
    makeBody(w, polygonProps({{0, 0}, {200, 0}, {200, 20}, {0, 20}}), "10 mm");
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    REQUIRE(ray::test::focusWindow(w.window()));
    const auto idle = [&] {
        return !drawings->toolBusy() && !drawings->busy();
    };
    const auto hover = [&](Vec2 at) {
        QTest::mouseMove(w.window(), screen(sheet, at));
        QTest::qWait(30);
    };
    const auto click = [&](Vec2 at) {
        QTest::mouseClick(w.window(), Qt::LeftButton, Qt::NoModifier, screen(sheet, at));
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    const auto drag = [&](Vec2 from, Vec2 to) {
        const QPoint a = screen(sheet, from), b = screen(sheet, to);
        QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, a);
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(w.window(), a + (b - a) * i / 10, 10);
        QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, b, 10);
        REQUIRE(QTest::qWaitFor(idle, kTimeoutMs));
    };
    const auto snappedTo = [&](Vec2 p) {
        return QTest::qWaitFor(
            [&] {
                const auto& s = drawings->snap();
                return s && std::hypot(s->at.x - p.x, s->at.y - p.y) < 0.01;
            },
            10000);
    };
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));

    // ---- Broken View: the front view, its break lines at x = 50 and x = 150 ----
    const drawing::PlacedView frontAt = *placed(drawings, "Front");
    const double wide = frontAt.box.max.x - frontAt.box.min.x;
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.break")));
    CHECK(drawings->tool() == QStringLiteral("break"));
    click(onSheet(frontAt, {100, 5}));
    REQUIRE(drawings->toolStage() == 1);
    CHECK(drawings->toolOptions().value(QStringLiteral("breakAxis")).toString() == QStringLiteral("x")); // wide
    click(onSheet(frontAt, {50, 5}));
    REQUIRE(drawings->toolStage() == 2);
    hover(onSheet(frontAt, {150, 5}));
    REQUIRE(QTest::qWaitFor([&] { return drawings->preview() && drawings->preview()->prims.size() == 2; }, 10000));
    click(onSheet(frontAt, {150, 5}));
    REQUIRE(
        QTest::qWaitFor([&] { return viewsReady(drawings, 4) && drawings->tool().isEmpty() && idle(); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Add Break to Front")));
    const drawing::View* front = viewNamed(drawings, "Front");
    REQUIRE(front != nullptr);
    const drawing::ViewId frontId = front->id;
    REQUIRE(front->breaks.size() == 1);
    CHECK(front->breaks[0].axis == drawing::BreakAxis::X);
    const double px = 1 / sheet->zoom(); // a pixel, in sheet mm
    CHECK(front->breaks[0].from == Approx(50).margin(2 * px / frontAt.scale));
    CHECK(front->breaks[0].to == Approx(150).margin(2 * px / frontAt.scale));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* p = placed(drawings, "Front");
            return p != nullptr && p->map.broken() && viewsReady(drawings, 4) && idle();
        },
        kTimeoutMs));
    const drawing::PlacedView broken = *placed(drawings, "Front");
    const double cut = (front->breaks[0].to - front->breaks[0].from) * broken.scale - front->breakGap;
    CHECK((broken.box.max.x - broken.box.min.x) == Approx(wide - cut).margin(1e-6));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_broken.png"));

    // ---- A horizontal dimension across the break, by the bar's end corners where the sheet shows them ----
    const Vec2 leftTop = onSheet(broken, {0, 10}), rightTop = onSheet(broken, {200, 10});
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.tool.horizontal")));
    hover({leftTop.x + px, leftTop.y - px});
    REQUIRE(snappedTo(leftTop));
    click({leftTop.x + px, leftTop.y - px});
    hover({rightTop.x - px, rightTop.y - px});
    REQUIRE(snappedTo(rightTop));
    click({rightTop.x - px, rightTop.y - px});
    click({(leftTop.x + rightTop.x) / 2 + 20, leftTop.y + 12});
    REQUIRE(QTest::qWaitFor([&] { return sheetAnnotations(drawings).size() == 1 && idle(); }, kTimeoutMs));
    const drawing::AnnotationId dimId = sheetAnnotations(drawings).back().id;
    const QString length = drawings->unit() == QStringLiteral("in") ? QStringLiteral("7.874") : QStringLiteral("200");
    REQUIRE(QTest::qWaitFor([&] { return texts(drawings, dimId).contains(length); }, kTimeoutMs));
    {
        const drawing::PlacedAnnotation* pa = placedAnnotation(drawings, dimId);
        REQUIRE(pa != nullptr);
        REQUIRE(pa->grips.size() == 2);
        CHECK(pa->grips[1].x - pa->grips[0].x == Approx(rightTop.x - leftTop.x).margin(1e-6)); // across the gap
    }
    drawings->cancelTool();
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool().isEmpty(); }, 5000));
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_broken_dimension.png"));

    // ---- The break's second line dragged 10 mm right by its grip: one step; the dimension still the model's ----
    drawings->setSelectedView(QString::fromStdString(frontId.value.toString()));
    REQUIRE(QTest::qWaitFor([&] { return drawings->grips().size() == 2; }, 10000));
    DrawingModel::Grip to = drawings->grips()[1];
    CHECK(to.kind == DrawingModel::Grip::Kind::BreakTo);
    const double before = drawing::findView(*drawings->sheet(), frontId)->breaks[0].to;
    drag(to.at, {to.at.x + 10, to.at.y});
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::View* v = drawing::findView(*drawings->sheet(), frontId);
            return v != nullptr && std::abs(v->breaks[0].to - (before + 10 / broken.scale)) < 3 * px / broken.scale &&
                   viewsReady(drawings, 4) && idle();
        },
        kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Move Break in Front")));
    CHECK(texts(drawings, dimId).contains(length));

    // ---- Straight break lines from the panel's call; exports ----
    REQUIRE(drawings->setBreakStyle(QString::fromStdString(frontId.value.toString()), QStringLiteral("straight")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4) && idle(); }, kTimeoutMs));
    CHECK(undoIs(w, QStringLiteral("Straight Break Lines in Front")));
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString pdf = dir.filePath(QStringLiteral("bar.pdf"));
    const QString dxf = dir.filePath(QStringLiteral("bar.dxf"));
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    CHECK(finished.at(0).at(0).toBool());
    REQUIRE(drawings->exportDxf(QUrl::fromLocalFile(dxf)));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    CHECK(finished.at(1).at(0).toBool());
    CHECK(readFile(pdf).startsWith("%PDF-"));
    CHECK(pdfPages(readFile(pdf)) == 1);
    const QByteArray dxfBytes = readFile(dxf);
    CHECK(dxfBytes.contains("THIN"));
    CHECK(dxfTexts(dxfBytes, QStringLiteral("DIMENSION")).contains(length));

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
