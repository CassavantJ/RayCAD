// The `CamOperation` QML singleton (task T-045): the operation panel of the CAM workspace (qml/cam/OperationPanel.qml),
// creating and editing an operation of any registered type with a live toolpath preview. Nothing here knows a type:
// the type's schema (IOperationType::paramsSchemaJson) gives the parameter form (SchemaFormModel, operation_form.h)
// and, through its annotations, what the other sections show (docs/operation_types.md).
//
//   Open         start() / startFor(setup) a new operation (the CAM tree's "New operation" on a setup row, the
//                cam.opTool.new command), of the type last added or changed with OK in this session, else drill (the
//                type list in a fixed order, camui::orderedTypeNames); edit(op) an existing one (the tree's
//                double-click, operationEditRequested).
//   Sections     Tool (the tool library's picker, qml/cam/ToolPicker.qml over CamTools' catalog: the document's tools
//                first, the types x-toolTypes offers for the current params, every tool behind "Show every tool", and
//                the tool library manager one click away; the list follows the library as it changes (the stack's
//                listeners, and a rescan of its folders on a worker when the panel opens); a library tool is embedded
//                in the same undo step as the operation, ToolLibraryModel::libraryArgsFor; holder, stick-out, tool
//                number); Geometry (x-geometry: hole picks a hole by
//                any of its faces, face and edge pick those, a type may take edges and faces together; a list with
//                remove, by kind when there are several; a wrong pick is refused with the reason in the status line);
//                Heights (x-heightsUsed); Parameters (the schema form); Feeds and speeds
//                (x-cuttingUsed; computeFeeds for the tool, the setup's material and machine, with the limit that
//                applied; "Use calculated" writes the values and records them, Operation::calculated; a typed value is
//                never replaced without that click; when the tool or material changes and the values are still the
//                calculated ones, an update is offered, not made).
//   Numbers      as the feature panels take them: numbers in the display unit, numbers with units, expressions and
//                parameter names (api::cam_operation::evaluate); feeds in mm/min or in/min.
//   Preview      every change previews the operation command through Document::beginPreview (completed as the action
//                completes it, api::cam_operation::completeCommand), then, on the preview's build, checks it
//                (ICamEngine::validate: errors block OK, warnings do not) and generates its toolpath
//                (ICamEngine::preview) on workers; a superseded check or generation is cancelled, and Esc or Cancel
//                cancels them. The toolpath's backplot is built on a worker and shown in the operation's place
//                (ToolpathDisplay); the generation's progress is shown.
//   OK / Cancel  commit() runs cam.operation.add / edit as Caller::User (one undo step, no confirmation for the
//                user's own click), then asks the engine for the committed operation's toolpath (found at once in the
//                cache when the preview made it). cancel() (Esc) ends the preview: the document is as it was.
#pragma once

#include "operation_form.h"
#include "operation_logic.h"

#include <ray/api.h>
#include <ray/render.h>
#include <ray_api/cam_operation.h>

#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtCore/QVariantList>
#include <QtCore/QVariantMap>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickItem>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace ray::ui {

class AppContext;
class CommandCatalog;
class LineOverlay;
class SceneController;
class SelectionModel;
class Session;
class SetupTreeModel;
class SetupToolModel;
class ToolLibraryModel;
class ToolpathDisplay;
class UnitsObject;

class OperationToolModel : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(CamOperation)
    QML_SINGLETON

    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool editing READ editing NOTIFY activeChanged)
    Q_PROPERTY(QString title READ title NOTIFY activeChanged)
    Q_PROPERTY(QString operationId READ operationId NOTIFY activeChanged)
    // The registered types [{name, title}] in the panel's order (camui::orderedTypeNames) and the one chosen.
    Q_PROPERTY(QVariantList types READ types NOTIFY activeChanged)
    Q_PROPERTY(QString type READ type NOTIFY typeChanged)
    Q_PROPERTY(QString typeTitle READ typeTitle NOTIFY typeChanged)
    Q_PROPERTY(SchemaFormModel* form READ form CONSTANT)
    // Gap row 2.10: the pattern of copies of the toolpath (cam.h OpPattern) as a form of its own: mode none, linear
    // (copies and spacing along X and Y) or circular (copies, angle, centre).
    Q_PROPERTY(SchemaFormModel* patternForm READ patternForm CONSTANT)
    // Field text by key: name, clearance, retract, feedPlane, top, bottom, rpm, feedCut, feedPlunge, feedRamp,
    // feedLeadIn, feedLeadOut (text), coolant (string), clockwise (bool), stickOut, toolNumber (text).
    Q_PROPERTY(QVariantMap values READ values NOTIFY valuesChanged)
    // The text to edit, by key, of a length field that shows a stored value: the value in full (at rest it shows in the
    // app's display format, UnitsObject::formatLength).
    Q_PROPERTY(QVariantMap fullValues READ fullValues NOTIFY valuesChanged)
    // Messages beside those fields, by key.
    Q_PROPERTY(QVariantMap fieldMessages READ fieldMessages NOTIFY statusChanged)
    // The heights the type uses [{key, label, hint, from}] ("from": what x-heightsUsed says it is measured from, as
    // the hint under the field, "from stock top"; "" when it does not say) and the cutting members it uses.
    Q_PROPERTY(QVariantList heights READ heights NOTIFY typeChanged)
    Q_PROPERTY(QStringList cutting READ cutting NOTIFY typeChanged)
    // Tool: the chosen one ("" none) and its text; the tool types x-toolTypes offers for the current params (empty:
    // any), which the picker shows unless showAllTools.
    Q_PROPERTY(QString toolId READ toolId NOTIFY toolChanged)
    Q_PROPERTY(QString toolText READ toolText NOTIFY toolChanged)
    Q_PROPERTY(QStringList toolTypes READ toolTypes NOTIFY toolsChanged)
    Q_PROPERTY(bool showAllTools READ showAllTools WRITE setShowAllTools NOTIFY toolsChanged)
    Q_PROPERTY(QVariantList holders READ holders NOTIFY optionsChanged) // [{id, name}], "" first (none)
    Q_PROPERTY(QString holderId READ holderId NOTIFY toolChanged)
    // Geometry: x-geometry's kinds ("hole" alone, or "edge" and/or "face"; empty: none), the first of them as
    // geometryKind ("none" when the type picks nothing), the prompt, picking. The selection filter takes every kind the
    // type accepts. picks [{index, text, kind ("hole", "edge", "face"), heading ("" or the kind's heading, "Edges",
    // on the first row of each kind when the type takes several)}]: in pick order, grouped by kind in the order of
    // geometryKinds when there are several; `index` is the pick's own (removePick, hoveredPick).
    Q_PROPERTY(QString geometryKind READ geometryKind NOTIFY typeChanged)
    Q_PROPERTY(QStringList geometryKinds READ geometryKinds NOTIFY typeChanged)
    Q_PROPERTY(QString geometryPrompt READ geometryPrompt NOTIFY typeChanged)
    Q_PROPERTY(QVariantList picks READ picks NOTIFY picksChanged)
    // Gap B7: sketch curves machined like picked edges (types that pick edges): the document's sketches with curves
    // [{id, name, curves}], and those added [{index, text}].
    Q_PROPERTY(bool takesSketch READ takesSketch NOTIFY typeChanged)
    Q_PROPERTY(QVariantList sketchChoices READ sketchChoices NOTIFY picksChanged)
    Q_PROPERTY(QVariantList sketchPicks READ sketchPicks NOTIFY picksChanged)
    // Gap B7: clicking sketch curves and points in the view. While on, the document's sketches are drawn; a click on a
    // drawn curve (within kSketchPickPx of it; the nearest the model does not hide wins, camui::visibleSketchPick; when
    // all are behind the model a second click in the same place takes the nearest, sketchHoverText saying so) or a
    // point adds it or takes it away (toggleSketchItem), with Shift every curve joined to it end to end, and the curve
    // under the pointer is drawn
    // stronger (sketchHoverText names it). Markers in view coordinates [{index, x, y, picked, point, text}] are the
    // fallback where a click on the drawing cannot reach: every point, and every curve shorter than kSketchMarkerPx on
    // screen.
    Q_PROPERTY(bool sketchPicking READ sketchPicking WRITE setSketchPicking NOTIFY picksChanged)
    Q_PROPERTY(QVariantList sketchMarkers READ sketchMarkers NOTIFY sketchMarkersChanged)
    Q_PROPERTY(QString sketchHoverText READ sketchHoverText NOTIFY sketchHoverChanged)
    // Sketch curves and no model picks: the part bodies are not checked for gouges by this operation (said in the panel
    // and on the setup sheet, never a silent exemption).
    Q_PROPERTY(bool sketchOnly READ sketchOnly NOTIFY picksChanged)
    Q_PROPERTY(QObject* view READ view WRITE setView NOTIFY sketchMarkersChanged)
    Q_PROPERTY(bool picking READ picking NOTIFY picksChanged)
    // How many are picked, in words for the panel's fixed header ("3 holes", "No faces picked", "2 edges, 1 face");
    // "" when the type picks nothing. Every pick is highlighted in the view (SelectionModel::setToolHighlight: a hole
    // by all its faces); hoveredPick (the list row under the pointer, -1 none) is drawn with the hover highlight on
    // top.
    Q_PROPERTY(QString pickCountText READ pickCountText NOTIFY picksChanged)
    Q_PROPERTY(int hoveredPick READ hoveredPick WRITE setHoveredPick NOTIFY picksChanged)
    // A points parameter (x-format "pointsXY", SchemaForm's point list) taking clicks in the view: its key, "" none.
    // While it does, the selection filter takes faces and vertices, and a click adds a point on the setup's XY plane:
    // the centre of the hole whose face was clicked, the vertex, else where the face was clicked (WCS X and Y). The
    // points of every relevant points parameter are drawn in the view while the panel is open: a cross at the stock's
    // top and a dashed line down to its bottom.
    Q_PROPERTY(QString pointPickKey READ pointPickKey NOTIFY picksChanged)
    // Feeds: the materials [{id, name}], the one used, where it comes from ("setup", "document", "chosen", "").
    Q_PROPERTY(QVariantList materials READ materials NOTIFY optionsChanged)
    Q_PROPERTY(QString materialId READ materialId NOTIFY feedsChanged)
    Q_PROPERTY(QString materialSource READ materialSource NOTIFY feedsChanged)
    // computeFeeds: {available, error, rpm, feed, chipLoad, surfaceSpeed, actualSurfaceSpeed, power, torque, opClass,
    // mode, limits [{name, state, machine, requested}], limited (the names of the limits that applied), notes}.
    Q_PROPERTY(QVariantMap calculated READ calculated NOTIFY feedsChanged)
    // "none" (nothing typed or calculated), "calculated" (the values are the record's), "offer" (they are, but the
    // tool or material changed since: an update is offered), "user" (typed by the user).
    Q_PROPERTY(QString feedsState READ feedsState NOTIFY feedsChanged)
    Q_PROPERTY(QString feedsNote READ feedsNote NOTIFY feedsChanged)
    // Status.
    Q_PROPERTY(QString message READ message NOTIFY statusChanged) // why the values cannot be used, or a pick
    Q_PROPERTY(QString messageField READ messageField NOTIFY statusChanged)
    Q_PROPERTY(
        QString previewStatus READ previewStatus NOTIFY statusChanged)  // "", "incomplete", "building", "ok", "failed"
    Q_PROPERTY(QStringList errors READ errors NOTIFY statusChanged)     // validation: block OK
    Q_PROPERTY(QStringList warnings READ warnings NOTIFY statusChanged) // validation: do not
    Q_PROPERTY(double progress READ progress NOTIFY statusChanged)      // the preview generation, 0..1, or -1
    Q_PROPERTY(QString statusLine READ statusLine NOTIFY statusChanged) // the next step, or "Ready: ..."
    Q_PROPERTY(bool committing READ committing NOTIFY statusChanged)
    Q_PROPERTY(bool canCommit READ canCommit NOTIFY statusChanged)

public:
    OperationToolModel(SceneController* scene, SelectionModel* selection, Session* session, AppContext* context,
                       QObject* parent = nullptr);
    ~OperationToolModel() override;
    static OperationToolModel* create(QQmlEngine* qml, QJSEngine* js);
    void setCommands(CommandCatalog* commands);
    void setUnits(UnitsObject* units);
    void setTree(SetupTreeModel* tree);
    void setSetupTool(SetupToolModel* tool) { setupTool_ = tool; }
    void setDisplay(ToolpathDisplay* display) { display_ = display; }
    void setTools(ToolLibraryModel* tools);

    bool active() const { return id_.has_value(); }
    bool editing() const { return editing_; }
    QString title() const;
    QString operationId() const;
    QVariantList types() const;
    QString type() const { return type_; }
    QString typeTitle() const;
    SchemaFormModel* form() const { return form_; }
    SchemaFormModel* patternForm() const { return patternForm_; }
    QVariantMap values() const { return values_; }
    QVariantMap fullValues() const;
    QVariantMap fieldMessages() const;
    QVariantList heights() const;
    QStringList cutting() const { return cutting_; }
    QString toolId() const { return toolId_; }
    QString toolText() const;
    QStringList toolTypes() const;
    bool showAllTools() const { return showAllTools_; }
    void setShowAllTools(bool all);
    QVariantList holders() const;
    QString holderId() const { return holderId_; }
    QString geometryKind() const { return geometry_.kind; }
    QStringList geometryKinds() const { return geometry_.kinds; }
    QString geometryPrompt() const;
    QVariantList picks() const;
    bool picking() const { return picking_; }
    QString pickCountText() const;
    int hoveredPick() const { return hoveredPick_; }
    void setHoveredPick(int index);
    QString pointPickKey() const { return pointPickKey_; }
    QVariantList materials() const;
    QString materialId() const { return materialId_; }
    QString materialSource() const { return materialSource_; }
    QVariantMap calculated() const { return calculated_; }
    QString feedsState() const { return feedsState_; }
    QString feedsNote() const;
    QString message() const { return message_; }
    QString messageField() const { return messageField_; }
    QString previewStatus() const { return previewStatus_; }
    QStringList errors() const { return errors_; }
    // The check's warnings, then those the preview's generation added (after M3).
    QStringList warnings() const { return camui::mergedWarnings(warnings_, generatedWarnings_); }
    double progress() const { return progress_; }
    QString statusLine() const;
    bool committing() const { return committing_; }
    bool canCommit() const;

    // ---- QML ----
    Q_INVOKABLE bool start();
    Q_INVOKABLE bool startFor(const QString& setupId);
    Q_INVOKABLE bool edit(const QString& operationId);
    Q_INVOKABLE void setType(const QString& type);
    Q_INVOKABLE void setValue(const QString& key, const QVariant& value);
    Q_INVOKABLE void chooseTool(const QString& toolId);
    Q_INVOKABLE void chooseHolder(const QString& holderId);
    Q_INVOKABLE void setMaterial(const QString& materialId);
    Q_INVOKABLE void setPicking(bool on);
    Q_INVOKABLE void removePick(int index);
    Q_INVOKABLE void clearPicks();
    // Gap B7: every curve of a sketch (its non-construction lines, arcs, circles and splines), as one reference.
    Q_INVOKABLE bool addSketch(const QString& sketchId);
    Q_INVOKABLE void removeSketch(int index);
    Q_INVOKABLE void toggleSketchItem(int index, bool chain);
    bool sketchPicking() const { return sketchPicking_; }
    bool sketchOnly() const { return !sketchRefs_.isEmpty() && picks_.empty(); }
    void setSketchPicking(bool on);
    QVariantList sketchMarkers() const;
    QString sketchHoverText() const;
    // The sketch item nearest view point (x, y) within kSketchPickPx (-1 none), and an item's place in the view to
    // click it by (its curve's middle; tests).
    int sketchItemAt(double x, double y) const;
    std::optional<QPointF> sketchItemPlace(int index) const;
    static constexpr double kSketchPickPx = 8, kSketchMarkerPx = 16;
    QObject* view() const;
    void setView(QObject* view);
    bool takesSketch() const;
    QVariantList sketchChoices() const;
    QVariantList sketchPicks() const;
    // Clicks in the view add points to points parameter `key` ("" stops; picking geometry stops while it does).
    Q_INVOKABLE void setPointPicking(const QString& key);
    Q_INVOKABLE void useCalculated();
    Q_INVOKABLE bool commit();
    Q_INVOKABLE void cancel();

    // ---- the command catalog's hooks (cam.opTool.*, cam.operation.add) ----
    QString commandReason(const QString& id) const;
    bool runCommand(const QString& id);

    // ---- C++ (tests) ----
    std::optional<OperationId> id() const { return id_; }
    std::optional<SetupId> setupId() const { return setup_; }
    // Until what the panel shows is final: a pick or the holes being worked out, a preview scheduled or building, a
    // check, a generation or a backplot running, a commit.
    bool previewBusy() const;
    int previewsShown() const { return previewsShown_; }
    int previewsCancelled() const { return previewsCancelled_; }
    std::shared_ptr<const cam::Toolpath> previewToolpath() const { return previewPath_; }
    std::shared_ptr<const sim::Backplot> previewBackplot() const { return previewBackplot_; }
    std::size_t holeCount() const { return holes_.size(); }
    const std::vector<api::cam_operation::Hole>& holes() const { return holes_; }
    // The view's highlight of pick `index`: its faces (a hole's every face) or its edge; empty when it does not
    // resolve or its body is not shown.
    std::vector<render::PickHit> pickHits(int index) const;
    // The marks of the points parameters drawn in the view (model frame): the crosses' segments, two per point; and
    // whether the setup's frame is known (points can be placed and drawn).
    const std::vector<Vec3>& pointMarks() const { return pointMarks_; }
    bool pointFrameReady() const { return frame_.has_value(); }
    // The arguments OK would run now, or why it cannot (the field it is about in *field).
    std::optional<QJsonObject> arguments(QString* error, QString* field) const;

signals:
    void activeChanged();
    void typeChanged();
    void valuesChanged();
    void toolChanged();
    void toolsChanged();
    void optionsChanged(); // the holders and materials on offer
    void picksChanged();
    void sketchMarkersChanged(); // gap B7
    void sketchHoverChanged();
    void feedsChanged();
    void statusChanged();
    void committed(const QString& operationId);

private:
    struct Pick {
        QJsonObject ref; // TopoRef JSON
        QString body;    // body id
        std::uint32_t element = 0;
        kernel::SubKind kind = kernel::SubKind::Face; // of `element` (a hole: its bore face)
        QString text;
        bool resolved = true; // false: a stored reference that does not resolve (element means nothing)
    };
    // "hole", "edge" or "face": what pick `p` is.
    QString pickKind(const Pick& p) const;
    void updatePickHighlight();
    api::IApp* app() const;
    doc::Document* liveDoc() const;
    void subscribe();
    void unsubscribe();
    void subscribeLibrary();
    void onLibraryChanged();
    void onDocumentChanged();
    void open(const SetupId& setup, const std::optional<OperationId>& existing, const QString& type);
    void close();
    void loadOperation(const doc::DocState& state, const cam::Operation& op);
    void applyType(const QString& type, bool keepParams);
    void defaults(const doc::DocState& state);
    void loadOptions();
    void loadHoles(std::vector<QJsonObject> refsToName);
    void updateFeeds();
    void applyPickMode();
    void onSelectionChanged();
    void takePoint(int bodyIndex, kernel::SubId sub, Vec3 at);
    void updatePointMarks();
    void takePick(int bodyIndex, kernel::SubId sub);
    void addPick(const QString& body, std::uint32_t element, const QString& text, kernel::SubKind kind);
    QString holeText(const api::cam_operation::Hole& hole) const;
    void setStatus(const QString& status, const QString& message, const QString& field = QString());
    void schedulePreview();
    void startPreview();
    void onPreviewBuilt(doc::DocStatePtr state, doc::BuildResultPtr build);
    void cancelJobs();
    void showBackplot(std::shared_ptr<const sim::Backplot> backplot);
    camui::ExprFn exprFn() const;
    bool inch() const;
    QString lengthText(double mm) const;
    void setStoredLength(const QString& key, double mm);
    bool isExactText(const QString& key, const QString& text) const;
    std::optional<double> length(const QString& key, QString* error) const;
    // The chosen tool: the document's copy, else the library's.
    std::optional<lib::Tool> chosenTool() const;
    const cam::Setup* setupOf(const doc::DocState& state) const;
    void mapError(const QString& message);

    QPointer<SceneController> scene_;
    QPointer<SelectionModel> selection_;
    QPointer<Session> session_;
    QPointer<AppContext> context_;
    QPointer<CommandCatalog> commands_;
    QPointer<UnitsObject> units_;
    QPointer<SetupTreeModel> tree_;
    QPointer<SetupToolModel> setupTool_;
    QPointer<ToolpathDisplay> display_;
    QPointer<ToolLibraryModel> tools_;
    SchemaFormModel* form_ = nullptr;
    SchemaFormModel* patternForm_ = nullptr;
    // The library stack listened to (the app's; a new session's stack is listened to anew).
    lib::LibraryStack* stackSubscribed_ = nullptr;
    int stackListener_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    // The document observed.
    std::string docId_;
    doc::Document* doc_ = nullptr;
    int docListener_ = 0;
    int previewListener_ = 0;
    std::uint64_t docGeneration_ = 0;

    // The open panel.
    std::optional<OperationId> id_;
    std::optional<SetupId> setup_;
    bool editing_ = false;
    QString type_;
    QString lastUsedType_; // of the last operation added or changed with OK in this session ("" none yet)
    QJsonObject schema_;   // the type's schema (annotations)
    camui::GeometrySpec geometry_;
    QStringList heights_, cutting_;
    QVariantMap values_;
    std::map<QString, QString> fieldErrors_; // from the API, by key
    QString toolId_, holderId_;
    // A field's text as it was written from a stored or calculated value, and that value: while the text is unchanged
    // it reads as exactly that value (no round trip through the display unit's rounding).
    std::map<QString, std::pair<QString, double>> exact_;
    std::map<QString, QString> fullText_; // a stored length's text in full precision, which reads exactly too
    QVariantList holderList_;
    bool showAllTools_ = false;
    std::vector<Pick> picks_;
    QJsonArray sketchRefs_; // gap B7: [{"sketch", "entities"}]
    // Gap B7: the sketches' curves and points as the view shows them while picking them.
    struct SketchItem {
        QString sketch;   // feature id
        QString entity;   // entity id (a slot's curve: its derived id)
        QStringList more; // further curves taken with it (an ellipse's other pieces)
        bool point = false;
        std::vector<Vec3> poly;   // model frame, a polyline
        Vec3 mark;                // where its marker goes
        std::optional<Vec2> a, b; // its ends in the sketch plane (none for a circle or a point)
        QString text;
    };
    std::vector<SketchItem> sketchItems_;
    bool sketchPicking_ = false;
    QPointer<QQuickItem> view_;
    QList<QMetaObject::Connection> viewConnections_;
    std::unique_ptr<LineOverlay> sketchLines_;
    int sketchHover_ = -1;
    bool sketchPressed_ = false;
    QPointF sketchPressAt_;
    // A click whose curves within reach were all behind the model: the nearest, where, and what the panel says.
    int hiddenOffer_ = -1;
    QPointF hiddenOfferAt_;
    QString sketchNotice_;
    std::uint64_t sketchPickSerial_ = 0, sketchHoverSerial_ = 0;
    int sketchHoverNearest_ = -1; // the nearest curve within reach of the pointer, shown or behind the model
    std::vector<camui::SketchCandidate> sketchCandidates(double x, double y) const;
    std::optional<double> bodyDepth(const std::optional<render::PickHit>& hit, const render::Camera& cam) const;
    void pickSketchAt(QPointF at, bool chain);
    void hoverSketchAt(QPointF at);
    void setSketchHover(int index, int nearest = -1);
    bool eventFilter(QObject* watched, QEvent* event) override;
    void loadSketchItems();
    void drawSketchLines();
    bool sketchPicked(const SketchItem& item) const;
    bool hadSketch_ = false; // gap B7: the operation edited had sketch curves
    int hoveredPick_ = -1;
    bool picking_ = false;
    std::uint8_t savedFilter_ = 0;
    bool filterSaved_ = false;
    std::uint64_t pickSerial_ = 0;
    bool pickPending_ = false;
    std::vector<api::cam_operation::Hole> holes_;
    bool holesReady_ = false;
    std::optional<std::pair<int, kernel::SubId>> queuedPick_; // a click while the holes were being found
    // What loadHoles works out on a worker: the setup's holes (a hole picker), and where each reference of an edited
    // operation is (its element, -1 when it does not resolve, or for holes the hole it is in).
    // With points parameters, also the setup's frame and stock (points are placed in its XY and drawn on its stock).
    struct PickSupport {
        std::vector<api::cam_operation::Hole> holes;
        std::vector<std::pair<int, kernel::SubKind>> located;
        std::optional<cam::ResolvedSetup> frame;
        QString frameError;
    };
    JobHandle<std::shared_ptr<const PickSupport>> holesJob_;
    // Points parameters (x-format "pointsXY").
    QString pointPickKey_;
    std::optional<cam::ResolvedSetup> frame_;
    QString frameError_;
    std::unique_ptr<LineOverlay> pointLines_;
    std::vector<Vec3> pointMarks_;
    // Feeds.
    std::vector<lib::Material> materialItems_;
    QString materialId_, materialSource_;
    QVariantMap calculated_;
    std::optional<cam::FeedsResult> feeds_;
    std::optional<cam::CalculatedFeeds> record_;       // what "Use calculated" wrote (loaded, or this session's)
    std::optional<cam::CalculatedFeeds> loadedRecord_; // as the operation had it
    QString feedsState_ = QStringLiteral("none");
    // Status.
    QString message_, messageField_, previewStatus_;
    QStringList errors_, warnings_;
    QStringList generatedWarnings_; // the preview toolpath's (Toolpath::warnings) for the values now
    double progress_ = -1;
    bool committing_ = false;
    bool rejected_ = false;
    bool checked_ = false; // the check of the values now has come back
    // Preview.
    QTimer previewTimer_;
    bool previewBusy_ = false, previewPending_ = false;
    doc::DocStatePtr previewBase_;
    std::uint64_t previewSerial_ = 0;
    JobHandle<cam::OpValidation> validateJob_;
    JobHandle<std::shared_ptr<const cam::Toolpath>> previewJob_;
    JobHandle<std::shared_ptr<const sim::Backplot>> backplotJob_;
    std::shared_ptr<const cam::Toolpath> previewPath_;
    std::shared_ptr<const sim::Backplot> previewBackplot_;
    int previewsShown_ = 0;
    int previewsCancelled_ = 0;
    int nameSerial_ = 0;
};

} // namespace ray::ui
