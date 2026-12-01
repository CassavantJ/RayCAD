// The `CamTrim` QML singleton (feature gap B16): the trim mode of the CAM workspace (qml/cam/TrimPanel.qml), where the
// passes and regions removed from an operation's toolpath are picked in the view.
//
//   Open       open(op) ("Edit Toolpath…", cam.trim.edit, on the CAM tree's current operation and its context menu)
//              for an operation whose toolpath the view shows (CamToolpaths). Not for drilling (its canned cycles are
//              not trimmed). One CAM panel at a time: it does not open over the setup or operation panel, and closes
//              the fixtures panel; either of those opening, the tree's current row moving to another operation, or
//              another document shown, cancels it.
//   Pick       while open, the view picks the toolpath (SelectionModel path picking, the selection filter set to it
//              alone and given back on close): the pass under the pointer is highlighted (the selection's tool
//              highlight, every move of the pass); a click toggles it for removal; a box dragged in the view marks a
//              region: its corners projected along the view onto a WCS XY plane above the whole toolpath (a view from
//              above gives the box as drawn), every cutting move inside removed at any depth.
//              Passes marked are drawn over in the error colour (dashed), regions as their outline. Picks on another
//              operation's toolpath are ignored. A pass is what src/cam/toolpath_edit.h calls one (ray_api/cam_trim.h).
//   Edits      the list shows the operation's stored edits and the new ones; remove(i) drops one (a stored one is
//              then dropped on Apply). The stored part follows the document while the mode is open: an undo or redo
//              (or any other change of the operation's edits) shows the edits the operation has then, the new ones and
//              the stored ones dropped here kept as they were; the operation removed (an undo of its adding) cancels
//              the mode.
//   Apply      apply() (Enter) runs cam.operation.trim as the user with the list (one undo step), closes the mode and
//              has the toolpath generated again (the engine applies the edits after the type: toolpath_edit.h).
//              cancel() (Esc) leaves the document as it was.
//   Clear      clear(op) ("Clear Toolpath Edits", cam.trim.clear): cam.operation.trim with none, then generated again:
//              the whole toolpath back.
//   Message    what Apply and Clear did, or why they failed, shown under the CAM tree while the mode is closed (in the
//              panel while it is open).
#pragma once

#include <ray/api.h>
#include <ray_api/cam_trim.h>
#include <ray_render/viewport.h>

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QVariantList>
#include <QtQml/QQmlEngine>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ray::ui {

class AppContext;
class CommandCatalog;
class FixturesToolModel;
class OperationToolModel;
class SceneController;
class SelectionModel;
class Session;
class SetupToolModel;
class SetupTreeModel;
class ToolpathDisplay;
class UnitsObject;

class TrimToolModel : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(CamTrim)
    QML_SINGLETON

    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(QString operationName READ operationName NOTIFY activeChanged)
    // [{text, pending, region}] the stored edits still kept, then the new ones.
    Q_PROPERTY(QVariantList edits READ edits NOTIFY editsChanged)
    Q_PROPERTY(bool canApply READ canApply NOTIFY editsChanged)
    // The pass under the pointer ("Pass 12: 34 moves, marked"), "" when none.
    Q_PROPERTY(QString hoverText READ hoverText NOTIFY hoverChanged)
    // Why the last request was refused or what it did; "" when nothing to say.
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)

public:
    TrimToolModel(SceneController* scene, SelectionModel* selection, Session* session, AppContext* context,
                  QObject* parent = nullptr);
    ~TrimToolModel() override;
    static TrimToolModel* create(QQmlEngine* qml, QJSEngine* js);
    void setCommands(CommandCatalog* commands);
    void setPanels(SetupTreeModel* tree, ToolpathDisplay* display, OperationToolModel* operation, SetupToolModel* setup,
                   FixturesToolModel* fixtures, UnitsObject* units);

    bool active() const { return op_.has_value(); }
    QString operationName() const { return opName_; }
    QVariantList edits() const;
    bool canApply() const { return changed_; }
    QString hoverText() const { return hoverText_; }
    QString message() const { return message_; }

    // ---- QML ----
    // `operationId` "" : the CAM tree's current operation.
    Q_INVOKABLE bool open(const QString& operationId = QString());
    Q_INVOKABLE bool apply();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void remove(int index);
    Q_INVOKABLE bool clear(const QString& operationId = QString());
    Q_INVOKABLE void dismissMessage() { setMessage(QString()); }

    // ---- C++ (the view's picks; tests) ----
    // Toggles the pass holding move `move` of the shown toolpath; false when that move is no cutting move.
    bool togglePassAt(std::uint32_t move);
    // Marks a region: a polygon in the WCS XY plane (mm).
    bool addRegion(const std::vector<Vec2>& polygon);
    // The pass under the pointer (index into the shown toolpath's passes) and the passes marked.
    std::optional<std::size_t> hoveredPass() const { return hovered_; }
    std::vector<std::size_t> markedPasses() const;
    // The toolpath the mode works on (the one shown when it opened, or since regenerated); null when closed.
    std::shared_ptr<const cam::Toolpath> toolpath() const { return path_; }
    std::optional<OperationId> operation() const { return op_; }

    // ---- the command catalog's hooks (cam.trim.*) ----
    QString commandReason(const QString& id) const;
    bool runCommand(const QString& id);

signals:
    void activeChanged();
    void editsChanged();
    void hoverChanged();
    void messageChanged();

private:
    struct Entry {
        api::cam_trim::EditInfo info;
        bool pending = false;
    };
    api::IApp* app() const;
    doc::Document* liveDoc() const;
    const cam::Operation* liveOperation(const OperationId& id) const;
    std::optional<OperationId> resolve(const QString& operationId) const;
    QString refusal(const OperationId& id) const;
    // The shown toolpath of the operation (its backplot item and backplot); false when the view does not show it.
    bool findShown();
    void close();
    void setMessage(const QString& message);
    void onPathPicked(const render::PickHit& hit);
    void onPathBox(const std::vector<Vec3>& rays);
    void onHighlight(bool force = false);
    double planeZ() const; // WCS Z of the plane a dragged box is projected on
    void updateHighlight();
    void updateOverlay();
    void removeOverlay();
    void displayChanged();
    bool runTrim(const OperationId& op, const std::vector<std::string>& edits, const QString& label);
    void watchDocument();
    void unwatchDocument();
    void refreshFromDocument(); // the stored edits as the document has them now (Edits above)
    QString pointText(Vec3 at) const;

    QPointer<SceneController> scene_;
    QPointer<SelectionModel> selection_;
    QPointer<Session> session_;
    QPointer<AppContext> context_;
    QPointer<CommandCatalog> commands_;
    QPointer<SetupTreeModel> tree_;
    QPointer<ToolpathDisplay> display_;
    QPointer<OperationToolModel> operation_;
    QPointer<SetupToolModel> setup_;
    QPointer<FixturesToolModel> fixtures_;
    QPointer<UnitsObject> units_;

    std::optional<OperationId> op_;
    QString opName_;
    double toolDiameter_ = 0;
    std::string docId_;
    std::shared_ptr<const cam::Toolpath> path_;
    std::shared_ptr<const sim::Backplot> backplot_;
    render::ItemId item_ = 0;
    std::optional<Xform> frame_; // modelFromWcs of the shown toolpath
    std::vector<api::cam_trim::Pass> passes_;
    std::vector<Entry> entries_;
    std::vector<std::string> removedStored_; // the JSON of the stored edits remove() dropped
    bool changed_ = false;
    doc::Document* watched_ = nullptr; // the document whose changes refresh the list, while open
    int docListener_ = 0;
    std::uint64_t watchGeneration_ = 0;
    std::optional<std::size_t> hovered_;
    QString hoverText_;
    QString message_;
    std::uint8_t savedFilter_ = 0;
    bool savedPathPicking_ = false;
    std::vector<render::ItemId> overlay_;
    render::IRenderViewport* overlayViewport_ = nullptr;
    bool inHighlight_ = false;
};

} // namespace ray::ui
