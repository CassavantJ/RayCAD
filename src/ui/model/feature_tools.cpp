#include "feature_tools.h"

#include "../app_context.h"
#include "../palette_commands.h"
#include "../scene_controller.h"
#include "../selection_model.h"
#include "../session.h"
#include "../sketch/sketch_geom.h"
#include "../sketch/sketch_mode.h"
#include "../ui_commands.h"
#include "../units.h"
#include "../viewport_item.h"
#include "../viewport_navigation.h"
#include "directedit_logic.h" // the drag steps and their length text, shared with Push/Pull
#include "feature_tree.h"
#include "model_util.h"

#include <ray_api/sketch_edit.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QLocale>
#include <QtGui/QMouseEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ray::ui {

namespace {

// B10: the feature clipboard, one for the whole app (copy in one document, paste in another).
struct ClipFeature {
    std::string id; // in the document it was copied from
    std::string type;
    std::string propsJson;
};

std::vector<ClipFeature>& featureClipboard()
{
    static std::vector<ClipFeature> clip;
    return clip;
}

} // namespace

using namespace modelui;

namespace {
// T-098: the feature tools and the feature tree (FeatureToolModel runs these). The tool keys work while no sketch
// is edited.
// clang-format off
constexpr UiCommand kModelCommands[] = {
    {"model.tool.extrude", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Extrude…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Extrude panel: sketch regions into a new body, or joined to, cut from or intersected with one"), "E", CommandContext::Model, "feature.extrude.add"},
    {"model.tool.revolve", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Revolve…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Revolve panel: sketch regions turned about an axis"), "Shift+R", CommandContext::Model, "feature.revolve.add"},
    {"model.tool.fillet", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Fillet…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Fillet panel: rounds the edges picked in the view"), "Shift+G", CommandContext::Model, "feature.fillet.add"},
    {"model.tool.chamfer", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Chamfer…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Chamfer panel: bevels the edges picked in the view"), "Shift+B", CommandContext::Model, "feature.chamfer.add"},
    {"model.tool.hole", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Hole…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Hole panel: drilled, tapped, counterbored or countersunk holes at sketch points"), "Shift+H", CommandContext::Model, "feature.hole.add"},
    {"model.tool.datumPlane", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Datum Plane…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Datum Plane panel: a plane offset from a principal plane, a datum or a face"), "Shift+D", CommandContext::Model, "feature.datum_plane.add"},
    // Feature gap 7.
    {"model.tool.mirror", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Mirror…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Mirror panel: features of a body, or a whole body, mirrored about a plane"), "", CommandContext::Model, "feature.mirror.add"},
    {"model.tool.linearPattern", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Linear Pattern…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Linear Pattern panel: copies of a feature or a body along one or two directions"), "", CommandContext::Model, "feature.linear_pattern.add"},
    {"model.tool.circularPattern", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Circular Pattern…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Circular Pattern panel: copies of a feature or a body about an axis"), "", CommandContext::Model, "feature.circular_pattern.add"},
    {"model.tool.shell", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Shell…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Shell panel: hollows a body to a wall thickness, open at the faces picked in the view"), "", CommandContext::Model, "feature.shell.add"},
    {"model.tool.draft", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draft…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Draft panel: tilts the faces picked in the view by an angle about a neutral plane"), "", CommandContext::Model, "feature.draft.add"},
    {"model.tool.splitBody", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Split Body…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Split Body panel: cuts a body in two along a plane"), "", CommandContext::Model, "feature.split_body.add"},
    // Feature gap B9: reference geometry.
    {"model.tool.datumAxis", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Datum Axis…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Datum Axis panel: an axis along an edge or a cylinder, through two points, or where two planes meet"), "", CommandContext::Model, "feature.datum_axis.add"},
    {"model.tool.datumPoint", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Datum Point…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Datum Point panel: a point at a vertex, at coordinates, or at the centre or middle of an edge"), "", CommandContext::Model, "feature.datum_point.add"},
    // Rib, sweep and loft.
    {"model.tool.rib", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Rib…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Rib panel: sketch lines grown into walls until they meet the body"), "", CommandContext::Model, "feature.rib.add"},
    {"model.tool.sweep", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sweep…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Sweep panel: a sketch's regions moved along a path, another sketch's or model edges"), "", CommandContext::Model, "feature.sweep.add"},
    {"model.tool.loft", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Loft…"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the Loft panel: a solid through the regions of two to six sketches"), "", CommandContext::Model, "feature.loft.add"},
    {"model.feature.edit", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Edit Feature"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the feature selected in the model tree for editing"), "", CommandContext::Global, "feature.edit"},
    {"model.feature.rename", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Rename Feature"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Renames the feature selected in the model tree"), "F2", CommandContext::Global, ""},
    {"model.feature.suppress", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Suppress or Unsuppress Feature"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Switches the feature selected in the model tree off or on again"), "", CommandContext::Global, "feature.suppress"},
    {"model.feature.copy", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Copy Feature"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Copies the feature selected in the model tree, with the earlier features it is made from (its sketch)"), "", CommandContext::Global, ""},
    {"model.feature.paste", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Paste Feature"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Adds the copied features at the end of this document's history, with new ids; references to faces and edges may need picking again"), "", CommandContext::Global, ""},
    {"model.feature.delete", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Delete Feature"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Deletes the feature selected in the model tree"), "", CommandContext::Global, "feature.remove"},
    {"model.rollback.here", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Roll Back to Here"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Builds the history only up to the feature selected in the model tree; new features go in after it"), "", CommandContext::Global, "feature.rollback"},
    {"model.rollback.end", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Roll Forward to the End"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Builds the whole history again after a rollback"), "", CommandContext::Global, ""},
    {"model.parameters", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Parameters"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Model"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Shows the parameter table in the model panel"), "", CommandContext::Global, ""},
};
// clang-format on

} // namespace

std::span<const UiCommand> modelUiCommands()
{
    return kModelCommands;
}

namespace {

constexpr const char* kTrContext = "ray::ui::FeatureToolModel";
constexpr double kPi = 3.14159265358979323846;
constexpr const char* kToolPrefix = "model.tool.";
constexpr const char* kModelPrefix = "model.";

QString trf(const char* text)
{
    return QCoreApplication::translate(kTrContext, text);
}

struct ToolType {
    const char* type;  // feature type
    const char* tool;  // model.tool.<tool>
    const char* title; // panel title
};
constexpr ToolType kTools[] = {
    {"extrude", "extrude", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Extrude")},
    {"revolve", "revolve", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Revolve")},
    {"fillet", "fillet", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Fillet")},
    {"chamfer", "chamfer", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Chamfer")},
    {"hole", "hole", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Hole")},
    {"datum_plane", "datumPlane", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Datum Plane")},
    {"mirror", "mirror", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Mirror")}, // feature gap 7
    {"linear_pattern", "linearPattern", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Linear Pattern")},
    {"circular_pattern", "circularPattern", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Circular Pattern")},
    {"shell", "shell", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Shell")},
    {"draft", "draft", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Draft")},
    {"split_body", "splitBody", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Split Body")},
    {"datum_axis", "datumAxis", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Datum Axis")}, // feature gap B9
    {"datum_point", "datumPoint", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Datum Point")},
    {"rib", "rib", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Rib")},
    {"sweep", "sweep", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Sweep")},
    {"loft", "loft", QT_TRANSLATE_NOOP("ray::ui::FeatureToolModel", "Loft")},
};

const ToolType* toolOfType(const QString& type)
{
    for (const ToolType& t : kTools) {
        if (type == QLatin1String(t.type))
            return &t;
    }
    return nullptr;
}

const doc::Feature* findFeature(const doc::DocState& state, const FeatureId& id)
{
    const auto it =
        std::find_if(state.features.begin(), state.features.end(), [&](const doc::Feature& f) { return f.id == id; });
    return it == state.features.end() ? nullptr : &*it;
}

std::ptrdiff_t featureIndex(const doc::DocState& state, const FeatureId& id)
{
    const auto it =
        std::find_if(state.features.begin(), state.features.end(), [&](const doc::Feature& f) { return f.id == id; });
    return it == state.features.end() ? -1 : it - state.features.begin();
}

FeatureId featureIdOf(const QString& text)
{
    return FeatureId{Uuid::fromString(text.toStdString())};
}

bool sweepType(const QString& t)
{
    return t == QLatin1String("extrude") || t == QLatin1String("revolve");
}

bool blendType(const QString& t)
{
    return t == QLatin1String("fillet") || t == QLatin1String("chamfer");
}

bool usesSketch(const QString& t)
{
    return sweepType(t) || t == QLatin1String("hole");
}

// The tools whose sketch is read and drawn while they are open: those above, and the rib (its lines are picked in the
// view).
bool loadsSketch(const QString& t)
{
    return usesSketch(t) || t == QLatin1String("rib");
}

// A sweep whose path is model edges picked in the view.
bool edgePath(const QString& t, const QVariantMap& values)
{
    return t == QLatin1String("sweep") && values.value(QStringLiteral("pathMode")).toString() == QLatin1String("edges");
}

// The loft's section rows (the first is "sketch").
constexpr std::array<const char*, 6> kLoftSections{"sketch", "sketch2", "sketch3", "sketch4", "sketch5", "sketch6"};

// Rib, sweep and loft: made from sketches (their whole lines or regions; nothing is picked in the view).
bool pathType(const QString& t)
{
    return t == QLatin1String("rib") || t == QLatin1String("sweep") || t == QLatin1String("loft");
}

// Feature gap 7: mirror and the patterns copy features or bodies; shell, draft and split change a body.
bool copyType(const QString& t)
{
    return t == QLatin1String("mirror") || t == QLatin1String("linear_pattern") ||
           t == QLatin1String("circular_pattern");
}

bool gapType(const QString& t)
{
    return copyType(t) || t == QLatin1String("shell") || t == QLatin1String("draft") ||
           t == QLatin1String("split_body") || t == QLatin1String("datum_axis") || t == QLatin1String("datum_point");
}

// Feature gap B9: a datum plane in a mode other than an offset picks through the generic path (several kinds at once).
bool datumMode(const QString& t, const QVariantMap& values)
{
    const QString mode = values.value(QStringLiteral("mode")).toString();
    return t == QLatin1String("datum_plane") && !mode.isEmpty() && mode != QLatin1String("offset");
}

// What the view's selection feeds while a tool is open: edges and/or faces; one element (kept in faceRef_) or many
// (in edges_). Through the same model.reference path as the fillet's edges and the datum plane's face.
struct PickSpec {
    bool edge = false;
    bool face = false;
    bool single = false;
    bool vertex = false; // feature gap B9: points
    bool any() const { return edge || face || vertex; }
};

PickSpec pickSpecOf(const QString& type, const QVariantMap& values)
{
    const auto is = [&](const char* key, const char* value) {
        return values.value(QLatin1String(key)).toString() == QLatin1String(value);
    };
    if (blendType(type)) {
        // A face fillet picks faces: the first one, then the faces it meets.
        if (type == QLatin1String("fillet") && is("mode", "faces"))
            return {false, true, false};
        return {true, false, false};
    }
    // Feature gap B9: the face or vertex an extrude or a revolve ends at.
    if (type == QLatin1String("extrude") || type == QLatin1String("revolve")) {
        if (is("extent", "up_to_face") || is("extent", "offset_from_face"))
            return {false, true, true};
        if (is("extent", "up_to_vertex"))
            return PickSpec{false, false, true, true};
        return {};
    }
    if (type == QLatin1String("datum_plane")) {
        // Several picks at once are told apart by kind: the face is the base, the edge the axis (angle mode).
        PickSpec s;
        const QString mode = values.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("angle")) {
            s.face = is("base", "face");
            s.edge = is("axis", "edge");
        } else if (mode == QLatin1String("three_points")) {
            s.vertex = true;
        } else if (mode == QLatin1String("mid_plane")) {
            s.face = is("base", "face") || is("base2", "face");
        } else if (mode == QLatin1String("tangent")) {
            s.face = true;
        } else {
            return is("base", "face") ? PickSpec{false, true, true} : PickSpec{};
        }
        return s;
    }
    if (type == QLatin1String("datum_axis")) {
        if (is("mode", "edge"))
            return {true, false, true};
        if (is("mode", "face"))
            return {false, true, true};
        if (is("mode", "points"))
            return PickSpec{false, false, false, true};
        return {};
    }
    if (type == QLatin1String("datum_point")) {
        if (is("mode", "vertex"))
            return PickSpec{false, false, true, true};
        if (is("mode", "center") || is("mode", "midpoint"))
            return {true, false, true};
        return {};
    }
    if (type == QLatin1String("mirror") || type == QLatin1String("split_body"))
        return is("plane", "face") ? PickSpec{false, true, true} : PickSpec{};
    if (type == QLatin1String("linear_pattern"))
        return is("direction", "edge") ? PickSpec{true, false, true} : PickSpec{};
    if (type == QLatin1String("circular_pattern"))
        return is("axis", "pick") ? PickSpec{true, true, true} : PickSpec{};
    if (type == QLatin1String("shell") || type == QLatin1String("draft"))
        return {false, true, false};
    if (edgePath(type, values))
        return {true, false, false}; // the sweep's path: model edges, end to end
    return {};
}

// A plane value of the panel ("xy", "datum:<id>", "face") as props, or nothing when the face is not picked yet.
std::optional<QJsonObject> planeProp(const QString& base, const QJsonObject& face)
{
    if (base == QLatin1String("face")) {
        if (face.isEmpty())
            return std::nullopt;
        return QJsonObject{{QStringLiteral("face"), face}};
    }
    if (base.startsWith(QLatin1String("datum:")))
        return QJsonObject{{QStringLiteral("datum"), base.mid(6)}};
    return QJsonObject{{QStringLiteral("principal"), base}};
}

// The panel value of a stored plane; `face` gets a stored face reference.
QString planeValue(const QJsonObject& plane, QJsonObject* face)
{
    if (plane.contains(QStringLiteral("principal")))
        return plane.value(QStringLiteral("principal")).toString();
    if (plane.contains(QStringLiteral("datum")))
        return QStringLiteral("datum:") + plane.value(QStringLiteral("datum")).toString();
    if (face != nullptr)
        *face = plane.value(QStringLiteral("face")).toObject();
    return QStringLiteral("face");
}

// Whether `f` is a feature a mirror or pattern can copy (an extrude or revolve that joins or cuts, or a hole).
bool copyableFeature(const doc::Feature& f)
{
    if (f.suppressed)
        return false;
    if (f.type == "hole")
        return true;
    if (f.type != "extrude" && f.type != "revolve")
        return false;
    const QString op = jsonObject(f.propsJson).value(QStringLiteral("operation")).toString();
    return op == QLatin1String("join") || op == QLatin1String("cut") || op == QLatin1String("intersect");
}

// Text for a stored numeric prop: an expression as it is, a number (mm or rad) with its unit.
QString storedText(const QJsonValue& v, bool angle)
{
    if (v.isString())
        return v.toString();
    if (v.isDouble()) {
        const double x = angle ? v.toDouble() * 180.0 / kPi : v.toDouble();
        return QLocale::c().toString(x, 'g', 10) + (angle ? QStringLiteral(" deg") : QStringLiteral(" mm"));
    }
    return {};
}

Vec3 add3(Vec3 a, Vec3 b)
{
    return modelui::add(a, b);
}

// The closest point of the line p + t d (d unit) to the ray: its t.
std::optional<double> closestOnLine(Vec3 p, Vec3 d, const render::Ray& ray)
{
    const Vec3 w0 = sub(p, ray.origin);
    const double b = dot(d, ray.dir);
    const double denom = 1.0 - b * b;
    if (std::abs(denom) < 1e-9)
        return std::nullopt;
    const double d1 = dot(d, w0);
    const double e = dot(ray.dir, w0);
    return (b * e - d1) / denom;
}

} // namespace

// ---------- construction ----------
FeatureToolModel::FeatureToolModel(SceneController* scene, SelectionModel* selection, Session* session,
                                   AppContext* context, QObject* parent)
    : QObject(parent), scene_(scene), selection_(selection), session_(session), context_(context),
      lines_(std::make_unique<LineOverlay>(scene))
{
    previewTimer_.setSingleShot(true);
    previewTimer_.setInterval(0);
    connect(&previewTimer_, &QTimer::timeout, this, [this] { startPreview(); });
    if (scene_) {
        connect(&scene_->preview(), &BodyOverlay::shown, this, [this] {
            if (scene_ && scene_->preview().owner() == this)
                emit statusChanged();
        });
        // Edit mode: the stored references are selected in the model before the feature once its meshes are shown.
        connect(scene_, &SceneController::stateChanged, this, [this] {
            if (selectStored_)
                selectStored();
        });
    }
    if (session_) {
        connect(session_, &Session::documentChanged, this, [this] {
            if (!session_)
                return;
            const std::string id = session_->documentId().toStdString();
            if (id != docId_) {
                if (active())
                    close();
                offer_.clear();
                emit offerChanged();
                subscribe();
            }
        });
    }
    if (selection_) {
        connect(selection_, &SelectionModel::changed, this, [this] {
            if (!active())
                return;
            if (pickSpecOf(type_, values_).any())
                applyEdges(); // edges or faces (a datum plane's face), through the same reference path
            emit optionsChanged();
        });
    }
}

FeatureToolModel::~FeatureToolModel()
{
    if (commands_) {
        commands_->setUiHandler(QString::fromLatin1(kModelPrefix), {});
        for (const ToolType& t : kTools)
            commands_->setUiHandler(QStringLiteral("feature.%1.add").arg(QLatin1String(t.type)), {});
    }
    if (doc::Document* d = liveDoc(); d != nullptr && active())
        d->cancelPreview();
    if (scene_)
        scene_->preview().clear(this);
    if (session_)
        session_->clearShownModel(this);
    lines_.reset();
    unsubscribe();
}

bool FeatureToolModel::picking() const
{
    return active() && (blendType(type_) ||
                        ((gapType(type_) || type_ == QLatin1String("sweep")) && pickSpecOf(type_, values_).any()));
}

const BodyOverlay& FeatureToolModel::overlay() const
{
    static BodyOverlay* const none = new BodyOverlay(nullptr); // without a scene: an empty slot (never freed)
    return scene_ ? scene_->preview() : *none;
}

bool FeatureToolModel::previewBusy() const
{
    // Busy until what the panel shows is final: references of picked edges still resolving, a preview scheduled but
    // not started yet (the next event loop pass starts it), one building, or its meshes still being made; when
    // editing, also the model before the feature and the selection of the stored references in it.
    const bool meshing = scene_ && scene_->preview().owner() == this && scene_->preview().meshing();
    return edgesPending_ || previewTimer_.isActive() || previewBusy_ || previewPending_ || meshing || baseBusy_ ||
           selectStored_;
}

FeatureToolModel* FeatureToolModel::create(QQmlEngine* qml, QJSEngine*)
{
    SceneController* scene = nullptr;
    SelectionModel* selection = nullptr;
    Session* session = nullptr;
    AppContext* context = nullptr;
    CommandCatalog* commands = nullptr;
    UnitsObject* units = nullptr;
    FeatureTreeModel* tree = nullptr;
    SketchModel* sketch = nullptr;
    if (qml != nullptr) {
        const QString uri = QStringLiteral("RayCad.Ui");
        scene = qml->singletonInstance<SceneController*>(uri, QStringLiteral("Scene"));
        selection = qml->singletonInstance<SelectionModel*>(uri, QStringLiteral("Selection"));
        session = qml->singletonInstance<Session*>(uri, QStringLiteral("Session"));
        context = qml->singletonInstance<AppContext*>(uri, QStringLiteral("AppContext"));
        commands = qml->singletonInstance<CommandCatalog*>(uri, QStringLiteral("Commands"));
        units = qml->singletonInstance<UnitsObject*>(uri, QStringLiteral("Units"));
        tree = qml->singletonInstance<FeatureTreeModel*>(uri, QStringLiteral("FeatureTree"));
        sketch = qml->singletonInstance<SketchModel*>(uri, QStringLiteral("SketchTool"));
    }
    auto* model = new FeatureToolModel(scene, selection, session, context);
    model->setCommands(commands);
    model->setUnits(units);
    model->setTree(tree);
    model->setSketchTool(sketch);
    if (tree)
        tree->setFeatureTool(model);
    model->subscribe();
    return model; // owned by the engine
}

void FeatureToolModel::setCommands(CommandCatalog* commands)
{
    commands_ = commands;
    if (!commands_)
        return;
    QPointer<FeatureToolModel> self(this);
    const CommandCatalog::UiHandler handler{[self](const QString& id) {
                                                return self ? self->commandReason(id)
                                                            : trf("The feature tools are not available");
                                            },
                                            [self](const QString& id) { return self && self->runCommand(id); }};
    commands_->setUiHandler(QString::fromLatin1(kModelPrefix), handler);
    for (const ToolType& t : kTools)
        commands_->setUiHandler(QStringLiteral("feature.%1.add").arg(QLatin1String(t.type)), handler);
}

void FeatureToolModel::setUnits(UnitsObject* units)
{
    units_ = units;
}

void FeatureToolModel::setSketchTool(SketchModel* sketch)
{
    sketchTool_ = sketch;
    if (!sketch)
        return;
    // Remember the sketch being edited; when the sketch mode closes on one with closed regions, offer Extrude.
    connect(sketch, &SketchModel::modelChanged, this, [this] {
        if (sketchTool_ && sketchTool_->active() && sketchTool_->featureInDocument())
            lastSketch_ = sketchTool_->featureId();
    });
    connect(sketch, &SketchModel::activeChanged, this, [this] {
        if (!sketchTool_)
            return;
        if (sketchTool_->active()) {
            if (active())
                cancel();
            lastSketch_ = sketchTool_->featureInDocument() ? sketchTool_->featureId() : std::nullopt;
            offer_.clear();
            emit offerChanged();
            return;
        }
        doc::Document* d = liveDoc();
        if (!lastSketch_ || d == nullptr)
            return;
        const doc::DocStatePtr state = d->state();
        const doc::Feature* f = findFeature(*state, *lastSketch_);
        auto regions =
            f ? api::feature_edit::regionsOf(*state, *lastSketch_) : Result<std::vector<api::feature_edit::Region>>();
        const QString text = idText(lastSketch_->value);
        const bool used = std::any_of(state->features.begin(), state->features.end(), [&](const doc::Feature& g) {
            return g.type != "sketch" && jsonObject(g.propsJson).value(QStringLiteral("sketch")).toString() == text;
        });
        if (f != nullptr && !used && regions && !regions->empty()) {
            offer_ =
                QVariantMap{{QStringLiteral("id"), idText(lastSketch_->value)}, {QStringLiteral("name"), qs(f->name)}};
            emit offerChanged();
        }
        lastSketch_.reset();
    });
}

// ---------- document access ----------
api::IApp* FeatureToolModel::app() const
{
    return context_ ? context_->app() : nullptr;
}

api::OpenDocument* FeatureToolModel::document() const
{
    api::IApp* a = app();
    if (a == nullptr)
        return nullptr;
    return docId_.empty() ? a->active() : a->findDocument(docId_);
}

doc::Document* FeatureToolModel::liveDoc() const
{
    api::IApp* a = app();
    if (a == nullptr || docId_.empty() || doc_ == nullptr)
        return nullptr;
    api::OpenDocument* od = a->findDocument(docId_);
    return od != nullptr && od->document.get() == doc_ ? doc_ : nullptr;
}

void FeatureToolModel::subscribe()
{
    unsubscribe();
    api::IApp* a = app();
    api::OpenDocument* od = a != nullptr ? a->active() : nullptr;
    if (od == nullptr || !od->document)
        return;
    docId_ = od->id;
    doc_ = od->document.get();
    const std::uint64_t generation = ++docGeneration_;
    QPointer<FeatureToolModel> self(this);
    docListener_ = doc_->subscribe([self, generation](doc::DocStatePtr, doc::BuildResultPtr) {
        if (self && self->docGeneration_ == generation)
            self->onDocumentChanged();
    });
    previewListener_ = doc_->subscribePreview([self, generation](doc::DocStatePtr state, doc::BuildResultPtr build) {
        if (self && self->docGeneration_ == generation && self->previewBusy_)
            self->onPreviewBuilt(std::move(state), std::move(build));
    });
}

void FeatureToolModel::unsubscribe()
{
    if (doc::Document* d = liveDoc(); d != nullptr) {
        if (docListener_ != 0)
            d->unsubscribe(docListener_);
        if (previewListener_ != 0)
            d->unsubscribePreview(previewListener_);
    }
    doc_ = nullptr;
    docListener_ = previewListener_ = 0;
    docId_.clear();
    ++docGeneration_;
}

void FeatureToolModel::onDocumentChanged()
{
    if (!active() || committing_)
        return;
    doc::Document* d = liveDoc();
    if (d == nullptr) {
        close();
        return;
    }
    // An edited feature that is gone (undone): the tool closes.
    if (editId_ && findFeature(*d->state(), *editId_) == nullptr) {
        close();
        return;
    }
    // The document's state changed under the tool (an undo, a command from elsewhere): that ended the running
    // preview, which is built again on the new state. A rebuild of the same state finishing changes nothing here.
    if (d->state() == previewBase_)
        return;
    if (previewBusy_)
        previewBusy_ = false;
    // Editing: the model before the feature is made again from the new state (its picks start from the stored ones).
    if (editId_ && d->state() != baseFrom_)
        loadBase();
    emit optionsChanged();
    schedulePreview();
}

// ---------- open and close ----------
QString FeatureToolModel::title() const
{
    const ToolType* t = toolOfType(type_);
    if (t == nullptr)
        return {};
    if (!editId_)
        return trf(t->title);
    doc::Document* d = liveDoc();
    const doc::Feature* f = d ? findFeature(*d->state(), *editId_) : nullptr;
    return f ? trf("Edit %1").arg(qs(f->name)) : trf(t->title);
}

QString FeatureToolModel::commandReason(const QString& id) const
{
    api::IApp* a = app();
    if (a == nullptr)
        return trf("There is no session");
    api::OpenDocument* od = a->active();
    if (od == nullptr)
        return trf("Open or create a document first");
    if (od->readOnly)
        return trf("The document is read-only");
    if (id == QLatin1String("model.parameters"))
        return {};
    if (id == QLatin1String("model.rollback.end"))
        return od->document->state()->rollback ? QString() : trf("The model is not rolled back");
    if (id == QLatin1String("model.rollback.here")) {
        if (!tree_ || !tree_->currentFeatureId())
            return trf("Select a feature in the model tree first");
        return tree_->currentIndex() >= tree_->count() - 1 && !od->document->state()->rollback
                   ? trf("It is the last feature: the whole history is built")
                   : QString();
    }
    if (id == QLatin1String("model.feature.paste"))
        return featureClipboard().empty() ? trf("Copy a feature first") : QString();
    if (id.startsWith(QLatin1String("model.feature."))) {
        if (!tree_ || !tree_->currentFeatureId())
            return trf("Select a feature in the model tree first");
        return {};
    }
    if (sketchTool_ && (sketchTool_->active() || sketchTool_->placing()))
        return trf("Finish the sketch first");
    QString type;
    if (id.startsWith(QLatin1String(kToolPrefix))) {
        const QString tool = id.mid(int(std::char_traits<char>::length(kToolPrefix)));
        for (const ToolType& t : kTools) {
            if (tool == QLatin1String(t.tool))
                type = QLatin1String(t.type);
        }
    } else if (id.startsWith(QLatin1String("feature."))) {
        type = id.section(QLatin1Char('.'), 1, 1);
    }
    if (type.isEmpty())
        return trf("Unknown model command");
    const doc::DocStatePtr state = od->document->state();
    const bool hasSketch = std::any_of(state->features.begin(), state->features.end(),
                                       [](const doc::Feature& f) { return f.type == "sketch"; });
    if ((usesSketch(type) || pathType(type)) && !hasSketch)
        return trf("Draw a sketch first");
    if (type == QLatin1String("rib") && state->bodies.empty())
        return trf("There is no body yet");
    if ((blendType(type) || type == QLatin1String("hole") || gapType(type)) && state->bodies.empty())
        return trf("There is no body yet");
    return {};
}

bool FeatureToolModel::runCommand(const QString& id)
{
    if (id == QLatin1String("model.parameters")) {
        if (tree_)
            emit tree_->parametersRequested();
        return true;
    }
    if (id == QLatin1String("model.rollback.end"))
        return tree_ && tree_->rollTo(-1);
    if (id == QLatin1String("model.rollback.here"))
        return tree_ && tree_->rollTo(tree_->currentIndex());
    if (id == QLatin1String("model.feature.copy"))
        return copyFeature();
    if (id == QLatin1String("model.feature.paste"))
        return pasteFeatures();
    if (id.startsWith(QLatin1String("model.feature.")) && tree_) {
        const int row = tree_->currentIndex();
        if (id == QLatin1String("model.feature.edit"))
            return tree_->edit(row);
        if (id == QLatin1String("model.feature.rename")) {
            emit tree_->renameRequested(row);
            return true;
        }
        if (id == QLatin1String("model.feature.suppress"))
            return tree_->setSuppressed(row, !tree_->get(row).value(QStringLiteral("suppressed")).toBool());
        if (id == QLatin1String("model.feature.delete"))
            return tree_->remove(row);
        return false;
    }
    if (id.startsWith(QLatin1String(kToolPrefix))) {
        const QString tool = id.mid(int(std::char_traits<char>::length(kToolPrefix)));
        for (const ToolType& t : kTools) {
            if (tool == QLatin1String(t.tool))
                return start(QLatin1String(t.type));
        }
        return false;
    }
    return start(id.section(QLatin1Char('.'), 1, 1));
}

// ---------- B10: copy and paste of features, between documents too ----------

bool FeatureToolModel::copyFeature()
{
    doc::Document* d = liveDoc();
    if (d == nullptr) {
        if (doc_ == nullptr)
            subscribe();
        d = liveDoc();
    }
    if (d == nullptr || !tree_ || !tree_->currentFeatureId())
        return false;
    const doc::DocStatePtr state = d->state();
    // The feature and, transitively, the earlier features whose ids its props name (an extrude's sketch).
    std::set<std::string> take{tree_->currentFeatureId()->value.toString()};
    for (bool grew = true; grew;) {
        grew = false;
        for (const doc::Feature& f : state->features) {
            if (take.count(f.id.value.toString()) == 0)
                continue;
            for (const doc::Feature& g : state->features) {
                const std::string gid = g.id.value.toString();
                if (take.count(gid) == 0 && f.propsJson.find(gid) != std::string::npos) {
                    take.insert(gid);
                    grew = true;
                }
            }
        }
    }
    std::vector<ClipFeature> clip;
    for (const doc::Feature& f : state->features) { // history order
        if (take.count(f.id.value.toString()) != 0)
            clip.push_back({f.id.value.toString(), f.type, f.propsJson});
    }
    const std::size_t n = clip.size();
    featureClipboard() = std::move(clip);
    if (context_)
        context_->setStatusText(n == 1 ? trf("Copied 1 feature") : trf("Copied %1 features").arg(n));
    return true;
}

bool FeatureToolModel::pasteFeatures()
{
    api::IApp* a = app();
    const std::vector<ClipFeature>& clip = featureClipboard();
    if (a == nullptr || clip.empty() || a->active() == nullptr || !a->active()->document)
        return false;
    // A pasted feature that cuts or joins a body the destination does not have (nor one of the pasted features
    // makes) needs a body of this document: the only one, or the one the person picks (pasteBodies, pasteInto).
    const doc::DocStatePtr state = a->active()->document->state();
    std::set<std::string> made;
    bool needsTarget = false;
    for (const ClipFeature& f : clip) {
        const QJsonObject props = QJsonDocument::fromJson(QByteArray::fromStdString(f.propsJson)).object();
        const std::string target = props.value(QStringLiteral("target")).toString().toStdString();
        if (target.empty())
            continue;
        if (props.value(QStringLiteral("operation")).toString() == QLatin1String("new")) {
            made.insert(target);
            continue;
        }
        const bool here = std::any_of(state->bodies.begin(), state->bodies.end(),
                                      [&](const doc::Body& b) { return b.id.value.toString() == target; });
        if (!here && made.count(target) == 0)
            needsTarget = true;
    }
    if (!needsTarget)
        return runPaste({});
    std::vector<const doc::Body*> parts;
    for (const doc::Body& b : state->bodies) {
        if (b.role == doc::Body::Role::Part)
            parts.push_back(&b);
    }
    if (parts.empty()) {
        if (context_)
            context_->showMessage(trf("The copied feature cuts or joins a body, and this document has none: paste "
                                      "its sketch (copy the sketch alone) and make the feature here"),
                                  true);
        return false;
    }
    if (parts.size() == 1)
        return runPaste(parts.front()->id.value.toString());
    pasteBodies_.clear();
    for (const doc::Body* b : parts) {
        pasteBodies_.push_back(
            QVariantMap{{QStringLiteral("id"), qs(b->id.value.toString())}, {QStringLiteral("name"), qs(b->name)}});
    }
    emit pasteChanged(); // the paste panel asks which body (PasteTarget.qml)
    return true;
}

void FeatureToolModel::pasteInto(const QString& bodyId)
{
    if (pasteBodies_.isEmpty())
        return;
    pasteBodies_.clear();
    emit pasteChanged();
    runPaste(bodyId.toStdString());
}

void FeatureToolModel::cancelPaste()
{
    if (pasteBodies_.isEmpty())
        return;
    pasteBodies_.clear();
    emit pasteChanged();
}

bool FeatureToolModel::runPaste(const std::string& targetBody)
{
    api::IApp* a = app();
    const std::vector<ClipFeature>& clip = featureClipboard();
    if (a == nullptr || clip.empty() || a->active() == nullptr)
        return false;
    // New ids for the features, and for the bodies they make ("operation": "new" with its "target"); a body cut or
    // joined that the destination lacks becomes `targetBody`; every other reference is kept (into another document,
    // a face or edge picked in the first one shows in the reference review).
    const doc::DocStatePtr state = a->active()->document->state();
    std::map<std::string, std::string> ids;
    for (const ClipFeature& f : clip) {
        ids[f.id] = Uuid::generate().toString();
        const QJsonObject props = QJsonDocument::fromJson(QByteArray::fromStdString(f.propsJson)).object();
        const std::string target = props.value(QStringLiteral("target")).toString().toStdString();
        if (target.empty() || ids.count(target) != 0)
            continue;
        if (props.value(QStringLiteral("operation")).toString() == QLatin1String("new")) {
            ids[target] = Uuid::generate().toString();
        } else if (!targetBody.empty() &&
                   std::none_of(state->bodies.begin(), state->bodies.end(),
                                [&](const doc::Body& b) { return b.id.value.toString() == target; })) {
            ids[target] = targetBody;
        }
    }
    QPointer<FeatureToolModel> self(this);
    for (const ClipFeature& f : clip) {
        std::string props = f.propsJson;
        for (const auto& [from, to] : ids) {
            for (std::size_t at = props.find(from); at != std::string::npos; at = props.find(from, at + to.size()))
                props.replace(at, from.size(), to);
        }
        const std::string args = R"({"id":")" + ids[f.id] + R"(","props":)" + props + "}";
        JobHandle<api::ActionResult> job = a->actions().invoke("feature." + f.type + ".add", args, api::Caller::User);
        const QString type = qs(f.type);
        job.then([self, type](Result<api::ActionResult> r) {
            if (self && !r && self->context_)
                self->context_->showMessage(trf("Paste %1 failed: %2").arg(type, qs(r.error().message)), true);
        });
    }
    return true;
}
bool FeatureToolModel::start(const QString& type)
{
    if (toolOfType(type) == nullptr)
        return false;
    if (const QString reason = commandReason(QStringLiteral("feature.%1.add").arg(type)); !reason.isEmpty()) {
        if (context_)
            context_->showMessage(reason, true);
        return false;
    }
    open(type, std::nullopt);
    return active();
}

bool FeatureToolModel::edit(const QString& featureId)
{
    if (!docId_.empty() && document() == nullptr)
        subscribe();
    if (doc_ == nullptr)
        subscribe();
    doc::Document* d = liveDoc();
    if (d == nullptr)
        return false;
    const FeatureId id = featureIdOf(featureId);
    const doc::Feature* f = findFeature(*d->state(), id);
    if (f == nullptr || toolOfType(qs(f->type)) == nullptr)
        return false;
    if (sketchTool_ && (sketchTool_->active() || sketchTool_->placing()))
        return false;
    open(qs(f->type), id);
    return active();
}

void FeatureToolModel::open(const QString& type, std::optional<FeatureId> editId)
{
    if (active())
        close();
    if (doc_ == nullptr || document() == nullptr || document()->document.get() != doc_)
        subscribe();
    doc::Document* d = liveDoc();
    if (d == nullptr)
        return;
    type_ = type;
    editId_ = editId;
    id_ = editId ? *editId : FeatureId{Uuid::generate()};
    newBody_ = BodyId{Uuid::generate()};
    values_.clear();
    regionPicks_.clear();
    pointPicks_.clear();
    datumPoints_.clear();
    edges_ = QJsonArray();
    storedRefs_ = QJsonArray();
    located_.clear();
    storedFound_.clear();
    selectStored_ = false;
    baseState_.reset();
    baseFrom_.reset();
    baseBuild_.reset();
    baseBusy_ = false;
    lastPreviewState_.reset();
    lastPreviewBuild_.reset();
    edgePoints_.clear();
    faceRef_ = QJsonObject();
    plane_.reset();
    regions_.clear();
    freePoints_.clear();
    sketchLines_.clear();
    flipTouched_ = false;
    message_.clear();
    messageField_.clear();
    previewStatus_.clear();
    committing_ = false;
    rejected_ = false;
    previewBusy_ = previewPending_ = false;
    previewBuilds_ = 0;
    offer_.clear();
    defaults();
    if (editId_) {
        if (const doc::Feature* f = findFeature(*d->state(), *editId_))
            loadFeature(*f);
    } else {
        prefillFromSelection();
    }
    if (type_ == QLatin1String("hole")) {
        loadThreads();
        loadScrews(); // feature gap 10
    }
    if (blendType(type_)) {
        if (selection_) {
            savedFilter_ = selection_->filterMask();
            filterSaved_ = true;
            selection_->setFilterMask(static_cast<std::uint8_t>(render::PickFilter::Edges));
            updatePickFilter(); // a face fillet picks faces
        }
        // A new fillet: the edges selected before the tool opened are its edges. An edit: the feature's own edges,
        // selected in the model before it once that is shown (loadBase). The view's clicks add and remove edges from
        // then on, with the preview shown.
        if (editId_) {
            storedRefs_ = edges_;
            if (selection_)
                selection_->clear();
        }
        applyEdges();
    } else if (type_ == QLatin1String("datum_plane") && selection_ && !datumMode(type_, values_)) {
        savedFilter_ = selection_->filterMask();
        filterSaved_ = true;
        selection_->setFilterMask(static_cast<std::uint8_t>(render::PickFilter::Faces));
        if (editId_) {
            if (!faceRef_.isEmpty())
                storedRefs_.append(faceRef_);
            selection_->clear();
        }
    } else if (gapType(type_) || datumMode(type_, values_) || sweepType(type_) || type_ == QLatin1String("sweep")) {
        if (selection_) {
            savedFilter_ = selection_->filterMask();
            filterSaved_ = true;
        }
        updatePickFilter();
        const PickSpec spec = pickSpecOf(type_, values_);
        if (editId_) {
            if (spec.single && !faceRef_.isEmpty())
                storedRefs_.append(faceRef_);
            else if (!spec.single)
                storedRefs_ = edges_;
            if (selection_)
                selection_->clear();
        } else if (spec.any()) {
            applyEdges(); // what was selected before the tool opened
        }
    }
    emit activeChanged();
    emit valuesChanged();
    emit optionsChanged();
    emit picksChanged();
    emit offerChanged();
    loadSketch();
    if (editId_)
        loadBase();
    schedulePreview();
}

void FeatureToolModel::close()
{
    const bool was = active();
    previewTimer_.stop();
    ++previewSerial_;
    if (doc::Document* d = liveDoc(); d != nullptr && was)
        d->cancelPreview();
    if (scene_)
        scene_->preview().clear(this);
    lines_->clear();
    if (filterSaved_ && selection_)
        selection_->setFilterMask(savedFilter_);
    filterSaved_ = false;
    type_.clear();
    editId_.reset();
    id_.reset();
    values_.clear();
    message_.clear();
    messageField_.clear();
    previewStatus_.clear();
    committing_ = false;
    previewBusy_ = previewPending_ = false;
    storedRefs_ = QJsonArray();
    located_.clear();
    storedFound_.clear();
    selectStored_ = false;
    ++baseSerial_; // a model-before job still running is dropped
    baseBusy_ = false;
    baseState_.reset();
    baseFrom_.reset();
    baseBuild_.reset();
    lastPreviewState_.reset();
    lastPreviewBuild_.reset();
    ++edgeSerial_; // answers for this tool's picks still on their way are dropped
    edgesPending_ = false;
    dragKey_.clear();
    if (tree_)
        tree_->setToolSketch(std::nullopt);
    // Editing: the document's build is shown again (the scene's new body set clears the selection).
    if (session_)
        session_->clearShownModel(this);
    if (was) {
        emit activeChanged();
        emit valuesChanged();
        emit statusChanged();
        emit picksChanged();
        emit handlesChanged();
    }
}

void FeatureToolModel::cancel()
{
    close();
}

void FeatureToolModel::defaults()
{
    doc::Document* d = liveDoc();
    const doc::DocStatePtr state = d->state();
    const bool inch = units_ ? units_->system() == UnitSystem::Inch : state->settings.units == UnitSystem::Inch;
    const QString len = [&](double mm, double in) {
        return inch ? QLocale::c().toString(in) + QStringLiteral(" in")
                    : QLocale::c().toString(mm) + QStringLiteral(" mm");
    }(10, 0.5);
    // The sketch: the one the tree has current, else the offered one, else the last before the insertion point.
    QString sketch;
    const std::size_t limit = insertIndex().value_or(state->features.size());
    for (std::size_t i = 0; i < state->features.size() && i < limit; ++i) {
        if (state->features[i].type == "sketch" && !state->features[i].suppressed)
            sketch = idText(state->features[i].id.value);
    }
    if (preferredSketch_) {
        if (findFeature(*state, *preferredSketch_) != nullptr)
            sketch = idText(preferredSketch_->value);
        preferredSketch_.reset();
    } else if (tree_) {
        if (const auto cur = tree_->currentFeatureId()) {
            const doc::Feature* f = findFeature(*state, *cur);
            if (f != nullptr && f->type == "sketch")
                sketch = idText(cur->value);
        }
    }
    const QString firstBody = state->bodies.empty() ? QString() : idText(state->bodies.front().id.value);
    values_[QStringLiteral("sketch")] = sketch;
    values_[QStringLiteral("operation")] = state->bodies.empty() ? QStringLiteral("new") : QStringLiteral("join");
    values_[QStringLiteral("target")] = firstBody;
    values_[QStringLiteral("flip")] = false;
    if (type_ == QLatin1String("extrude")) {
        values_[QStringLiteral("extent")] = QStringLiteral("distance");
        values_[QStringLiteral("distance")] = len;
        values_[QStringLiteral("symmetric")] = false;
        values_[QStringLiteral("draft")] = QString();
        values_[QStringLiteral("offset")] = QString(); // feature gap B9
        values_[QStringLiteral("distance2")] = QString();
    } else if (type_ == QLatin1String("revolve")) {
        values_[QStringLiteral("axis")] = QStringLiteral("x");
        values_[QStringLiteral("angle")] = QStringLiteral("360 deg");
        values_[QStringLiteral("extent")] = QStringLiteral("angle"); // feature gap B9
        values_[QStringLiteral("symmetric")] = false;
    } else if (type_ == QLatin1String("fillet")) {
        values_[QStringLiteral("radius")] = inch ? QStringLiteral("0.0625 in") : QStringLiteral("1 mm");
        values_[QStringLiteral("radius2")] = QString(); // a variable fillet's end radius; empty: constant
        values_[QStringLiteral("mode")] = QStringLiteral("edges");
    } else if (type_ == QLatin1String("chamfer")) {
        values_[QStringLiteral("distance")] = inch ? QStringLiteral("0.03 in") : QStringLiteral("0.5 mm");
    } else if (type_ == QLatin1String("hole")) {
        values_[QStringLiteral("kind")] = QStringLiteral("simple");
        values_[QStringLiteral("tapped")] = false;
        values_[QStringLiteral("diameter")] = inch ? QStringLiteral("0.25 in") : QStringLiteral("5 mm");
        values_[QStringLiteral("end")] = QStringLiteral("through");
        values_[QStringLiteral("depth")] = inch ? QStringLiteral("0.5 in") : QStringLiteral("10 mm");
        values_[QStringLiteral("bottom")] = QStringLiteral("angle");
        values_[QStringLiteral("tipAngle")] = QStringLiteral("118 deg");
        values_[QStringLiteral("cboreDiameter")] = inch ? QStringLiteral("0.4375 in") : QStringLiteral("11 mm");
        values_[QStringLiteral("cboreDepth")] = inch ? QStringLiteral("0.25 in") : QStringLiteral("6 mm");
        values_[QStringLiteral("csinkDiameter")] = inch ? QStringLiteral("0.5 in") : QStringLiteral("12 mm");
        values_[QStringLiteral("csinkAngle")] = QStringLiteral("90 deg");
        values_[QStringLiteral("series")] = inch ? QStringLiteral("unc") : QStringLiteral("iso_metric_coarse");
        values_[QStringLiteral("size")] = inch ? QStringLiteral("1/4-20 UNC") : QStringLiteral("M6x1");
        values_[QStringLiteral("threadClass")] = QString();
        values_[QStringLiteral("threadDepth")] = QString();
        // Feature gap 10: no screw chosen; the series offered first follows the document's units.
        values_[QStringLiteral("screwSeries")] =
            inch ? QStringLiteral("inch_socket_head") : QStringLiteral("iso_metric_socket_head");
        values_[QStringLiteral("screwSize")] = QString();
        values_[QStringLiteral("screwFit")] = QStringLiteral("normal");
    } else if (type_ == QLatin1String("datum_plane")) {
        values_[QStringLiteral("mode")] = QStringLiteral("offset");
        values_[QStringLiteral("base")] = QStringLiteral("xy");
        values_[QStringLiteral("base2")] = QStringLiteral("xy");
        values_[QStringLiteral("axis")] = QStringLiteral("x");
        values_[QStringLiteral("angle")] = QStringLiteral("45 deg");
        values_[QStringLiteral("offset")] = len;
    } else if (type_ == QLatin1String("datum_axis")) { // feature gap B9
        values_[QStringLiteral("mode")] = QStringLiteral("edge");
        values_[QStringLiteral("plane1")] = QStringLiteral("xz");
        values_[QStringLiteral("plane2")] = QStringLiteral("yz");
        values_[QStringLiteral("flip")] = false;
    } else if (type_ == QLatin1String("datum_point")) {
        values_[QStringLiteral("mode")] = QStringLiteral("vertex");
        values_[QStringLiteral("x")] = QStringLiteral("0 mm");
        values_[QStringLiteral("y")] = QStringLiteral("0 mm");
        values_[QStringLiteral("z")] = QStringLiteral("0 mm");
    }
    if (copyType(type_)) {
        // The feature to copy: the one the tree has current if it can be copied, else the last one before the
        // insertion point; without one, the first body.
        QString seed;
        for (std::size_t i = 0; i < state->features.size() && i < limit; ++i) {
            if (copyableFeature(state->features[i]))
                seed = idText(state->features[i].id.value);
        }
        if (tree_) {
            if (const auto cur = tree_->currentFeatureId()) {
                const doc::Feature* f = findFeature(*state, *cur);
                if (f != nullptr && copyableFeature(*f))
                    seed = idText(cur->value);
            }
        }
        values_[QStringLiteral("mode")] = seed.isEmpty() ? QStringLiteral("bodies") : QStringLiteral("features");
        values_[QStringLiteral("seed")] = seed;
        values_[QStringLiteral("source")] = firstBody;
        values_[QStringLiteral("merge")] = true;
    }
    if (type_ == QLatin1String("mirror"))
        values_[QStringLiteral("plane")] = QStringLiteral("yz");
    if (pathType(type_)) {
        // The last sketch, and the one before it (a sweep's path, a loft's first section).
        QString last, before;
        for (std::size_t i = 0; i < state->features.size() && i < limit; ++i) {
            if (state->features[i].type == "sketch" && !state->features[i].suppressed) {
                before = last;
                last = idText(state->features[i].id.value);
            }
        }
        if (type_ == QLatin1String("rib")) {
            values_[QStringLiteral("thickness")] = inch ? QStringLiteral("0.08 in") : QStringLiteral("2 mm");
            values_[QStringLiteral("sides")] = QStringLiteral("both");
            values_[QStringLiteral("flip")] = false;
            values_[QStringLiteral("direction")] = QStringLiteral("parallel");
        } else if (type_ == QLatin1String("sweep")) {
            values_[QStringLiteral("sketch")] = before.isEmpty() ? last : before;
            values_[QStringLiteral("pathSketch")] = last;
            values_[QStringLiteral("pathMode")] = QStringLiteral("sketch");
            values_[QStringLiteral("twist")] = QString();       // none
            values_[QStringLiteral("guideSketch")] = QString(); // none
        } else {
            values_[QStringLiteral("sketch")] = before.isEmpty() ? last : before;
            values_[QStringLiteral("sketch2")] = last;
            for (std::size_t i = 2; i < kLoftSections.size(); ++i)
                values_[QLatin1String(kLoftSections[i])] = QString();
            values_[QStringLiteral("ruled")] = false;
        }
    }
    if (type_ == QLatin1String("linear_pattern")) {
        values_[QStringLiteral("direction")] = QStringLiteral("x");
        values_[QStringLiteral("count")] = QStringLiteral("3");
        values_[QStringLiteral("spacing")] = len;
        values_[QStringLiteral("direction2")] = QString();
        values_[QStringLiteral("count2")] = QStringLiteral("2");
        values_[QStringLiteral("spacing2")] = len;
        values_[QStringLiteral("flip")] = false;
        values_[QStringLiteral("flip2")] = false;
    } else if (type_ == QLatin1String("circular_pattern")) {
        values_[QStringLiteral("axis")] = QStringLiteral("z");
        values_[QStringLiteral("count")] = QStringLiteral("6");
        values_[QStringLiteral("angle")] = QStringLiteral("360 deg");
        values_[QStringLiteral("flip")] = false;
    } else if (type_ == QLatin1String("shell")) {
        values_[QStringLiteral("thickness")] = inch ? QStringLiteral("0.04 in") : QStringLiteral("1 mm");
        values_[QStringLiteral("outward")] = false;
    } else if (type_ == QLatin1String("draft")) {
        values_[QStringLiteral("neutral")] = QStringLiteral("xy");
        values_[QStringLiteral("angle")] = QStringLiteral("3 deg");
        values_[QStringLiteral("flip")] = false;
    } else if (type_ == QLatin1String("split_body")) {
        values_[QStringLiteral("plane")] = QStringLiteral("xy");
    }
    // A sweep on a sketch that lies on a face of a body joins that body by default.
    if (sweepType(type_) || type_ == QLatin1String("hole")) {
        auto planeJson = sketch.isEmpty() ? Result<std::string>(tl::unexpected(Error{ErrorCode::NotFound, "", {}}))
                                          : api::sketch_edit::planeJsonOf(*state, featureIdOf(sketch));
        if (planeJson) {
            const QJsonObject plane = jsonObject(*planeJson);
            const QJsonObject face = plane.value(QStringLiteral("face")).toObject();
            const QString body = face.value(QStringLiteral("body")).toString();
            if (!body.isEmpty()) {
                values_[QStringLiteral("target")] = body;
                values_[QStringLiteral("operation")] = QStringLiteral("join");
            } else if (type_ != QLatin1String("hole")) {
                values_[QStringLiteral("operation")] = QStringLiteral("new");
            }
        }
    }
}

void FeatureToolModel::prefillFromSelection()
{
    if (!selection_ || !scene_)
        return;
    if (type_ == QLatin1String("datum_plane")) {
        for (const SelectionEntry& e : selection_->entries()) {
            if (e.sub && e.sub->kind == kernel::SubKind::Face) {
                values_[QStringLiteral("base")] = QStringLiteral("face");
                values_[QStringLiteral("offset")] = QStringLiteral("0 mm");
                applyEdges();
                break;
            }
        }
    }
}

void FeatureToolModel::loadFeature(const doc::Feature& f)
{
    const QJsonObject p = jsonObject(f.propsJson);
    oldPropsJson_ = f.propsJson;
    auto str = [&](const char* key) {
        return p.value(QLatin1String(key)).toString();
    };
    if (p.contains(QStringLiteral("sketch")))
        values_[QStringLiteral("sketch")] = str("sketch");
    if (p.contains(QStringLiteral("operation")))
        values_[QStringLiteral("operation")] = str("operation");
    if (p.contains(QStringLiteral("target")))
        values_[QStringLiteral("target")] = str("target");
    if (sweepType(type_)) {
        values_[QStringLiteral("flip")] = str("direction") == QLatin1String("reverse");
        for (const QJsonValue& r : p.value(QStringLiteral("regions")).toArray()) {
            std::vector<SketchEntId> ids;
            for (const QJsonValue& e : r.toArray())
                ids.push_back(SketchEntId{Uuid::fromString(e.toString().toStdString())});
            std::sort(ids.begin(), ids.end());
            regionPicks_.push_back(std::move(ids));
        }
        if (str("operation") == QLatin1String("new"))
            newBody_ = BodyId{Uuid::fromString(str("target").toStdString())};
    }
    if (type_ == QLatin1String("extrude")) {
        values_[QStringLiteral("extent")] = str("extent").isEmpty() ? QStringLiteral("distance") : str("extent");
        faceRef_ = p.value(QStringLiteral("to")).toObject(); // feature gap B9
        values_[QStringLiteral("offset")] =
            p.contains(QStringLiteral("offset")) ? storedText(p.value(QStringLiteral("offset")), false) : QString();
        values_[QStringLiteral("distance2")] = p.contains(QStringLiteral("distance2"))
                                                   ? storedText(p.value(QStringLiteral("distance2")), false)
                                                   : QString();
        if (p.contains(QStringLiteral("distance")))
            values_[QStringLiteral("distance")] = storedText(p.value(QStringLiteral("distance")), false);
        values_[QStringLiteral("symmetric")] = p.value(QStringLiteral("symmetric")).toBool();
        values_[QStringLiteral("draft")] =
            p.contains(QStringLiteral("draft")) ? storedText(p.value(QStringLiteral("draft")), true) : QString();
    } else if (type_ == QLatin1String("revolve")) {
        const QJsonObject axis = p.value(QStringLiteral("axis")).toObject();
        values_[QStringLiteral("axis")] =
            axis.contains(QStringLiteral("entity"))
                ? QStringLiteral("line:") + axis.value(QStringLiteral("entity")).toString()
                : axis.value(QStringLiteral("principal")).toString();
        values_[QStringLiteral("angle")] = p.contains(QStringLiteral("angle"))
                                               ? storedText(p.value(QStringLiteral("angle")), true)
                                               : QStringLiteral("360 deg");
        values_[QStringLiteral("symmetric")] = p.value(QStringLiteral("symmetric")).toBool(); // feature gap B9
        values_[QStringLiteral("extent")] = str("extent").isEmpty() ? QStringLiteral("angle") : str("extent");
        faceRef_ = p.value(QStringLiteral("to")).toObject();
    } else if (blendType(type_)) {
        edges_ = p.value(QStringLiteral("edges")).toArray();
        const char* size = type_ == QLatin1String("fillet") ? "radius" : "distance";
        values_[QLatin1String(size)] = storedText(p.value(QLatin1String(size)), false);
        if (type_ == QLatin1String("fillet")) {
            values_[QStringLiteral("radius2")] = p.contains(QStringLiteral("radius2"))
                                                     ? storedText(p.value(QStringLiteral("radius2")), false)
                                                     : QString();
            values_[QStringLiteral("mode")] =
                p.contains(QStringLiteral("faces1")) ? QStringLiteral("faces") : QStringLiteral("edges");
            for (const char* key : {"faces1", "faces2"}) {
                for (const QJsonValue& v : p.value(QLatin1String(key)).toArray())
                    edges_.append(v);
            }
        }
    } else if (type_ == QLatin1String("hole")) {
        values_[QStringLiteral("flip")] = p.value(QStringLiteral("flip")).toBool();
        for (const QJsonValue& v : p.value(QStringLiteral("points")).toArray())
            pointPicks_.push_back(SketchEntId{Uuid::fromString(v.toString().toStdString())});
        const QString kind = str("kind");
        values_[QStringLiteral("tapped")] = kind.contains(QLatin1String("tapped"));
        values_[QStringLiteral("kind")] = kind.startsWith(QLatin1String("counterbore")) ? QStringLiteral("counterbore")
                                          : kind.startsWith(QLatin1String("countersink"))
                                              ? QStringLiteral("countersink")
                                              : QStringLiteral("simple");
        if (p.contains(QStringLiteral("diameter")))
            values_[QStringLiteral("diameter")] = storedText(p.value(QStringLiteral("diameter")), false);
        values_[QStringLiteral("end")] = str("end");
        if (p.contains(QStringLiteral("depth")))
            values_[QStringLiteral("depth")] = storedText(p.value(QStringLiteral("depth")), false);
        if (p.contains(QStringLiteral("bottom")))
            values_[QStringLiteral("bottom")] = str("bottom");
        if (p.contains(QStringLiteral("tipAngle")))
            values_[QStringLiteral("tipAngle")] = storedText(p.value(QStringLiteral("tipAngle")), true);
        const QJsonObject cb = p.value(QStringLiteral("counterbore")).toObject();
        if (!cb.isEmpty()) {
            values_[QStringLiteral("cboreDiameter")] = storedText(cb.value(QStringLiteral("diameter")), false);
            values_[QStringLiteral("cboreDepth")] = storedText(cb.value(QStringLiteral("depth")), false);
        }
        const QJsonObject cs = p.value(QStringLiteral("countersink")).toObject();
        if (!cs.isEmpty()) {
            values_[QStringLiteral("csinkDiameter")] = storedText(cs.value(QStringLiteral("diameter")), false);
            if (cs.contains(QStringLiteral("angle")))
                values_[QStringLiteral("csinkAngle")] = storedText(cs.value(QStringLiteral("angle")), true);
        }
        const QJsonObject th = p.value(QStringLiteral("thread")).toObject();
        if (!th.isEmpty()) {
            values_[QStringLiteral("series")] = th.value(QStringLiteral("standard")).toString();
            values_[QStringLiteral("size")] = th.value(QStringLiteral("designation")).toString();
            values_[QStringLiteral("threadClass")] = th.value(QStringLiteral("class")).toString();
            values_[QStringLiteral("threadDepth")] =
                th.contains(QStringLiteral("depth")) ? storedText(th.value(QStringLiteral("depth")), false) : QString();
        }
        // Feature gap 10: the screw the sizes came from (a record only).
        const QJsonObject screw = p.value(QStringLiteral("screw")).toObject();
        if (!screw.isEmpty()) {
            values_[QStringLiteral("screwSeries")] = screw.value(QStringLiteral("series")).toString();
            values_[QStringLiteral("screwSize")] = screw.value(QStringLiteral("size")).toString();
            values_[QStringLiteral("screwFit")] = screw.value(QStringLiteral("fit")).toString(QStringLiteral("normal"));
        } else {
            values_[QStringLiteral("screwSize")] = QString();
            values_[QStringLiteral("screwFit")] = QStringLiteral("normal");
        }
    } else if (type_ == QLatin1String("datum_plane")) {
        const QJsonObject base = p.value(QStringLiteral("base")).toObject();
        if (base.contains(QStringLiteral("principal")))
            values_[QStringLiteral("base")] = base.value(QStringLiteral("principal")).toString();
        else if (base.contains(QStringLiteral("datum")))
            values_[QStringLiteral("base")] = QStringLiteral("datum:") + base.value(QStringLiteral("datum")).toString();
        else {
            values_[QStringLiteral("base")] = QStringLiteral("face");
            faceRef_ = base.value(QStringLiteral("face")).toObject();
        }
        values_[QStringLiteral("offset")] =
            p.contains(QStringLiteral("offset")) ? storedText(p.value(QStringLiteral("offset")), false) : QString();
        values_[QStringLiteral("flip")] = p.value(QStringLiteral("flip")).toBool();
        // Feature gap B9: the other modes keep their picks (faces, the axis edge, the points) in edges_, in order.
        const QString mode = p.contains(QStringLiteral("mode")) ? str("mode") : QStringLiteral("offset");
        values_[QStringLiteral("mode")] = mode;
        if (mode != QLatin1String("offset")) {
            edges_ = QJsonArray();
            faceRef_ = QJsonObject();
            QJsonObject picked;
            if (p.contains(QStringLiteral("base"))) {
                values_[QStringLiteral("base")] = planeValue(p.value(QStringLiteral("base")).toObject(), &picked);
                if (!picked.isEmpty())
                    edges_.append(picked);
            }
            if (p.contains(QStringLiteral("base2"))) {
                QJsonObject second;
                values_[QStringLiteral("base2")] = planeValue(p.value(QStringLiteral("base2")).toObject(), &second);
                if (!second.isEmpty())
                    edges_.append(second);
            }
            const QJsonObject axis = p.value(QStringLiteral("axis")).toObject();
            if (axis.contains(QStringLiteral("edge"))) {
                values_[QStringLiteral("axis")] = QStringLiteral("edge");
                edges_.append(axis.value(QStringLiteral("edge")).toObject());
            } else if (axis.contains(QStringLiteral("datum"))) {
                values_[QStringLiteral("axis")] =
                    QStringLiteral("datum:") + axis.value(QStringLiteral("datum")).toString();
            } else if (axis.contains(QStringLiteral("principal"))) {
                values_[QStringLiteral("axis")] = axis.value(QStringLiteral("principal")).toString();
            }
            if (p.contains(QStringLiteral("angle")))
                values_[QStringLiteral("angle")] = storedText(p.value(QStringLiteral("angle")), true);
            for (const QJsonValue& pt : p.value(QStringLiteral("points")).toArray()) {
                const QJsonObject o = pt.toObject();
                if (o.contains(QStringLiteral("datum")))
                    datumPoints_.append(QStringLiteral("datum:") + o.value(QStringLiteral("datum")).toString());
                else
                    edges_.append(o.value(QStringLiteral("vertex")).toObject());
            }
            if (p.contains(QStringLiteral("face")))
                edges_.append(p.value(QStringLiteral("face")).toObject());
        }
    } else if (type_ == QLatin1String("datum_axis")) {
        values_[QStringLiteral("flip")] = p.value(QStringLiteral("flip")).toBool();
        if (p.contains(QStringLiteral("edge"))) {
            values_[QStringLiteral("mode")] = QStringLiteral("edge");
            faceRef_ = p.value(QStringLiteral("edge")).toObject();
        } else if (p.contains(QStringLiteral("face"))) {
            values_[QStringLiteral("mode")] = QStringLiteral("face");
            faceRef_ = p.value(QStringLiteral("face")).toObject();
        } else if (p.contains(QStringLiteral("points"))) {
            values_[QStringLiteral("mode")] = QStringLiteral("points");
            for (const QJsonValue& pt : p.value(QStringLiteral("points")).toArray()) {
                const QJsonObject o = pt.toObject();
                if (o.contains(QStringLiteral("datum")))
                    datumPoints_.append(QStringLiteral("datum:") + o.value(QStringLiteral("datum")).toString());
                else
                    edges_.append(o.value(QStringLiteral("vertex")).toObject());
            }
        } else {
            values_[QStringLiteral("mode")] = QStringLiteral("planes");
            const QJsonArray planes = p.value(QStringLiteral("planes")).toArray();
            if (planes.size() == 2) {
                values_[QStringLiteral("plane1")] = planeValue(planes.at(0).toObject(), nullptr);
                values_[QStringLiteral("plane2")] = planeValue(planes.at(1).toObject(), nullptr);
            }
        }
    } else if (type_ == QLatin1String("datum_point")) {
        for (const char* key : {"vertex", "center", "midpoint"}) {
            if (p.contains(QLatin1String(key))) {
                values_[QStringLiteral("mode")] = QLatin1String(key);
                faceRef_ = p.value(QLatin1String(key)).toObject();
            }
        }
        const QJsonArray xyz = p.value(QStringLiteral("xyz")).toArray();
        if (xyz.size() == 3) {
            values_[QStringLiteral("mode")] = QStringLiteral("xyz");
            values_[QStringLiteral("x")] = storedText(xyz.at(0), false);
            values_[QStringLiteral("y")] = storedText(xyz.at(1), false);
            values_[QStringLiteral("z")] = storedText(xyz.at(2), false);
        }
    }
    if (copyType(type_)) {
        const QJsonArray seeds = p.value(QStringLiteral("features")).toArray();
        values_[QStringLiteral("mode")] = seeds.isEmpty() ? QStringLiteral("bodies") : QStringLiteral("features");
        if (!seeds.isEmpty())
            values_[QStringLiteral("seed")] = seeds.first().toString();
        const QJsonArray bodies = p.value(QStringLiteral("bodies")).toArray();
        if (!bodies.isEmpty())
            values_[QStringLiteral("source")] = bodies.first().toString();
        values_[QStringLiteral("merge")] =
            p.contains(QStringLiteral("merge")) ? p.value(QStringLiteral("merge")).toBool() : true;
        const QJsonArray fresh = p.value(QStringLiteral("newBodies")).toArray();
        if (!fresh.isEmpty())
            newBody_ = BodyId{Uuid::fromString(fresh.first().toString().toStdString())};
    }
    if (type_ == QLatin1String("mirror"))
        values_[QStringLiteral("plane")] = planeValue(p.value(QStringLiteral("plane")).toObject(), &faceRef_);
    if (type_ == QLatin1String("rib")) {
        values_[QStringLiteral("thickness")] = storedText(p.value(QStringLiteral("thickness")), false);
        values_[QStringLiteral("sides")] = str("sides").isEmpty() ? QStringLiteral("both") : str("sides");
        values_[QStringLiteral("flip")] = p.value(QStringLiteral("flip")).toBool();
        values_[QStringLiteral("direction")] =
            str("direction").isEmpty() ? QStringLiteral("parallel") : str("direction");
        entityPicks_ = p.value(QStringLiteral("entities")).toArray();
    } else if (type_ == QLatin1String("sweep")) {
        const QJsonObject path = p.value(QStringLiteral("path")).toObject();
        values_[QStringLiteral("pathSketch")] = path.value(QStringLiteral("sketch")).toString();
        // A path of model edges: picked in the view (edges_), as a fillet's edges are.
        values_[QStringLiteral("pathMode")] =
            path.contains(QStringLiteral("edges")) ? QStringLiteral("edges") : QStringLiteral("sketch");
        if (path.contains(QStringLiteral("edges")))
            edges_ = path.value(QStringLiteral("edges")).toArray();
        values_[QStringLiteral("twist")] =
            p.contains(QStringLiteral("twist")) ? storedText(p.value(QStringLiteral("twist")), true) : QString();
        values_[QStringLiteral("guideSketch")] =
            p.value(QStringLiteral("guide")).toObject().value(QStringLiteral("sketch")).toString();
    } else if (type_ == QLatin1String("loft")) {
        const QJsonArray sections = p.value(QStringLiteral("sections")).toArray();
        for (std::size_t i = 0; i < kLoftSections.size(); ++i) {
            const auto at = static_cast<qsizetype>(i);
            values_[QLatin1String(kLoftSections[i])] =
                at < sections.size() ? sections.at(at).toObject().value(QStringLiteral("sketch")).toString()
                                     : QString();
        }
        values_[QStringLiteral("ruled")] = p.value(QStringLiteral("ruled")).toBool();
    }
    // A pattern's direction or axis: a model axis, or the picked edge (face) kept in faceRef_.
    const auto dirValue = [&](const char* key, const char* pick) {
        const QJsonObject d = p.value(QLatin1String(key)).toObject();
        if (d.contains(QStringLiteral("principal")))
            return d.value(QStringLiteral("principal")).toString();
        if (d.contains(QStringLiteral("datum")))
            return QStringLiteral("datum:") + d.value(QStringLiteral("datum")).toString();
        if (d.isEmpty())
            return QString();
        faceRef_ = d.contains(QStringLiteral("edge")) ? d.value(QStringLiteral("edge")).toObject()
                                                      : d.value(QStringLiteral("face")).toObject();
        return QString::fromLatin1(pick);
    };
    const auto countText = [&](const char* key) {
        const QJsonValue v = p.value(QLatin1String(key));
        return v.isString() ? v.toString() : QLocale::c().toString(v.toDouble());
    };
    if (type_ == QLatin1String("linear_pattern")) {
        values_[QStringLiteral("direction")] = dirValue("direction", "edge");
        values_[QStringLiteral("count")] = countText("count");
        values_[QStringLiteral("spacing")] = storedText(p.value(QStringLiteral("spacing")), false);
        values_[QStringLiteral("flip")] = p.value(QStringLiteral("reverse")).toBool();
        const QJsonObject d2 = p.value(QStringLiteral("direction2")).toObject();
        values_[QStringLiteral("direction2")] = d2.value(QStringLiteral("principal")).toString();
        if (!d2.isEmpty()) {
            values_[QStringLiteral("count2")] = countText("count2");
            values_[QStringLiteral("spacing2")] = storedText(p.value(QStringLiteral("spacing2")), false);
            values_[QStringLiteral("flip2")] = p.value(QStringLiteral("reverse2")).toBool();
        }
    } else if (type_ == QLatin1String("circular_pattern")) {
        values_[QStringLiteral("axis")] = dirValue("axis", "pick");
        values_[QStringLiteral("count")] = countText("count");
        if (p.contains(QStringLiteral("angle")))
            values_[QStringLiteral("angle")] = storedText(p.value(QStringLiteral("angle")), true);
        values_[QStringLiteral("flip")] = p.value(QStringLiteral("reverse")).toBool();
    } else if (type_ == QLatin1String("shell")) {
        edges_ = p.value(QStringLiteral("faces")).toArray();
        values_[QStringLiteral("thickness")] = storedText(p.value(QStringLiteral("thickness")), false);
        values_[QStringLiteral("outward")] = p.value(QStringLiteral("outward")).toBool();
    } else if (type_ == QLatin1String("draft")) {
        edges_ = p.value(QStringLiteral("faces")).toArray();
        QJsonObject unused;
        values_[QStringLiteral("neutral")] = planeValue(p.value(QStringLiteral("neutral")).toObject(), &unused);
        values_[QStringLiteral("angle")] = storedText(p.value(QStringLiteral("angle")), true);
        values_[QStringLiteral("flip")] = p.value(QStringLiteral("reverse")).toBool();
    } else if (type_ == QLatin1String("split_body")) {
        values_[QStringLiteral("target")] = p.value(QStringLiteral("body")).toString();
        values_[QStringLiteral("plane")] = planeValue(p.value(QStringLiteral("plane")).toObject(), &faceRef_);
        newBody_ = BodyId{Uuid::fromString(p.value(QStringLiteral("newBody")).toString().toStdString())};
    }
}

// ---------- the chosen sketch ----------
void FeatureToolModel::loadSketch()
{
    plane_.reset();
    regions_.clear();
    freePoints_.clear();
    sketchLines_.clear();
    const QString sketchText = values_.value(QStringLiteral("sketch")).toString();
    if (tree_)
        tree_->setToolSketch(loadsSketch(type_) && !sketchText.isEmpty()
                                 ? std::optional<FeatureId>(featureIdOf(sketchText))
                                 : std::nullopt);
    emit optionsChanged();
    updateHighlights();
    updateHandles();
    doc::Document* d = liveDoc();
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (!loadsSketch(type_) || sketchText.isEmpty() || d == nullptr || jobs == nullptr)
        return;
    const FeatureId id = featureIdOf(sketchText);
    const doc::DocStatePtr state = d->state();
    const doc::BuildResultPtr build = d->build();
    const std::uint64_t serial = ++sketchSerial_;
    JobHandle<std::shared_ptr<SketchInfo>> job = jobs->submit<std::shared_ptr<SketchInfo>>(
        JobInfo{"Sketch regions", JobPriority::Interactive, false},
        [state, build, id](JobContext& ctx) -> Result<std::shared_ptr<SketchInfo>> {
            auto info = std::make_shared<SketchInfo>();
            info->id = id;
            auto planeJson = api::sketch_edit::planeJsonOf(*state, id);
            if (planeJson) {
                auto plane = api::sketch_edit::resolvePlane(*state, build.get(), *planeJson, ctx);
                if (plane)
                    info->plane = *plane;
                else
                    info->error = qs(plane.error().message);
            }
            if (auto regions = api::feature_edit::regionsOf(*state, id))
                info->regions = std::move(*regions);
            if (auto model = api::sketch_edit::modelOf(*state, id)) {
                const sketchui::SketchView view(*model);
                for (const sketchui::ViewPoint& p : view.points()) {
                    // (The sketch's origin is a construction point: never a hole position by itself.)
                    if (!p.construction && (!p.used || p.center))
                        info->freePoints.emplace_back(p.id, p.p);
                    if (!p.construction && p.used && p.center)
                        info->centres.insert(p.id);
                }
                for (const sketchui::ViewCurve& c : view.curves()) {
                    if (c.kind == sketchui::ViewCurve::Kind::Line)
                        info->lines.push_back({c.id, {c.a, c.b}});
                }
            }
            return info;
        });
    QPointer<FeatureToolModel> self(this);
    job.then([self, serial](Result<std::shared_ptr<SketchInfo>> info) {
        if (!self || serial != self->sketchSerial_ || !info)
            return;
        self->plane_ = (*info)->plane;
        self->regions_ = std::move((*info)->regions);
        self->freePoints_ = std::move((*info)->freePoints);
        self->centres_ = std::move((*info)->centres);
        self->sketchLines_ = std::move((*info)->lines);
        // Regions picked before that are no longer in the sketch are dropped.
        auto& picks = self->regionPicks_;
        picks.erase(std::remove_if(picks.begin(), picks.end(),
                                   [&](const std::vector<SketchEntId>& p) {
                                       return std::none_of(
                                           self->regions_.begin(), self->regions_.end(),
                                           [&](const api::feature_edit::Region& r) { return r.entities == p; });
                                   }),
                    picks.end());
        emit self->optionsChanged();
        emit self->picksChanged();
        self->updateHighlights();
        self->updateHandles();
        self->schedulePreview();
    });
}

void FeatureToolModel::loadThreads()
{
    if (!threadTable_.isEmpty() || threadsLoading_)
        return;
    api::IApp* a = app();
    if (a == nullptr)
        return;
    threadsLoading_ = true;
    JobHandle<api::ActionResult> job = a->actions().invoke("standards.threads.list", "{}", api::Caller::User);
    QPointer<FeatureToolModel> self(this);
    job.then([self](Result<api::ActionResult> r) {
        if (!self)
            return;
        self->threadsLoading_ = false;
        if (!r)
            return;
        self->threadTable_ = jsonObject(r->resultJson).value(QStringLiteral("series")).toArray();
        emit self->optionsChanged();
        self->schedulePreview();
    });
}

// Feature gap 10: the screw table (standards.screws.list), read once like the thread table.
void FeatureToolModel::loadScrews()
{
    if (!screwTable_.isEmpty() || screwsLoading_)
        return;
    api::IApp* a = app();
    if (a == nullptr)
        return;
    screwsLoading_ = true;
    JobHandle<api::ActionResult> job = a->actions().invoke("standards.screws.list", "{}", api::Caller::User);
    QPointer<FeatureToolModel> self(this);
    job.then([self](Result<api::ActionResult> r) {
        if (!self)
            return;
        self->screwsLoading_ = false;
        if (!r)
            return;
        self->screwTable_ = jsonObject(r->resultJson).value(QStringLiteral("series")).toArray();
        emit self->optionsChanged();
    });
}

void FeatureToolModel::applyScrew()
{
    const QString seriesId = values_.value(QStringLiteral("screwSeries")).toString();
    const QString sizeName = values_.value(QStringLiteral("screwSize")).toString();
    const QString fit = values_.value(QStringLiteral("screwFit")).toString();
    if (sizeName.isEmpty())
        return;
    for (const QJsonValue& s : screwTable_) {
        const QJsonObject series = s.toObject();
        if (series.value(QStringLiteral("id")).toString() != seriesId)
            continue;
        const bool inch = series.value(QStringLiteral("system")).toString() == QLatin1String("inch");
        const QString head = series.value(QStringLiteral("head")).toString();
        auto length = [inch](const QJsonObject& mm, const QJsonObject& in, const char* key) -> QString {
            const QJsonValue v = inch ? in.value(QLatin1String(key)) : mm.value(QLatin1String(key));
            if (!v.isDouble())
                return {};
            return QString::number(v.toDouble(), 'g', 6) + (inch ? QStringLiteral(" in") : QStringLiteral(" mm"));
        };
        for (const QJsonValue& z : series.value(QStringLiteral("sizes")).toArray()) {
            const QJsonObject size = z.toObject();
            if (size.value(QStringLiteral("designation")).toString() != sizeName)
                continue;
            const QString clearance =
                length(size.value(QStringLiteral("clearance")).toObject(),
                       size.value(QStringLiteral("clearanceIn")).toObject(), fit.toLatin1().constData());
            if (!clearance.isEmpty())
                values_[QStringLiteral("diameter")] = clearance;
            const QJsonObject cb = size.value(QStringLiteral("counterbore")).toObject();
            const QJsonObject cbIn = size.value(QStringLiteral("counterboreIn")).toObject();
            const QJsonObject cs = size.value(QStringLiteral("countersink")).toObject();
            const QJsonObject csIn = size.value(QStringLiteral("countersinkIn")).toObject();
            if (head == QLatin1String("socket") && !cb.isEmpty()) {
                values_[QStringLiteral("kind")] = QStringLiteral("counterbore");
                const QString d = length(cb, cbIn, "diameter"), h = length(cb, cbIn, "depth");
                if (!d.isEmpty())
                    values_[QStringLiteral("cboreDiameter")] = d;
                if (!h.isEmpty())
                    values_[QStringLiteral("cboreDepth")] = h;
            } else if (head == QLatin1String("flat") && !cs.isEmpty()) {
                values_[QStringLiteral("kind")] = QStringLiteral("countersink");
                if (cs.value(QStringLiteral("angle")).isDouble())
                    values_[QStringLiteral("csinkAngle")] =
                        QString::number(cs.value(QStringLiteral("angle")).toDouble(), 'g', 6) + QStringLiteral(" deg");
                const QString d = length(cs, csIn, "diameter");
                if (!d.isEmpty())
                    values_[QStringLiteral("csinkDiameter")] = d;
            }
            return;
        }
    }
}

QString FeatureToolModel::threadNote() const
{
    if (type_ != QLatin1String("hole") || !values_.value(QStringLiteral("tapped")).toBool() ||
        values_.value(QStringLiteral("series")).toString() != QLatin1String("npt"))
        return {};
    return trf("A tapered pipe thread is tapped with the ordinary tapping cycle (rigid or floating) to a depth, like a "
               "straight tap; that depth decides how far the fitting goes in and how tight it seats. Set the thread "
               "depth from the fitting or a thread gauge (hand-tight engagement, plus wrench make-up, plus the tap's "
               "chamfer) and gauge the first part. The tap drill listed is for tapping without a taper reamer; the "
               "model shows the hole straight at that drill.");
}

QVariantList FeatureToolModel::screwSeries() const
{
    QVariantList out;
    for (const QJsonValue& s : screwTable_) {
        const QJsonObject o = s.toObject();
        out.append(QVariantMap{{QStringLiteral("id"), o.value(QStringLiteral("id")).toString()},
                               {QStringLiteral("name"), o.value(QStringLiteral("name")).toString()}});
    }
    return out;
}

QVariantList FeatureToolModel::screwSizes() const
{
    QVariantList out;
    out.append(
        QVariantMap{{QStringLiteral("designation"), QString()}, {QStringLiteral("text"), trf("None (enter sizes)")}});
    const QString series = values_.value(QStringLiteral("screwSeries")).toString();
    for (const QJsonValue& s : screwTable_) {
        const QJsonObject o = s.toObject();
        if (o.value(QStringLiteral("id")).toString() != series)
            continue;
        for (const QJsonValue& z : o.value(QStringLiteral("sizes")).toArray()) {
            const QString name = z.toObject().value(QStringLiteral("designation")).toString();
            out.append(QVariantMap{{QStringLiteral("designation"), name}, {QStringLiteral("text"), name}});
        }
    }
    return out;
}

// Fillet and chamfer edges, or the datum plane's face, from the view's selection: references through model.reference,
// which reads the document's latest build (the build the view shows) or, when editing, the model before the feature
// (the model the view shows then). A selected element that is one of the feature's stored references keeps that
// reference as it is.
void FeatureToolModel::applyEdges()
{
    api::IApp* a = app();
    if (a == nullptr || !selection_ || !scene_)
        return;
    const PickSpec spec = pickSpecOf(type_, values_);
    if (!spec.any())
        return;
    const bool face = spec.single; // one element, kept in faceRef_ (a datum plane's face, a mirror plane's face...)
    const bool editing = editId_.has_value();
    if (editing && (!baseBuild_ || selectStored_)) {
        // The model before the feature is not shown (or its stored references not selected) yet: they hold.
        if (!face) {
            ++edgeSerial_;
            edgesPending_ = false;
            edges_ = storedRefs_;
            edgePoints_.clear();
            emit picksChanged();
            updateHandles();
            schedulePreview();
        }
        return;
    }
    struct Want {
        BodyId body;
        std::uint32_t index;
        Vec3 point;
        int stored; // the stored reference it is, or -1
        kernel::SubKind kind = kernel::SubKind::Edge;
    };
    std::vector<Want> wanted;
    for (const SelectionEntry& e : selection_->entries()) {
        if (!e.sub) // a pending entry knows its face or edge already (only a vertex waits for it)
            continue;
        const kernel::SubKind kind = e.sub->kind;
        if (!((kind == kernel::SubKind::Edge && spec.edge) || (kind == kernel::SubKind::Face && spec.face) ||
              (kind == kernel::SubKind::Vertex && spec.vertex)))
            continue;
        const api::viewer::Body* body = scene_->body(e.body);
        if (body == nullptr)
            continue;
        Want w{body->id, e.sub->index, e.hit.point, -1, kind};
        for (const StoredPick& s : located_) {
            if (s.body == w.body && s.kind == kind && s.index == w.index)
                w.stored = s.stored;
        }
        wanted.push_back(w);
        if (face)
            break;
    }
    // The stored references kept: those still selected, and those the model before the feature does not have (they
    // go only with Clear).
    std::vector<bool> keep(static_cast<std::size_t>(storedRefs_.size()), false);
    for (std::size_t k = 0; k < keep.size(); ++k)
        keep[k] = k < storedFound_.size() && !storedFound_[k];
    std::vector<QJsonObject> known(wanted.size());
    std::vector<Vec3> points;
    std::vector<std::size_t> ask; // the picks that need a new reference
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        points.push_back(wanted[i].point);
        if (wanted[i].stored >= 0) {
            keep[static_cast<std::size_t>(wanted[i].stored)] = true;
            known[i] = storedRefs_.at(wanted[i].stored).toObject();
        } else {
            ask.push_back(i);
        }
    }
    const std::uint64_t serial = ++edgeSerial_;
    if (wanted.empty() && face)
        return; // the face stays until another is selected
    edgesPending_ = !ask.empty();
    if (ask.empty()) {
        finishEdges(serial, face, known, points, keep, QString());
        return;
    }
    auto refs = std::make_shared<std::vector<QJsonObject>>(std::move(known));
    auto left = std::make_shared<int>(static_cast<int>(ask.size()));
    auto failedMessage = std::make_shared<QString>();
    for (const std::size_t i : ask) {
        QJsonObject args{{QStringLiteral("body"), idText(wanted[i].body.value)},
                         {QStringLiteral("kind"), wanted[i].kind == kernel::SubKind::Face     ? QStringLiteral("face")
                                                  : wanted[i].kind == kernel::SubKind::Vertex ? QStringLiteral("vertex")
                                                                                              : QStringLiteral("edge")},
                         {QStringLiteral("index"), static_cast<int>(wanted[i].index)}};
        if (editing)
            args.insert(QStringLiteral("before"), idText(editId_->value)); // the model the view shows
        JobHandle<api::ActionResult> job = a->actions().invoke("model.reference", jsonText(args), api::Caller::User);
        if (!job.valid()) { // no answer will come: leave the picks as they were
            ++edgeSerial_;
            edgesPending_ = false;
            return;
        }
        QPointer<FeatureToolModel> self(this);
        job.then([self, serial, refs, left, failedMessage, i, face, points, keep](Result<api::ActionResult> r) {
            if (!self || serial != self->edgeSerial_)
                return;
            if (r)
                (*refs)[i] = jsonObject(r->resultJson).value(QStringLiteral("ref")).toObject();
            else
                *failedMessage = qs(r.error().message);
            if (--*left > 0)
                return;
            self->finishEdges(serial, face, *refs, points, keep, *failedMessage);
        });
    }
}

void FeatureToolModel::finishEdges(std::uint64_t serial, bool face, const std::vector<QJsonObject>& refs,
                                   const std::vector<Vec3>& points, const std::vector<bool>& keep,
                                   const QString& failed)
{
    if (serial != edgeSerial_)
        return;
    edgesPending_ = false;
    if (face) {
        if (!refs.empty())
            faceRef_ = refs.front();
    } else {
        // The stored references kept, in their order, then the new picks.
        QJsonArray edges;
        for (std::size_t k = 0; k < keep.size() && k < static_cast<std::size_t>(storedRefs_.size()); ++k) {
            if (keep[k])
                edges.append(storedRefs_.at(static_cast<qsizetype>(k)));
        }
        std::vector<Vec3> at;
        for (std::size_t k = 0; k < refs.size(); ++k) {
            if (refs[k].isEmpty())
                continue;
            if (!edges.contains(refs[k]))
                edges.append(refs[k]);
            if (k < points.size())
                at.push_back(points[k]);
        }
        edges_ = edges;
        edgePoints_ = std::move(at);
    }
    if (!failed.isEmpty())
        setStatus(QStringLiteral("failed"), failed);
    emit picksChanged();
    updateHandles();
    schedulePreview();
}

// Edit mode: the model as it was just before the feature, built by the document's own rebuilder (its cache: nothing
// new is built) on a worker, then shown under the preview; the stored references are found in it there too.
void FeatureToolModel::loadBase()
{
    doc::Document* d = liveDoc();
    api::IApp* a = app();
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (!editId_ || d == nullptr || a == nullptr || jobs == nullptr)
        return;
    const doc::DocStatePtr state = d->state();
    doc::DocStatePtr base = api::feature_edit::stateBefore(*state, *editId_);
    if (!base)
        return;
    baseFrom_ = state;
    baseState_ = base;
    baseBusy_ = true;
    const std::uint64_t serial = ++baseSerial_;
    std::vector<std::string> refs;
    for (const QJsonValue& v : storedRefs_)
        refs.push_back(jsonText(v.toObject()));
    struct Base {
        doc::BuildResultPtr build;
        std::vector<std::optional<api::feature_edit::Located>> located; // per stored reference
    };
    const std::string docId = docId_;
    JobHandle<std::shared_ptr<Base>> job = jobs->submit<std::shared_ptr<Base>>(
        JobInfo{"Model before the feature", JobPriority::Interactive, false},
        [a, docId, base, refs](JobContext& ctx) -> Result<std::shared_ptr<Base>> {
            auto built = api::feature_edit::buildSnapshot(*a, docId, base, ctx);
            if (!built)
                return tl::unexpected(built.error());
            if (!*built)
                return tl::unexpected(Error{ErrorCode::Internal, "The rebuild returned no result", {}});
            auto out = std::make_shared<Base>();
            out->build = *built;
            for (const std::string& r : refs)
                out->located.push_back(api::feature_edit::locate(**built, r));
            return out;
        });
    QPointer<FeatureToolModel> self(this);
    job.then([self, serial](Result<std::shared_ptr<Base>> r) {
        if (!self || serial != self->baseSerial_ || !self->active())
            return;
        self->baseBusy_ = false;
        if (!r) {
            // Picks then stay those of the document's build shown (the stored ones hold).
            if (r.error().code != ErrorCode::Cancelled)
                self->setStatus(QStringLiteral("failed"),
                                trf("The model before the feature could not be built: %1").arg(qs(r.error().message)));
            emit self->statusChanged();
            return;
        }
        const PickSpec spec = pickSpecOf(self->type_, self->values_);
        const auto wanted = [&](kernel::SubKind k) {
            return (k == kernel::SubKind::Edge && spec.edge) || (k == kernel::SubKind::Face && spec.face) ||
                   (k == kernel::SubKind::Vertex && spec.vertex);
        };
        self->located_.clear();
        self->storedFound_.assign(static_cast<std::size_t>(self->storedRefs_.size()), false);
        for (std::size_t k = 0; k < (*r)->located.size() && k < self->storedFound_.size(); ++k) {
            const auto& found = (*r)->located[k];
            if (!found)
                continue;
            for (const kernel::SubId& sub : found->elements) {
                if (wanted(sub.kind))
                    self->located_.push_back(StoredPick{found->body, sub.kind, sub.index, static_cast<int>(k)});
            }
            self->storedFound_[k] = std::any_of(found->elements.begin(), found->elements.end(),
                                                [&](const kernel::SubId& sub) { return wanted(sub.kind); });
        }
        self->baseBuild_ = (*r)->build;
        // Selected once the scene shows the model's meshes; picks hold the stored references until then.
        self->selectStored_ = true;
        if (self->session_)
            self->session_->showModel(self, self->baseState_, self->baseBuild_);
        self->selectStored();
        // The preview shown so far was set against the document's build: set it against this model.
        if (self->lastPreviewState_ && self->lastPreviewBuild_)
            self->showPreview(*self->lastPreviewState_, *self->lastPreviewBuild_);
        emit self->statusChanged();
    });
}

void FeatureToolModel::selectStored()
{
    if (!selectStored_ || !scene_ || !selection_)
        return;
    if (scene_->meshing())
        return; // the model's meshes are on their way (stateChanged calls again)
    std::vector<render::PickHit> hits;
    for (const StoredPick& s : located_) {
        int index = -1;
        for (int i = 0; i < scene_->bodyCount(); ++i) {
            const api::viewer::Body* b = scene_->body(i);
            if (b != nullptr && b->id == s.body)
                index = i;
        }
        const render::ItemId item = scene_->itemForBody(index);
        if (item == 0)
            continue; // not shown (no viewport, or its mesh failed)
        render::PickHit hit{item, s.kind, s.index, Vec3{}, 0};
        // Where it was "picked": the middle of the element (the radius handle stands there).
        if (const auto box = scene_->boundsOf(std::span<const render::PickHit>(&hit, 1)))
            hit.point =
                Vec3{(box->min.x + box->max.x) / 2, (box->min.y + box->max.y) / 2, (box->min.z + box->max.z) / 2};
        hits.push_back(hit);
    }
    selectStored_ = false;
    if (hits.empty())
        applyEdges();
    else
        selection_->applyBox(hits, Qt::NoModifier); // replaces the selection; its change applies the edges
}

// ---------- values ----------
void FeatureToolModel::setValue(const QString& key, const QVariant& value)
{
    if (!active() || values_.value(key) == value)
        return;
    values_[key] = value;
    if (key == QLatin1String("flip"))
        flipTouched_ = true;
    if (key == QLatin1String("operation")) {
        // A cut from a sketch on a face goes into the body: against the face's outward normal.
        if (value.toString() == QLatin1String("cut") && !flipTouched_ && type_ == QLatin1String("extrude")) {
            doc::Document* d = liveDoc();
            const QString sketch = values_.value(QStringLiteral("sketch")).toString();
            auto planeJson = d && !sketch.isEmpty() ? api::sketch_edit::planeJsonOf(*d->state(), featureIdOf(sketch))
                                                    : Result<std::string>(tl::unexpected(Error{}));
            if (planeJson && jsonObject(*planeJson).contains(QStringLiteral("face")))
                values_[QStringLiteral("flip")] = true;
        }
        if (value.toString() != QLatin1String("new") && values_.value(QStringLiteral("target")).toString().isEmpty()) {
            doc::Document* d = liveDoc();
            if (d && !d->state()->bodies.empty())
                values_[QStringLiteral("target")] = idText(d->state()->bodies.front().id.value);
        }
    }
    if (key == QLatin1String("series")) {
        // The first size of the new series.
        for (const QJsonValue& s : threadTable_) {
            if (s.toObject().value(QStringLiteral("id")).toString() == value.toString()) {
                const QJsonArray sizes = s.toObject().value(QStringLiteral("sizes")).toArray();
                if (!sizes.isEmpty())
                    values_[QStringLiteral("size")] =
                        sizes.first().toObject().value(QStringLiteral("designation")).toString();
            }
        }
        emit optionsChanged();
    }
    // Feature gap 10: a screw fills the sizes; a size typed by hand means no screw of the table any more.
    if (key == QLatin1String("screwSeries")) {
        values_[QStringLiteral("screwSize")] = QString();
        emit optionsChanged();
    } else if (key == QLatin1String("screwSize") || key == QLatin1String("screwFit")) {
        applyScrew();
    } else if (type_ == QLatin1String("hole") &&
               (key == QLatin1String("diameter") || key == QLatin1String("cboreDiameter") ||
                key == QLatin1String("cboreDepth") || key == QLatin1String("csinkDiameter") ||
                key == QLatin1String("csinkAngle"))) {
        values_[QStringLiteral("screwSize")] = QString();
    }
    emit valuesChanged();
    if (key == QLatin1String("sketch")) {
        regionPicks_.clear();
        pointPicks_.clear();
        if (type_ == QLatin1String("rib"))
            entityPicks_ = QJsonArray(); // the rib's lines are the old sketch's
        emit picksChanged();
        loadSketch();
    } else if (key == QLatin1String("base") && value.toString() == QLatin1String("face")) {
        applyEdges();
    } else if (((gapType(type_) || type_ == QLatin1String("datum_plane")) &&
                (key == QLatin1String("plane") || key == QLatin1String("direction") || key == QLatin1String("axis") ||
                 key == QLatin1String("mode") || key == QLatin1String("base") || key == QLatin1String("base2"))) ||
               (sweepType(type_) && key == QLatin1String("extent")) ||
               (type_ == QLatin1String("fillet") && key == QLatin1String("mode")) ||
               (type_ == QLatin1String("sweep") && key == QLatin1String("pathMode"))) {
        // What the view picks changed (a face for the plane, an edge for the direction...): the old picks go.
        if (key == QLatin1String("mode"))
            datumPoints_.clear();
        ++edgeSerial_;
        edgesPending_ = false;
        faceRef_ = QJsonObject();
        if (!copyType(type_) || key != QLatin1String("mode"))
            edges_ = QJsonArray();
        updatePickFilter();
        applyEdges();
        emit picksChanged();
    }
    updateHighlights();
    updateHandles();
    schedulePreview();
}

void FeatureToolModel::clearPicks()
{
    regionPicks_.clear();
    pointPicks_.clear();
    datumPoints_.clear();
    if (type_ == QLatin1String("rib"))
        entityPicks_ = QJsonArray();
    if (blendType(type_) || gapType(type_) || type_ == QLatin1String("sweep")) {
        ++edgeSerial_;
        edgesPending_ = false;
        edges_ = QJsonArray();
        faceRef_ = QJsonObject();
        storedRefs_ = QJsonArray(); // editing: the feature's own edges go too, also those the earlier model lacks
        located_.clear();
        storedFound_.clear();
        edgePoints_.clear();
        if (selection_)
            selection_->clear();
    }
    emit picksChanged();
    updateHighlights();
    updateHandles();
    schedulePreview();
}

QString FeatureToolModel::exprOf(const QString& key, bool angle) const
{
    const QString text = values_.value(key).toString().trimmed();
    if (text.isEmpty())
        return {};
    bool ok = false;
    QLocale::c().toDouble(text, &ok);
    if (!ok)
        return text; // an expression, a number with a unit, a parameter name
    if (angle)
        return text + QStringLiteral(" deg");
    const QString unit = units_ ? units_->unitLabel() : QStringLiteral("mm");
    return text + QLatin1Char(' ') + unit;
}

std::optional<double> FeatureToolModel::numberOf(const QString& key, bool angle) const
{
    doc::Document* d = liveDoc();
    const QString e = exprOf(key, angle);
    if (d == nullptr || e.isEmpty())
        return std::nullopt;
    auto v = api::feature_edit::evaluate(*d->state(), e.toStdString(), angle);
    return v ? std::optional<double>(*v) : std::nullopt;
}

QString FeatureToolModel::lengthText(double mm) const
{
    if (units_ && units_->system() == UnitSystem::Inch)
        return QLocale::c().toString(mm / 25.4, 'f', 4) + QStringLiteral(" in");
    return QLocale::c().toString(mm, 'f', 3) + QStringLiteral(" mm");
}

Result<std::string> FeatureToolModel::propsJson() const
{
    const auto fail = [](const QString& m) {
        return Result<std::string>(tl::unexpected(Error{ErrorCode::InvalidArgument, m.toStdString(), {}}));
    };
    QJsonObject p;
    const auto setExpr = [&](QJsonObject& o, const char* prop, const QString& key, bool angle) {
        const QString e = exprOf(key, angle);
        if (!e.isEmpty())
            o.insert(QLatin1String(prop), e);
        return !e.isEmpty();
    };
    const QString sketch = values_.value(QStringLiteral("sketch")).toString();
    const QString operation = values_.value(QStringLiteral("operation")).toString();
    const QString target = values_.value(QStringLiteral("target")).toString();
    if (sweepType(type_)) {
        if (sketch.isEmpty())
            return fail(trf("Pick a sketch"));
        p.insert(QStringLiteral("sketch"), sketch);
        if (!regionPicks_.empty()) {
            QJsonArray regions;
            for (const auto& r : regionPicks_) {
                QJsonArray ids;
                for (const SketchEntId& e : r)
                    ids.append(idText(e.value));
                regions.append(ids);
            }
            p.insert(QStringLiteral("regions"), regions);
        }
        p.insert(QStringLiteral("operation"), operation);
        if (operation == QLatin1String("new")) {
            p.insert(QStringLiteral("target"), idText(newBody_.value));
        } else {
            if (target.isEmpty())
                return fail(trf("Pick the body to %1").arg(operation));
            p.insert(QStringLiteral("target"), target);
        }
        p.insert(QStringLiteral("direction"),
                 values_.value(QStringLiteral("flip")).toBool() ? QStringLiteral("reverse") : QStringLiteral("normal"));
        if (type_ == QLatin1String("extrude")) {
            // Through all stores the extent (the length comes from the body at every rebuild), never a distance.
            const QString extent = values_.value(QStringLiteral("extent")).toString();
            if (extent == QLatin1String("through_all")) {
                p.insert(QStringLiteral("extent"), QStringLiteral("through_all"));
            } else if (extent == QLatin1String("distance") || extent.isEmpty()) {
                if (!setExpr(p, "distance", QStringLiteral("distance"), false))
                    return fail(trf("'distance' is empty: give a length"));
                if (!values_.value(QStringLiteral("symmetric")).toBool())
                    setExpr(p, "distance2", QStringLiteral("distance2"), false); // feature gap B9: two directions
            } else {
                // Feature gap B9: up to a face, the next material, a vertex, or short of a face.
                p.insert(QStringLiteral("extent"), extent);
                if (extent != QLatin1String("up_to_next")) {
                    if (faceRef_.isEmpty())
                        return fail(extent == QLatin1String("up_to_vertex") ? trf("Select the vertex in the view")
                                                                            : trf("Select the face in the view"));
                    p.insert(QStringLiteral("to"), faceRef_);
                }
                if (extent == QLatin1String("offset_from_face") &&
                    !setExpr(p, "offset", QStringLiteral("offset"), false))
                    return fail(trf("'offset' is empty: give a length"));
            }
            p.insert(QStringLiteral("symmetric"), values_.value(QStringLiteral("symmetric")).toBool());
            setExpr(p, "draft", QStringLiteral("draft"), true);
        } else {
            const QString axis = values_.value(QStringLiteral("axis")).toString();
            if (axis.startsWith(QLatin1String("line:")))
                p.insert(QStringLiteral("axis"), QJsonObject{{QStringLiteral("entity"), axis.mid(5)}});
            else
                p.insert(QStringLiteral("axis"), QJsonObject{{QStringLiteral("principal"), axis}});
            // Feature gap B9: up to a face through the axis, or half the angle each side.
            if (values_.value(QStringLiteral("extent")).toString() == QLatin1String("up_to_face")) {
                if (faceRef_.isEmpty())
                    return fail(trf("Select the face to turn up to in the view"));
                p.insert(QStringLiteral("extent"), QStringLiteral("up_to_face"));
                p.insert(QStringLiteral("to"), faceRef_);
            } else {
                setExpr(p, "angle", QStringLiteral("angle"), true);
                if (values_.value(QStringLiteral("symmetric")).toBool())
                    p.insert(QStringLiteral("symmetric"), true);
            }
        }
    } else if (blendType(type_)) {
        if (type_ == QLatin1String("fillet") &&
            values_.value(QStringLiteral("mode")).toString() == QLatin1String("faces")) {
            // A face fillet: the first face picked against the others.
            if (edges_.size() < 2)
                return fail(trf("Pick a face, then the faces it meets, in the view"));
            p.insert(QStringLiteral("faces1"), QJsonArray{edges_.first()});
            QJsonArray rest = edges_;
            rest.removeFirst();
            p.insert(QStringLiteral("faces2"), rest);
        } else {
            if (edges_.isEmpty())
                return fail(trf("Pick the edges in the view"));
            p.insert(QStringLiteral("edges"), edges_);
        }
        if (type_ == QLatin1String("fillet"))
            setExpr(p, "radius2", QStringLiteral("radius2"), false);
        const char* size = type_ == QLatin1String("fillet") ? "radius" : "distance";
        if (!setExpr(p, size, QLatin1String(size), false))
            return fail(trf("'%1' is empty: give a length").arg(QLatin1String(size)));
    } else if (type_ == QLatin1String("hole")) {
        if (sketch.isEmpty())
            return fail(trf("Pick a sketch with points"));
        if (target.isEmpty())
            return fail(trf("Pick the body to drill"));
        p.insert(QStringLiteral("sketch"), sketch);
        p.insert(QStringLiteral("target"), target);
        p.insert(QStringLiteral("flip"), values_.value(QStringLiteral("flip")).toBool());
        std::vector<SketchEntId> points = pointPicks_;
        // No free-standing point but circle centres: drill at the centres.
        const bool anyFree = std::any_of(freePoints_.begin(), freePoints_.end(),
                                         [&](const auto& fp) { return centres_.count(fp.first) == 0; });
        if (points.empty() && !anyFree) {
            for (const auto& fp : freePoints_)
                points.push_back(fp.first);
        }
        if (!points.empty()) {
            QJsonArray list;
            for (const SketchEntId& id : points)
                list.append(idText(id.value));
            p.insert(QStringLiteral("points"), list);
        }
        const QString kindBase = values_.value(QStringLiteral("kind")).toString();
        const bool tapped = values_.value(QStringLiteral("tapped")).toBool();
        QString kind = kindBase;
        if (tapped)
            kind =
                kindBase == QLatin1String("simple") ? QStringLiteral("tapped") : kindBase + QStringLiteral("_tapped");
        p.insert(QStringLiteral("kind"), kind);
        if (!tapped && !setExpr(p, "diameter", QStringLiteral("diameter"), false))
            return fail(trf("'diameter' is empty: give a length"));
        const QString end = values_.value(QStringLiteral("end")).toString();
        p.insert(QStringLiteral("end"), end);
        if (end == QLatin1String("blind")) {
            if (!setExpr(p, "depth", QStringLiteral("depth"), false))
                return fail(trf("'depth' is empty: give a length"));
            p.insert(QStringLiteral("bottom"), values_.value(QStringLiteral("bottom")).toString());
            if (values_.value(QStringLiteral("bottom")).toString() == QLatin1String("angle"))
                setExpr(p, "tipAngle", QStringLiteral("tipAngle"), true);
        }
        if (kindBase == QLatin1String("counterbore")) {
            QJsonObject cb;
            setExpr(cb, "diameter", QStringLiteral("cboreDiameter"), false);
            setExpr(cb, "depth", QStringLiteral("cboreDepth"), false);
            p.insert(QStringLiteral("counterbore"), cb);
        } else if (kindBase == QLatin1String("countersink")) {
            QJsonObject cs;
            setExpr(cs, "diameter", QStringLiteral("csinkDiameter"), false);
            setExpr(cs, "angle", QStringLiteral("csinkAngle"), true);
            p.insert(QStringLiteral("countersink"), cs);
        }
        if (tapped) {
            const QString series = values_.value(QStringLiteral("series")).toString();
            const QString size = values_.value(QStringLiteral("size")).toString();
            QJsonObject entry;
            for (const QJsonValue& s : threadTable_) {
                if (s.toObject().value(QStringLiteral("id")).toString() != series)
                    continue;
                for (const QJsonValue& z : s.toObject().value(QStringLiteral("sizes")).toArray()) {
                    if (z.toObject().value(QStringLiteral("designation")).toString() == size)
                        entry = z.toObject();
                }
            }
            if (entry.isEmpty())
                return fail(threadTable_.isEmpty() ? trf("Reading the thread table…")
                                                   : trf("Pick a thread size of the series"));
            QJsonObject th{{QStringLiteral("designation"), size},
                           {QStringLiteral("standard"), series},
                           {QStringLiteral("nominalDiameter"), entry.value(QStringLiteral("majorDiameter"))},
                           {QStringLiteral("tapDrill"),
                            entry.value(QStringLiteral("tapDrill")).toObject().value(QStringLiteral("diameter"))}};
            if (entry.contains(QStringLiteral("tpi")))
                th.insert(QStringLiteral("tpi"), entry.value(QStringLiteral("tpi")));
            else
                th.insert(QStringLiteral("pitch"), entry.value(QStringLiteral("pitch")));
            const QString cls = values_.value(QStringLiteral("threadClass")).toString().trimmed();
            if (!cls.isEmpty())
                th.insert(QStringLiteral("class"), cls);
            setExpr(th, "depth", QStringLiteral("threadDepth"), false);
            p.insert(QStringLiteral("thread"), th);
        } else if (!values_.value(QStringLiteral("screwSize")).toString().isEmpty()) {
            // Feature gap 10: the screw the sizes were taken from, kept for the panel.
            p.insert(QStringLiteral("screw"),
                     QJsonObject{{QStringLiteral("series"), values_.value(QStringLiteral("screwSeries")).toString()},
                                 {QStringLiteral("size"), values_.value(QStringLiteral("screwSize")).toString()},
                                 {QStringLiteral("fit"), values_.value(QStringLiteral("screwFit")).toString()}});
        }
    } else if (type_ == QLatin1String("datum_plane")) {
        const QString base = values_.value(QStringLiteral("base")).toString();
        if (datumMode(type_, values_)) {
            // (the mode's own props follow below)
        } else if (base == QLatin1String("face")) {
            if (faceRef_.isEmpty())
                return fail(trf("Select a planar face in the view"));
            p.insert(QStringLiteral("base"), QJsonObject{{QStringLiteral("face"), faceRef_}});
        } else if (base.startsWith(QLatin1String("datum:"))) {
            p.insert(QStringLiteral("base"), QJsonObject{{QStringLiteral("datum"), base.mid(6)}});
        } else {
            p.insert(QStringLiteral("base"), QJsonObject{{QStringLiteral("principal"), base}});
        }
        setExpr(p, "offset", QStringLiteral("offset"), false);
        p.insert(QStringLiteral("flip"), values_.value(QStringLiteral("flip")).toBool());
        const QString mode = values_.value(QStringLiteral("mode")).toString();
        if (!mode.isEmpty() && mode != QLatin1String("offset")) {
            // Feature gap B9: the picks by kind, in the order they were made.
            const auto picks = [&](const char* kind) {
                std::vector<QJsonObject> out;
                for (const QJsonValue& v : edges_) {
                    if (v.toObject().value(QStringLiteral("kind")).toString() == QLatin1String(kind))
                        out.push_back(v.toObject());
                }
                return out;
            };
            const std::vector<QJsonObject> faces = picks("face");
            std::size_t nextFace = 0;
            const auto plane = [&](const QString& value) -> std::optional<QJsonObject> {
                if (value == QLatin1String("face")) {
                    if (nextFace >= faces.size())
                        return std::nullopt;
                    return QJsonObject{{QStringLiteral("face"), faces[nextFace++]}};
                }
                return planeProp(value, QJsonObject());
            };
            p.insert(QStringLiteral("mode"), mode);
            p.remove(QStringLiteral("base"));
            if (mode == QLatin1String("angle") || mode == QLatin1String("mid_plane") ||
                mode == QLatin1String("tangent")) {
                const QString baseValue = values_.value(QStringLiteral("base")).toString();
                if (mode == QLatin1String("tangent") && baseValue == QLatin1String("face"))
                    return fail(trf("Pick a principal or datum plane as the base: the face picked is the cylinder"));
                const auto basePlane = plane(baseValue);
                if (!basePlane)
                    return fail(trf("Select a planar face in the view"));
                p.insert(QStringLiteral("base"), *basePlane);
            }
            if (mode == QLatin1String("mid_plane")) {
                const auto base2 = plane(values_.value(QStringLiteral("base2")).toString());
                if (!base2)
                    return fail(trf("Select the second planar face in the view"));
                p.insert(QStringLiteral("base2"), *base2);
            } else if (mode == QLatin1String("angle")) {
                const QString axis = values_.value(QStringLiteral("axis")).toString();
                if (axis == QLatin1String("edge")) {
                    const std::vector<QJsonObject> edges = picks("edge");
                    if (edges.empty())
                        return fail(trf("Select the edge to turn about in the view"));
                    p.insert(QStringLiteral("axis"), QJsonObject{{QStringLiteral("edge"), edges.front()}});
                } else if (axis.startsWith(QLatin1String("datum:"))) {
                    p.insert(QStringLiteral("axis"), QJsonObject{{QStringLiteral("datum"), axis.mid(6)}});
                } else {
                    p.insert(QStringLiteral("axis"), QJsonObject{{QStringLiteral("principal"), axis}});
                }
                if (!setExpr(p, "angle", QStringLiteral("angle"), true))
                    return fail(trf("'angle' is empty: give an angle"));
            } else if (mode == QLatin1String("three_points")) {
                const std::vector<QJsonObject> points = picks("vertex");
                if (points.size() + static_cast<std::size_t>(datumPoints_.size()) < 3)
                    return fail(trf("Pick three vertices or datum points in the view"));
                QJsonArray list;
                for (std::size_t i = 0; i < points.size() && list.size() < 3; ++i)
                    list.append(QJsonObject{{QStringLiteral("vertex"), points[i]}});
                for (qsizetype i = 0; i < datumPoints_.size() && list.size() < 3; ++i)
                    list.append(QJsonObject{{QStringLiteral("datum"), datumPoints_.at(i).mid(6)}});
                p.insert(QStringLiteral("points"), list);
            } else if (mode == QLatin1String("tangent")) {
                if (faces.empty())
                    return fail(trf("Select a cylindrical face in the view"));
                p.insert(QStringLiteral("face"), faces.front());
            }
        }
    } else if (type_ == QLatin1String("datum_axis")) { // feature gap B9
        const QString mode = values_.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("edge") || mode == QLatin1String("face")) {
            if (faceRef_.isEmpty())
                return fail(mode == QLatin1String("edge") ? trf("Select an edge in the view")
                                                          : trf("Select a cylindrical face in the view"));
            p.insert(mode, faceRef_);
        } else if (mode == QLatin1String("points")) {
            if (edges_.size() + datumPoints_.size() < 2)
                return fail(trf("Pick two vertices or datum points in the view"));
            QJsonArray list;
            for (qsizetype i = 0; i < edges_.size() && list.size() < 2; ++i)
                list.append(QJsonObject{{QStringLiteral("vertex"), edges_.at(i)}});
            for (qsizetype i = 0; i < datumPoints_.size() && list.size() < 2; ++i)
                list.append(QJsonObject{{QStringLiteral("datum"), datumPoints_.at(i).mid(6)}});
            p.insert(QStringLiteral("points"), list);
        } else {
            p.insert(QStringLiteral("planes"),
                     QJsonArray{*planeProp(values_.value(QStringLiteral("plane1")).toString(), QJsonObject()),
                                *planeProp(values_.value(QStringLiteral("plane2")).toString(), QJsonObject())});
        }
        p.insert(QStringLiteral("flip"), values_.value(QStringLiteral("flip")).toBool());
    } else if (type_ == QLatin1String("datum_point")) {
        const QString mode = values_.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("xyz")) {
            QJsonArray xyz;
            for (const char* key : {"x", "y", "z"}) {
                const QString e = exprOf(QLatin1String(key), false);
                if (e.isEmpty())
                    return fail(trf("'%1' is empty: give a length").arg(QLatin1String(key)));
                xyz.append(e);
            }
            p.insert(QStringLiteral("xyz"), xyz);
        } else {
            if (faceRef_.isEmpty())
                return fail(mode == QLatin1String("vertex") ? trf("Select a vertex in the view")
                                                            : trf("Select an edge in the view"));
            p.insert(mode, faceRef_);
        }
    }
    if (copyType(type_)) {
        if (values_.value(QStringLiteral("mode")).toString() == QLatin1String("features")) {
            const QString seed = values_.value(QStringLiteral("seed")).toString();
            if (seed.isEmpty())
                return fail(trf("Pick a feature to copy"));
            doc::Document* d = liveDoc();
            const doc::Feature* f = d ? findFeature(*d->state(), featureIdOf(seed)) : nullptr;
            const QString body = f ? jsonObject(f->propsJson).value(QStringLiteral("target")).toString() : QString();
            if (body.isEmpty())
                return fail(trf("The feature to copy changes no body"));
            p.insert(QStringLiteral("features"), QJsonArray{seed});
            p.insert(QStringLiteral("body"), body);
        } else {
            const QString source = values_.value(QStringLiteral("source")).toString();
            if (source.isEmpty())
                return fail(trf("Pick the body to copy"));
            p.insert(QStringLiteral("bodies"), QJsonArray{source});
            if (type_ == QLatin1String("mirror")) {
                const bool merge = values_.value(QStringLiteral("merge")).toBool();
                p.insert(QStringLiteral("merge"), merge);
                if (!merge)
                    p.insert(QStringLiteral("newBodies"), QJsonArray{idText(newBody_.value)});
            }
        }
    }
    if (pathType(type_)) {
        const QString body = operation == QLatin1String("new") ? idText(newBody_.value) : target;
        if (sketch.isEmpty())
            return fail(trf("Pick a sketch"));
        if (type_ == QLatin1String("rib")) {
            if (target.isEmpty())
                return fail(trf("Pick the body the rib joins"));
            p.insert(QStringLiteral("sketch"), sketch);
            if (!entityPicks_.isEmpty())
                p.insert(QStringLiteral("entities"), entityPicks_);
            if (!setExpr(p, "thickness", QStringLiteral("thickness"), false))
                return fail(trf("'thickness' is empty: give a length"));
            p.insert(QStringLiteral("sides"), values_.value(QStringLiteral("sides")).toString());
            p.insert(QStringLiteral("flip"), values_.value(QStringLiteral("flip")).toBool());
            if (values_.value(QStringLiteral("direction")).toString() == QLatin1String("normal"))
                p.insert(QStringLiteral("direction"), QStringLiteral("normal")); // (parallel: the default, left out)
            p.insert(QStringLiteral("target"), target);
        } else {
            if (operation != QLatin1String("new") && target.isEmpty())
                return fail(trf("Pick the body to %1").arg(operation));
            if (type_ == QLatin1String("sweep")) {
                const QString path = values_.value(QStringLiteral("pathSketch")).toString();
                if (edgePath(type_, values_)) {
                    if (edges_.isEmpty())
                        return fail(trf("Pick the path's edges in the view"));
                    p.insert(QStringLiteral("path"), QJsonObject{{QStringLiteral("edges"), edges_}});
                } else {
                    if (path.isEmpty() || path == sketch)
                        return fail(trf("Pick the sketch of the path (another sketch than the profile's)"));
                    p.insert(QStringLiteral("path"), QJsonObject{{QStringLiteral("sketch"), path}});
                }
                p.insert(QStringLiteral("sketch"), sketch);
                // Feature gap: a twist, or a guide sketch (not both).
                const QString guide = values_.value(QStringLiteral("guideSketch")).toString();
                const bool twisted = setExpr(p, "twist", QStringLiteral("twist"), true);
                if (!guide.isEmpty()) {
                    if (twisted)
                        return fail(trf("A sweep takes a twist or a guide, not both"));
                    p.insert(QStringLiteral("guide"), QJsonObject{{QStringLiteral("sketch"), guide}});
                }
            } else {
                QJsonArray sections;
                for (const char* key : kLoftSections) { // up to the first row left empty
                    const QString s = values_.value(QLatin1String(key)).toString();
                    if (s.isEmpty())
                        break;
                    sections.append(QJsonObject{{QStringLiteral("sketch"), s}});
                }
                if (sections.size() < 2)
                    return fail(trf("Pick two section sketches or more"));
                p.insert(QStringLiteral("sections"), sections);
                p.insert(QStringLiteral("ruled"), values_.value(QStringLiteral("ruled")).toBool());
            }
            p.insert(QStringLiteral("operation"), operation);
            p.insert(QStringLiteral("target"), body);
        }
    }
    if (type_ == QLatin1String("mirror")) {
        const auto plane = planeProp(values_.value(QStringLiteral("plane")).toString(), faceRef_);
        if (!plane)
            return fail(trf("Select a planar face in the view"));
        p.insert(QStringLiteral("plane"), *plane);
    }
    const auto countProp = [&](const char* prop, const QString& key) {
        const QString text = values_.value(key).toString().trimmed();
        bool ok = false;
        const double n = QLocale::c().toDouble(text, &ok);
        if (ok)
            p.insert(QLatin1String(prop), n);
        else if (!text.isEmpty())
            p.insert(QLatin1String(prop), text);
        return !text.isEmpty();
    };
    if (type_ == QLatin1String("linear_pattern")) {
        const QString dir = values_.value(QStringLiteral("direction")).toString();
        if (dir == QLatin1String("edge")) {
            if (faceRef_.isEmpty())
                return fail(trf("Select a straight edge in the view"));
            p.insert(QStringLiteral("direction"), QJsonObject{{QStringLiteral("edge"), faceRef_}});
        } else if (dir.startsWith(QLatin1String("datum:"))) {
            p.insert(QStringLiteral("direction"), QJsonObject{{QStringLiteral("datum"), dir.mid(6)}});
        } else {
            p.insert(QStringLiteral("direction"), QJsonObject{{QStringLiteral("principal"), dir}});
        }
        if (!countProp("count", QStringLiteral("count")))
            return fail(trf("'count' is empty: give a number"));
        if (!setExpr(p, "spacing", QStringLiteral("spacing"), false))
            return fail(trf("'spacing' is empty: give a length"));
        p.insert(QStringLiteral("reverse"), values_.value(QStringLiteral("flip")).toBool());
        const QString dir2 = values_.value(QStringLiteral("direction2")).toString();
        if (!dir2.isEmpty()) {
            p.insert(QStringLiteral("direction2"), QJsonObject{{QStringLiteral("principal"), dir2}});
            if (!countProp("count2", QStringLiteral("count2")))
                return fail(trf("'count2' is empty: give a number"));
            if (!setExpr(p, "spacing2", QStringLiteral("spacing2"), false))
                return fail(trf("'spacing2' is empty: give a length"));
            p.insert(QStringLiteral("reverse2"), values_.value(QStringLiteral("flip2")).toBool());
        }
    } else if (type_ == QLatin1String("circular_pattern")) {
        const QString axis = values_.value(QStringLiteral("axis")).toString();
        if (axis == QLatin1String("pick")) {
            if (faceRef_.isEmpty())
                return fail(trf("Select an edge or a cylindrical face in the view"));
            const bool edge = faceRef_.value(QStringLiteral("kind")).toString() == QLatin1String("edge");
            p.insert(QStringLiteral("axis"),
                     QJsonObject{{edge ? QStringLiteral("edge") : QStringLiteral("face"), faceRef_}});
        } else if (axis.startsWith(QLatin1String("datum:"))) {
            p.insert(QStringLiteral("axis"), QJsonObject{{QStringLiteral("datum"), axis.mid(6)}});
        } else {
            p.insert(QStringLiteral("axis"), QJsonObject{{QStringLiteral("principal"), axis}});
        }
        if (!countProp("count", QStringLiteral("count")))
            return fail(trf("'count' is empty: give a number"));
        setExpr(p, "angle", QStringLiteral("angle"), true);
        p.insert(QStringLiteral("reverse"), values_.value(QStringLiteral("flip")).toBool());
    } else if (type_ == QLatin1String("shell")) {
        if (edges_.isEmpty())
            return fail(trf("Pick the faces to remove in the view"));
        p.insert(QStringLiteral("faces"), edges_);
        if (!setExpr(p, "thickness", QStringLiteral("thickness"), false))
            return fail(trf("'thickness' is empty: give a length"));
        p.insert(QStringLiteral("outward"), values_.value(QStringLiteral("outward")).toBool());
    } else if (type_ == QLatin1String("draft")) {
        if (edges_.isEmpty())
            return fail(trf("Pick the faces to draft in the view"));
        p.insert(QStringLiteral("faces"), edges_);
        const auto neutral = planeProp(values_.value(QStringLiteral("neutral")).toString(), QJsonObject());
        if (!neutral)
            return fail(trf("Pick a principal or datum plane as the neutral plane"));
        p.insert(QStringLiteral("neutral"), *neutral);
        if (!setExpr(p, "angle", QStringLiteral("angle"), true))
            return fail(trf("'angle' is empty: give an angle"));
        p.insert(QStringLiteral("reverse"), values_.value(QStringLiteral("flip")).toBool());
    } else if (type_ == QLatin1String("split_body")) {
        if (target.isEmpty())
            return fail(trf("Pick the body to split"));
        p.insert(QStringLiteral("body"), target);
        const auto plane = planeProp(values_.value(QStringLiteral("plane")).toString(), faceRef_);
        if (!plane)
            return fail(trf("Select a planar face in the view"));
        p.insert(QStringLiteral("plane"), *plane);
        p.insert(QStringLiteral("newBody"), idText(newBody_.value));
    }
    return jsonText(p);
}

// Where a new feature goes: right after the document's rollback bar (the add command puts it there), else the end.
std::optional<std::size_t> FeatureToolModel::insertIndex() const
{
    doc::Document* d = liveDoc();
    if (editId_ || d == nullptr)
        return std::nullopt;
    const doc::DocStatePtr state = d->state();
    if (!state->rollback)
        return std::nullopt;
    const std::ptrdiff_t at = featureIndex(*state, *state->rollback);
    return at < 0 ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(at) + 1);
}

Result<doc::Command> FeatureToolModel::command() const
{
    auto props = propsJson();
    if (!props)
        return tl::unexpected(props.error());
    const std::string type = type_.toStdString();
    QJsonObject args{{QStringLiteral("id"), idText(id_->value)}};
    QJsonObject propsObject = jsonObject(*props);
    doc::Command c;
    if (editId_) {
        // The edit replaces the keys it names; a key the feature had and the panel no longer gives is removed.
        const QJsonObject old = jsonObject(oldPropsJson_);
        for (auto it = old.begin(); it != old.end(); ++it) {
            if (!propsObject.contains(it.key()))
                propsObject.insert(it.key(), QJsonValue::Null);
        }
        args.insert(QStringLiteral("props"), propsObject);
        c.name = "feature." + type + ".edit";
        c.label = title().toStdString();
    } else {
        // No index: the document puts it at the end, or right after the rollback bar (moving the bar past it).
        args.insert(QStringLiteral("props"), propsObject);
        c.name = "feature." + type + ".add";
        c.label = title().toStdString();
    }
    c.argsJson = jsonText(args);
    return c;
}

// ---------- preview ----------
void FeatureToolModel::schedulePreview()
{
    if (!active())
        return;
    previewTimer_.start();
}

void FeatureToolModel::setStatus(const QString& status, const QString& message, const QString& field)
{
    previewStatus_ = status;
    message_ = message;
    messageField_ = field.isEmpty() && !message.isEmpty() ? fieldOfMessage(message) : field;
    emit statusChanged();
}

QString FeatureToolModel::fieldOfMessage(const QString& message) const
{
    static const std::pair<const char*, const char*> fields[] = {
        {"'distance'", "distance"},       {"'draft'", "draft"},         {"'angle'", "angle"},
        {"'radius'", "radius"},           {"'depth'", "depth"},         {"'diameter'", "diameter"},
        {"'offset'", "offset"},           {"'tipAngle'", "tipAngle"},   {"counterbore", "cboreDiameter"},
        {"countersink", "csinkDiameter"}, {"'thread", "size"},          {"/props/distance", "distance"},
        {"/props/radius", "radius"},      {"/props/angle", "angle"},    {"/props/depth", "depth"},
        {"/props/diameter", "diameter"},  {"'extent'", "extent"},       {"'distance2'", "distance2"},
        {"'count2'", "count2"},           {"'spacing2'", "spacing2"},   {"'count'", "count"},
        {"'spacing'", "spacing"},         {"'thickness'", "thickness"},
    };
    for (const auto& [needle, key] : fields) {
        if (message.contains(QLatin1String(needle)))
            return QLatin1String(key);
    }
    if (type_ == QLatin1String("fillet") && message.contains(QLatin1String("radius")))
        return QStringLiteral("radius");
    if (type_ == QLatin1String("chamfer") && message.contains(QLatin1String("distance")))
        return QStringLiteral("distance");
    return {};
}

void FeatureToolModel::startPreview()
{
    if (!active() || committing_)
        return;
    doc::Document* d = liveDoc();
    api::IApp* a = app();
    if (d == nullptr || a == nullptr)
        return;
    if (previewBusy_) {
        previewPending_ = true;
        return;
    }
    previewPending_ = false;
    auto cmd = command();
    if (!cmd) {
        rejected_ = true;
        setStatus(QString(), qs(cmd.error().message));
        // A fillet or chamfer without edges previews nothing: the model as it is shows (its edges to pick).
        if (blendType(type_) && edges_.isEmpty() && scene_)
            scene_->preview().clear(this);
        return;
    }
    rejected_ = false;
    ++previewSerial_;
    previewBase_ = d->state();
    previewBusy_ = true;
    // The message about the last values stays while the new ones build, so the panel does not change size twice
    // for every change (and nothing in it moves under the pointer).
    setStatus(QStringLiteral("building"), message_, messageField_);
    d->beginPreview(*cmd);
    if (const auto error = d->previewError()) {
        previewBusy_ = false;
        rejected_ = true;
        setStatus(QStringLiteral("failed"), qs(error->message));
    }
}

void FeatureToolModel::onPreviewBuilt(doc::DocStatePtr state, doc::BuildResultPtr build)
{
    previewBusy_ = false;
    ++previewBuilds_;
    if (!active())
        return;
    if (!state || !build) {
        doc::Document* d = liveDoc();
        const auto error = d ? d->previewError() : std::nullopt;
        setStatus(QStringLiteral("failed"), error ? qs(error->message) : trf("The preview could not be built"));
    } else {
        const auto report = std::find_if(build->reports.begin(), build->reports.end(),
                                         [&](const doc::FeatureReport& r) { return r.id == *id_; });
        if (report == build->reports.end()) {
            setStatus(QStringLiteral("failed"), trf("The feature was not built"));
        } else if (report->status == doc::FeatureStatus::Failed || report->status == doc::FeatureStatus::NotBuilt) {
            QString m = qs(report->message);
            if (m.isEmpty())
                m = report->status == doc::FeatureStatus::NotBuilt ? trf("An earlier feature it needs did not build")
                                                                   : trf("The feature failed to build");
            setStatus(QStringLiteral("failed"), m);
        } else {
            lastPreviewState_ = state;
            lastPreviewBuild_ = build;
            showPreview(*state, *build);
            setStatus(report->status == doc::FeatureStatus::Warning ? QStringLiteral("warning") : QStringLiteral("ok"),
                      report->status == doc::FeatureStatus::Warning ? qs(report->message) : QString());
        }
    }
    if (previewPending_)
        startPreview();
}

void FeatureToolModel::showPreview(const doc::DocState& state, const doc::BuildResult& build)
{
    doc::Document* d = liveDoc();
    if (d == nullptr || !scene_)
        return;
    std::vector<api::viewer::Body> bodies = api::viewer::bodiesFromDocument(state, build);
    std::set<BodyId> hide;
    {
        // What the scene shows: the model before the feature while editing (once built), else the latest build.
        const doc::BuildResultPtr current = editId_ && baseBuild_ ? baseBuild_ : d->build();
        std::vector<api::viewer::Body> changed;
        for (api::viewer::Body& b : bodies) {
            bool same = false;
            if (current) {
                const auto it = current->bodies.find(b.id);
                same = it != current->bodies.end() && it->second.shape.impl == b.shape.impl;
            }
            if (!same) {
                hide.insert(b.id);
                changed.push_back(std::move(b));
            }
        }
        if (current) {
            for (const auto& [id, built] : current->bodies) {
                if (build.bodies.find(id) == build.bodies.end())
                    hide.insert(id);
            }
        }
        bodies = std::move(changed);
    }
    render::MeshStyle style{render::Token::ModelFace, render::Token::Accent, 1.0f, true, false};
    scene_->preview().show(this, std::move(bodies), std::move(hide), false, style);
    if (type_ == QLatin1String("datum_plane"))
        showDatumPlane(state, build);
}

// The new plane as a square around its origin, sized to the model (resolved on a worker: a face needs the kernel).
void FeatureToolModel::showDatumPlane(const doc::DocState& state, const doc::BuildResult& build)
{
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (jobs == nullptr || !id_)
        return;
    auto st = std::make_shared<const doc::DocState>(state);
    auto bd = std::make_shared<const doc::BuildResult>(build);
    const std::string planeJson = "{\"datum\":\"" + id_->value.toString() + "\"}";
    double size = 50;
    if (render::IRenderViewport* viewport = scene_->viewport()) {
        if (const auto box = viewport->sceneBounds())
            size = std::max(10.0, 0.6 * length(sub(box->max, box->min)));
    }
    const std::uint64_t serial = previewSerial_;
    JobHandle<kernel::Plane> job = jobs->submit<kernel::Plane>(
        JobInfo{"Datum plane preview", JobPriority::Interactive, false},
        [st, bd, planeJson](JobContext& ctx) { return api::sketch_edit::resolvePlane(*st, bd.get(), planeJson, ctx); });
    QPointer<FeatureToolModel> self(this);
    job.then([self, serial, size](Result<kernel::Plane> plane) {
        if (!self || serial != self->previewSerial_ || !self->active() || !plane)
            return;
        const double h = size / 2;
        std::vector<Vec3> square;
        for (const Vec2 c : {Vec2{-h, -h}, Vec2{h, -h}, Vec2{h, h}, Vec2{-h, h}, Vec2{-h, -h}})
            square.push_back(worldOf(*plane, c));
        std::vector<Vec3> segs;
        appendPolyline(segs, square);
        // The normal, from the origin.
        segs.push_back(plane->origin);
        segs.push_back(add3(plane->origin, mul(plane->normal, size / 6)));
        self->lines_->set(QStringLiteral("datum"), std::move(segs), render::Token::Accent, 2.0f);
    });
}

// ---------- commit ----------
bool FeatureToolModel::canCommit() const
{
    // A feature that fails to build may be added (the tree then shows why); one the document refuses may not.
    return active() && !committing_ && !rejected_ && propsJson().has_value();
}

bool FeatureToolModel::commit()
{
    if (!active() || committing_)
        return false;
    api::IApp* a = app();
    auto cmd = command();
    if (a == nullptr)
        return false;
    if (!cmd) {
        setStatus(QStringLiteral("failed"), qs(cmd.error().message));
        return false;
    }
    committing_ = true;
    emit statusChanged();
    previewTimer_.stop();
    JobHandle<api::ActionResult> job = a->actions().invoke(cmd->name, cmd->argsJson, api::Caller::User);
    if (!job.valid()) {
        committing_ = false;
        setStatus(QStringLiteral("failed"), trf("The feature could not be added"));
        return false;
    }
    const FeatureId id = *id_;
    QPointer<FeatureToolModel> self(this);
    job.then([self, id](Result<api::ActionResult> r) {
        if (!self)
            return;
        self->committing_ = false;
        if (!r) {
            self->setStatus(QStringLiteral("failed"), qs(r.error().message));
            self->schedulePreview();
            return;
        }
        self->close();
        emit self->committed(idText(id.value));
    });
    return true;
}

// ---------- offer after a sketch ----------
void FeatureToolModel::acceptOffer()
{
    if (offer_.isEmpty())
        return;
    preferredSketch_ = featureIdOf(offer_.value(QStringLiteral("id")).toString());
    offer_.clear();
    emit offerChanged();
    start(QStringLiteral("extrude"));
}

void FeatureToolModel::dismissOffer()
{
    offer_.clear();
    emit offerChanged();
}

// ---------- options ----------
QVariantList FeatureToolModel::sketches() const
{
    QVariantList out;
    doc::Document* d = liveDoc();
    if (d == nullptr)
        return out;
    const doc::DocStatePtr state = d->state();
    std::size_t limit = insertIndex().value_or(state->features.size());
    if (editId_) {
        const std::ptrdiff_t at = featureIndex(*state, *editId_);
        if (at >= 0)
            limit = static_cast<std::size_t>(at);
    }
    for (std::size_t i = 0; i < state->features.size() && i < limit; ++i) {
        const doc::Feature& f = state->features[i];
        if (f.type == "sketch")
            out.append(QVariantMap{{QStringLiteral("id"), idText(f.id.value)}, {QStringLiteral("name"), qs(f.name)}});
    }
    return out;
}

QVariantList FeatureToolModel::bodies() const
{
    QVariantList out;
    doc::Document* d = liveDoc();
    if (d == nullptr)
        return out;
    for (const doc::Body& b : d->state()->bodies)
        out.append(QVariantMap{{QStringLiteral("id"), idText(b.id.value)}, {QStringLiteral("name"), qs(b.name)}});
    return out;
}

QVariantList FeatureToolModel::axes() const
{
    QVariantList out{
        QVariantMap{{QStringLiteral("key"), QStringLiteral("x")}, {QStringLiteral("title"), trf("X axis")}},
        QVariantMap{{QStringLiteral("key"), QStringLiteral("y")}, {QStringLiteral("title"), trf("Y axis")}},
        QVariantMap{{QStringLiteral("key"), QStringLiteral("z")}, {QStringLiteral("title"), trf("Z axis")}}};
    int n = 0;
    for (const auto& [id, ends] : sketchLines_) {
        ++n;
        out.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("line:") + idText(id.value)},
                               {QStringLiteral("title"), trf("Sketch line %1").arg(n)}});
    }
    return out;
}

QVariantList FeatureToolModel::planes() const
{
    QVariantList out{
        QVariantMap{{QStringLiteral("key"), QStringLiteral("xy")}, {QStringLiteral("title"), trf("XY plane")}},
        QVariantMap{{QStringLiteral("key"), QStringLiteral("xz")}, {QStringLiteral("title"), trf("XZ plane")}},
        QVariantMap{{QStringLiteral("key"), QStringLiteral("yz")}, {QStringLiteral("title"), trf("YZ plane")}}};
    doc::Document* d = liveDoc();
    if (d != nullptr) {
        for (const doc::Feature& f : d->state()->features) {
            if (f.type == "datum_plane" && (!editId_ || f.id != *editId_))
                out.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("datum:") + idText(f.id.value)},
                                       {QStringLiteral("title"), qs(f.name)}});
        }
    }
    out.append(
        QVariantMap{{QStringLiteral("key"), QStringLiteral("face")}, {QStringLiteral("title"), trf("Selected face")}});
    return out;
}

QString FeatureToolModel::endPick() const
{
    if (!sweepType(type_) || !pickSpecOf(type_, values_).any())
        return {};
    if (faceRef_.isEmpty())
        return pickSpecOf(type_, values_).vertex ? trf("Select the vertex in the view")
                                                 : trf("Select the face in the view");
    return faceRef_.value(QStringLiteral("kind")).toString() == QLatin1String("vertex") ? trf("A vertex")
                                                                                        : trf("A face");
}

QString FeatureToolModel::datumWanted() const
{
    if (!active())
        return {};
    const QString mode = values_.value(QStringLiteral("mode")).toString();
    if (type_ == QLatin1String("linear_pattern") || type_ == QLatin1String("circular_pattern") ||
        (type_ == QLatin1String("datum_plane") && mode == QLatin1String("angle")))
        return QStringLiteral("axis");
    if ((type_ == QLatin1String("datum_plane") && mode == QLatin1String("three_points")) ||
        (type_ == QLatin1String("datum_axis") && mode == QLatin1String("points")))
        return QStringLiteral("point");
    return {};
}

bool FeatureToolModel::takeDatum(const QString& key, bool point)
{
    const QString wanted = datumWanted();
    if (wanted.isEmpty() || point != (wanted == QLatin1String("point")) || !key.startsWith(QLatin1String("datum:")))
        return false;
    if (editId_ && key.mid(6) == idText(editId_->value))
        return false; // not the datum being edited
    if (!point) {
        setValue(type_ == QLatin1String("linear_pattern") ? QStringLiteral("direction") : QStringLiteral("axis"), key);
        return true;
    }
    if (datumPoints_.contains(key))
        datumPoints_.removeAll(key);
    else
        datumPoints_.append(key);
    emit picksChanged();
    schedulePreview();
    return true;
}

QVariantList FeatureToolModel::datumAxes() const
{
    QVariantList out;
    doc::Document* d = liveDoc();
    if (d == nullptr)
        return out;
    for (const doc::Feature& f : d->state()->features) {
        if (f.type == "datum_axis" && !f.suppressed && (!editId_ || f.id != *editId_))
            out.append(QVariantMap{{QStringLiteral("key"), QStringLiteral("datum:") + idText(f.id.value)},
                                   {QStringLiteral("title"), qs(f.name)}});
    }
    return out;
}

QVariantList FeatureToolModel::seeds() const
{
    QVariantList out;
    doc::Document* d = liveDoc();
    if (d == nullptr)
        return out;
    const doc::DocStatePtr state = d->state();
    std::size_t limit = insertIndex().value_or(state->features.size());
    if (editId_) {
        const std::ptrdiff_t at = featureIndex(*state, *editId_);
        if (at >= 0)
            limit = static_cast<std::size_t>(at);
    }
    for (std::size_t i = 0; i < state->features.size() && i < limit; ++i) {
        const doc::Feature& f = state->features[i];
        if (copyableFeature(f))
            out.append(QVariantMap{{QStringLiteral("id"), idText(f.id.value)}, {QStringLiteral("name"), qs(f.name)}});
    }
    return out;
}

void FeatureToolModel::updatePickFilter()
{
    if (!selection_ || !filterSaved_ ||
        !(gapType(type_) || type_ == QLatin1String("datum_plane") || sweepType(type_) || blendType(type_) ||
          type_ == QLatin1String("sweep")))
        return;
    const PickSpec spec = pickSpecOf(type_, values_);
    std::uint8_t mask = 0;
    if (spec.vertex)
        mask |= static_cast<std::uint8_t>(render::PickFilter::Vertices);
    if (spec.edge)
        mask |= static_cast<std::uint8_t>(render::PickFilter::Edges);
    if (spec.face)
        mask |= static_cast<std::uint8_t>(render::PickFilter::Faces);
    selection_->setFilterMask(mask != 0 ? mask : savedFilter_);
}

QVariantList FeatureToolModel::threadSeries() const
{
    QVariantList out;
    for (const QJsonValue& s : threadTable_) {
        const QJsonObject o = s.toObject();
        out.append(QVariantMap{{QStringLiteral("id"), o.value(QStringLiteral("id")).toString()},
                               {QStringLiteral("name"), o.value(QStringLiteral("name")).toString()}});
    }
    return out;
}

QVariantList FeatureToolModel::threadSizes() const
{
    QVariantList out;
    const QString series = values_.value(QStringLiteral("series")).toString();
    for (const QJsonValue& s : threadTable_) {
        const QJsonObject o = s.toObject();
        if (o.value(QStringLiteral("id")).toString() != series)
            continue;
        for (const QJsonValue& z : o.value(QStringLiteral("sizes")).toArray()) {
            const QJsonObject size = z.toObject();
            out.append(QVariantMap{
                {QStringLiteral("designation"), size.value(QStringLiteral("designation")).toString()},
                {QStringLiteral("tapDrill"),
                 size.value(QStringLiteral("tapDrill")).toObject().value(QStringLiteral("size")).toString()}});
        }
    }
    return out;
}

// ---------- picks ----------
int FeatureToolModel::pickCount() const
{
    if (sweepType(type_))
        return static_cast<int>(regionPicks_.size());
    if (type_ == QLatin1String("hole"))
        return static_cast<int>(pointPicks_.size());
    if (type_ == QLatin1String("rib"))
        return static_cast<int>(entityPicks_.size());
    if (blendType(type_) || edgePath(type_, values_))
        return edges_.size();
    if (datumMode(type_, values_))
        return static_cast<int>(edges_.size() + datumPoints_.size());
    if (type_ == QLatin1String("datum_plane"))
        return faceRef_.isEmpty() ? 0 : 1;
    if (gapType(type_)) {
        const PickSpec spec = pickSpecOf(type_, values_);
        if (!spec.any())
            return 0;
        return spec.single ? (faceRef_.isEmpty() ? 0 : 1) : static_cast<int>(edges_.size() + datumPoints_.size());
    }
    return 0;
}

QString FeatureToolModel::pickText() const
{
    if (sweepType(type_)) {
        if (regions_.empty())
            return trf("No closed region in the sketch");
        if (regionPicks_.empty())
            return regions_.size() == 1 ? trf("The sketch's region") : trf("All %1 regions").arg(regions_.size());
        return trf("%1 of %2 regions").arg(regionPicks_.size()).arg(regions_.size());
    }
    if (type_ == QLatin1String("hole")) {
        if (freePoints_.empty())
            return trf("No point in the sketch");
        if (pointPicks_.empty())
            return trf("Every point (%1)").arg(freePoints_.size());
        return trf("%1 of %2 points").arg(pointPicks_.size()).arg(freePoints_.size());
    }
    if (type_ == QLatin1String("rib")) {
        if (sketchLines_.empty())
            return trf("No line in the sketch");
        if (entityPicks_.isEmpty())
            return trf("Every line (%1)").arg(sketchLines_.size());
        return trf("%1 of %2 lines").arg(entityPicks_.size()).arg(sketchLines_.size());
    }
    if (blendType(type_) || edgePath(type_, values_))
        return edges_.size() == 1 ? trf("1 edge") : trf("%1 edges").arg(edges_.size());
    if (datumMode(type_, values_) || ((type_ == QLatin1String("datum_axis")) && pickSpecOf(type_, values_).vertex)) {
        int faces = 0, edges = 0, vertices = 0;
        for (const QJsonValue& v : edges_) {
            const QString kind = v.toObject().value(QStringLiteral("kind")).toString();
            faces += kind == QLatin1String("face") ? 1 : 0;
            edges += kind == QLatin1String("edge") ? 1 : 0;
            vertices += kind == QLatin1String("vertex") ? 1 : 0;
        }
        if (edges_.isEmpty() && datumPoints_.isEmpty())
            return trf("Nothing selected");
        QStringList parts;
        if (faces > 0)
            parts << (faces == 1 ? trf("1 face") : trf("%1 faces").arg(faces));
        if (edges > 0)
            parts << (edges == 1 ? trf("1 edge") : trf("%1 edges").arg(edges));
        if (vertices > 0)
            parts << (vertices == 1 ? trf("1 vertex") : trf("%1 vertices").arg(vertices));
        if (!datumPoints_.isEmpty())
            parts << (datumPoints_.size() == 1 ? trf("1 datum point")
                                               : trf("%1 datum points").arg(datumPoints_.size()));
        return parts.join(QStringLiteral(", "));
    }
    if (type_ == QLatin1String("datum_plane"))
        return faceRef_.isEmpty() ? trf("No face selected") : trf("A face");
    if (gapType(type_)) {
        const PickSpec spec = pickSpecOf(type_, values_);
        if (spec.single) {
            if (faceRef_.isEmpty())
                return spec.face && !spec.edge   ? trf("No face selected")
                       : spec.edge && !spec.face ? trf("No edge selected")
                                                 : trf("Nothing selected");
            const QString kind = faceRef_.value(QStringLiteral("kind")).toString();
            return kind == QLatin1String("edge")     ? trf("An edge")
                   : kind == QLatin1String("vertex") ? trf("A vertex")
                                                     : trf("A face");
        }
        if (spec.any())
            return edges_.size() == 1 ? trf("1 face") : trf("%1 faces").arg(edges_.size());
    }
    return {};
}

QString FeatureToolModel::pickHint() const
{
    if (sweepType(type_))
        return trf("Click regions of the sketch in the view to pick them");
    if (type_ == QLatin1String("hole"))
        return trf("Click points of the sketch in the view to pick them");
    if (type_ == QLatin1String("rib"))
        return trf("Click lines of the sketch in the view to pick them (none picked: every line)");
    if (edgePath(type_, values_))
        return trf("Click the path's edges in the view, end to end (Shift adds, Ctrl toggles)");
    if (type_ == QLatin1String("fillet") && values_.value(QStringLiteral("mode")).toString() == QLatin1String("faces"))
        return trf("Click a face, then Shift-click the faces it meets: the edges between them are rounded");
    if (blendType(type_))
        return editing() ? trf("The feature's edges are picked in the model before it: Ctrl-click takes one off, "
                               "Shift-click adds one")
                         : trf("Click edges in the view (Shift adds, Ctrl toggles)");
    if (type_ == QLatin1String("datum_plane")) {
        const QString mode = values_.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("angle"))
            return trf("Select the base face and the edge to turn about in the view, as the lists ask");
        if (mode == QLatin1String("three_points"))
            return trf("Click three vertices in the view (Shift adds)");
        if (mode == QLatin1String("mid_plane"))
            return trf("Select the planar faces in the view (Shift adds)");
        if (mode == QLatin1String("tangent"))
            return trf("Select a cylindrical face in the view");
        return trf("Select a planar face in the view");
    }
    if (type_ == QLatin1String("datum_axis")) {
        const QString mode = values_.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("edge"))
            return trf("Select a straight or round edge in the view");
        if (mode == QLatin1String("face"))
            return trf("Select a cylindrical or conical face in the view");
        return trf("Click two vertices or datum points in the view (Shift adds)");
    }
    if (type_ == QLatin1String("datum_point")) {
        const QString mode = values_.value(QStringLiteral("mode")).toString();
        if (mode == QLatin1String("vertex"))
            return trf("Select a vertex in the view");
        if (mode == QLatin1String("center"))
            return trf("Select a circle or an arc in the view");
        return trf("Select an edge in the view");
    }
    if (type_ == QLatin1String("mirror") || type_ == QLatin1String("split_body"))
        return trf("Select a planar face in the view");
    if (type_ == QLatin1String("linear_pattern"))
        return trf("Select a straight edge in the view: the pattern runs along it");
    if (type_ == QLatin1String("circular_pattern"))
        return trf("Select a straight or round edge, or a cylindrical face, in the view: the axis");
    if (type_ == QLatin1String("shell"))
        return trf("Click the faces to remove in the view (Shift adds, Ctrl toggles)");
    if (type_ == QLatin1String("draft"))
        return trf("Click the faces to draft in the view (Shift adds, Ctrl toggles)");
    return {};
}

bool FeatureToolModel::pickAt(qreal x, qreal y)
{
    if (!active() || !view_)
        return false;
    if (sweepType(type_)) {
        if (!plane_)
            return false;
        const auto ray = rayAt(QPointF(x, y));
        if (!ray)
            return false;
        const auto hit = nav::rayPlane(*ray, plane_->origin, plane_->normal);
        if (!hit)
            return false;
        const Vec2 q = planeOf(*plane_, *hit);
        const api::feature_edit::Region* best = nullptr;
        for (const api::feature_edit::Region& r : regions_) {
            if (!insidePolygon(r.outer, q))
                continue;
            if (std::any_of(r.holes.begin(), r.holes.end(), [&](const auto& h) { return insidePolygon(h, q); }))
                continue;
            if (best == nullptr || r.area < best->area)
                best = &r;
        }
        if (best == nullptr)
            return false;
        auto it = std::find(regionPicks_.begin(), regionPicks_.end(), best->entities);
        if (it != regionPicks_.end())
            regionPicks_.erase(it);
        else
            regionPicks_.push_back(best->entities);
    } else if (type_ == QLatin1String("rib")) {
        // The sketch line nearest the click, within 8 pixels, is picked or unpicked.
        if (!plane_)
            return false;
        double bestD = 8;
        std::optional<SketchEntId> best;
        for (const auto& [id, ends] : sketchLines_) {
            const auto a = toView(worldOf(*plane_, ends.first));
            const auto b = toView(worldOf(*plane_, ends.second));
            if (!a || !b)
                continue;
            const QPointF ab = *b - *a;
            const double len2 = QPointF::dotProduct(ab, ab);
            const double t = len2 > 0 ? std::clamp(QPointF::dotProduct(QPointF(x, y) - *a, ab) / len2, 0.0, 1.0) : 0.0;
            const QPointF q = *a + ab * t;
            const double dd = std::hypot(q.x() - x, q.y() - y);
            if (dd <= bestD) {
                bestD = dd;
                best = id;
            }
        }
        if (!best)
            return false;
        const QString key = idText(best->value);
        bool removed = false;
        for (qsizetype i = 0; i < entityPicks_.size(); ++i) {
            if (entityPicks_.at(i).toString() == key) {
                entityPicks_.removeAt(i);
                removed = true;
                break;
            }
        }
        if (!removed)
            entityPicks_.append(key);
    } else if (type_ == QLatin1String("hole")) {
        if (!plane_)
            return false;
        const double tol = 10;
        const std::pair<SketchEntId, Vec2>* best = nullptr;
        double bestD = tol;
        for (const auto& fp : freePoints_) {
            const auto v = toView(worldOf(*plane_, fp.second));
            if (!v)
                continue;
            const double dd = std::hypot(v->x() - x, v->y() - y);
            if (dd <= bestD) {
                bestD = dd;
                best = &fp;
            }
        }
        if (best == nullptr)
            return false;
        auto it = std::find(pointPicks_.begin(), pointPicks_.end(), best->first);
        if (it != pointPicks_.end())
            pointPicks_.erase(it);
        else
            pointPicks_.push_back(best->first);
    } else {
        return false;
    }
    emit picksChanged();
    updateHighlights();
    updateHandles();
    schedulePreview();
    return true;
}

bool FeatureToolModel::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == view_ && active()) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* m = static_cast<QMouseEvent*>(event);
            pressed_ = m->button() == Qt::LeftButton;
            pressAt_ = m->position();
        } else if (event->type() == QEvent::MouseButtonRelease && pressed_) {
            auto* m = static_cast<QMouseEvent*>(event);
            pressed_ = false;
            const QPointF d = m->position() - pressAt_;
            if (m->button() == Qt::LeftButton && std::hypot(d.x(), d.y()) < 4)
                pickAt(m->position().x(), m->position().y());
        }
    }
    return QObject::eventFilter(watched, event);
}

// What is picked, drawn in the view: the picked regions (all, when none is picked) and the hole points.
void FeatureToolModel::updateHighlights()
{
    lines_->clear();
    if (!active() || !plane_)
        return;
    if (sweepType(type_)) {
        std::vector<Vec3> segs;
        for (const api::feature_edit::Region& r : regions_) {
            const bool picked = regionPicks_.empty() ||
                                std::find(regionPicks_.begin(), regionPicks_.end(), r.entities) != regionPicks_.end();
            if (!picked)
                continue;
            auto loop = [&](const std::vector<Vec2>& poly) {
                std::vector<Vec3> w;
                for (const Vec2& p : poly)
                    w.push_back(worldOf(*plane_, p));
                if (!w.empty())
                    w.push_back(w.front());
                appendPolyline(segs, w);
            };
            loop(r.outer);
            for (const auto& h : r.holes)
                loop(h);
        }
        lines_->set(QStringLiteral("regions"), std::move(segs), render::Token::Accent, 2.5f);
    } else if (type_ == QLatin1String("hole")) {
        std::vector<Vec3> segs;
        // A small cross (about 6 pixels) at every drill point (picked, or all).
        for (const auto& fp : freePoints_) {
            double size = 1.0;
            const Vec3 at = worldOf(*plane_, fp.second);
            const auto pa = toView(at);
            const auto pb = toView(add3(at, plane_->xDir));
            if (pa && pb) {
                const double px = std::hypot(pa->x() - pb->x(), pa->y() - pb->y());
                if (px > 1e-6)
                    size = 6.0 / px;
            }
            const bool picked =
                pointPicks_.empty() || std::find(pointPicks_.begin(), pointPicks_.end(), fp.first) != pointPicks_.end();
            if (!picked)
                continue;
            const Vec2 c = fp.second;
            for (const auto& [a, b] : {std::pair<Vec2, Vec2>{{c.x - size, c.y - size}, {c.x + size, c.y + size}},
                                       std::pair<Vec2, Vec2>{{c.x - size, c.y + size}, {c.x + size, c.y - size}}}) {
                segs.push_back(worldOf(*plane_, a));
                segs.push_back(worldOf(*plane_, b));
            }
        }
        lines_->set(QStringLiteral("points"), std::move(segs), render::Token::Accent, 2.5f);
    } else if (type_ == QLatin1String("rib")) {
        // The lines that grow into ribs: those picked, or every one.
        std::vector<Vec3> segs;
        for (const auto& [id, ends] : sketchLines_) {
            const QString key = idText(id.value);
            if (!entityPicks_.isEmpty() && std::none_of(entityPicks_.begin(), entityPicks_.end(),
                                                        [&](const QJsonValue& v) { return v.toString() == key; }))
                continue;
            segs.push_back(worldOf(*plane_, ends.first));
            segs.push_back(worldOf(*plane_, ends.second));
        }
        lines_->set(QStringLiteral("ribLines"), std::move(segs), render::Token::Accent, 2.5f);
    }
}

// ---------- view and handles ----------
QObject* FeatureToolModel::view() const
{
    return view_;
}

void FeatureToolModel::setView(QObject* view)
{
    auto* item = qobject_cast<ViewportItem*>(view);
    if (item == view_)
        return;
    for (const auto& c : viewConnections_)
        disconnect(c);
    viewConnections_.clear();
    if (view_)
        view_->removeEventFilter(this);
    view_ = item;
    if (view_) {
        view_->installEventFilter(this);
        viewConnections_ << connect(view_, &ViewportItem::cameraChanged, this, [this] {
            if (active())
                emit handlesChanged();
        });
        viewConnections_ << connect(view_, &QQuickItem::widthChanged, this, [this] {
            if (active())
                emit handlesChanged();
        });
        viewConnections_ << connect(view_, &QQuickItem::heightChanged, this, [this] {
            if (active())
                emit handlesChanged();
        });
    }
    emit viewChanged();
}

std::optional<QPointF> FeatureToolModel::toView(Vec3 world) const
{
    if (!view_)
        return std::nullopt;
    return nav::project(view_->camera(), world, view_->width(), view_->height());
}

std::optional<render::Ray> FeatureToolModel::rayAt(QPointF viewPos) const
{
    if (!view_ || view_->width() <= 0 || view_->height() <= 0)
        return std::nullopt;
    return render::cameraRay(view_->camera(), viewPos.x(), viewPos.y(), static_cast<int>(view_->width()),
                             static_cast<int>(view_->height()));
}

void FeatureToolModel::updateHandles()
{
    emit handlesChanged();
}

// The handle's base point and direction (unit) in the world; the handle's tip is base + dir * value.
std::optional<Vec3> FeatureToolModel::handleBase(const QString& key, Vec3* dir) const
{
    if (!active())
        return std::nullopt;
    if (type_ == QLatin1String("extrude") && key == QLatin1String("distance")) {
        if (!plane_ || regions_.empty() ||
            values_.value(QStringLiteral("extent")).toString() != QLatin1String("distance"))
            return std::nullopt; // through all and the "up to" extents have no length to drag
        // The centre of the picked regions' outlines (all regions when none is picked).
        Vec2 c{0, 0};
        int n = 0;
        for (const api::feature_edit::Region& r : regions_) {
            if (!regionPicks_.empty() &&
                std::find(regionPicks_.begin(), regionPicks_.end(), r.entities) == regionPicks_.end())
                continue;
            for (const Vec2& p : r.outer) {
                c.x += p.x;
                c.y += p.y;
                ++n;
            }
        }
        if (n == 0)
            return std::nullopt;
        c = {c.x / n, c.y / n};
        const bool flip = values_.value(QStringLiteral("flip")).toBool();
        *dir = mul(plane_->normal, flip ? -1.0 : 1.0);
        Vec3 base = worldOf(*plane_, c);
        if (values_.value(QStringLiteral("symmetric")).toBool()) {
            const double d = numberOf(QStringLiteral("distance"), false).value_or(0);
            base = sub(base, mul(*dir, std::abs(d) / 2));
        }
        return base;
    }
    if (type_ == QLatin1String("hole") && key == QLatin1String("depth")) {
        if (!plane_ || freePoints_.empty() || values_.value(QStringLiteral("end")).toString() != QLatin1String("blind"))
            return std::nullopt;
        Vec2 c = freePoints_.front().second;
        if (!pointPicks_.empty()) {
            for (const auto& fp : freePoints_) {
                if (fp.first == pointPicks_.front())
                    c = fp.second;
            }
        }
        const bool flip = values_.value(QStringLiteral("flip")).toBool();
        *dir = mul(plane_->normal, flip ? 1.0 : -1.0);
        return worldOf(*plane_, c);
    }
    if (blendType(type_) && (key == QLatin1String("radius") || key == QLatin1String("distance"))) {
        if (edgePoints_.empty() || !scene_)
            return std::nullopt;
        const Vec3 at = edgePoints_.front();
        // Towards the middle of the body: the side the blend takes material from.
        std::optional<Box3> box;
        if (selection_ && !selection_->entries().empty()) {
            const SelectionEntry& e = selection_->entries().front();
            const render::PickHit hit{scene_->itemForBody(e.body), kernel::SubKind::Solid, 0, {}, 0};
            box = scene_->boundsOf(std::span<const render::PickHit>(&hit, 1));
        }
        Vec3 centre =
            box ? Vec3{(box->min.x + box->max.x) / 2, (box->min.y + box->max.y) / 2, (box->min.z + box->max.z) / 2}
                : Vec3{0, 0, 0};
        Vec3 d = unit(sub(centre, at));
        if (length(d) < 0.5)
            d = {0, 0, -1};
        *dir = d;
        return at;
    }
    return std::nullopt;
}

QVariantList FeatureToolModel::handles() const
{
    QVariantList out;
    if (!active() || !view_)
        return out;
    const auto add = [&](const QString& key, const QString& kind, Vec3 base, Vec3 tip) {
        const auto b = toView(base);
        const auto t = toView(tip);
        if (!b || !t)
            return;
        out.append(QVariantMap{{QStringLiteral("key"), key},
                               {QStringLiteral("kind"), kind},
                               {QStringLiteral("x"), b->x()},
                               {QStringLiteral("y"), b->y()},
                               {QStringLiteral("tipX"), t->x()},
                               {QStringLiteral("tipY"), t->y()}});
    };
    Vec3 dir{};
    if (type_ == QLatin1String("extrude")) {
        if (const auto base = handleBase(QStringLiteral("distance"), &dir)) {
            const double d = std::abs(numberOf(QStringLiteral("distance"), false).value_or(0));
            add(QStringLiteral("distance"), QStringLiteral("arrow"), *base, add3(*base, mul(dir, d)));
        }
    } else if (type_ == QLatin1String("hole")) {
        if (const auto base = handleBase(QStringLiteral("depth"), &dir)) {
            const double d = std::abs(numberOf(QStringLiteral("depth"), false).value_or(0));
            add(QStringLiteral("depth"), QStringLiteral("arrow"), *base, add3(*base, mul(dir, d)));
        }
    } else if (blendType(type_)) {
        const QString key = type_ == QLatin1String("fillet") ? QStringLiteral("radius") : QStringLiteral("distance");
        if (const auto base = handleBase(key, &dir)) {
            const double r = std::abs(numberOf(key, false).value_or(0));
            add(key, QStringLiteral("radius"), *base, add3(*base, mul(dir, r)));
        }
    } else if (type_ == QLatin1String("revolve") && plane_ && !regions_.empty()) {
        // Axis, the regions' centre, and that centre turned by the angle.
        Vec3 axisOrigin{0, 0, 0}, axisDir{1, 0, 0};
        const QString axis = values_.value(QStringLiteral("axis")).toString();
        if (axis == QLatin1String("y"))
            axisDir = {0, 1, 0};
        else if (axis == QLatin1String("z"))
            axisDir = {0, 0, 1};
        else if (axis.startsWith(QLatin1String("line:"))) {
            for (const auto& [id, ends] : sketchLines_) {
                if (idText(id.value) == axis.mid(5)) {
                    axisOrigin = worldOf(*plane_, ends.first);
                    axisDir = unit(sub(worldOf(*plane_, ends.second), axisOrigin));
                }
            }
        }
        Vec2 c{0, 0};
        int n = 0;
        for (const auto& r : regions_) {
            for (const Vec2& p : r.outer) {
                c.x += p.x;
                c.y += p.y;
                ++n;
            }
        }
        if (n > 0 && length(axisDir) > 0.5) {
            const Vec3 R = worldOf(*plane_, Vec2{c.x / n, c.y / n});
            const Vec3 centre = add3(axisOrigin, mul(axisDir, dot(sub(R, axisOrigin), axisDir)));
            const Vec3 radial = sub(R, centre);
            double angle = numberOf(QStringLiteral("angle"), true).value_or(2 * kPi);
            if (values_.value(QStringLiteral("flip")).toBool())
                angle = -angle;
            const Vec3 tip = add3(centre, rotate(radial, axisDir, angle));
            add(QStringLiteral("angle"), QStringLiteral("angle"), centre, tip);
        }
    }
    return out;
}

void FeatureToolModel::dragHandle(const QString& key, qreal x, qreal y, bool finished, bool fine)
{
    if (!active())
        return;
    const auto ray = rayAt(QPointF(x, y));
    if (ray) {
        Vec3 dir{};
        if (key == QLatin1String("angle") && type_ == QLatin1String("revolve")) {
            // The angle about the axis from the regions' centre to where the pointer meets the turning plane.
            Vec3 axisOrigin{0, 0, 0}, axisDir{1, 0, 0};
            const QString axis = values_.value(QStringLiteral("axis")).toString();
            if (axis == QLatin1String("y"))
                axisDir = {0, 1, 0};
            else if (axis == QLatin1String("z"))
                axisDir = {0, 0, 1};
            else if (axis.startsWith(QLatin1String("line:")) && plane_) {
                for (const auto& [id, ends] : sketchLines_) {
                    if (idText(id.value) == axis.mid(5)) {
                        axisOrigin = worldOf(*plane_, ends.first);
                        axisDir = unit(sub(worldOf(*plane_, ends.second), axisOrigin));
                    }
                }
            }
            if (plane_ && !regions_.empty()) {
                Vec2 c{0, 0};
                int n = 0;
                for (const auto& r : regions_) {
                    for (const Vec2& p : r.outer) {
                        c.x += p.x;
                        c.y += p.y;
                        ++n;
                    }
                }
                const Vec3 R = worldOf(*plane_, Vec2{c.x / std::max(n, 1), c.y / std::max(n, 1)});
                const Vec3 centre = add3(axisOrigin, mul(axisDir, dot(sub(R, axisOrigin), axisDir)));
                const Vec3 radial = sub(R, centre);
                if (const auto hit = nav::rayPlane(*ray, centre, axisDir)) {
                    const Vec3 w = sub(*hit, centre);
                    double a = std::atan2(dot(cross(radial, w), axisDir), dot(radial, w));
                    if (values_.value(QStringLiteral("flip")).toBool())
                        a = -a;
                    if (a <= 0)
                        a += 2 * kPi;
                    values_[QStringLiteral("angle")] =
                        QLocale::c().toString(a * 180 / kPi, 'f', 1) + QStringLiteral(" deg");
                }
            }
        } else if (const auto base = handleBase(key, &dir)) {
            if (const auto t = closestOnLine(*base, dir, *ray)) {
                const double v = std::max(*t, 0.001); // symmetric extrude: the base is moved back, the pointer
                                                      // gives the whole length all the same
                const bool snapped = (key == QLatin1String("distance") && type_ == QLatin1String("extrude")) ||
                                     (key == QLatin1String("depth") && type_ == QLatin1String("hole"));
                if (snapped) {
                    // As Push/Pull's arrow: whole steps of 0.1 mm or 0.005 in (a tenth with Shift), never 0.
                    const bool inch = units_ && units_->system() == UnitSystem::Inch;
                    values_[key] = directedit::lengthText(directedit::snapLength(v, inch, fine), inch, fine);
                } else {
                    values_[key] = lengthText(v);
                }
            }
        }
        dragKey_ = finished ? QString() : key;
        emit valuesChanged();
        emit handlesChanged();
        schedulePreview();
    }
    if (finished) {
        dragKey_.clear();
        emit handlesChanged();
    }
}

} // namespace ray::ui
