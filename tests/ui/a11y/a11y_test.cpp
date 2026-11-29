// The accessibility audit of the desktop app (task T-103), on the real Qt Quick window with the real application
// session: in each main state of the application every control shown is reachable by Tab and labelled for screen
// readers (../a11y_audit.h says what that means and how it is found).
#include "../a11y_audit.h"
#include "../contrast_audit.h"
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
#include "theme_object.h"
#include "viewport_item.h"

#include "engine_test_util.h" // tests/unit/cam: the test-only operation type and the library items' JSON

#include <ray/kernel.h>
#include <ray_api/viewer.h>

#include <QtCore/QDir>
#include <QtCore/QFile>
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

#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

    explicit Window(QSize size = QSize(1440, 900))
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
struct Check {
    std::function<void(const Window&, const char*, const char*, bool)> fn;
    void operator()(const Window& w, const char* state, const char* scope = nullptr, bool popup = false) const
    {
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
    // The File menu.
    {
        QQuickItem* file = w.find(QStringLiteral("fileMenuButton"));
        REQUIRE(file != nullptr);
        QMetaObject::invokeMethod(file, "click");
        check(w, "file menu", "fileMenu.new", true);
        escape(w);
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
    escape(w);
    show(w, "cam.toolLibrary.open", "toolLibraryBackground");
    check(w, "tool library", "toolLibraryBackground", true);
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
    // The post dialog, once the toolpaths are generated (when the test library's machine has a post to choose).
    w.host->app()->cam()->generateAllStale(w.host->app()->active()->document->state(),
                                           w.host->app()->active()->document->build());
    QTest::qWait(1500);
    tree->setCurrentIndex(0);
    if (w.run("cam.post.open")) {
        QQuickItem* post = nullptr;
        if (QTest::qWaitFor([&] { return (post = w.find(QStringLiteral("postDialog"))) && post->isVisible(); },
                            20000)) {
            check(w, "post dialog", "postDialog");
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
    check(w, "simulate");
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
    show(w, "model.tool.extrude", "featurePanel");
    check(w, "extrude tool");
    escape(w);
    show(w, "model.tool.fillet", "featurePanel");
    check(w, "fillet tool");
    escape(w);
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
}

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

const Check kKeyboard{
    [](const Window& w, const char* state, const char* scope, bool popup) { audit(w, state, scope, popup); }};
const Check kContrast{contrast};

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
