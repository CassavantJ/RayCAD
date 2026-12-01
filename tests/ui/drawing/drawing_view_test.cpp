// 2D drawings in the window (feature-gaps.md 2.4; Drawings, src/ui/drawing/drawing_model.h; drawing/DrawingView.qml)
// on the real Qt Quick window with the real application session:
//   - a part (a 40 x 25 x 10 mm extruded rectangle), then File > New Drawing from Part (drawings.new): the drawing is
//     in the document, the view opens, its four views are made on the job system and none is left out of date
//   - a view dragged on the sheet with the mouse moves by the drag (one drawing.view.move), the projected view above
//     it follows; Undo puts it back
//   - the model changed (the extrude made 20 mm): the views are made again from it (associative)
//   - Export PDF and DXF write their files; Undo of the drawing's creation closes the view
// Windows go on RAY_TEST_SCREEN (tests/ui/screen); run with it set to keep the primary screen free. Screenshots:
// build/shots/drawing_view*.png.
#include "../window_focus.h"
#include "app_context.h"
#include "app_host.h"
#include "app_options.h"
#include "drawing/drawing_model.h"
#include "drawing/sheet_item.h"
#include "files.h"
#include "palette_commands.h"
#include "scene_controller.h"
#include "session.h"
#include "viewport_item.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGuiApplication>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace ray;
using Catch::Approx;
using ray::ui::AppHost;
using ray::ui::AppOptions;
using ray::ui::DrawingModel;

namespace {

constexpr int kTimeoutMs = 120000;

struct Window {
    QTemporaryDir cache;
    QTemporaryDir userData;
    std::unique_ptr<AppHost> host;

    Window()
    {
        AppOptions options;
        options.theme = QStringLiteral("dark");
        options.glass = false;
        options.size = QSize(1440, 900);
        host = std::make_unique<AppHost>(options, cache.path());
        REQUIRE(host->optionError().isEmpty());
        REQUIRE(host->load());
        host->show();
        REQUIRE(QTest::qWaitForWindowExposed(host->window()));
        REQUIRE(ray::test::focusWindow(host->window()));
        REQUIRE(host->startSession(userData.path().toStdString()));
        host->files()->setUseNativeDialogs(false);
        host->viewport()->setAnimationsEnabled(false);
    }
    QQuickWindow* window() const { return host->window(); }
    template <class T>
    T* singleton(const char* name) const
    {
        auto* s = host->engine()->singletonInstance<T*>(QStringLiteral("RayCad.Ui"), QString::fromLatin1(name));
        REQUIRE(s != nullptr);
        return s;
    }
    QQuickItem* find(const QString& objectName) const { return findItem(window()->contentItem(), objectName); }
    static QQuickItem* findItem(QQuickItem* item, const QString& objectName)
    {
        if (item->objectName() == objectName)
            return item;
        for (QQuickItem* child : item->childItems())
            if (QQuickItem* found = findItem(child, objectName))
                return found;
        return nullptr;
    }
    bool settled() const
    {
        api::OpenDocument* od = host->app()->active();
        return od != nullptr && !od->document->rebuildPending() && !host->scene()->meshing();
    }
    void invoke(const std::string& action, const std::string& args) const
    {
        JobHandle<api::ActionResult> job = host->app()->actions().invoke(action, args, api::Caller::User);
        REQUIRE(QTest::qWaitFor([&] { return job.done(); }, kTimeoutMs));
        auto r = job.wait();
        if (!r)
            FAIL(action << " failed: " << r.error().message);
    }
};

const std::string kSketch = "f0000000-0000-4000-8000-000000000001";
const std::string kExtrude = "f0000000-0000-4000-8000-000000000002";

// A 40 x 25 rectangle on XY extruded 10 mm (as the accessibility test makes its part).
void makePart(const Window& w)
{
    w.host->files()->newPart();
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->hasDocument(); }, kTimeoutMs));
    w.invoke(
        "feature.sketch.add",
        R"({"id":")" + kSketch +
            R"(","props":{"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)"
            R"({"id":"e0000000-0000-4000-8000-000000000001","type":"point","x":0,"y":0},)"
            R"({"id":"e0000000-0000-4000-8000-000000000002","type":"point","x":40,"y":0},)"
            R"({"id":"e0000000-0000-4000-8000-000000000003","type":"point","x":40,"y":25},)"
            R"({"id":"e0000000-0000-4000-8000-000000000004","type":"point","x":0,"y":25},)"
            R"({"id":"e0000000-0000-4000-8000-000000000005","type":"line","a":"e0000000-0000-4000-8000-000000000001","b":"e0000000-0000-4000-8000-000000000002"},)"
            R"({"id":"e0000000-0000-4000-8000-000000000006","type":"line","a":"e0000000-0000-4000-8000-000000000002","b":"e0000000-0000-4000-8000-000000000003"},)"
            R"({"id":"e0000000-0000-4000-8000-000000000007","type":"line","a":"e0000000-0000-4000-8000-000000000003","b":"e0000000-0000-4000-8000-000000000004"},)"
            R"({"id":"e0000000-0000-4000-8000-000000000008","type":"line","a":"e0000000-0000-4000-8000-000000000004","b":"e0000000-0000-4000-8000-000000000001"})"
            R"(],"constraints":[]}}})");
    w.invoke("feature.extrude.add",
             R"({"id":")" + kExtrude + R"(","props":{"sketch":")" + kSketch +
                 R"(","distance":"10 mm","operation":"new","target":"b0000000-0000-4000-8000-000000000001"}})");
    REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 1; }, kTimeoutMs));
}

// Every view made from the model as it is now.
bool viewsReady(const DrawingModel* m, int count)
{
    const auto g = m->graphics();
    if (!m->isOpen() || m->busy() || !g || static_cast<int>(g->views.size()) != count || m->staleCount() != 0)
        return false;
    for (const drawing::PlacedView& v : g->views) {
        if (v.stale || v.missing || !v.error.empty())
            return false;
    }
    return true;
}

const drawing::PlacedView* placed(const DrawingModel* m, const std::string& name)
{
    const auto g = m->graphics();
    if (!g)
        return nullptr;
    for (const drawing::PlacedView& v : g->views) {
        if (v.name == name)
            return &v;
    }
    return nullptr;
}

QByteArray readFile(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

TEST_CASE("a drawing of the part: made, moved, undone, made again after a model change, exported, closed", "[drawing]")
{
    Window w;
    makePart(w);
    auto* drawings = w.singleton<DrawingModel>("Drawings");
    CHECK_FALSE(drawings->isOpen());
    CHECK(drawings->commandReason(QStringLiteral("drawings.new")).isEmpty());
    CHECK_FALSE(drawings->commandReason(QStringLiteral("drawings.exportPdf")).isEmpty()); // nothing open yet

    // File > New Drawing from Part.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.new")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));
    CHECK(drawings->drawings().size() == 1);
    CHECK(drawings->name() == QStringLiteral("Drawing 1"));
    CHECK(drawings->views().size() == 4);
    CHECK(drawings->statusText().isEmpty());
    QQuickItem* view = w.find(QStringLiteral("drawingView"));
    REQUIRE(view != nullptr);
    CHECK(view->isVisible());
    auto* sheet = qobject_cast<ui::SheetItem*>(w.find(QStringLiteral("drawingSheet")));
    REQUIRE(sheet != nullptr);
    REQUIRE(QTest::qWaitFor([&] { return sheet->width() > 100 && sheet->zoom() > 0.5; }, 5000));
    QTest::qWait(200);
    QDir().mkpath(QStringLiteral(RAY_SHOTS_DIR));
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_view.png"));

    // Drag the front view 20 mm to the right with the mouse: one move; the top view (projected from it) follows.
    const drawing::PlacedView* front = placed(drawings, "Front");
    const drawing::PlacedView* top = placed(drawings, "Top");
    REQUIRE(front != nullptr);
    REQUIRE(top != nullptr);
    const Vec2 frontAt = front->position;
    const double topX = top->position.x;
    const QPointF centre((front->box.min.x + front->box.max.x) / 2, (front->box.min.y + front->box.max.y) / 2);
    const QPoint from = sheet->mapToScene(sheet->toItem(centre)).toPoint();
    const double px = 20 * sheet->zoom();
    REQUIRE(ray::test::focusWindow(w.window()));
    QTest::mousePress(w.window(), Qt::LeftButton, Qt::NoModifier, from);
    CHECK(drawings->selectedView() == QString::fromStdString(front->id.value.toString()));
    for (int i = 1; i <= 10; ++i)
        QTest::mouseMove(w.window(), from + QPoint(static_cast<int>(std::lround(px * i / 10.0)), 0), 10);
    QTest::mouseRelease(w.window(), Qt::LeftButton, Qt::NoModifier, from + QPoint(static_cast<int>(std::lround(px)), 0),
                        10);
    const double dragged = std::lround(px) / sheet->zoom();
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return f != nullptr && std::abs(f->position.x - (frontAt.x + dragged)) < 0.05 && viewsReady(drawings, 4);
        },
        kTimeoutMs));
    CHECK(placed(drawings, "Front")->position.y == Approx(frontAt.y).margin(1e-6));
    CHECK(placed(drawings, "Top")->position.x == Approx(topX + dragged).margin(0.05)); // aligned with the front
    // Undo: back where it was.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return f != nullptr && std::abs(f->position.x - frontAt.x) < 1e-6 && viewsReady(drawings, 4);
        },
        kTimeoutMs));

    // An edit through the model: hidden lines on the right view.
    const QString rightId = QString::fromStdString(placed(drawings, "Right")->id.value.toString());
    REQUIRE(drawings->setViewOption(rightId, QStringLiteral("hidden"), true));
    REQUIRE(QTest::qWaitFor(
        [&] {
            drawings->setSelectedView(rightId);
            return drawings->selected().value(QStringLiteral("showHidden")).toBool() && viewsReady(drawings, 4);
        },
        kTimeoutMs));
    QQuickItem* panel = w.find(QStringLiteral("drawingViewPanel"));
    REQUIRE(panel != nullptr);
    CHECK(panel->isVisible());
    QTest::qWait(200);
    w.window()->grabWindow().save(QStringLiteral(RAY_SHOTS_DIR "/drawing_view_selected.png"));

    // The model changes (the extrude made 20 mm): the views are made again from it, the front twice as tall.
    const double frontHeight = placed(drawings, "Front")->box.max.y - placed(drawings, "Front")->box.min.y;
    w.invoke("feature.extrude.edit", R"({"id":")" + kExtrude + R"(","props":{"distance":"20 mm"}})");
    REQUIRE(QTest::qWaitFor(
        [&] {
            const drawing::PlacedView* f = placed(drawings, "Front");
            return w.settled() && f != nullptr && viewsReady(drawings, 4) &&
                   std::abs((f->box.max.y - f->box.min.y) - 2 * frontHeight) < 1e-3;
        },
        kTimeoutMs));

    // Exports: PDF (every sheet) and DXF (the sheet shown).
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString pdf = dir.filePath(QStringLiteral("part.pdf"));
    const QString dxf = dir.filePath(QStringLiteral("part.dxf"));
    QSignalSpy finished(drawings, &DrawingModel::exportFinished);
    REQUIRE(drawings->exportPdf(pdf));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 1; }, kTimeoutMs));
    CHECK(finished.at(0).at(0).toBool());
    REQUIRE(drawings->exportDxf(QUrl::fromLocalFile(dxf)));
    REQUIRE(QTest::qWaitFor([&] { return finished.count() == 2; }, kTimeoutMs));
    CHECK(finished.at(1).at(0).toBool());
    const QByteArray pdfBytes = readFile(pdf);
    CHECK(pdfBytes.startsWith("%PDF-"));
    CHECK(pdfBytes.size() > 5000);
    const QByteArray dxfBytes = readFile(dxf);
    CHECK(dxfBytes.size() > 5000);
    CHECK(dxfBytes.contains("HIDDEN"));
    CHECK(dxfBytes.contains("ENTITIES"));

    // Close and open again (File > Open Drawing... with one drawing opens it).
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.close")));
    CHECK_FALSE(drawings->isOpen());
    REQUIRE(QTest::qWaitFor([&] { return !view->isVisible(); }, 5000));
    REQUIRE(w.host->commands()->trigger(QStringLiteral("drawings.open")));
    REQUIRE(QTest::qWaitFor([&] { return viewsReady(drawings, 4); }, kTimeoutMs));

    // Undo back to before the drawing was made: the view closes.
    for (int i = 0; i < 4 && drawings->isOpen(); ++i) {
        REQUIRE(w.host->commands()->trigger(QStringLiteral("edit.undo")));
        QTest::qWait(300);
    }
    REQUIRE(QTest::qWaitFor([&] { return !drawings->isOpen(); }, kTimeoutMs));
    CHECK(drawings->drawings().isEmpty());
    CHECK_FALSE(drawings->commandReason(QStringLiteral("drawings.open")).isEmpty());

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
