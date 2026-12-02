// Auxiliary views in the window (drawing/drawing_views.cpp, the auxiliary view tool; sheet.h alignment) on the real
// Qt Quick window with the real application session:
//   - a block whose corner is cut off at 45 degrees (the top view sees the inclined face edge on), New Drawing from
//     Part; Auxiliary View: the top view clicked, the inclined edge clicked (snapped to the edge, referenced), the view
//     placed with the mouse up and to the right of it: it looks at the face from outside the part (third angle), shows
//     it at its true size, sits on the line through the top view square to the edge, is labelled "VIEW A" and the top
//     view shows its arrow and letter; one undo step "Add View Auxiliary View A";
//   - the view dragged with the mouse: it slides along the edge's normal only; the top view moved: it goes along;
//   - the model changed (the cut made steeper): its edge follows in the same undo step; Undo puts both back;
//   - Shift+F looks from the other side.
// Windows go on RAY_TEST_SCREEN (tests/ui/screen); run with it set to keep the primary screen free. Screenshots:
// build/shots/drawing_auxiliary*.png.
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

// The sketch's props: a 40 x 30 profile with its corner cut from (40, 10) to (cornerX, 30).
std::string profileProps(double cornerX)
{
    const double xs[] = {0, 40, 40, cornerX, 0}, ys[] = {0, 0, 10, 30, 30};
    std::string entities;
    for (int i = 0; i < 5; ++i) {
        std::ostringstream p;
        p << R"({"id":")" << entity(i + 1) << R"(","type":"point","x":)" << xs[i] << R"(,"y":)" << ys[i] << "}";
        entities += (i == 0 ? "" : ",") + p.str();
    }
    for (int i = 0; i < 5; ++i) {
        entities += R"(,{"id":")" + entity(i + 6) + R"(","type":"line","a":")" + entity(i + 1) + R"(","b":")" +
                    entity((i + 1) % 5 + 1) + R"("})";
    }
    return R"({"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" + entities + R"(],"constraints":[]}})";
}

// The block 15 mm high.
void makeBlock(const Window& w)
{
    w.host->files()->newPart();
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->hasDocument(); }, kTimeoutMs));
    w.invoke("feature.sketch.add", R"({"id":")" + kSketch + R"(","props":)" + profileProps(20) + "}");
    w.invoke("feature.extrude.add", R"({"id":")" + kExtrude + R"(","props":{"sketch":")" + kSketch +
                                        R"(","distance":"15 mm","operation":"new","target":")" + kBody + R"("}})");
    REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 1; }, kTimeoutMs));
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

int main(int argc, char** argv)
{
    // The real user profile is never touched.
    QTemporaryDir profile;
    qputenv("RAYCAD_USER_DATA_DIR", QDir::toNativeSeparators(profile.path()).toUtf8());
    QGuiApplication app(argc, argv);
    QGuiApplication::setQuitOnLastWindowClosed(false);
    return Catch::Session().run(argc, argv);
}
