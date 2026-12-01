// The trim mode of the CAM workspace (feature gap B16; cam/trim_tool.h, qml/cam/TrimPanel.qml) on the real Qt Quick
// window with the real application session: a contour of a plate generated; the trim mode opened on it from the CAM
// tree's command; the pass under the pointer highlighted; a pass picked with a real click in the view; Apply stores the
// edit (one undo step) and the toolpath comes back with fewer cutting moves, the tree marking the operation trimmed; a
// box dragged in a view from above marks a region; Cancel leaves the document as it was; Clear Toolpath Edits gives
// the whole toolpath back. Window tests: RAY_TEST_SCREEN chooses the screen.
#include "../scene_graph_probe.h"
#include "../window_focus.h"
#include "app_context.h"
#include "app_host.h"
#include "app_options.h"
#include "cam/operation_view.h"
#include "cam/setup_tree.h"
#include "cam/trim_tool.h"
#include "engine_test_util.h" // the CAM engine tests' library JSON (tests/unit/cam)
#include "files.h"
#include "palette_commands.h"
#include "scene_controller.h"
#include "selection_model.h"
#include "session.h"
#include "viewport_item.h"
#include "viewport_navigation.h"

#include <ray/sim.h>
#include <ray_api/cam_setup.h>
#include <ray_api/cam_trim.h>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtQml/QQmlApplicationEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>

using namespace ray;
using ray::ui::AppHost;
using ray::ui::AppOptions;
using ray::ui::SetupTreeModel;
using ray::ui::ToolpathDisplay;
using ray::ui::TrimToolModel;
namespace ct = ray::cam::test;

namespace {

constexpr int kTimeoutMs = 60000;
// plate_thru_holes_1 (tools/corpus_gen): a 120 x 80 x 10 mm plate with six 6.6 mm through holes.
const QString kPlate = QStringLiteral(RAY_CORPUS_DIR "/raycad-synthetic/plate_thru_holes_1.stp");
const std::string kVmc = "b903ede7-5123-4c26-bc15-466e92fba4c6"; // the shipped "Generic VMC"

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
        REQUIRE(host->viewport() != nullptr);
        REQUIRE(host->startSession(userData.path().toStdString()));
        host->app()->setConfirmHook([](const api::ActionInfo&, std::string_view, std::string_view) { return true; });
        host->files()->setUseNativeDialogs(false);
        host->viewport()->setAnimationsEnabled(false);
        host->scene()->setPreset(render::presetFor(render::Tier::Medium));
    }

    QQuickWindow* window() const { return host->window(); }
    ui::ViewportItem* view() const { return host->viewport(); }
    template <class T>
    T* singleton(const char* name) const
    {
        auto* s = host->engine()->singletonInstance<T*>(QStringLiteral("RayCad.Ui"), QString::fromLatin1(name));
        REQUIRE(s != nullptr);
        return s;
    }
    SetupTreeModel* tree() const { return singleton<SetupTreeModel>("CamTreeModel"); }
    ToolpathDisplay* display() const { return singleton<ToolpathDisplay>("CamToolpaths"); }
    TrimToolModel* trim() const { return singleton<TrimToolModel>("CamTrim"); }
    QQuickItem* find(const QString& objectName) const { return findItem(window()->contentItem(), objectName); }
    static QQuickItem* findItem(QQuickItem* item, const QString& objectName)
    {
        if (item->objectName() == objectName)
            return item;
        for (QQuickItem* child : item->childItems()) {
            if (QQuickItem* found = findItem(child, objectName))
                return found;
        }
        return nullptr;
    }
    QQuickItem* shown(const QString& objectName) const
    {
        QQuickItem* item = nullptr;
        const bool ok = QTest::qWaitFor([&] { return (item = find(objectName)) && item->isVisible(); }, 10000);
        INFO("item " << objectName.toStdString());
        REQUIRE(ok);
        return item;
    }
    void sendMouse(QEvent::Type type, QPointF scenePos, Qt::MouseButton button, Qt::MouseButtons buttons) const
    {
        QMouseEvent e(type, scenePos, window()->mapToGlobal(scenePos), button, buttons, Qt::NoModifier);
        QGuiApplication::sendEvent(window(), &e);
    }
    void clickScene(QPointF p) const
    {
        sendMouse(QEvent::MouseMove, p, Qt::NoButton, Qt::NoButton);
        QCoreApplication::processEvents();
        sendMouse(QEvent::MouseButtonPress, p, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, p, Qt::LeftButton, Qt::NoButton);
        QCoreApplication::processEvents();
    }
    void click(QQuickItem* item) const
    {
        REQUIRE(item != nullptr);
        window()->grabWindow();
        clickScene(item->mapToScene(QPointF(item->width() / 2, item->height() / 2)));
    }
    doc::Document* document() const
    {
        api::OpenDocument* od = host->app()->active();
        REQUIRE(od != nullptr);
        return od->document.get();
    }
    bool settled() const
    {
        doc::Document* d = host->app()->active() ? host->app()->active()->document.get() : nullptr;
        return d != nullptr && !d->rebuildPending() && !host->files()->busy() && host->scene()->ready() &&
               !host->scene()->meshing() && !view()->animating();
    }
    void settle() const
    {
        for (int pass = 0; pass < 2; ++pass) {
            REQUIRE(QTest::qWaitFor([&] { return settled(); }, kTimeoutMs));
            QTest::qWait(50);
        }
    }
    std::string invoke(const std::string& action, const std::string& args) const
    {
        JobHandle<api::ActionResult> job = host->app()->actions().invoke(action, args, api::Caller::User);
        REQUIRE(QTest::qWaitFor([&] { return job.done(); }, kTimeoutMs));
        auto r = job.wait();
        INFO(action << ": " << (r ? std::string() : r.error().message));
        REQUIRE(r);
        return r->resultJson;
    }
    cam::OpStatus status(std::uint64_t op) const
    {
        const auto all = host->app()->cam()->status(document()->state(), document()->build());
        const auto it = all.find(ct::opId(op));
        return it == all.end() ? cam::OpStatus::Stale : it->second.status;
    }
    // With RAY_TRIM_SHOTS set to a folder, the window saved there (to look at; nothing is compared).
    void shot(const QString& name) const
    {
        const QString dir = qEnvironmentVariable("RAY_TRIM_SHOTS");
        if (dir.isEmpty())
            return;
        QDir().mkpath(dir);
        QTest::qWait(300);
        window()->grabWindow().save(QDir(dir).filePath(name + QStringLiteral(".png")), "PNG");
    }
    // The toolpath the view shows for operation `op` (its first part), with its item; null while none.
    const ToolpathDisplay::Shown* shownOf(std::uint64_t op, std::vector<ToolpathDisplay::Shown>& keep) const
    {
        keep = display()->shown();
        for (const ToolpathDisplay::Shown& s : keep)
            if (s.op == ct::opId(op) && !s.preview && s.part == 0 && s.toolpath && s.backplot && s.item != 0)
                return &s;
        return nullptr;
    }
};

std::string jsonText(const QJsonObject& o)
{
    return QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
}

std::size_t cutting(const cam::Toolpath& p)
{
    std::size_t n = 0;
    for (const api::cam_trim::Pass& pass : api::cam_trim::passesOf(p))
        n += pass.last - pass.first + 1;
    return n;
}

// The plate in the CAM workspace with setup a1 and contour c1 of its outline (four depths of 2.5 mm), generated.
void contourSetup(Window& w)
{
    REQUIRE(QFileInfo::exists(kPlate));
    REQUIRE(w.host->files()->open(kPlate));
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->hasDocument() && w.settled(); }, kTimeoutMs));
    w.settle();
    w.click(w.shown(QStringLiteral("workspaceTab.%1").arg(ui::kCamWorkspace)));
    REQUIRE(QTest::qWaitFor([&] { return w.host->context()->workspace() == ui::kCamWorkspace; }, 5000));
    const api::viewer::Body* body = w.host->scene()->body(0);
    REQUIRE(body != nullptr);
    const lib::MachineDef* m = w.host->app()->libraries()->machine(MachineId{Uuid::fromString(kVmc)});
    REQUIRE(m != nullptr);
    (void)w.invoke("cam.setup.add", R"({"id":")" + ct::id('a', 1) + R"(","name":"Op 1","partBodies":[")" +
                                        body->id.value.toString() + R"("],"machine":")" + kVmc +
                                        R"(","library":{"machines":[)" + api::cam_setup::machineJson(*m) + "]}}");
    // The plate's top face (the highest face facing up).
    const doc::BuildResultPtr build = w.document()->build();
    REQUIRE(build != nullptr);
    const kernel::Shape& shape = build->bodies.at(body->id).shape;
    std::optional<std::uint32_t> top;
    double topZ = -1e9;
    for (std::uint32_t i = 0; i < shape.count(kernel::SubKind::Face); ++i) {
        const kernel::SubId f{kernel::SubKind::Face, i};
        auto s = kernel::surfaceInfo(shape, f);
        auto sample = kernel::faceSample(shape, f);
        if (s && sample && s->type == kernel::SurfaceType::Plane && sample->normal.z > 0.999 &&
            s->bounds.max.z > topZ + 1e-9) {
            top = i;
            topZ = s->bounds.max.z;
        }
    }
    REQUIRE(top);
    const QJsonObject refArgs{{QStringLiteral("body"), QString::fromStdString(body->id.value.toString())},
                              {QStringLiteral("kind"), QStringLiteral("face")},
                              {QStringLiteral("index"), static_cast<int>(*top)}};
    const QJsonValue ref =
        QJsonDocument::fromJson(QByteArray::fromStdString(w.invoke("model.reference", jsonText(refArgs))))
            .object()
            .value(QStringLiteral("ref"));
    QJsonObject args{
        {QStringLiteral("id"), QString::fromStdString(ct::id('c', 1))},
        {QStringLiteral("setup"), QString::fromStdString(ct::id('a', 1))},
        {QStringLiteral("type"), QStringLiteral("contour2d")},
        {QStringLiteral("name"), QStringLiteral("Outline")},
        {QStringLiteral("tool"), QJsonObject{{QStringLiteral("tool"), QString::fromStdString(ct::id('d', 1))}}},
        {QStringLiteral("cutting"), QJsonObject{{QStringLiteral("rpm"), 8000},
                                                {QStringLiteral("feedCut"), 800},
                                                {QStringLiteral("feedPlunge"), 200}}},
        {QStringLiteral("heights"), QJsonObject{{QStringLiteral("clearance"), 15},
                                                {QStringLiteral("retract"), 5},
                                                {QStringLiteral("feedPlane"), 2},
                                                {QStringLiteral("top"), 0},
                                                {QStringLiteral("bottom"), -10}}},
        {QStringLiteral("geometry"), QJsonArray{ref}},
        {QStringLiteral("params"), QJsonObject{{QStringLiteral("maxStepdown"), 3}}}};
    args.insert(QStringLiteral("library"),
                QJsonDocument::fromJson(QByteArray::fromStdString(ct::library(ct::toolJson(1)))).object());
    (void)w.invoke("cam.operation.add", jsonText(args));
    auto job = w.host->app()->cam()->generate(w.document()->state(), w.document()->build(), ct::opId(1));
    REQUIRE(QTest::qWaitFor([&] { return job.done(); }, kTimeoutMs * 3));
    REQUIRE(QTest::qWaitFor([&] { return w.status(1) == cam::OpStatus::UpToDate; }, kTimeoutMs));
    // The operation's row current: the view shows its toolpath.
    REQUIRE(QTest::qWaitFor([&] { return w.tree()->rowOf(QString::fromStdString(ct::id('c', 1))) >= 0; }, 10000));
    w.tree()->setCurrentIndex(w.tree()->rowOf(QString::fromStdString(ct::id('c', 1))));
    std::vector<ToolpathDisplay::Shown> keep;
    REQUIRE(QTest::qWaitFor([&] { return w.shownOf(1, keep) != nullptr && !w.display()->busy(); }, kTimeoutMs));
    w.view()->fitAll();
    w.window()->grabWindow();
}

// A point in the view (scene coordinates) on a Cut move of pass `k` of the shown toolpath, inside the view and clear
// of the panels; nullopt when none is.
std::optional<std::pair<QPointF, std::uint32_t>> spotOnPass(const Window& w, const ToolpathDisplay::Shown& s,
                                                            const api::cam_trim::Pass& pass)
{
    const QRectF viewRect = QRectF(w.view()->mapToScene(QPointF(0, 0)), QSizeF(w.view()->width(), w.view()->height()))
                                .adjusted(40, 80, -40, -40);
    QRectF panel;
    if (QQuickItem* p = w.find(QStringLiteral("trimPanel")); p != nullptr && p->isVisible())
        panel = QRectF(p->mapToScene(QPointF(0, 0)), QSizeF(p->width(), p->height())).adjusted(-20, -20, 20, 20);
    QRectF tree;
    if (QQuickItem* t = w.find(QStringLiteral("camTree")); t != nullptr && t->isVisible())
        tree = QRectF(t->mapToScene(QPointF(0, 0)), QSizeF(t->width(), t->height())).adjusted(-20, -20, 20, 20);
    const auto& v = s.backplot->lineVertices;
    for (std::uint32_t m = pass.first; m <= pass.last; ++m) {
        if (s.toolpath->moves[m].role != cam::MoveRole::Cut)
            continue;
        const std::uint32_t a = s.backplot->moveFirstVertex[m], b = s.backplot->moveFirstVertex[m + 1];
        for (std::uint32_t i = std::max<std::uint32_t>(a, 1); i < b; ++i) {
            const Vec3 mid{(v[i].x + v[i - 1].x) / 2.0, (v[i].y + v[i - 1].y) / 2.0, (v[i].z + v[i - 1].z) / 2.0};
            const auto p = ui::nav::project(w.view()->camera(), mid, w.view()->width(), w.view()->height());
            if (!p)
                continue;
            const QPointF sp = w.view()->mapToScene(*p);
            if (viewRect.contains(sp) && !panel.contains(sp) && !tree.contains(sp))
                return std::pair<QPointF, std::uint32_t>(sp, m);
        }
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("the trim mode: a pass picked in the view, applied, regenerated; a region; clear gives it all back",
          "[cam][trim][e2e]")
{
    RAY_REQUIRE_RHI();
    Window w;
    contourSetup(w);
    std::vector<ToolpathDisplay::Shown> keep;
    const ToolpathDisplay::Shown* s = w.shownOf(1, keep);
    REQUIRE(s != nullptr);
    const std::shared_ptr<const cam::Toolpath> whole = s->toolpath;
    const std::size_t wholeCutting = cutting(*whole);
    const auto passes = api::cam_trim::passesOf(*whole);
    REQUIRE(passes.size() >= 3);

    // The CAM tree's context menu offers the trim mode (and no clear yet: nothing is trimmed).
    bool offered = false, clearOffered = false;
    for (const QVariant& e : w.host->commands()->menuEntries(QStringLiteral("camTree"))) {
        const QVariantMap m = e.toMap();
        if (m.value(QStringLiteral("id")).toString() == QLatin1String("cam.trim.edit"))
            offered = m.value(QStringLiteral("enabled")).toBool();
        if (m.value(QStringLiteral("id")).toString() == QLatin1String("cam.trim.clear"))
            clearOffered = m.value(QStringLiteral("enabled")).toBool();
    }
    CHECK(offered);
    CHECK_FALSE(clearOffered);
    // Opened from the CAM tree's command on the current operation: the panel shows, the view picks the toolpath.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("cam.trim.edit")));
    REQUIRE(w.trim()->active());
    w.shown(QStringLiteral("trimPanel"));
    CHECK(w.host->selection()->pathPicking());
    CHECK(w.host->selection()->pathBoxPicking());

    // The pass under the pointer is highlighted (every move of it), and said.
    std::optional<std::pair<QPointF, std::uint32_t>> spot;
    std::size_t target = 0;
    for (std::size_t k = 0; k < passes.size() && !spot; ++k) {
        spot = spotOnPass(w, *s, passes[k]);
        target = k;
    }
    REQUIRE(spot);
    bool hovered = false;
    for (int attempt = 0; attempt < 4 && !hovered; ++attempt) {
        w.sendMouse(QEvent::MouseMove, spot->first + QPointF(attempt, 0), Qt::NoButton, Qt::NoButton);
        hovered = QTest::qWaitFor([&] { return w.trim()->hoveredPass().has_value(); }, 3000);
    }
    REQUIRE(hovered);
    const std::size_t hoveredPass = *w.trim()->hoveredPass();
    const auto& hp = passes[hoveredPass];
    CHECK(w.host->selection()->toolHighlight().size() == hp.last - hp.first + 1);
    CHECK_FALSE(w.trim()->hoverText().isEmpty());

    // A real click marks it; the list says so; Apply is offered.
    w.clickScene(spot->first);
    REQUIRE(QTest::qWaitFor([&] { return w.trim()->markedPasses().size() == 1; }, 5000));
    const std::size_t marked = w.trim()->markedPasses().front();
    INFO("pointed at pass " << target << ", hovered " << hoveredPass << ", marked " << marked);
    CHECK(marked == hoveredPass);
    CHECK(w.trim()->edits().size() == 1);
    CHECK(w.trim()->canApply());
    w.shown(QStringLiteral("trimEdit.0"));
    w.shot(QStringLiteral("b16_pass_marked"));
    // Picked again: kept; and once more: marked.
    REQUIRE(w.trim()->togglePassAt(passes[marked].first));
    CHECK(w.trim()->markedPasses().empty());
    REQUIRE(w.trim()->togglePassAt(passes[marked].first));
    CHECK(w.trim()->markedPasses().size() == 1);

    // Apply: one undo step; the toolpath is generated again without the pass; the tree marks the operation.
    const std::size_t undoBefore = w.document()->undoCount();
    w.click(w.shown(QStringLiteral("trimApply")));
    REQUIRE(QTest::qWaitFor([&] { return !w.trim()->active(); }, 5000));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto st = w.document()->state();
            return st->cam && !api::cam_trim::storedEdits(st->cam->operations.at(ct::opId(1))).empty();
        },
        kTimeoutMs));
    CHECK(w.document()->undoCount() == undoBefore + 1);
    CHECK(w.document()->undoCommand()->name == "cam.operation.trim");
    REQUIRE(QTest::qWaitFor(
        [&] {
            const ToolpathDisplay::Shown* now = w.shownOf(1, keep);
            return w.status(1) == cam::OpStatus::UpToDate && now != nullptr && now->toolpath != whole && !now->stale;
        },
        kTimeoutMs * 3));
    const std::shared_ptr<const cam::Toolpath> trimmed = w.shownOf(1, keep)->toolpath;
    INFO("cutting moves: " << cutting(*trimmed) << " of " << wholeCutting);
    CHECK(cutting(*trimmed) < wholeCutting);
    CHECK(std::any_of(trimmed->warnings.begin(), trimmed->warnings.end(),
                      [](const std::string& x) { return x.find("1 pass removed") != std::string::npos; }));
    const int row = w.tree()->rowOf(QString::fromStdString(ct::id('c', 1)));
    REQUIRE(row >= 0);
    CHECK(w.tree()->data(w.tree()->index(row), SetupTreeModel::TrimmedRole).toInt() == 1);
    w.shown(QStringLiteral("camRowTrimmed.%1").arg(row));
    // What the edits did is a note under the row in the neutral colour, not one of its warnings.
    REQUIRE(QTest::qWaitFor(
        [&] {
            return w.tree()
                ->data(w.tree()->index(row), SetupTreeModel::NotesRole)
                .toString()
                .contains("1 pass removed");
        },
        kTimeoutMs));
    CHECK_FALSE(w.tree()->data(w.tree()->index(row), SetupTreeModel::WarningsRole).toString().contains("Trimmed:"));
    CHECK(w.shown(QStringLiteral("camRowNotes.%1").arg(row))->property("text").toString().startsWith("Trimmed: "));
    w.shown(QStringLiteral("camTreeTrimMessage")); // what Apply did, under the tree
    w.shot(QStringLiteral("b16_applied"));
    CHECK(w.host->selection()->filterMask() != std::uint8_t(render::PickFilter::Toolpath)); // the filter given back
    CHECK_FALSE(w.host->selection()->pathBoxPicking());

    // A region: a box dragged in the view from above marks it; Cancel leaves the document as it was.
    REQUIRE(w.view()->setStandardView(QStringLiteral("top")));
    w.view()->fitAll();
    w.window()->grabWindow();
    REQUIRE(w.trim()->open());
    REQUIRE(w.trim()->edits().size() == 1); // the stored one
    const QPointF c = w.view()->mapToScene(QPointF(w.view()->width() * 0.62, w.view()->height() * 0.45));
    w.sendMouse(QEvent::MouseMove, c, Qt::NoButton, Qt::NoButton);
    w.sendMouse(QEvent::MouseButtonPress, c, Qt::LeftButton, Qt::LeftButton);
    for (int i = 1; i <= 6; ++i)
        w.sendMouse(QEvent::MouseMove, c + QPointF(16 * i, 12 * i), Qt::NoButton, Qt::LeftButton);
    w.sendMouse(QEvent::MouseButtonRelease, c + QPointF(96, 72), Qt::LeftButton, Qt::NoButton);
    REQUIRE(QTest::qWaitFor([&] { return w.trim()->edits().size() == 2; }, 5000));
    w.shot(QStringLiteral("b16_region"));
    CHECK(w.trim()->edits().back().toMap().value(QStringLiteral("region")).toBool());
    CHECK(w.trim()->edits().back().toMap().value(QStringLiteral("pending")).toBool());
    const Hash256 beforeCancel = w.document()->state()->stateHash();
    w.click(w.shown(QStringLiteral("trimCancel")));
    REQUIRE(QTest::qWaitFor([&] { return !w.trim()->active(); }, 5000));
    CHECK(w.document()->state()->stateHash() == beforeCancel);

    // Clear Toolpath Edits: the whole toolpath again.
    REQUIRE(w.host->commands()->trigger(QStringLiteral("cam.trim.clear")));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto st = w.document()->state();
            return api::cam_trim::storedEdits(st->cam->operations.at(ct::opId(1))).empty();
        },
        kTimeoutMs));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const ToolpathDisplay::Shown* now = w.shownOf(1, keep);
            return w.status(1) == cam::OpStatus::UpToDate && now != nullptr && !now->stale &&
                   cutting(*now->toolpath) == wholeCutting;
        },
        kTimeoutMs * 3));
    CHECK(w.shownOf(1, keep)->toolpath->hash() == whole->hash());
    CHECK(w.tree()
              ->data(w.tree()->index(w.tree()->rowOf(QString::fromStdString(ct::id('c', 1)))),
                     SetupTreeModel::TrimmedRole)
              .toInt() == 0);
}

TEST_CASE("the trim mode's list follows the document: undo and redo while it is open", "[cam][trim][e2e]")
{
    RAY_REQUIRE_RHI();
    Window w;
    contourSetup(w);
    std::vector<ToolpathDisplay::Shown> keep;
    const ToolpathDisplay::Shown* s = w.shownOf(1, keep);
    REQUIRE(s != nullptr);
    const auto passes = api::cam_trim::passesOf(*s->toolpath);
    REQUIRE(passes.size() >= 3);
    // One edit stored (one undo step).
    const std::string stored = api::cam_trim::passEditJson(*s->toolpath, 1, passes[1].first);
    (void)w.invoke("cam.operation.trim", api::cam_trim::trimArgsJson(ct::opId(1), {stored}));
    REQUIRE(w.document()->undoCommand()->name == "cam.operation.trim");
    const auto listed = [&] {
        std::vector<std::pair<bool, bool>> out; // (pending, region) of each row of the list
        for (const QVariant& e : w.trim()->edits()) {
            const QVariantMap m = e.toMap();
            out.emplace_back(m.value(QStringLiteral("pending")).toBool(), m.value(QStringLiteral("region")).toBool());
        }
        return out;
    };
    using Rows = std::vector<std::pair<bool, bool>>;

    // Opened: the stored edit; a new region added.
    REQUIRE(w.trim()->open());
    w.shown(QStringLiteral("trimPanel"));
    CHECK(listed() == Rows{{false, false}});
    REQUIRE(w.trim()->addRegion({Vec2{-20, -20}, Vec2{10, -20}, Vec2{10, 10}, Vec2{-20, 10}}));
    CHECK(listed() == (Rows{{false, false}, {true, true}}));

    // Undo (the stored edit goes): the list shows the operation's edits as they are now, the new region kept.
    REQUIRE(w.document()->undo());
    REQUIRE(QTest::qWaitFor([&] { return listed() == Rows{{true, true}}; }, kTimeoutMs));
    CHECK(w.trim()->active());
    w.shown(QStringLiteral("trimEdit.0"));
    QQuickItem* second = w.find(QStringLiteral("trimEdit.1"));
    CHECK_FALSE((second != nullptr && second->isVisible()));
    // Redo: it is back, before the new one.
    REQUIRE(w.document()->redo());
    REQUIRE(QTest::qWaitFor([&] { return listed() == (Rows{{false, false}, {true, true}}); }, kTimeoutMs));
    w.shown(QStringLiteral("trimEdit.1"));

    // The stored edit dropped in the list stays dropped across an undo and a redo of the document.
    w.trim()->remove(0);
    CHECK(listed() == Rows{{true, true}});
    REQUIRE(w.document()->undo());
    QTest::qWait(200);
    CHECK(listed() == Rows{{true, true}});
    REQUIRE(w.document()->redo());
    QTest::qWait(200);
    CHECK(listed() == Rows{{true, true}});
    // Applied: the region alone is stored.
    w.click(w.shown(QStringLiteral("trimApply")));
    REQUIRE(QTest::qWaitFor([&] { return !w.trim()->active(); }, 5000));
    REQUIRE(QTest::qWaitFor(
        [&] {
            const auto edits = api::cam_trim::storedEdits(w.document()->state()->cam->operations.at(ct::opId(1)));
            return edits.size() == 1 && edits.front().region;
        },
        kTimeoutMs));

    // Undo past the operation's adding while the mode is open: it closes.
    REQUIRE(QTest::qWaitFor([&] { return w.status(1) == cam::OpStatus::UpToDate; }, kTimeoutMs * 3));
    REQUIRE(QTest::qWaitFor([&] { return w.trim()->open(); }, kTimeoutMs));
    while (w.document()->state()->cam && w.document()->state()->cam->operations.count(ct::opId(1)) != 0) {
        REQUIRE(w.document()->undo());
    }
    REQUIRE(QTest::qWaitFor([&] { return !w.trim()->active(); }, kTimeoutMs));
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
