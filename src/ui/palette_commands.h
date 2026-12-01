// The `Commands` QML singleton (task T-021): every command the keyboard, the command palette and the context menus
// can run, and the one place that runs them.
//
// A command is either an action of the session's api::IActionRegistry (file.save, edit.undo, ...), or a command of
// the UI itself (view.fitAll, model.tool.extrude, sketch.tool.line, ...: ui_commands.h, each table declared in the
// file that runs it, with its default key and context) for which no action exists. When the registry has an action
// with a UI command's id, the action wins. A registry action that a UI command stands for (UiCommand::fronts, e.g.
// feature.extrude.add behind model.tool.extrude) is left out of commands() and search(), so the palette shows each
// command once; find() still finds it.
//
// Running (run / trigger): file actions go to Files first (AppContext::handleAction, T-019: native dialogs for a
// path, the unsaved-changes prompt); other registry actions go through IActionRegistry::invoke as Caller::User, with
// results and errors in the shell's message banner (AppContext::showMessage). Long-running ones are IApp jobs, shown
// and cancelled through the jobs panel and the status bar's slot (Session). A command that cannot run now says why
// (disabledReason): no session, no document open, the document is read-only, nothing selected, nothing to undo.
// trigger() asks for the argument form (formRequested) when the action has required arguments.
//
// Context menus (contextEntries): which commands apply to the current selection comes from kContextMenu in the .cpp,
// a table keyed by command id with the selection kinds each entry applies to (nothing selected, face, edge, vertex,
// body). A proper api field for it is described there.
//
// The menu bar (menuEntries, ShellMenuBar.qml): File, Edit, View, the shown workspace's own menu (Model, CAM or
// Simulate) and Help. Which commands each menu lists, in which order and groups, comes from kMenuBar in the .cpp, a
// table of command ids only; every title, shortcut, enabled state and reason comes from the catalog, as in the
// palette and the context menus, so the three cannot drift apart.
//
// Use counts for "recently used first" are kept per user in <IApp::userDataDir()>/palette-usage.json.
#pragma once

#include "app_context.h"
#include "ui_commands.h"

#include <ray/api.h>

#include <QtCore/QObject>
#include <QtCore/QPointF>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>

#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace ray::ui {

class SceneController;
class SectionModel;
class SelectionModel;
class SettingsObject;
class ShortcutManager;
class ViewportItem;

struct Command {
    QString id, title, category, description;
    QString schema;          // JSON Schema of the arguments ("" for view commands)
    QString defaultShortcut; // QKeySequence::PortableText, "" for none
    bool fromRegistry = false;
    bool longRunning = false;
    bool changesDocument = false;
    CommandContext context = CommandContext::Global; // where its shortcut works (registry actions: everywhere)
};

class CommandCatalog : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(Commands)
    QML_SINGLETON

    // Changes when the session changes (the set of commands may differ); QML re-reads what it shows.
    Q_PROPERTY(int revision READ revision NOTIFY commandsChanged)
    // Alt is held down in the window (alone so far): the menu bar underlines its menus' access keys meanwhile.
    Q_PROPERTY(bool altHeld READ altHeld NOTIFY altHeldChanged)

public:
    using ViewportProvider = std::function<ViewportItem*()>;

    // All may be null except `context`; they must outlive this object.
    CommandCatalog(AppContext* context, SceneController* scene, SelectionModel* selection, ViewportProvider viewport,
                   QObject* parent = nullptr);
    ~CommandCatalog() override;

    static CommandCatalog* create(QQmlEngine* qml, QJSEngine* js);
    static void provideFor(QQmlEngine* engine, CommandCatalog* commands);

    // Watches the window's right button (without taking any event from the items): a press and release within the
    // drag distance, not on a popup, emits contextMenuRequested. Right drags (pan, orbit) are left alone. T-103: the
    // Menu key and Shift+F10 emit it too, at the middle of the item with the keyboard focus (no popup open).
    void attachWindow(QQuickWindow* window);
    void setShortcuts(ShortcutManager* shortcuts) { shortcuts_ = shortcuts; }
    // T-023: view.section.* and view.draft.* run on the section view (section_model.h).
    void setSectionView(SectionModel* section);
    // view.toggleOrigin reads and writes the model origin's settings here (view.origin.model / view.origin.cam).
    void setSettings(SettingsObject* settings);
    // The setting that says whether the model origin is shown in workspace `workspace` (AppContext::workspace):
    // "view.origin.cam" in the CAM and Simulate workspaces, else "view.origin.model". QML binds to it with the
    // workspace as the argument.
    static QString originSettingKey(int workspace);
    Q_INVOKABLE QString originKey(int workspace) const { return originSettingKey(workspace); }
    // Whether the model origin is shown in the workspace shown now (false without settings).
    bool originShown() const;
    ShortcutManager* shortcuts() const { return shortcuts_; }
    AppContext* context() const { return context_; }

    // ---- the commands ----
    std::vector<Command> commands() const; // registry actions (not the fronted ones) and UI commands, by id
    std::optional<Command> find(const QString& id) const;
    // Best match first: the registry's ranking (IActionRegistry::search) with view commands merged in by how well
    // their title matches. Deterministic.
    std::vector<Command> search(const QString& query) const;
    // Most used first (then most recent, then id), at most `limit`.
    std::vector<Command> mostUsed(int limit) const;
    // Why the command cannot run now; "" when it can.
    QString disabledReason(const Command& command) const;
    bool needsForm(const Command& command) const;
    // The user data folder of the session ("" without one: nothing is persisted).
    QString userDataDir() const;
    // The context keyboard shortcuts work in now (ui_commands.h): Cam while the CAM workspace is shown (T-044), else
    // what the probe says (the sketch mode installs one: Sketch while a sketch is being edited, else Model); Model
    // without a probe.
    CommandContext activeContext() const;
    void setContextProbe(std::function<CommandContext()> probe) { contextProbe_ = std::move(probe); }
    // 2D drawings: whether a drawing is open (its view then takes the keys: CommandContext::Drawing).
    void setDrawingProbe(std::function<bool()> probe) { drawingProbe_ = std::move(probe); }
    // Whether the command palette lists the command in the workspace shown (T-044): Cam commands only in the CAM
    // workspace, Model and Sketch ones only outside it. find() and commands() list every command regardless.
    bool inPalette(const Command& command) const;

    // ---- QML ----
    // { id, title, category, description, shortcut (native text), enabled, reason, needsForm }; empty if unknown.
    Q_INVOKABLE QVariantMap info(const QString& id) const;
    Q_INVOKABLE QVariantList formFields(const QString& id) const;
    // { ok, json, error, field } (see palette::buildArgs).
    Q_INVOKABLE QVariantMap buildArgs(const QString& id, const QVariantMap& values) const;
    // Keyboard shortcut, palette Enter, menu: runs the command, or asks for its argument form. False if it cannot run
    // now (the reason is shown in the banner).
    Q_INVOKABLE bool trigger(const QString& id);
    // Runs with these arguments (a JSON object). False if it did not start.
    Q_INVOKABLE bool run(const QString& id, const QString& argsJson = QStringLiteral("{}"));
    // The context menu for the current selection: a list of { kind: "item" | "separator" | "menu", id, title,
    // shortcut, enabled, reason, marked, items (kind "menu") }.
    Q_INVOKABLE QVariantList contextEntries() const;
    // A menu of the menu bar ("file", "edit", "view", "model", "cam", "simulate", "help"), as contextEntries; each item
    // also has `label`: the text the menu shows (its title; Undo and Redo name the step, "Undo Extrude 1"). Entries
    // for another workspace, and commands the palette does not list in the workspace shown (inPalette), are left out.
    Q_INVOKABLE QVariantList menuEntries(const QString& menu) const;
    // Every command id kMenuBar names for `menu` ("" for every menu), in order (the tests check each one exists).
    static QStringList menuIds(const QString& menu = QString());
    Q_INVOKABLE void openPalette(const QString& text = QString());
    Q_INVOKABLE void openShortcutSettings();
    Q_INVOKABLE void openSettings(); // T-024: panels/Settings.qml (ui.settings, Ctrl+,)
    // MenuBar.qml: a press and release of `key` delivered to the bar itself (Right highlights its first title when
    // none is, Esc clears the highlight), the moves Qt's menu bar keeps to itself otherwise.
    Q_INVOKABLE void menuBarKey(QQuickItem* bar, int key);
    Q_INVOKABLE QString localPath(const QUrl& url) const { return url.toLocalFile(); }
    Q_INVOKABLE QUrl fileUrl(const QString& path) const { return QUrl::fromLocalFile(path); }

    int revision() const { return revision_; }
    bool altHeld() const { return altHeld_; }

    // Use statistics (persisted). recordUse is called by run().
    void recordUse(const QString& id);
    int useCount(const QString& id) const;

    // Commands that act on UI state the catalog does not own (T-022: the measure tool runs measure.* on the current
    // selection). For ids starting with `prefix`, `reason` says why one cannot run now ("" when it can) and `run` runs
    // it; registry actions with that prefix go to `run` instead of the argument form when they get no arguments.
    // An empty handler removes it.
    struct UiHandler {
        std::function<QString(const QString& id)> reason;
        std::function<bool(const QString& id)> run;
    };
    void setUiHandler(const QString& prefix, UiHandler handler);

signals:
    void commandsChanged();
    void paletteRequested(const QString& text);
    void formRequested(const QString& id);
    void shortcutSettingsRequested();
    void settingsRequested();
    // A command finished (or failed to start): what the banner showed.
    void finished(const QString& id, bool ok, const QString& message);
    // A right-click (press and release without dragging) at this window point; ContextMenu.qml opens there.
    void contextMenuRequested(const QPointF& scenePos);
    void altHeldChanged();
    // Alt was pressed and released with nothing between (Windows' way to the menu bar); emitted after the release.
    void menuBarFocusRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Usage {
        int count = 0;
        qint64 lastMs = 0;
    };
    bool runUi(const QString& id);
    void finishLater(const QString& id); // `finished` for a command Files ran, posted
    QString uiReason(const QString& id) const;
    void loadUsage() const;
    void saveUsage() const;
    void sessionChanged();
    QString shortcutText(const QString& id) const;
    QVariantMap entry(const Command& command) const;
    const UiHandler* handlerFor(const QString& id) const;

    QPointer<AppContext> context_;
    QPointer<SceneController> scene_;
    QPointer<SelectionModel> selection_;
    ViewportProvider viewport_;
    ShortcutManager* shortcuts_ = nullptr;
    QPointer<SectionModel> section_; // T-023
    QPointer<SettingsObject> settings_;
    QPointer<QQuickWindow> window_;
    bool rightDown_ = false;
    QPointF rightAt_;
    bool altHeld_ = false;
    bool altAlone_ = false; // Alt is down and nothing else happened since
    void setAltHeld(bool held);
    int revision_ = 0;
    mutable bool usageLoaded_ = false;
    mutable std::map<QString, Usage> usage_;
    std::map<QString, UiHandler> handlers_; // by id prefix
    std::function<CommandContext()> contextProbe_;
    std::function<bool()> drawingProbe_;
};

} // namespace ray::ui
