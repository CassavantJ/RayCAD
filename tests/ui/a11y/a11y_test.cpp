// The accessibility audit of the desktop app (task T-103), on the real Qt Quick window with the real application
// session: in each main state of the application every control shown is reachable by Tab and labelled for screen
// readers (../a11y_audit.h says what that means and how it is found).
#include "../a11y_audit.h"
#include "../contrast_audit.h"
#include "../layout_audit.h"
#include "../scene_graph_probe.h"
#include "../screen/test_screen.h"
#include "../window_focus.h"
#include "app_context.h"
#include "app_host.h"
#include "app_options.h"
#include "cam/nc_program.h"
#include "cam/operation_form.h"
#include "cam/post_tool.h"
#include "cam/setup_tree.h"
#include "cam/sim_tool.h"
#include "drawing/drawing_model.h"
#include "files.h"
#include "model/feature_tree.h"
#include "model/replace_import.h"
#include "palette_commands.h"
#include "scene_controller.h"
#include "selection_model.h"
#include "session.h"
#include "session_recovery.h"
#include "sketch/sketch_mode.h"
#include "theme_object.h"
#include "viewport_item.h"

#include "engine_test_util.h" // tests/unit/cam: the test-only operation type and the library items' JSON

#include <ray/kernel.h>
#include <ray/store.h>
#include <ray_api/viewer.h>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QScreen>
#include <QtQml/QQmlApplicationEngine>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

using namespace ray;
using Catch::Approx;
using ray::ui::AppHost;
using ray::ui::AppOptions;
namespace ct = ray::cam::test;

namespace {

constexpr int kTimeoutMs = 120000;
const QString kPlate = QStringLiteral(RAY_CORPUS_ROOT_DIR "/directedit/synthetic/syn_02_plate_holes_1.stp");

struct Window {
    QTemporaryDir cache;
    QTemporaryDir userData;
    std::unique_ptr<AppHost> host;

    explicit Window(QSize size = QSize(1440, 900), std::unique_ptr<ui::IRecoverySource> recovery = {})
    {
        AppOptions options;
        options.theme = QStringLiteral("dark");
        options.glass = true; // the contrast audit judges glass panels (their tint over the backdrop)
        options.size = size;
        host = std::make_unique<AppHost>(options, cache.path());
        REQUIRE(host->optionError().isEmpty());
        const bool loaded = host->load();
        INFO(host->errorString().toStdString() << " " << host->warnings().join(QStringLiteral("; ")).toStdString());
        REQUIRE(loaded);
        if (recovery)
            host->setRecoverySource(std::move(recovery));
        host->show();
        REQUIRE(QTest::qWaitForWindowExposed(host->window()));
        REQUIRE(ray::test::focusWindow(host->window()));
        REQUIRE(host->startSession(userData.path().toStdString()));
        host->files()->setUseNativeDialogs(false);
        host->viewport()->setAnimationsEnabled(false);
    }
    QQuickWindow* window() const { return host->window(); }
    QQuickItem* find(const QString& name) const { return findItem(window()->contentItem(), name); }
    static QQuickItem* findItem(QQuickItem* item, const QString& name)
    {
        if (item->objectName() == name)
            return item;
        for (QQuickItem* c : item->childItems()) {
            if (QQuickItem* f = findItem(c, name))
                return f;
        }
        return nullptr;
    }
    bool settled() const
    {
        api::OpenDocument* od = host->app()->active();
        return od != nullptr && !od->document->rebuildPending() && !host->scene()->meshing();
    }
    void open(const QString& path) const
    {
        REQUIRE(QFileInfo::exists(path));
        REQUIRE(host->files()->open(path));
        REQUIRE(QTest::qWaitFor([&] { return host->session()->hasDocument() && settled(); }, 5 * kTimeoutMs));
        host->viewport()->fitAll();
        QTest::qWait(200);
    }
    bool run(const char* id) const { return host->commands()->trigger(QString::fromLatin1(id)); }
    template <class T>
    T* singleton(const char* name) const
    {
        auto* s = host->engine()->singletonInstance<T*>(QStringLiteral("RayCad.Ui"), QString::fromLatin1(name));
        REQUIRE(s != nullptr);
        return s;
    }
    std::string invokeResult(const std::string& action, const std::string& args) const
    {
        JobHandle<api::ActionResult> job = host->app()->actions().invoke(action, args, api::Caller::User);
        REQUIRE(QTest::qWaitFor([&] { return job.done(); }, kTimeoutMs));
        auto r = job.wait();
        if (!r)
            FAIL(action << " failed: " << r.error().message);
        return r->resultJson;
    }
    void invoke(const std::string& action, const std::string& args) const { (void)invokeResult(action, args); }
    QString bodyId() const
    {
        const api::viewer::Body* b = host->scene()->body(0);
        REQUIRE(b != nullptr);
        return QString::fromStdString(b->id.value.toString());
    }
    // A face of body 0 as a reference (TopoRef JSON).
    std::string refJson(std::uint32_t face) const
    {
        const QJsonObject args{{QStringLiteral("body"), bodyId()},
                               {QStringLiteral("kind"), QStringLiteral("face")},
                               {QStringLiteral("index"), static_cast<int>(face)}};
        const QJsonObject r =
            QJsonDocument::fromJson(
                QByteArray::fromStdString(
                    invokeResult("model.reference", QJsonDocument(args).toJson(QJsonDocument::Compact).toStdString())))
                .object();
        return QJsonDocument(r.value(QStringLiteral("ref")).toObject()).toJson(QJsonDocument::Compact).toStdString();
    }
};

// What the app's own parts are exempt from, and why (the report lists each one met).
ray::test::A11yOptions options()
{
    ray::test::A11yOptions o;
    o.keyboardExempt = {
        {QStringLiteral("paletteRow."), QStringLiteral("the search field keeps the focus: Up and Down move through "
                                                       "the list, Enter runs the row (a combo box's pattern)")},
        {QStringLiteral("directEditHandle."), QStringLiteral("a drag handle over the view: its value is the panel's "
                                                             "field, typed (Shift+P opens it with the field focused)")},
        {QStringLiteral("featureHandle."), QStringLiteral("a drag handle over the view: its value is the panel's "
                                                          "field, typed")},
        {QStringLiteral("simMarker."), QStringLiteral("a problem's mark on the timeline: Ctrl+Left and Ctrl+Right go "
                                                      "to the previous and next problem, and the Simulate panel lists "
                                                      "each problem as a Tab stop")},
    };
    o.exempt = {
        {QStringLiteral("viewportItem"), QStringLiteral("the 3D view: picking is by pointer; the view's keys and the "
                                                        "view cube's buttons move the camera")},
    };
    return o;
}

// Audits the window (or only `scope`, a modal dialog shown in it) in the state named. A popup's own object is no item:
// `scope` then names an item in it (its background, an entry), and the popup's item that holds it is the scope.
const QQuickItem* scopeItem(const Window& w, const char* scope, bool popup)
{
    if (scope == nullptr)
        return nullptr;
    QQuickItem* s = nullptr;
    REQUIRE(QTest::qWaitFor([&] { return (s = w.find(QString::fromLatin1(scope))) && s->isVisible(); }, 10000));
    if (popup) {
        QQuickItem* p = s;
        while (p != nullptr && !p->inherits("QQuickPopupItem"))
            p = p->parentItem();
        REQUIRE(p != nullptr);
        s = p;
    }
    return s;
}

void audit(const Window& w, const char* state, const char* scope = nullptr, bool popup = false)
{
    REQUIRE(ray::test::focusWindow(w.window()));
    ray::test::A11yOptions o = options();
    o.scope = scopeItem(w, scope, popup);
    QTest::qWait(100);
    const ray::test::A11yReport r = ray::test::auditWindow(w.window(), o);
    INFO(state << ": " << r.describe());
    for (const QString& e : r.exempted)
        UNSCOPED_INFO("exempt: " << e.toStdString());
    WARN(state << ": " << r.describe());
    CHECK(r.controls > 0);
    CHECK(r.tabCycled);
    CHECK(r.issues.empty());
}

// Runs a command and waits for the item it shows.
void show(const Window& w, const char* command, const char* item)
{
    INFO(command);
    REQUIRE(w.run(command));
    QQuickItem* i = nullptr;
    REQUIRE(QTest::qWaitFor([&] { return (i = w.find(QString::fromLatin1(item))) && i->isVisible(); }, 20000));
    QTest::qWait(200);
}

void escape(const Window& w)
{
    QTest::keyClick(w.window(), Qt::Key_Escape);
    QTest::qWait(150);
}

} // namespace

TEST_CASE("the audit finds what it is there to find", "[a11y][keyboard][selftest]")
{
    // A window with one control of each kind the audit must report, and one it must pass.
    QQuickWindow window;
    window.resize(600, 300);
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(import QtQuick
import QtQuick.Templates as T
Item {
    width: 600; height: 300
    T.Button { objectName: "fine"; text: "OK"; width: 80; height: 30; focusPolicy: Qt.StrongFocus }
    T.Button { objectName: "nameless"; x: 100; width: 80; height: 30; focusPolicy: Qt.StrongFocus }
    T.Button { objectName: "unreachable"; text: "Far"; x: 200; width: 80; height: 30; focusPolicy: Qt.NoFocus }
    Rectangle { objectName: "bare"; y: 100; width: 50; height: 50
        MouseArea { anchors.fill: parent; onClicked: parent.color = "red" } }
    Rectangle { objectName: "roled"; x: 100; y: 100; width: 50; height: 50
        Accessible.role: Accessible.Button; Accessible.name: "Roled"
        TapHandler { onTapped: parent.color = "red" } }
    Rectangle { objectName: "hoverOnly"; x: 200; y: 100; width: 50; height: 50
        MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton } }
})",
                      QUrl(QStringLiteral("selftest.qml")));
    std::unique_ptr<QObject> root(component.create());
    INFO(component.errorString().toStdString());
    REQUIRE(root != nullptr);
    auto* item = qobject_cast<QQuickItem*>(root.get());
    REQUIRE(item != nullptr);
    item->setParentItem(window.contentItem());
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    REQUIRE(ray::test::focusWindow(&window));
    const ray::test::A11yReport r = ray::test::auditWindow(&window, {});
    INFO(r.describe());
    const auto has = [&](const char* name, const char* problem) {
        return std::any_of(r.issues.begin(), r.issues.end(), [&](const ray::test::A11yIssue& i) {
            return i.where.startsWith(QLatin1String(name)) && i.problem.startsWith(QLatin1String(problem));
        });
    };
    CHECK(has("nameless", "no accessible name"));
    CHECK(has("unreachable", "not reachable by Tab"));
    CHECK(has("bare", "clickable, but nothing"));
    CHECK(has("roled", "not reachable by Tab"));
    CHECK_FALSE(has("fine", ""));
    CHECK_FALSE(has("hoverOnly", ""));
    CHECK(r.issues.size() == 4);
    CHECK(r.tabCycled);
}

namespace {

// ---------- The states, walked with a check in each ----------
// check(window, state name, scope (an item's objectName) or null, whether the scope is in a popup)
// A state can say that its keys belong to something that takes them all while it lasts (drawing in the sketch: the
// typed size, Tab between sizes, Enter, Esc): the Tab walk is then not done there (the report says so); the contrast
// and the layout are judged as anywhere.
struct Check {
    std::function<void(const Window&, const char*, const char*, bool)> fn;
    bool tabWalk = false; // this is the keyboard check
    void operator()(const Window& w, const char* state, const char* scope = nullptr, bool popup = false,
                    bool keysHeld = false) const
    {
        if (keysHeld && tabWalk) {
            WARN(state << ": the keys are held by what is going on (no Tab walk here)");
            return;
        }
        fn(w, state, scope, popup);
    }
};

// The start screen, the palette, settings and shortcuts; Design with an imported part and its panels, tools, menus
// and dialogs; the unsaved-changes dialog; the start screen with a recent file.
void walkMain(Window& w, const Check& check)
{
    check(w, "start screen");
    show(w, "ui.commandPalette", "commandPaletteBackground");
    check(w, "command palette", "commandPaletteBackground", true);
    escape(w);
    show(w, "ui.settings", "settingsBackground");
    check(w, "settings: general", "settingsBackground", true);
    // Each section in turn (Down in the section list).
    for (const char* section :
         {"settings: appearance", "settings: graphics", "settings: navigation", "settings: keyboard"}) {
        QQuickItem* sections = w.find(QStringLiteral("settingsSections"));
        REQUIRE(sections != nullptr);
        sections->forceActiveFocus();
        QTest::keyClick(w.window(), Qt::Key_Down);
        QTest::qWait(150);
        audit(w, section, "settingsBackground", true);
    }
    escape(w);
    show(w, "ui.keyboardShortcuts", "shortcutSettingsBackground");
    check(w, "keyboard shortcuts", "shortcutSettingsBackground", true);
    escape(w);

    w.open(kPlate);
    check(w, "design, a part open");
    // A face selected: its properties.
    {
        const render::ItemId item = w.host->scene()->itemForBody(0);
        w.host->selection()->applyClick(render::PickHit{item, kernel::SubKind::Face, 0, Vec3{}, 0}, Qt::NoModifier);
        QTest::qWait(300);
    }
    check(w, "design, a face selected");
    // The context menu of the 3D view, from the keyboard (Shift+F10 with the view focused).
    w.host->viewport()->forceActiveFocus();
    QTest::keyClick(w.window(), Qt::Key_F10, Qt::ShiftModifier);
    check(w, "context menu (Shift+F10)", "contextItem.view.fitSelection", true);
    escape(w);
    // The menu bar's menus (ShellMenuBar.qml), each opened from its title as a press on it does.
    {
        const struct {
            const char* title;
            const char* state;
            const char* entry;
        } menus[] = {
            {"fileMenuButton", "file menu", "fileMenu.new"},
            {"editMenuButton", "edit menu", "editMenu.undo"},
            {"viewMenuButton", "view menu", "viewMenu.fitAll"},
            {"workspaceMenuButton", "model menu", "modelMenu.sketch.mode.new"},
            {"helpMenuButton", "help menu", "helpMenu.app.about"},
        };
        for (const auto& m : menus) {
            QQuickItem* title = w.find(QString::fromLatin1(m.title));
            REQUIRE(title != nullptr);
            QMetaObject::invokeMethod(title, "triggered");
            check(w, m.state, m.entry, true);
            escape(w);
        }
        QQuickItem* options = w.find(QStringLiteral("viewOptions"));
        REQUIRE(options != nullptr);
        QMetaObject::invokeMethod(options, "click");
        check(w, "view options menu", "openShortcutSettings", true);
        escape(w);
    }
    show(w, "measure.tool", "measurePanel");
    check(w, "measure");
    show(w, "view.section.toggle", "sectionPanel");
    check(w, "section");
    // A tool opened with the section panel open: the tool's panel goes below it (they lay over each other).
    show(w, "directEdit.pushPull", "directEditPanel");
    check(w, "section and push/pull");
    escape(w);
    QMetaObject::invokeMethod(w.find(QStringLiteral("sectionPanelClose")), "click");
    REQUIRE(QTest::qWaitFor([&] { return !w.find(QStringLiteral("sectionPanel"))->isVisible(); }, 5000));
    show(w, "directEdit.pushPull", "directEditPanel");
    check(w, "push/pull");
    escape(w);
    show(w, "model.tool.datumPlane", "featurePanel");
    check(w, "datum plane tool");
    escape(w);
    show(w, "references.review", "referenceReview");
    check(w, "reference review");
    w.run("references.review");
    show(w, "replaceImport.open", "replaceImport");
    check(w, "replace import");
    // Replaced by another file: the summary and its rows.
    {
        QTemporaryDir dir;
        const std::string box = QDir(dir.path()).filePath(QStringLiteral("box.stp")).toStdString();
        JobContext ctx;
        auto shape = kernel::makeBox({0, 0, 0}, {60, 40, 20});
        REQUIRE(shape);
        REQUIRE(kernel::exportStep(box, std::vector<kernel::Shape>{*shape}, ctx));
        auto* r = w.singleton<ui::ReplaceImportModel>("Replacement");
        r->setPath(QUrl::fromLocalFile(QString::fromStdString(box)).toString());
        REQUIRE(QTest::qWaitFor([&] { return r->canReplace(); }, kTimeoutMs));
        r->replace();
        REQUIRE(QTest::qWaitFor([&] { return r->hasResult() && !r->busy() && w.settled(); }, kTimeoutMs));
        REQUIRE(QTest::qWaitFor([&] { return w.find(QStringLiteral("replaceImportRow.0")) != nullptr; }, 20000));
        QTest::qWait(500);
        check(w, "replace import, the summary");
    }
    // Closing the changed document: the unsaved-changes dialog; then the start screen with the part as a recent file.
    REQUIRE(w.run("file.close"));
    check(w, "unsaved changes", "unsavedChangesDialog");
    QMetaObject::invokeMethod(w.find(QStringLiteral("unsavedDiscard")), "click");
    REQUIRE(QTest::qWaitFor([&] { return !w.host->session()->hasDocument(); }, kTimeoutMs));
    QTest::qWait(500);
    check(w, "start screen with a recent file");
}

// A setup with two operations (one with a reference to review); CAM with its panels and dialogs; Simulate.
void walkCam(Window& w, const Check& check)
{
    ct::Gate::instance().reset();
    w.host->app()->operationTypes()->add(std::make_unique<ct::TestOperation>());
    w.open(kPlate);
    // A setup and two operations: one on the plate's first face, one whose face cannot be found (a review row).
    const std::string body = w.bodyId().toStdString();
    const std::string face = w.refJson(0);
    QJsonObject broken = QJsonDocument::fromJson(QByteArray::fromStdString(face)).object();
    QJsonArray fake;
    for (int i = 0; i < broken.value(QStringLiteral("names")).toArray().size(); ++i)
        fake.append(QStringLiteral("0102030405060708091011121314151617181920212223242526272829303132"));
    broken.insert(QStringLiteral("names"), fake);
    broken.insert(QStringLiteral("families"), fake);
    broken.remove(QStringLiteral("neighbourNames"));
    broken.remove(QStringLiteral("hint"));
    broken.remove(QStringLiteral("outline"));
    w.invoke("cam.library.embed", ct::library(ct::toolJson(1), {}, ct::machineJson(1)));
    w.invoke("cam.setup.add", ct::setupAdd(1, "\"" + body + "\"").argsJson);
    w.invoke("cam.operation.add", ct::opAdd(1, 1, 1, "[" + face + "]").argsJson);
    w.invoke(
        "cam.operation.add",
        ct::opAdd(2, 1, 1, "[" + QJsonDocument(broken).toJson(QJsonDocument::Compact).toStdString() + "]").argsJson);
    QTest::qWait(500);
    show(w, "references.review", "referenceReview");
    REQUIRE(QTest::qWaitFor([&] { return w.find(QStringLiteral("referenceRow.1")) != nullptr; }, kTimeoutMs));
    check(w, "reference review with rows");
    w.run("references.review");

    w.host->context()->setWorkspace(ui::kCamWorkspace);
    REQUIRE(QTest::qWaitFor(
        [&] { return w.find(QStringLiteral("camTree")) && w.find(QStringLiteral("camTree"))->isVisible(); }, 20000));
    QTest::qWait(500);
    check(w, "cam, a setup and two operations");
    auto* tree = w.singleton<ui::SetupTreeModel>("CamTreeModel");
    tree->setCurrentIndex(0);
    show(w, "cam.tree.edit", "setupPanel");
    check(w, "setup panel");
    escape(w);
    tree->setCurrentIndex(tree->rowOf(QString::fromStdString(ct::id('c', 1))));
    show(w, "cam.tree.edit", "operationPanel");
    check(w, "operation panel");
    // Gap row 2.10: the Repeat section with a grid chosen (its copies and spacings shown), then the circular one.
    {
        // The operation tool's pattern form (its QML property: the tool's header needs the view's types).
        auto* form = w.singleton<QObject>("CamOperation")->property("patternForm").value<ui::SchemaFormModel*>();
        REQUIRE(form != nullptr);
        for (const char* mode : {"linear", "circular"}) {
            form->setValue(QStringLiteral("mode"), QString::fromLatin1(mode));
            QQuickItem* section = w.find(QStringLiteral("operationSection.pattern"));
            QQuickItem* scroll = w.find(QStringLiteral("operationScroll"));
            REQUIRE(section != nullptr);
            REQUIRE(scroll != nullptr);
            QTest::qWait(200);
            // Scrolled so the section's heading is at the top (or as far as the panel goes), whole pixels.
            const qreal top = section->mapToItem(scroll->property("contentItem").value<QQuickItem*>(), QPointF()).y();
            const qreal most = std::max(0.0, scroll->property("contentHeight").toReal() - scroll->height());
            scroll->setProperty("contentY", std::round(std::min(top, most)));
            QTest::qWait(300);
            const std::string state = std::string("operation panel, repeat: ") + mode;
            check(w, state.c_str());
        }
        auto* scroll = w.find(QStringLiteral("operationScroll"));
        scroll->setProperty("contentY", 0);
    }
    escape(w);
    show(w, "cam.toolLibrary.open", "toolLibraryBackground");
    check(w, "tool library", "toolLibraryBackground", true);
    // A tool chosen in the list: its editor.
    if (QQuickItem* row = w.find(QStringLiteral("toolRow.0")); row != nullptr && row->isVisible()) {
        const QPointF at = row->mapToScene(QPointF(row->width() / 2, row->height() / 2));
        for (const QEvent::Type type : {QEvent::MouseMove, QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent e(type, at, w.window()->mapToGlobal(at),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QGuiApplication::sendEvent(w.window(), &e);
            QCoreApplication::processEvents();
        }
        QQuickItem* fields = nullptr;
        REQUIRE(QTest::qWaitFor(
            [&] { return (fields = w.find(QStringLiteral("toolFieldsScroll"))) && fields->isVisible(); }, 10000));
        QTest::qWait(200);
        check(w, "tool library, a tool's card", "toolLibraryBackground", true);
    } else {
        WARN("the tool library shows no tool to open: its tool editor is not checked");
    }
    escape(w);
    show(w, "cam.templates.open", "templatesBackground");
    check(w, "templates", "templatesBackground", true);
    escape(w);
    show(w, "cam.fixtures.open", "fixturesPanel");
    check(w, "fixtures");
    escape(w);
    tree->setCurrentIndex(0);
    show(w, "cam.setupSheet.open", "sheetDialog");
    check(w, "setup sheet", "sheetDialog");
    escape(w);
    // The post dialog, once the toolpaths are generated (operation 2, whose face cannot be found, suppressed: it
    // would hold the post back).
    REQUIRE(tree->setSuppressed(tree->rowOf(QString::fromStdString(ct::id('c', 2))), true));
    QTest::qWait(500);
    w.host->app()->cam()->generateAllStale(w.host->app()->active()->document->state(),
                                           w.host->app()->active()->document->build());
    QTest::qWait(1500);
    tree->setCurrentIndex(0);
    if (w.run("cam.post.open")) {
        QQuickItem* post = nullptr;
        if (QTest::qWaitFor([&] { return (post = w.find(QStringLiteral("postDialog"))) && post->isVisible(); },
                            20000)) {
            check(w, "post dialog", "postDialog");
            // Posted (into a temporary folder: never the user's), then the G-code view with the program.
            auto* poster = w.singleton<ui::PostToolModel>("CamPost");
            QTemporaryDir out;
            // A shipped post (the test machine names a dialect, not a post the library has).
            poster->setPost(QStringLiteral("haas-ngc"));
            REQUIRE(QTest::qWaitFor([&] { return poster->postState() != QLatin1String("loading"); }, kTimeoutMs));
            INFO("post '" << poster->postId().toStdString() << "': " << poster->postState().toStdString() << ", "
                          << poster->postMessage().toStdString());
            REQUIRE(poster->postState() == QLatin1String("ok"));
            poster->setValue(QStringLiteral("directory"), QDir::toNativeSeparators(out.path()));
            REQUIRE(QTest::qWaitFor([&] { return !poster->checking(); }, kTimeoutMs));
            INFO("post blocked: " << poster->postBlockedReason().toStdString());
            REQUIRE(poster->post());
            REQUIRE(QTest::qWaitFor([&] { return poster->state() == QLatin1String("done"); }, kTimeoutMs));
            // Feature B14: the program verified after it is written (on by default): the report in the dialog.
            if (poster->verifyAfterPost()) {
                REQUIRE(QTest::qWaitFor(
                    [&] {
                        return !poster->verifyState().isEmpty() && poster->verifyState() != QLatin1String("running");
                    },
                    kTimeoutMs));
                QTest::qWait(300);
                INFO("verified: " << poster->verifyState().toStdString());
                check(w, "post dialog, the program verified after posting", "postDialog");
            } else {
                WARN("cam.verifyAfterPost is off here: the verify report is not audited");
            }
            poster->showGcode();
            QQuickItem* gcode = nullptr;
            REQUIRE(QTest::qWaitFor([&] { return (gcode = w.find(QStringLiteral("gcodeView"))) && gcode->isVisible(); },
                                    20000));
            QTest::qWait(300);
            check(w, "G-code view with a program");
        } else {
            WARN("the post dialog did not open: not audited");
        }
    } else {
        WARN("cam.post.open is not available here: the post dialog is not audited");
    }

    w.host->context()->setWorkspace(ui::kSimWorkspace);
    REQUIRE(QTest::qWaitFor(
        [&] { return w.find(QStringLiteral("simPanel")) && w.find(QStringLiteral("simPanel"))->isVisible(); }, 20000));
    QTest::qWait(500);
    check(w, "simulate");
    // A run: the timeline along the bottom.
    REQUIRE(w.run("cam.sim.run"));
    QQuickItem* timeline = nullptr;
    REQUIRE(QTest::qWaitFor([&] { return (timeline = w.find(QStringLiteral("simTimeline"))) && timeline->isVisible(); },
                            kTimeoutMs));
    QTest::qWait(500);
    check(w, "simulate after a run");
    // Gap B8: the stock coloured by its distance from the part: the colour map's legend and its summary.
    {
        auto* sim = w.singleton<ui::SimToolModel>("CamSim");
        REQUIRE(QTest::qWaitFor([&] { return sim->hasResult() && !sim->running(); }, kTimeoutMs));
        sim->setCompareOn(true);
        REQUIRE(QTest::qWaitFor([&] { return sim->compareOn() && !sim->compareBusy(); }, kTimeoutMs));
        QQuickItem* compare = w.find(QStringLiteral("simCompare"));
        REQUIRE(compare != nullptr);
        // The section in view (the panel scrolls when it is taller than the window).
        for (QQuickItem* p = compare->parentItem(); p != nullptr; p = p->parentItem()) {
            if (p->inherits("QQuickFlickable")) {
                QQuickItem* content = p->property("contentItem").value<QQuickItem*>();
                const qreal top = compare->mapToItem(content, QPointF()).y();
                const qreal most = std::max(0.0, p->property("contentHeight").toReal() - p->height());
                p->setProperty("contentY", std::round(std::min(top, most)));
                break;
            }
        }
        QTest::qWait(500);
        check(w, "simulate, the stock's colour map");
        sim->setCompareOn(false);
    }
}

// Design with a sketch, an extrude and a parameter (the feature tree), feature tools, the sketch mode.
void walkFeatures(Window& w, const Check& check)
{
    w.host->files()->newPart();
    REQUIRE(QTest::qWaitFor([&] { return w.host->session()->hasDocument(); }, kTimeoutMs));
    // A sketch and an extrude, so the tree has feature rows, the rollback bar and the parameters.
    const std::string sketch = "f0000000-0000-4000-8000-000000000001";
    w.invoke(
        "feature.sketch.add",
        R"({"id":")" + sketch +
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
             R"({"id":"f0000000-0000-4000-8000-000000000002","props":{"sketch":")" + sketch +
                 R"(","distance":"10 mm","operation":"new","target":"b0000000-0000-4000-8000-000000000001"}})");
    w.invoke("param.set",
             R"({"id":"a1000000-0000-4000-8000-000000000001","name":"width","expression":"40 mm","kind":"length"})");
    REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 1; }, kTimeoutMs));
    QTest::qWait(300);
    check(w, "design, a sketch, an extrude and a parameter");
    // Renaming the extrude in the tree (F2 on the current feature): the name field.
    {
        auto* tree = w.singleton<ui::FeatureTreeModel>("FeatureTree");
        tree->setCurrentIndex(1);
        QQuickItem* list = w.find(QStringLiteral("featureList"));
        REQUIRE(list != nullptr);
        list->forceActiveFocus();
        QTest::keyClick(w.window(), Qt::Key_F2);
        QQuickItem* rename = nullptr;
        REQUIRE(QTest::qWaitFor(
            [&] { return (rename = w.find(QStringLiteral("featureRename.1"))) && rename->isVisible(); }, 5000));
        check(w, "renaming a feature");
        rename->forceActiveFocus();
        escape(w);
    }
    show(w, "model.tool.extrude", "featurePanel");
    check(w, "extrude tool");
    escape(w);
    show(w, "model.tool.fillet", "featurePanel");
    check(w, "fillet tool");
    escape(w);
    // Feature gap 7: the mirror, pattern, shell, draft and split tools' panels.
    for (const char* tool :
         {"model.tool.mirror", "model.tool.linearPattern", "model.tool.circularPattern", "model.tool.shell",
          "model.tool.draft", "model.tool.splitBody", "model.tool.datumAxis", "model.tool.datumPoint", "model.tool.rib",
          "model.tool.sweep", "model.tool.loft"}) { // feature gap B9; rib, sweep and loft
        show(w, tool, "featurePanel");
        check(w, tool);
        escape(w);
    }
    REQUIRE(w.run("sketch.mode.new"));
    QQuickItem* plane = nullptr;
    REQUIRE(QTest::qWaitFor([&] { return (plane = w.find(QStringLiteral("sketchPlane.xy"))) && plane->isVisible(); },
                            20000));
    QTest::qWait(200);
    check(w, "new sketch: pick a plane");
    QMetaObject::invokeMethod(plane, "click");
    REQUIRE(QTest::qWaitFor(
        [&] { return w.find(QStringLiteral("sketchToolbar")) && w.find(QStringLiteral("sketchToolbar"))->isVisible(); },
        20000));
    QTest::qWait(300);
    check(w, "sketch mode");
    // Drawing: the first point clicked (when the tool places one), the pointer moved, a digit typed; the size fields
    // show. The circle, and (feature gaps B10) the slots, the ellipse and the chamfer's distances.
    {
        auto* sketchTool = w.singleton<ui::SketchModel>("SketchTool");
        ui::ViewportItem* view = w.host->viewport();
        const QPointF centre = view->mapToScene(sketchTool->mapToView(20, 12));
        const QPointF rim = view->mapToScene(sketchTool->mapToView(24, 12));
        const auto mouse = [&](QEvent::Type type, QPointF at, Qt::MouseButton button, Qt::MouseButtons buttons) {
            QMouseEvent e(type, at, w.window()->mapToGlobal(at), button, buttons, Qt::NoModifier);
            QGuiApplication::sendEvent(w.window(), &e);
            QCoreApplication::processEvents();
        };
        struct Drawing {
            const char* command;
            bool placesFirst;
            const char* state;
        };
        const Drawing drawings[] = {
            {"sketch.tool.circle", true, "sketch: drawing a circle, its size field"},
            {"sketch.tool.slotCenter", true, "sketch: drawing a centre-point slot, its size fields"},
            {"sketch.tool.slotArc", true, "sketch: drawing an arc slot, its radius field"},
            {"sketch.tool.ellipse", true, "sketch: drawing an ellipse, its size fields"},
            {"sketch.tool.chamfer", false, "sketch: chamfer tool, its distance fields"}};
        for (const Drawing& d : drawings) {
            REQUIRE(w.run(d.command));
            view->forceActiveFocus();
            if (d.placesFirst) {
                mouse(QEvent::MouseMove, centre, Qt::NoButton, Qt::NoButton);
                mouse(QEvent::MouseButtonPress, centre, Qt::LeftButton, Qt::LeftButton);
                mouse(QEvent::MouseButtonRelease, centre, Qt::LeftButton, Qt::NoButton);
            }
            mouse(QEvent::MouseMove, rim, Qt::NoButton, Qt::NoButton);
            QTest::keyClick(w.window(), '2'); // typing a size opens the field
            QQuickItem* fields = nullptr;
            INFO(d.command);
            REQUIRE(QTest::qWaitFor(
                [&] { return (fields = w.find(QStringLiteral("sketchFields"))) && fields->isVisible(); }, 10000));
            QTest::qWait(200);
            // While drawing, Tab moves between the drawing's size fields and stays there (Esc leaves): a dialog's
            // rule.
            check(w, d.state, nullptr, false, true);
            escape(w);
            QTest::qWait(100);
        }
        REQUIRE(w.run("sketch.tool.select"));
    }
    // Feature gaps A3 and A4: the options panel of the mirror, the patterns and Project, and the polygon tool's.
    const std::pair<const char*, const char*> operations[] = {
        {"sketch.tool.linearPattern", "sketch: linear pattern options"},
        {"sketch.tool.circularPattern", "sketch: circular pattern options"},
        {"sketch.tool.mirror", "sketch: mirror options"},
        {"sketch.tool.project", "sketch: project options"},
        {"sketch.tool.polygon", "sketch: polygon tool options"},
        {"sketch.tool.text", "sketch: text tool options"}};
    for (const auto& [command, state] : operations) {
        REQUIRE(w.run(command));
        REQUIRE(QTest::qWaitFor(
            [&] {
                QQuickItem* p = w.find(QStringLiteral("sketchOperationPanel"));
                return p != nullptr && p->isVisible();
            },
            5000));
        QTest::qWait(200);
        check(w, state);
    }
    REQUIRE(w.run("sketch.tool.select"));
    REQUIRE(w.run("sketch.mode.finish"));

    // Feature gap 9: an outside NC program open beside the model, with a line it does not read.
    QTemporaryDir nc;
    REQUIRE(nc.isValid());
    const QString program = QDir(nc.path()).filePath(QStringLiteral("plate.nc"));
    {
        QFile f(program);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write("%\nO1000\nG21 G90 G17\nG0 X0 Y0 Z5\nG1 Z-1 F200\nG1 X20 Y10\nQ99\nG0 Z5\nM30\n%\n");
    }
    auto* ncModel = w.singleton<ui::NcProgramModel>("NcProgram");
    REQUIRE(ncModel->openFile(program));
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* v = w.find(QStringLiteral("ncProgramView"));
            return v != nullptr && v->isVisible() && !ncModel->busy();
        },
        20000));
    QTest::qWait(300);
    check(w, "NC program view");
    ncModel->close();

    // B10: a second document open: the tab strip under the top bar.
    {
        const std::size_t before = w.host->app()->documents().size();
        const std::string first = w.host->app()->active()->id;
        w.host->files()->newPart();
        REQUIRE(QTest::qWaitFor([&] { return w.host->app()->documents().size() == before + 1; }, 10000));
        const std::string copied = w.host->app()->active()->id;
        QQuickItem* tabs = nullptr;
        REQUIRE(QTest::qWaitFor(
            [&] { return (tabs = w.find(QStringLiteral("documentTabs"))) != nullptr && tabs->isVisible(); }, 5000));
        QTest::qWait(200);
        check(w, "document tabs");
        // A cut copied in this document (a block cut from its own body), pasted into a third document with two
        // bodies and neither of them the cut's: the chooser of the body to cut.
        const auto rectangle = [](double x0, double y0, double x1, double y1) {
            std::string ids[8];
            for (std::string& s : ids)
                s = Uuid::generate().toString();
            const auto point = [&](int i, double x, double y) {
                return R"({"id":")" + ids[i] + R"(","type":"point","x":)" + std::to_string(x) + R"(,"y":)" +
                       std::to_string(y) + "}";
            };
            const auto line = [&](int i, int a, int b) {
                return R"({"id":")" + ids[i] + R"(","type":"line","a":")" + ids[a] + R"(","b":")" + ids[b] + "\"}";
            };
            return R"({"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" + point(0, x0, y0) + "," +
                   point(1, x1, y0) + "," + point(2, x1, y1) + "," + point(3, x0, y1) + "," + line(4, 0, 1) + "," +
                   line(5, 1, 2) + "," + line(6, 2, 3) + "," + line(7, 3, 0) + R"(],"constraints":[]}})";
        };
        const auto block = [&](double x0, double y0, double x1, double y1, const char* operation,
                               const std::string& target) {
            const std::string s = Uuid::generate().toString();
            w.invoke("feature.sketch.add", R"({"id":")" + s + R"(","props":)" + rectangle(x0, y0, x1, y1) + "}");
            w.invoke("feature.extrude.add", R"({"id":")" + Uuid::generate().toString() + R"(","props":{"sketch":")" +
                                                s + R"(","distance":"5 mm","operation":")" + operation +
                                                R"(","target":")" + target + "\"}}");
        };
        const std::string source = Uuid::generate().toString(), one = Uuid::generate().toString(),
                          two = Uuid::generate().toString();
        block(0, 0, 30, 30, "new", source);
        block(10, 10, 20, 20, "cut", source);
        REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 1; }, kTimeoutMs));
        auto* tree = w.singleton<ui::FeatureTreeModel>("FeatureTree");
        tree->setCurrentIndex(tree->count() - 1);
        REQUIRE(w.run("model.feature.copy"));
        w.host->files()->newPart();
        REQUIRE(QTest::qWaitFor([&] { return w.host->app()->documents().size() == before + 2; }, 10000));
        const std::string pasted = w.host->app()->active()->id;
        REQUIRE(pasted != copied);
        block(0, 0, 30, 30, "new", one);
        block(40, 0, 70, 30, "new", two);
        REQUIRE(QTest::qWaitFor([&] { return w.settled() && w.host->scene()->bodyCount() == 2; }, kTimeoutMs));
        REQUIRE(w.run("model.feature.paste"));
        QQuickItem* chooser = nullptr;
        REQUIRE(QTest::qWaitFor(
            [&] { return (chooser = w.find(QStringLiteral("pasteTarget"))) != nullptr && chooser->isVisible(); },
            5000));
        QTest::qWait(200);
        check(w, "pasting a cut: the body to cut");
        QMetaObject::invokeMethod(w.find(QStringLiteral("pasteTargetCancel")), "click");
        REQUIRE(QTest::qWaitFor([&] { return !chooser->isVisible(); }, 5000));
        // Both changed documents closed without saving.
        for (const std::string& id : {pasted, copied}) {
            const std::size_t open = w.host->app()->documents().size();
            w.host->files()->closeTab(QString::fromStdString(id));
            w.host->files()->answerPrompt(QStringLiteral("discard"));
            REQUIRE(QTest::qWaitFor([&] { return w.host->app()->documents().size() == open - 1; }, 10000));
        }
        REQUIRE(w.host->app()->documents().size() == before);
        REQUIRE(w.host->app()->active()->id == first);
    }

    // 2D drawings: a drawing of the part over the view area, a view selected (its property panel shown).
    auto* drawings = w.singleton<ui::DrawingModel>("Drawings");
    REQUIRE(w.run("drawings.new"));
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* v = w.find(QStringLiteral("drawingView"));
            return v != nullptr && v->isVisible() && drawings->views().size() == 4 && drawings->staleCount() == 0 &&
                   !drawings->busy();
        },
        kTimeoutMs));
    drawings->setSelectedView(drawings->views().front().toMap().value(QStringLiteral("id")).toString());
    QTest::qWait(300);
    check(w, "drawing view, a view selected");
    // Dimensions and annotations: a tool's options (the feature control frame's form, the note's text), a selected
    // annotation's panel and the dimension style.
    REQUIRE(w.run("drawings.tool.featureControl"));
    REQUIRE(QTest::qWaitFor([&] { return w.find(QStringLiteral("drawingToolCharacteristic")) != nullptr; }, 5000));
    QTest::qWait(300);
    check(w, "drawing: feature control frame tool");
    REQUIRE(w.run("drawings.tool.note"));
    QTest::qWait(300);
    check(w, "drawing: note tool");
    drawings->cancelTool();
    REQUIRE(drawings->tool().isEmpty());
    {
        const drawing::Sheet* s = drawings->sheet();
        REQUIRE(s != nullptr);
        drawing::Annotation note;
        note.id = drawing::AnnotationId{Uuid::generate()};
        note.view = s->views.front().id;
        note.kind = drawing::AnnotationKind::Note;
        note.text = "BREAK SHARP EDGES";
        note.textPos = {0, -45};
        const doc::Command cmd = api::drawing::annotationAddCommand(
            drawing::DrawingId{Uuid::fromString(drawings->drawingId().toStdString())}, s->id, note);
        w.invoke(cmd.name, cmd.argsJson);
        REQUIRE(QTest::qWaitFor([&] { return drawings->annotations().size() == 1 && !drawings->busy(); }, kTimeoutMs));
        drawings->selectAnnotation(QString::fromStdString(note.id.value.toString()));
    }
    REQUIRE(QTest::qWaitFor([&] { return w.find(QStringLiteral("drawingAnnotationNote")) != nullptr; }, 5000));
    QTest::qWait(300);
    check(w, "drawing: a note selected");
    drawings->clearSelection();
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingDimStyle")), "click");
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* p = w.find(QStringLiteral("drawingStylePanel"));
            return p != nullptr && p->isVisible();
        },
        5000));
    QTest::qWait(300);
    check(w, "drawing: dimension style");
    // Views and sheets: the sheet's settings (a second sheet's tab beside the first), the section tool's panel, a
    // section view placed with it and selected (its panel and its cutting line's grips).
    REQUIRE(w.run("drawings.sheet.add"));
    // The new sheet is shown once it is in the document; then the first again.
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->sheetCount() == 2 && drawings->sheetIndex() == 1 && !drawings->busy(); }, kTimeoutMs));
    drawings->setSheetIndex(0);
    REQUIRE(QTest::qWaitFor(
        [&] { return drawings->sheetIndex() == 0 && drawings->views().size() == 4 && !drawings->busy(); }, kTimeoutMs));
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingSheetSettings")), "click");
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* p = w.find(QStringLiteral("drawingSheetPanel"));
            return p != nullptr && p->isVisible();
        },
        5000));
    QTest::qWait(300);
    check(w, "drawing: sheet settings and tabs");
    // The title block panel: the template, every field, a revision row, saving the template.
    {
        drawing::Revision a;
        a.rev = "A";
        a.description = "First issue";
        const doc::Command add = api::drawing::revisionAddCommand(
            drawing::DrawingId{Uuid::fromString(drawings->drawingId().toStdString())}, a, "Add Revision A");
        w.invoke(add.name, add.argsJson);
    }
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingTitleBlock")), "click");
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* p = w.find(QStringLiteral("drawingTitlePanel"));
            return p != nullptr && p->isVisible() &&
                   w.find(QStringLiteral("drawingRevision.0.description")) != nullptr &&
                   !drawings->titleTemplatesLoading() && drawings->titleTemplates().size() >= 2 && !drawings->busy();
        },
        kTimeoutMs));
    QTest::qWait(300);
    check(w, "drawing: title block");
    // The template editor over the sheet: its canvas, a cell selected (its properties, a wrapping text cell's least
    // height among them), the block, zones, revision table and notes, saving.
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingTitleEditTemplate")), "click");
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* e = w.find(QStringLiteral("drawingTemplateEditor"));
            return e != nullptr && e->isVisible() && w.find(QStringLiteral("drawingTemplateCanvas"))->width() > 0;
        },
        5000));
    {
        QQuickItem* editor = w.find(QStringLiteral("drawingTemplateEditor"));
        // The first cell with a field: wrapping on, so every one of a text cell's controls shows.
        const QVariantList cells = drawings->templateEdit().value(QStringLiteral("cells")).toList();
        int textCell = -1;
        for (int i = 0; i < cells.size() && textCell < 0; ++i) {
            if (cells[i].toMap().value(QStringLiteral("content")).toString() == QStringLiteral("field"))
                textCell = i;
        }
        REQUIRE(textCell >= 0);
        REQUIRE(drawings->setTemplateCell(textCell, QStringLiteral("wrap"), true));
        REQUIRE(QTest::qWaitFor(
            [&] {
                return drawings->templateEdit()
                    .value(QStringLiteral("cells"))
                    .toList()
                    .value(textCell)
                    .toMap()
                    .value(QStringLiteral("wrap"))
                    .toBool();
            },
            kTimeoutMs));
        editor->setProperty("selected", textCell);
    }
    REQUIRE(QTest::qWaitFor([&] { return w.find(QStringLiteral("drawingTemplateCellMinHeight")) != nullptr; }, 5000));
    QTest::qWait(300);
    check(w, "drawing: title block template editor");
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingTemplateDone")), "click");
    REQUIRE(QTest::qWaitFor([&] { return !w.find(QStringLiteral("drawingTemplateEditor"))->isVisible(); }, 5000));
    QMetaObject::invokeMethod(w.find(QStringLiteral("drawingTitleClose")), "click");
    REQUIRE(w.run("drawings.tool.section"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool() == QStringLiteral("section"); }, 5000));
    {
        REQUIRE(drawings->graphics());
        REQUIRE_FALSE(drawings->graphics()->views.empty());
        const drawing::PlacedView front = drawings->graphics()->views.front();
        const auto at = [&](double fx, double fy) {
            return QPointF(front.box.min.x + fx * (front.box.max.x - front.box.min.x),
                           front.box.min.y + fy * (front.box.max.y - front.box.min.y));
        };
        const auto toolClick = [&](QPointF p) {
            drawings->toolClick(p.x(), p.y(), 0.01);
            REQUIRE(QTest::qWaitFor([&] { return !drawings->toolBusy(); }, kTimeoutMs));
        };
        toolClick(at(0.5, 0.5)); // the front view
        toolClick(at(0.1, 0.5)); // the cutting line, level across it
        toolClick(at(0.9, 0.5));
        QTest::qWait(300);
        check(w, "drawing: section tool");
        toolClick(QPointF(at(0.5, 0.5).x(), front.box.max.y + 60)); // above it
    }
    REQUIRE(QTest::qWaitFor(
        [&] {
            return drawings->views().size() == 5 && drawings->staleCount() == 0 && !drawings->busy() &&
                   drawings->selected().value(QStringLiteral("kind")).toString() == QStringLiteral("section");
        },
        kTimeoutMs));
    QTest::qWait(300);
    check(w, "drawing: a section view selected");
    // An auxiliary view of the front view, square to a slanted line through two points of it.
    REQUIRE(w.run("drawings.tool.auxiliary"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool() == QStringLiteral("auxiliary"); }, 5000));
    {
        const drawing::PlacedView front = drawings->graphics()->views.front();
        const auto at = [&](double fx, double fy) {
            return QPointF(front.box.min.x + fx * (front.box.max.x - front.box.min.x),
                           front.box.min.y + fy * (front.box.max.y - front.box.min.y));
        };
        const auto toolClick = [&](QPointF p) {
            drawings->toolClick(p.x(), p.y(), 0.01);
            REQUIRE(QTest::qWaitFor([&] { return !drawings->toolBusy(); }, kTimeoutMs));
        };
        const QPointF a = at(0.2, 0.3), b = at(0.8, 0.7);
        toolClick(at(0.5, 0.5)); // the front view
        toolClick(a);            // two points along the edge
        toolClick(b);
        QTest::qWait(300);
        check(w, "drawing: auxiliary view tool");
        const double l = std::hypot(b.x() - a.x(), b.y() - a.y());
        const QPointF normal(-(b.y() - a.y()) / l, (b.x() - a.x()) / l);
        toolClick(at(0.5, 0.5) + normal * 50); // beside it, square to the line
    }
    REQUIRE(QTest::qWaitFor(
        [&] {
            return drawings->views().size() == 6 && drawings->staleCount() == 0 && !drawings->busy() &&
                   drawings->selected().value(QStringLiteral("kind")).toString() == QStringLiteral("auxiliary");
        },
        kTimeoutMs));
    QTest::qWait(300);
    check(w, "drawing: an auxiliary view selected");
    // A break of the front view: the tool (nothing selected, so its first click picks the view), then the view
    // selected with its break's fields.
    drawings->clearSelection();
    REQUIRE(w.run("drawings.tool.break"));
    REQUIRE(QTest::qWaitFor([&] { return drawings->tool() == QStringLiteral("break"); }, 5000));
    const QString frontId = drawings->views().front().toMap().value(QStringLiteral("id")).toString();
    {
        const drawing::PlacedView front = drawings->graphics()->views.front();
        const auto at = [&](double fx, double fy) {
            return QPointF(front.box.min.x + fx * (front.box.max.x - front.box.min.x),
                           front.box.min.y + fy * (front.box.max.y - front.box.min.y));
        };
        const auto toolClick = [&](QPointF p) {
            drawings->toolClick(p.x(), p.y(), 0.01);
            REQUIRE(QTest::qWaitFor([&] { return !drawings->toolBusy(); }, kTimeoutMs));
        };
        toolClick(at(0.5, 0.5)); // the front view
        toolClick(at(0.3, 0.5)); // the first break line
        QTest::qWait(300);
        check(w, "drawing: break tool");
        toolClick(at(0.7, 0.5)); // the second
    }
    REQUIRE(QTest::qWaitFor(
        [&] {
            drawings->setSelectedView(frontId);
            return drawings->tool().isEmpty() && drawings->staleCount() == 0 && !drawings->busy() &&
                   drawings->selected().value(QStringLiteral("breaks")).toList().size() == 1 &&
                   w.find(QStringLiteral("drawingViewBreakFrom.0")) != nullptr;
        },
        kTimeoutMs));
    QTest::qWait(300);
    check(w, "drawing: a broken view selected");
    drawings->close();
}

// The recovery prompt (a crashed session's journals) and the notice of a document another session holds.
void walkDocuments(Window& w, const Check& check)
{
    QQuickItem* recovery = nullptr;
    REQUIRE(QTest::qWaitFor(
        [&] { return (recovery = w.find(QStringLiteral("recoveryDialog"))) && recovery->isVisible(); }, 10000));
    QTest::qWait(300);
    check(w, "recovery dialog", "recoveryDialog");
    QQuickItem* later = w.find(QStringLiteral("recoveryLater"));
    REQUIRE(later != nullptr);
    QMetaObject::invokeMethod(later, "click");
    REQUIRE(QTest::qWaitFor(
        [&] {
            QQuickItem* d = w.find(QStringLiteral("recoveryDialog"));
            return d == nullptr || !d->isVisible();
        },
        5000));

    // The STL units prompt (feature gap B17), then cancelled: nothing opens.
    QTemporaryDir work;
    {
        const QString stl = QDir(work.path()).filePath(QStringLiteral("mesh.stl"));
        QFile f(stl);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write("solid m\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\nendloop\nendfacet\n"
                "endsolid m\n");
        f.close();
        REQUIRE(w.host->files()->open(stl));
        QQuickItem* units = nullptr;
        REQUIRE(QTest::qWaitFor(
            [&] { return (units = w.find(QStringLiteral("stlUnitsDialog"))) && units->isVisible(); }, 10000));
        QTest::qWait(300);
        check(w, "STL units dialog", "stlUnitsDialog");
        QMetaObject::invokeMethod(w.find(QStringLiteral("stlUnitsCancel")), "click");
        REQUIRE(QTest::qWaitFor(
            [&] {
                QQuickItem* d = w.find(QStringLiteral("stlUnitsDialog"));
                return d == nullptr || !d->isVisible();
            },
            5000));
        CHECK_FALSE(w.host->session()->hasDocument());
    }

    // A part saved, then held by another session: it opens read-only, and says so.
    const QString raycad = QDir(work.path()).filePath(QStringLiteral("held part.raycad"));
    w.open(kPlate);
    w.host->files()->saveAs(raycad);
    REQUIRE(QTest::qWaitFor([&] { return !w.host->session()->dirty() && w.host->session()->documentPath() == raycad; },
                            kTimeoutMs));
    w.host->files()->close();
    REQUIRE(QTest::qWaitFor([&] { return !w.host->session()->hasDocument(); }, 10000));
    store::OpenInfo info{};
    auto other = store::IDocumentFile::open(raycad.toStdString(), store::OpenMode::ReadWrite, &info);
    REQUIRE(other.has_value());
    w.open(raycad);
    QQuickItem* notice = nullptr;
    REQUIRE(QTest::qWaitFor([&] { return (notice = w.find(QStringLiteral("readOnlyNotice"))) && notice->isVisible(); },
                            10000));
    QTest::qWait(300);
    check(w, "read-only notice");
    w.host->files()->close();
    REQUIRE(QTest::qWaitFor([&] { return !w.host->session()->hasDocument(); }, 10000));
    other->reset();
}

// A recovery source with one journal to offer (the prompt shows at start).
struct FakeRecovery final : ui::IRecoverySource {
    std::vector<ui::PendingRecovery> pending() override
    {
        ui::PendingRecovery p;
        p.id = QStringLiteral("journal-1");
        p.title = QStringLiteral("Untitled");
        p.unsaved = true;
        p.steps = 3;
        p.lastWriteMs = QDateTime::currentMSecsSinceEpoch() - 120000;
        return {p};
    }
    JobHandle<api::OpenDocument*> recover(const ui::PendingRecovery&) override { return {}; }
    Status discard(const ui::PendingRecovery&) override { return {}; }
};

// The text contrast of what the window shows (or the dialog `scope`), in both themes, each over the theme's own view
// background and over a pure black and a pure white one (glass panels: their tint over that backdrop).
void contrast(const Window& w, const char* state, const char* scope, bool popup)
{
    const QQuickItem* s = scopeItem(w, scope, popup);
    ui::ThemeObject* theme = w.host->theme();
    const QString was = theme->mode();
    for (const char* mode : {"dark", "light"}) {
        REQUIRE(theme->setMode(QString::fromLatin1(mode)));
        for (const double backdrop : {-1.0, 0.0, 1.0}) {
            theme->setViewportBackdropForTests(backdrop);
            QTest::qWait(250);
            const char* over = backdrop < 0 ? "its own view background" : backdrop == 0 ? "black" : "white";
            ray::test::ContrastOptions o;
            o.scope = s;
            o.panelsOnly = backdrop >= 0; // text drawn on the 3D view itself is judged on the theme's own background
            o.inactiveColors = {theme->textDisabled()};
            o.dumpName = QStringLiteral("%1 %2 %3")
                             .arg(QString::fromLatin1(state), QString::fromLatin1(mode), QString::fromLatin1(over));
            const ray::test::ContrastReport r = ray::test::auditContrast(w.window(), o);
            INFO(state << ", " << mode << " theme over " << over << ": " << r.describe());
            if (!r.issues.empty())
                WARN(state << ", " << mode << " theme over " << over << ": " << r.describe());
            if (const QString dir = qEnvironmentVariable("RAY_CONTRAST_DUMP"); !dir.isEmpty()) {
                QFile log(QDir(dir).filePath(QStringLiteral("issues.txt")));
                if (log.open(QIODevice::Append | QIODevice::Text))
                    log.write(
                        (QStringLiteral("%1, %2 over %3: ")
                             .arg(QString::fromLatin1(state), QString::fromLatin1(mode), QString::fromLatin1(over)) +
                         QString::fromStdString(r.describe()) + QLatin1Char('\n'))
                            .toUtf8());
            }
            CHECK(r.texts > 0);
            CHECK(r.issues.empty());
        }
    }
    theme->setViewportBackdropForTests(-1);
    theme->setMode(was);
    QTest::qWait(150);
}

// The layout of what the window shows (or the dialog `scope`) at the scale this run has.
void layout(const Window& w, const char* state, const char* scope, bool popup)
{
    ray::test::LayoutOptions o;
    o.scope = scopeItem(w, scope, popup);
    o.elideExempt = {
        {QStringLiteral("simEventMessage."),
         QStringLiteral("a problem's message: two lines in the list, in full when its row is chosen (Enter)")},
    };
    QTest::qWait(150);
    const ray::test::LayoutReport r = ray::test::auditLayout(w.window(), o);
    INFO(state << " at scale " << w.window()->devicePixelRatio() << ": " << r.describe());
    for (const QString& e : r.exempted)
        UNSCOPED_INFO("exempt: " << e.toStdString());
    if (!r.issues.empty())
        WARN(state << " at scale " << w.window()->devicePixelRatio() << ": " << r.describe());
    if (const QString dir = qEnvironmentVariable("RAY_CONTRAST_DUMP"); !dir.isEmpty()) {
        QString name = QString::fromLatin1(state);
        name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9]+")), QStringLiteral("_"));
        w.window()->grabWindow().save(QDir(dir).filePath(QStringLiteral("layout_%1.png").arg(name)));
        QFile log(QDir(dir).filePath(QStringLiteral("layout.txt")));
        if (log.open(QIODevice::Append | QIODevice::Text))
            log.write(
                (QStringLiteral("%1 at %2: ").arg(QString::fromLatin1(state)).arg(w.window()->devicePixelRatio()) +
                 QString::fromStdString(r.describe()) + QLatin1Char('\n'))
                    .toUtf8());
    }
    CHECK(r.texts > 0);
    CHECK(r.issues.empty());
}

// The window size for a run at RAY_TEST_SCALE: the default 1440 x 900, or what fits the test screen (RAY_TEST_SCREEN,
// never the primary one) at that scale with room for the frame; the application centres the window on it. The shell
// keeps its own minimum size (at 250 % the test screen is 1024 x 576 logical pixels: the minimum height just fits).
QSize scaledSize()
{
    QScreen* screen = ray::test::screen::testScreen();
    if (screen == nullptr)
        screen = QGuiApplication::primaryScreen();
    const QRect avail = screen->availableGeometry(); // logical pixels at this run's scale
    return QSize(1440, 900).boundedTo(QSize(avail.width() - 40, avail.height() - 50));
}

const Check kKeyboard{
    [](const Window& w, const char* state, const char* scope, bool popup) { audit(w, state, scope, popup); }, true};
const Check kContrast{contrast};
const Check kLayout{layout};

// The device pixel ratio is the scale of the run (QT_SCALE_FACTOR with the platform's scaling off), and the window
// lies on its screen.
void checkScale(const Window& w)
{
    const double scale =
        qEnvironmentVariableIsSet("RAY_TEST_SCALE") ? qEnvironmentVariable("RAY_TEST_SCALE").toDouble() : 0.0;
    INFO("window " << w.window()->width() << " x " << w.window()->height() << " at device pixel ratio "
                   << w.window()->devicePixelRatio());
    if (scale > 0 && qEnvironmentVariable("QT_ENABLE_HIGHDPI_SCALING") == QLatin1String("0"))
        CHECK(std::abs(w.window()->devicePixelRatio() - scale) < 0.01);
    const QRect screen = w.window()->screen()->geometry();
    CHECK(screen.contains(w.window()->geometry()));
    WARN("layout at scale " << w.window()->devicePixelRatio() << ": window " << w.window()->width() << " x "
                            << w.window()->height() << " on " << w.window()->screen()->name().toStdString());
}

} // namespace

TEST_CASE("every control of the main states is reachable by Tab and labelled", "[a11y][keyboard]")
{
    RAY_REQUIRE_RHI();
    Window w;
    walkMain(w, kKeyboard);
}

TEST_CASE("CAM and Simulate: every control reachable by Tab and labelled", "[a11y][keyboard][cam]")
{
    RAY_REQUIRE_RHI();
    Window w;
    walkCam(w, kKeyboard);
}

TEST_CASE("Design with features: the tree, the sketch mode and a feature tool", "[a11y][keyboard]")
{
    RAY_REQUIRE_RHI();
    Window w;
    walkFeatures(w, kKeyboard);
}

TEST_CASE("text contrast 4.5:1 in the main states, both themes, glass over black and white", "[a11y][contrast]")
{
    RAY_REQUIRE_RHI();
    Window w;
    walkMain(w, kContrast);
}

TEST_CASE("text contrast 4.5:1 in CAM and Simulate, both themes, glass over black and white", "[a11y][contrast][cam]")
{
    RAY_REQUIRE_RHI();
    Window w;
    walkCam(w, kContrast);
}

TEST_CASE("text contrast 4.5:1 with features and sketching, both themes, glass over black and white",
          "[a11y][contrast]")
{
    RAY_REQUIRE_RHI();
    Window w;
    walkFeatures(w, kContrast);
}

TEST_CASE("the recovery prompt and the read-only notice: reachable and labelled", "[a11y][keyboard]")
{
    RAY_REQUIRE_RHI();
    Window w(QSize(1440, 900), std::make_unique<FakeRecovery>());
    walkDocuments(w, kKeyboard);
}

TEST_CASE("text contrast 4.5:1 in the recovery prompt and the read-only notice", "[a11y][contrast]")
{
    RAY_REQUIRE_RHI();
    Window w(QSize(1440, 900), std::make_unique<FakeRecovery>());
    walkDocuments(w, kContrast);
}

TEST_CASE("layout at this scale: the recovery prompt and the read-only notice", "[a11y][scale]")
{
    RAY_REQUIRE_RHI();
    Window w(scaledSize(), std::make_unique<FakeRecovery>());
    checkScale(w);
    walkDocuments(w, kLayout);
}

TEST_CASE("layout at this scale: the main states", "[a11y][scale]")
{
    RAY_REQUIRE_RHI();
    Window w(scaledSize());
    checkScale(w);
    walkMain(w, kLayout);
}

TEST_CASE("layout at this scale: CAM and Simulate", "[a11y][scale][cam]")
{
    RAY_REQUIRE_RHI();
    Window w(scaledSize());
    checkScale(w);
    walkCam(w, kLayout);
}

TEST_CASE("layout at this scale: features and sketching", "[a11y][scale]")
{
    RAY_REQUIRE_RHI();
    Window w(scaledSize());
    checkScale(w);
    walkFeatures(w, kLayout);
}

TEST_CASE("the contrast audit finds what it is there to find", "[a11y][contrast][selftest]")
{
    // Grey on grey (too low), black on white (fine), a disabled grey (not judged), and a faded text (too low).
    QQuickWindow window;
    window.resize(600, 200);
    window.setColor(Qt::white);
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(import QtQuick
Rectangle {
    width: 600; height: 200; color: "#808080"
    Text { objectName: "low"; x: 10; y: 10; text: "Grey on grey"; color: "#a0a0a0"; font.pixelSize: 20 }
    Rectangle { x: 300; y: 0; width: 300; height: 200; color: "white"
        Text { objectName: "fine"; x: 10; y: 10; text: "Black on white"; color: "black"; font.pixelSize: 20 }
        Text { objectName: "faded"; x: 10; y: 60; text: "Faded"; color: "black"; opacity: 0.2; font.pixelSize: 20 }
    }
    Item { enabled: false; y: 100; width: 300; height: 100
        Text { objectName: "disabled"; x: 10; y: 10; text: "Disabled"; color: "#909090"; font.pixelSize: 20 }
    }
})",
                      QUrl(QStringLiteral("contrast.qml")));
    std::unique_ptr<QObject> root(component.create());
    INFO(component.errorString().toStdString());
    REQUIRE(root != nullptr);
    auto* item = qobject_cast<QQuickItem*>(root.get());
    REQUIRE(item != nullptr);
    item->setParentItem(window.contentItem());
    window.show();
    REQUIRE(QTest::qWaitForWindowExposed(&window));
    QTest::qWait(100);
    const ray::test::ContrastReport r = ray::test::auditContrast(&window, {});
    INFO(r.describe());
    const auto has = [&](const char* name) {
        return std::any_of(r.issues.begin(), r.issues.end(),
                           [&](const ray::test::ContrastIssue& i) { return i.where.startsWith(QLatin1String(name)); });
    };
    CHECK(r.texts == 3);
    CHECK(has("low"));
    CHECK(has("faded"));
    CHECK_FALSE(has("fine"));
    CHECK_FALSE(has("disabled"));
    // The measured ratios are the colours' own: #a0a0a0 on #808080 is 1.5:1, black on white 21:1.
    for (const auto& i : r.issues) {
        if (i.where.startsWith(QLatin1String("low")))
            CHECK(i.ratio ==
                  Approx(ray::test::contrastRatio(QColor(0xa0, 0xa0, 0xa0), QColor(0x80, 0x80, 0x80))).margin(0.05));
    }
    CHECK(ray::test::contrastRatio(Qt::black, Qt::white) == Approx(21.0));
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
