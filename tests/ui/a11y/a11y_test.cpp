// The accessibility audit of the desktop app (task T-103), on the real Qt Quick window with the real application
// session: in each main state of the application every control shown is reachable by Tab and labelled for screen
// readers (../a11y_audit.h says what that means and how it is found).
#include "../a11y_audit.h"
#include "../scene_graph_probe.h"
#include "../window_focus.h"
#include "app_context.h"
#include "app_host.h"
#include "app_options.h"
#include "cam/setup_tree.h"
#include "files.h"
#include "model/replace_import.h"
#include "palette_commands.h"
#include "scene_controller.h"
#include "selection_model.h"
#include "session.h"
#include "viewport_item.h"

#include "engine_test_util.h" // tests/unit/cam: the test-only operation type and the library items' JSON

#include <ray/kernel.h>
#include <ray_api/viewer.h>

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTemporaryDir>
#include <QtGui/QGuiApplication>
#include <QtQml/QQmlApplicationEngine>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace ray;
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

    explicit Window(QSize size = QSize(1440, 900))
    {
        AppOptions options;
        options.theme = QStringLiteral("dark");
        options.size = size;
        host = std::make_unique<AppHost>(options, cache.path());
        REQUIRE(host->optionError().isEmpty());
        const bool loaded = host->load();
        INFO(host->errorString().toStdString() << " " << host->warnings().join(QStringLiteral("; ")).toStdString());
        REQUIRE(loaded);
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
    };
    o.exempt = {
        {QStringLiteral("viewportItem"), QStringLiteral("the 3D view: picking is by pointer; the view's keys and the "
                                                        "view cube's buttons move the camera")},
    };
    return o;
}

// Audits the window (or only `scope`, a modal dialog shown in it) in the state named. A popup's own object is no item:
// `scope` then names an item in it (its background, an entry), and the popup's item that holds it is the scope.
void audit(const Window& w, const char* state, const char* scope = nullptr, bool popup = false)
{
    REQUIRE(ray::test::focusWindow(w.window()));
    ray::test::A11yOptions o = options();
    if (scope != nullptr) {
        QQuickItem* s = nullptr;
        REQUIRE(QTest::qWaitFor([&] { return (s = w.find(QString::fromLatin1(scope))) && s->isVisible(); }, 10000));
        if (popup) {
            QQuickItem* p = s;
            while (p != nullptr && !p->inherits("QQuickPopupItem"))
                p = p->parentItem();
            REQUIRE(p != nullptr);
            s = p;
        }
        o.scope = s;
    }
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

TEST_CASE("every control of the main states is reachable by Tab and labelled", "[a11y][keyboard]")
{
    RAY_REQUIRE_RHI();
    Window w;
    audit(w, "start screen");
    show(w, "ui.commandPalette", "commandPaletteBackground");
    audit(w, "command palette", "commandPaletteBackground", true);
    escape(w);
    show(w, "ui.settings", "settingsBackground");
    audit(w, "settings: general", "settingsBackground", true);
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
    audit(w, "keyboard shortcuts", "shortcutSettingsBackground", true);
    escape(w);

    w.open(kPlate);
    audit(w, "design, a part open");
    // A face selected: its properties.
    {
        const render::ItemId item = w.host->scene()->itemForBody(0);
        w.host->selection()->applyClick(render::PickHit{item, kernel::SubKind::Face, 0, Vec3{}, 0}, Qt::NoModifier);
        QTest::qWait(300);
    }
    audit(w, "design, a face selected");
    // The context menu of the 3D view, from the keyboard (Shift+F10 with the view focused).
    w.host->viewport()->forceActiveFocus();
    QTest::keyClick(w.window(), Qt::Key_F10, Qt::ShiftModifier);
    audit(w, "context menu (Shift+F10)", "contextItem.view.fitSelection", true);
    escape(w);
    // The File menu.
    {
        QQuickItem* file = w.find(QStringLiteral("fileMenuButton"));
        REQUIRE(file != nullptr);
        QMetaObject::invokeMethod(file, "click");
        audit(w, "file menu", "fileMenu.new", true);
        escape(w);
        QQuickItem* options = w.find(QStringLiteral("viewOptions"));
        REQUIRE(options != nullptr);
        QMetaObject::invokeMethod(options, "click");
        audit(w, "view options menu", "openShortcutSettings", true);
        escape(w);
    }
    show(w, "measure.tool", "measurePanel");
    audit(w, "measure");
    show(w, "view.section.toggle", "sectionPanel");
    audit(w, "section");
    w.run("view.section.toggle");
    show(w, "directEdit.pushPull", "directEditPanel");
    audit(w, "push/pull");
    escape(w);
    show(w, "model.tool.datumPlane", "featurePanel");
    audit(w, "datum plane tool");
    escape(w);
    show(w, "references.review", "referenceReview");
    audit(w, "reference review");
    w.run("references.review");
    show(w, "replaceImport.open", "replaceImport");
    audit(w, "replace import");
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
        audit(w, "replace import, the summary");
    }
    // Closing the changed document: the unsaved-changes dialog; then the start screen with the part as a recent file.
    REQUIRE(w.run("file.close"));
    audit(w, "unsaved changes", "unsavedChangesDialog");
    QMetaObject::invokeMethod(w.find(QStringLiteral("unsavedDiscard")), "click");
    REQUIRE(QTest::qWaitFor([&] { return !w.host->session()->hasDocument(); }, kTimeoutMs));
    QTest::qWait(500);
    audit(w, "start screen with a recent file");
}

TEST_CASE("CAM and Simulate: every control reachable by Tab and labelled", "[a11y][keyboard][cam]")
{
    RAY_REQUIRE_RHI();
    ct::Gate::instance().reset();
    Window w;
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
    audit(w, "reference review with rows");
    w.run("references.review");

    w.host->context()->setWorkspace(ui::kCamWorkspace);
    REQUIRE(QTest::qWaitFor(
        [&] { return w.find(QStringLiteral("camTree")) && w.find(QStringLiteral("camTree"))->isVisible(); }, 20000));
    QTest::qWait(500);
    audit(w, "cam, a setup and two operations");
    auto* tree = w.singleton<ui::SetupTreeModel>("CamTreeModel");
    tree->setCurrentIndex(0);
    show(w, "cam.tree.edit", "setupPanel");
    audit(w, "setup panel");
    escape(w);
    tree->setCurrentIndex(tree->rowOf(QString::fromStdString(ct::id('c', 1))));
    show(w, "cam.tree.edit", "operationPanel");
    audit(w, "operation panel");
    escape(w);
    show(w, "cam.toolLibrary.open", "toolLibraryBackground");
    audit(w, "tool library", "toolLibraryBackground", true);
    escape(w);
    show(w, "cam.templates.open", "templatesBackground");
    audit(w, "templates", "templatesBackground", true);
    escape(w);
    show(w, "cam.fixtures.open", "fixturesPanel");
    audit(w, "fixtures");
    escape(w);
    tree->setCurrentIndex(0);
    show(w, "cam.setupSheet.open", "sheetDialog");
    audit(w, "setup sheet", "sheetDialog");
    escape(w);
    // The post dialog, once the toolpaths are generated (when the test library's machine has a post to choose).
    w.host->app()->cam()->generateAllStale(w.host->app()->active()->document->state(),
                                           w.host->app()->active()->document->build());
    QTest::qWait(1500);
    tree->setCurrentIndex(0);
    if (w.run("cam.post.open")) {
        QQuickItem* post = nullptr;
        if (QTest::qWaitFor([&] { return (post = w.find(QStringLiteral("postDialog"))) && post->isVisible(); },
                            20000)) {
            audit(w, "post dialog", "postDialog");
            escape(w);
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
    audit(w, "simulate");
}

TEST_CASE("Design with features: the tree, the sketch mode and a feature tool", "[a11y][keyboard]")
{
    RAY_REQUIRE_RHI();
    Window w;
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
    audit(w, "design, a sketch, an extrude and a parameter");
    show(w, "model.tool.extrude", "featurePanel");
    audit(w, "extrude tool");
    escape(w);
    show(w, "model.tool.fillet", "featurePanel");
    audit(w, "fillet tool");
    escape(w);
    REQUIRE(w.run("sketch.mode.new"));
    QQuickItem* plane = nullptr;
    REQUIRE(QTest::qWaitFor([&] { return (plane = w.find(QStringLiteral("sketchPlane.xy"))) && plane->isVisible(); },
                            20000));
    QTest::qWait(200);
    audit(w, "new sketch: pick a plane");
    QMetaObject::invokeMethod(plane, "click");
    REQUIRE(QTest::qWaitFor(
        [&] { return w.find(QStringLiteral("sketchToolbar")) && w.find(QStringLiteral("sketchToolbar"))->isVisible(); },
        20000));
    QTest::qWait(300);
    audit(w, "sketch mode");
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
