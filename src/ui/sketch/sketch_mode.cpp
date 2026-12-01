#include "sketch_mode.h"

#include "sketch_pattern.h"
#include "sketch_text.h"

#include "../app_context.h"
#include "../files.h"
#include "../model/feature_tree.h"
#include "../palette_commands.h"
#include "../scene_controller.h"
#include "../selection_model.h"
#include "../session.h"
#include "../settings.h"
#include "../theme_object.h"
#include "../ui_commands.h"
#include "../units.h"
#include "../viewport_item.h"
#include "../viewport_navigation.h"

#include <ray_api/sketch_edit.h>
#include <ray_render/viewport.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QFileInfo>
#include <QtCore/QVariantMap>
#include <QtGui/QKeyEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ray::ui {

namespace su = sketchui;

namespace {
// T-092: the sketch mode (SketchModel runs these; feature.sketch.add from the palette goes there too). The tool keys
// work while a sketch is edited; Shift+S starts one from the model.
// clang-format off
constexpr UiCommand kSketchCommands[] = {
    {"sketch.mode.new", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Starts a new sketch on a plane or a planar face"), "Shift+S", CommandContext::Model, "feature.sketch.add"},
    {"sketch.mode.finish", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Finish Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Leaves the sketch being edited (every step is saved already)"), "Ctrl+Return", CommandContext::Sketch, ""},
    {"sketch.tool.select", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Select in Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Selects and drags sketch points and curves"), "", CommandContext::Sketch, ""},
    {"sketch.tool.point", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Point"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Places sketch points, such as hole positions; snaps to curves, midpoints and alignments"), "P", CommandContext::Sketch, ""},
    {"sketch.tool.line", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Line"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws connected lines; type a length and angle"), "L", CommandContext::Sketch, ""},
    {"sketch.tool.rectangle", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Rectangle"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a rectangle from two corners"), "R", CommandContext::Sketch, ""},
    {"sketch.tool.circle", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Circle"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a circle from its centre and a point or a diameter"), "C", CommandContext::Sketch, ""},
    {"sketch.tool.arc3", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Three-Point Arc"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws an arc through its start, its end and a point on it"), "A", CommandContext::Sketch, ""},
    {"sketch.tool.arcCenter", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Centre Arc"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws an arc from its centre, start and end"), "Shift+A", CommandContext::Sketch, ""},
    {"sketch.tool.arcTangent", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Tangent Arc"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws an arc that continues a line or arc smoothly"), "Shift+T", CommandContext::Sketch, ""},
    {"sketch.tool.slot", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Slot"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a straight slot from its two centres and width"), "S", CommandContext::Sketch, ""},
    {"sketch.tool.spline", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Spline"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a smooth curve through control points"), "B", CommandContext::Sketch, ""},
    {"sketch.tool.construction", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Construction Geometry"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Toggles construction for the selection, or for what is drawn next"), "X", CommandContext::Sketch, "sketch.construction"},
    {"sketch.tool.trim", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Trim"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Removes the piece of a curve between crossings"), "T", CommandContext::Sketch, "sketch.trim"},
    {"sketch.tool.extend", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Extend"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Grows a line or arc to the next curve"), "Shift+E", CommandContext::Sketch, "sketch.extend"},
    {"sketch.tool.offset", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Offset"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Copies a chain of curves at a distance"), "O", CommandContext::Sketch, "sketch.offset"},
    {"sketch.file.importDxf", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Import DXF"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Reads a DXF drawing into the sketch being edited, or into a new sketch on the XY plane"), "", CommandContext::Global, ""},
    {"sketch.file.exportDxf", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Export DXF"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Writes the sketch being edited, or the selected sketch, as a DXF drawing"), "", CommandContext::Global, ""},
    {"sketch.tool.polygon", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Polygon"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a regular polygon from its centre and a corner or the middle of a side"), "", CommandContext::Sketch, ""},
    {"sketch.tool.mirror", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch Mirror"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Mirrors the selection about the X or Y axis or a construction line, kept symmetric"), "", CommandContext::Sketch, ""},
    {"sketch.tool.linearPattern", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch Linear Pattern"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Copies the selection in a row at a spacing you can dimension later"), "", CommandContext::Sketch, ""},
    {"sketch.tool.circularPattern", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch Circular Pattern"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Copies the selection round a centre, such as a bolt circle of points"), "", CommandContext::Sketch, ""},
    {"sketch.tool.project", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Project Model Geometry"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Brings model edges, faces (their edges) or vertices into the sketch; they follow the model"), "", CommandContext::Sketch, ""},
    {"sketch.tool.fillet", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch Fillet"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Rounds the corner of two lines"), "Shift+C", CommandContext::Sketch, "sketch.fillet"},
    {"sketch.tool.chamfer", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch Chamfer"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Cuts the corner of two lines with a straight line, at one distance or two"), "", CommandContext::Sketch, "sketch.chamfer"},
    {"sketch.tool.slotCenter", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Centre-Point Slot"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a straight slot from its centre, one end centre and width"), "", CommandContext::Sketch, ""},
    {"sketch.tool.slotArc", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Arc Slot"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a curved slot along an arc from its centre, start and end, then the width"), "", CommandContext::Sketch, ""},
    {"sketch.tool.text", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch Text"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Writes text in a system font as sketch lines and curves (fixed geometry, for engraving or cutting)"), "", CommandContext::Sketch, ""},
    {"sketch.edit.copy", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Copy Sketch Entities"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Copies the selected sketch geometry and the constraints among it (Ctrl+C in a sketch)"), "", CommandContext::Sketch, ""},
    {"sketch.edit.paste", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Paste Sketch Entities"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Pastes copied sketch geometry into the sketch being edited, from this or another document (Ctrl+V in a sketch)"), "", CommandContext::Sketch, ""},
    {"sketch.tool.ellipse", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Ellipse"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Sketch"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws an ellipse from its centre, the end of its major axis and its minor radius"), "", CommandContext::Sketch, ""},
};
// clang-format on

} // namespace

std::span<const UiCommand> sketchUiCommands()
{
    return kSketchCommands;
}

namespace {

constexpr const char* kTrContext = "ray::ui::SketchModel";

QString trs(const char* text)
{
    return QCoreApplication::translate(kTrContext, text);
}

QString qs(const std::string& s)
{
    return QString::fromStdString(s);
}

std::string_view sv(const QByteArray& b)
{
    return {b.constData(), static_cast<std::size_t>(b.size())};
}

Vec3 v3add(Vec3 a, Vec3 b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 v3sub(Vec3 a, Vec3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 v3mul(Vec3 a, double s)
{
    return {a.x * s, a.y * s, a.z * s};
}
double v3dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 v3cross(Vec3 a, Vec3 b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double v3len(Vec3 a)
{
    return std::sqrt(v3dot(a, a));
}

Vec3 yDirOf(const kernel::Plane& p)
{
    return v3cross(p.normal, p.xDir);
}

Vec3 worldOf(const kernel::Plane& p, Vec2 uv)
{
    return v3add(p.origin, v3add(v3mul(p.xDir, uv.x), v3mul(yDirOf(p), uv.y)));
}

std::string principalJson(const QString& key)
{
    return "{\"principal\":\"" + key.toStdString() + "\"}";
}

bool isPrintable(const QKeyEvent* e)
{
    const QString t = e->text();
    if (t.isEmpty())
        return false;
    const QChar c = t.at(0);
    return c.isPrint() && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
}

bool startsNumber(const QKeyEvent* e)
{
    const QString t = e->text();
    if (t.isEmpty() || (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)))
        return false;
    const QChar c = t.at(0);
    return c.isDigit() || c == QLatin1Char('.') || c == QLatin1Char('-') || c == QLatin1Char(',');
}

} // namespace

SketchModel::SketchModel(SceneController* scene, SelectionModel* selection, Session* session, AppContext* context,
                         QObject* parent)
    : QObject(parent), scene_(scene), selection_(selection), session_(session), context_(context)
{
    if (session_) {
        connect(session_, &Session::documentChanged, this, [this] {
            if (!session_)
                return;
            const std::string id = session_->documentId().toStdString();
            if (active_ && id != docId_)
                leave();
            if (placing_ && id.empty()) {
                placing_ = false;
                emit placingChanged();
            }
        });
    }
    if (selection_) {
        connect(selection_, &SelectionModel::changed, this, [this] {
            if (placing_)
                emit placingChanged(); // the "selected face" entry
        });
    }
}

SketchModel::~SketchModel()
{
    if (commands_) {
        for (const char* prefix : {"sketch.tool.", "sketch.mode.", "sketch.file.", "sketch.edit.", "feature.sketch.add",
                                   "view.toggleSketchGrid"})
            commands_->setUiHandler(QString::fromLatin1(prefix), {});
        commands_->setContextProbe({});
    }
    if (files_)
        files_->setSketchHooks({}, {});
    drag_.reset();
    unsubscribe();
}

SketchModel* SketchModel::create(QQmlEngine* qml, QJSEngine*)
{
    SceneController* scene = nullptr;
    SelectionModel* selection = nullptr;
    Session* session = nullptr;
    AppContext* context = nullptr;
    CommandCatalog* commands = nullptr;
    UnitsObject* units = nullptr;
    ThemeObject* theme = nullptr;
    SettingsObject* settings = nullptr;
    Files* files = nullptr;
    if (qml != nullptr) {
        const QString uri = QStringLiteral("RayCad.Ui");
        scene = qml->singletonInstance<SceneController*>(uri, QStringLiteral("Scene"));
        selection = qml->singletonInstance<SelectionModel*>(uri, QStringLiteral("Selection"));
        session = qml->singletonInstance<Session*>(uri, QStringLiteral("Session"));
        context = qml->singletonInstance<AppContext*>(uri, QStringLiteral("AppContext"));
        commands = qml->singletonInstance<CommandCatalog*>(uri, QStringLiteral("Commands"));
        units = qml->singletonInstance<UnitsObject*>(uri, QStringLiteral("Units"));
        theme = qml->singletonInstance<ThemeObject*>(uri, QStringLiteral("Theme"));
        settings = qml->singletonInstance<SettingsObject*>(uri, QStringLiteral("AppSettings"));
        files = qml->singletonInstance<Files*>(uri, QStringLiteral("Files"));
    }
    auto* model = new SketchModel(scene, selection, session, context);
    model->setCommands(commands);
    model->setUnits(units);
    model->setTheme(theme);
    model->setSettings(settings);
    model->setFiles(files, qml);
    return model; // owned by the engine
}

void SketchModel::setFiles(Files* files, QQmlEngine* engine)
{
    if (files_)
        files_->setSketchHooks({}, {});
    files_ = files;
    engine_qml_ = engine;
    if (!files_)
        return;
    QPointer<SketchModel> self(this);
    files_->setSketchHooks([self](const QString& path) { return self && self->importDxf(path); },
                           [self]() { return self ? self->sketchToExport() : std::nullopt; });
}

bool SketchModel::importDxf(const QString& path)
{
    if (!active_)
        return false;
    api::OpenDocument* od = document();
    const UnitSystem unit = od != nullptr ? od->document->state()->settings.units : UnitSystem::Metric;
    auto read = api::sketch_edit::readDxf(path.toStdString(), unit, true);
    if (!read) {
        if (context_)
            context_->showMessage(
                trs("Could not read %1: %2").arg(QFileInfo(path).fileName(), qs(read.error().message)), true);
        return true;
    }
    if (read->sketch.entities.empty()) {
        if (context_)
            context_->showMessage(
                trs("%1 holds no lines, arcs, circles or splines RayCAD can read").arg(QFileInfo(path).fileName()),
                true);
        return true;
    }
    su::Action add;
    add.kind = su::Action::Kind::Add;
    add.batch.entities = std::move(read->sketch.entities);
    add.batch.constraints = std::move(read->sketch.constraints);
    add.label = "Import " + QFileInfo(path).fileName().toStdString();
    apply(add);
    if (context_) {
        QString text = trs("Imported %1").arg(QFileInfo(path).fileName());
        if (!read->warnings.empty())
            text += QStringLiteral(" (") + qs(read->warnings.front()) +
                    (read->warnings.size() > 1 ? trs("; %1 more notes in the log").arg(read->warnings.size() - 1)
                                               : QString()) +
                    QStringLiteral(")");
        for (const std::string& w : read->warnings)
            ray::log(LogLevel::Warn, "ui", QFileInfo(path).fileName().toStdString() + ": " + w);
        context_->showMessage(text, !read->warnings.empty());
    }
    return true;
}

std::optional<FeatureId> SketchModel::sketchToExport() const
{
    if (active_ && !pending_)
        return feature_;
    if (active_)
        return std::nullopt; // a new sketch with nothing in it yet
    auto* tree = engine_qml_ ? engine_qml_->singletonInstance<FeatureTreeModel*>(QStringLiteral("RayCad.Ui"),
                                                                                 QStringLiteral("FeatureTree"))
                             : nullptr;
    api::OpenDocument* od = document();
    if (tree == nullptr || od == nullptr)
        return std::nullopt;
    const std::optional<FeatureId> id = tree->featureAt(tree->currentIndex());
    if (!id)
        return std::nullopt;
    for (const doc::Feature& f : od->document->state()->features) {
        if (f.id == *id && f.type == "sketch")
            return id;
    }
    return std::nullopt;
}

void SketchModel::setUnits(UnitsObject* units)
{
    units_ = units;
}

void SketchModel::setTheme(ThemeObject* theme)
{
    theme_ = theme;
}

void SketchModel::setSettings(SettingsObject* settings)
{
    if (settings_)
        disconnect(settings_, nullptr, this, nullptr);
    settings_ = settings;
    if (settings_) // the grid's setting: redrawn only when a setting changes
        connect(settings_, &SettingsObject::changed, this, [this] {
            if (gridOn() != gridDrawn_)
                updateOverlay();
        });
}

bool SketchModel::gridOn() const
{
    return settings_ && settings_->value(QStringLiteral("view.sketchGrid")).toBool();
}

bool SketchModel::gridSnapOn() const
{
    return settings_ && settings_->value(QStringLiteral("view.sketchGridSnap")).toBool();
}

std::optional<su::GridSpacing> SketchModel::gridNow() const
{
    if (!view_)
        return std::nullopt;
    const double w = view_->width(), h = view_->height();
    const auto a = toPlane(QPointF(w / 2, h / 2)), b = toPlane(QPointF(w / 2 + 1, h / 2));
    if (!a || !b)
        return std::nullopt;
    return su::gridSpacing(su::distance(*a, *b), units_ && units_->system() == UnitSystem::Inch ? 25.4 : 1.0);
}

void SketchModel::hoverTool(Vec2 uv, double tol, bool snapping)
{
    // Snap to Grid: the step of the grid drawn now (whether the grid is shown or not).
    const auto g = gridSnapOn() ? gridNow() : std::nullopt;
    engine_.setGrid(g ? std::optional<double>(g->minor) : std::nullopt);
    engine_.hover(display_, uv, tol, snapping);
}

Vec2 SketchModel::dragTarget(Vec2 target, Qt::KeyboardModifiers mods) const
{
    // A point dragged with Snap to Grid goes to grid crossings (Alt: as the pointer is); a curve dragged by its
    // middle follows the pointer.
    if (!gridSnapOn() || (mods & Qt::AltModifier) || dragTempPoint_)
        return target;
    const auto g = gridNow();
    return g ? su::nearestGridPoint(target, g->minor) : target;
}

void SketchModel::setCommands(CommandCatalog* commands)
{
    commands_ = commands;
    if (!commands_)
        return;
    QPointer<SketchModel> self(this);
    const CommandCatalog::UiHandler handler{[self](const QString& id) {
                                                return self ? self->commandReason(id)
                                                            : trs("The sketch tools are not available");
                                            },
                                            [self](const QString& id) { return self && self->runCommand(id); }};
    for (const char* prefix : {"sketch.tool.", "sketch.mode.", "sketch.file.", "sketch.edit.", "feature.sketch.add",
                               "view.toggleSketchGrid"})
        commands_->setUiHandler(QString::fromLatin1(prefix), handler);
    // Which shortcuts work: the sketch tools' while a sketch is edited, the model tools' otherwise (ui_commands.h).
    commands_->setContextProbe(
        [self] { return self && self->active() ? CommandContext::Sketch : CommandContext::Model; });
}

// ---------- document access ----------
api::IApp* SketchModel::app() const
{
    return context_ ? context_->app() : nullptr;
}

api::OpenDocument* SketchModel::document() const
{
    api::IApp* a = app();
    if (a == nullptr)
        return nullptr;
    return docId_.empty() ? a->active() : a->findDocument(docId_);
}

doc::Document* SketchModel::liveDoc() const
{
    api::IApp* a = app();
    if (a == nullptr || docId_.empty() || doc_ == nullptr)
        return nullptr;
    api::OpenDocument* od = a->findDocument(docId_);
    return od != nullptr && od->document.get() == doc_ ? doc_ : nullptr;
}

void SketchModel::subscribe()
{
    unsubscribe();
    api::IApp* a = app();
    api::OpenDocument* od = a != nullptr ? a->active() : nullptr;
    if (od == nullptr || !od->document)
        return;
    docId_ = od->id;
    doc_ = od->document.get();
    const std::uint64_t generation = ++docGeneration_;
    QPointer<SketchModel> self(this);
    docListener_ = doc_->subscribe([self, generation](doc::DocStatePtr, doc::BuildResultPtr) {
        if (self && self->docGeneration_ == generation)
            self->syncFromDocument();
    });
}

void SketchModel::unsubscribe()
{
    if (doc::Document* d = liveDoc(); d != nullptr && docListener_ != 0)
        d->unsubscribe(docListener_);
    doc_ = nullptr;
    docListener_ = 0;
    docId_.clear();
    ++docGeneration_;
}

void SketchModel::syncFromDocument()
{
    if (!active_ || inFlight_ > 0 || dragging_)
        return;
    doc::Document* d = liveDoc();
    if (d == nullptr) {
        leave();
        return;
    }
    const doc::DocStatePtr state = d->state();
    auto model = api::sketch_edit::modelOf(*state, feature_);
    if (model) {
        pending_ = false;
        setModel(std::move(*model));
        return;
    }
    if (created_) {
        // The step that made the feature was undone: the mode stays on the same plane, empty.
        pending_ = true;
        setModel({});
        return;
    }
    if (context_)
        context_->showMessage(trs("The sketch is no longer in the document"), false);
    leave();
}

// ---------- entering and leaving ----------
QVariantList SketchModel::planes() const
{
    QVariantList out;
    const auto add = [&out](const QString& key, const QString& title, const QString& kind) {
        QVariantMap m;
        m.insert(QStringLiteral("key"), key);
        m.insert(QStringLiteral("title"), title);
        m.insert(QStringLiteral("kind"), kind);
        out << m;
    };
    add(QStringLiteral("xy"), trs("XY plane (top)"), QStringLiteral("principal"));
    add(QStringLiteral("xz"), trs("XZ plane (front)"), QStringLiteral("principal"));
    add(QStringLiteral("yz"), trs("YZ plane (right)"), QStringLiteral("principal"));
    if (api::OpenDocument* od = document(); od != nullptr && od->document) {
        for (const doc::Feature& f : od->document->state()->features) {
            if (f.type == "datum_plane" && !f.suppressed)
                add(QStringLiteral("datum:") + qs(f.id.value.toString()), qs(f.name.empty() ? f.type : f.name),
                    QStringLiteral("datum"));
        }
    }
    if (selection_) {
        int faces = 0;
        for (const SelectionEntry& e : selection_->entries())
            faces += e.hit.kind == kernel::SubKind::Face ? 1 : 0;
        if (faces == 1 && selection_->entries().size() == 1)
            add(QStringLiteral("face"), trs("Selected face"), QStringLiteral("face"));
    }
    return out;
}

void SketchModel::newSketch()
{
    api::OpenDocument* od = app() != nullptr ? app()->active() : nullptr;
    if (od == nullptr) {
        if (context_)
            context_->showMessage(trs("Open or create a document first"), true);
        return;
    }
    if (active_)
        return;
    placing_ = true;
    emit placingChanged();
    updateHint();
}

void SketchModel::cancelPlacing()
{
    if (!placing_)
        return;
    placing_ = false;
    ++placeSerial_;
    emit placingChanged();
    updateHint();
}

QString SketchModel::nextName(const char* prefix, const char* type) const
{
    int n = 1;
    if (api::OpenDocument* od = document(); od != nullptr && od->document) {
        for (const doc::Feature& f : od->document->state()->features)
            n += f.type == type ? 1 : 0;
    }
    return QStringLiteral("%1 %2").arg(QString::fromLatin1(prefix)).arg(n);
}

void SketchModel::placeOn(const QString& key, const QString& offsetText)
{
    api::IApp* a = app();
    api::OpenDocument* od = a != nullptr ? a->active() : nullptr;
    if (od == nullptr || !od->document) {
        if (context_)
            context_->showMessage(trs("Open or create a document first"), true);
        return;
    }
    if (od->readOnly) {
        if (context_)
            context_->showMessage(trs("The document is read-only"), true);
        return;
    }
    double offset = 0;
    const QString trimmed = offsetText.trimmed();
    if (!trimmed.isEmpty()) {
        offset = units_ ? units_->parseLength(trimmed) : trimmed.toDouble();
        if (!std::isfinite(offset)) {
            if (context_)
                context_->showMessage(trs("The offset '%1' is not a length").arg(trimmed), true);
            return;
        }
    }
    const std::uint64_t serial = ++placeSerial_;
    QPointer<SketchModel> self(this);
    // Step 2: an offset makes a datum plane on the chosen base first.
    auto withOffset = [self, serial, offset](std::string planeJson) {
        if (!self || serial != self->placeSerial_)
            return;
        if (offset == 0) {
            self->placeResolved(std::move(planeJson));
            return;
        }
        api::IApp* app = self->app();
        if (app == nullptr)
            return;
        const FeatureId datum{Uuid::generate()};
        const QByteArray args = QByteArray::fromStdString(api::sketch_edit::datumAddArgs(
            datum, self->nextName("Plane", "datum_plane").toStdString(), planeJson, offset));
        JobHandle<api::ActionResult> job =
            app->actions().invoke("feature.datum_plane.add", sv(args), api::Caller::User);
        job.then([self, serial, datum](Result<api::ActionResult> r) {
            if (!self || serial != self->placeSerial_)
                return;
            if (!r) {
                if (self->context_)
                    self->context_->showMessage(
                        trs("The datum plane could not be added: %1").arg(qs(r.error().message)), true);
                return;
            }
            self->placeResolved("{\"datum\":\"" + datum.value.toString() + "\"}");
        });
    };
    if (key == QLatin1String("xy") || key == QLatin1String("xz") || key == QLatin1String("yz")) {
        withOffset(principalJson(key));
        return;
    }
    if (key.startsWith(QLatin1String("datum:"))) {
        withOffset("{\"datum\":\"" + key.mid(6).toStdString() + "\"}");
        return;
    }
    if (key == QLatin1String("face")) {
        const SelectionEntry* face = nullptr;
        if (selection_) {
            for (const SelectionEntry& e : selection_->entries()) {
                if (e.hit.kind == kernel::SubKind::Face)
                    face = &e;
            }
        }
        const api::viewer::Body* body = face != nullptr && scene_ ? scene_->body(face->body) : nullptr;
        if (body == nullptr) {
            if (context_)
                context_->showMessage(trs("Select a planar face first"), true);
            return;
        }
        const std::uint32_t index = face->sub ? face->sub->index : face->hit.subIndex;
        const std::string args = "{\"body\":\"" + body->id.value.toString() +
                                 "\",\"kind\":\"face\",\"index\":" + std::to_string(index) + "}";
        JobHandle<api::ActionResult> job = a->actions().invoke("model.reference", args, api::Caller::User);
        job.then([self, serial, withOffset](Result<api::ActionResult> r) {
            if (!self || serial != self->placeSerial_)
                return;
            if (!r) {
                if (self->context_)
                    self->context_->showMessage(trs("That face cannot hold a sketch: %1").arg(qs(r.error().message)),
                                                true);
                return;
            }
            // {"ref":<TopoRef>} (canonical): the reference is everything after "{\"ref\":" up to the last brace.
            const std::string& text = r->resultJson;
            const std::string prefix = "{\"ref\":";
            if (text.rfind(prefix, 0) != 0 || text.size() < prefix.size() + 1) {
                if (self->context_)
                    self->context_->showMessage(trs("That face cannot hold a sketch"), true);
                return;
            }
            withOffset("{\"face\":" + text.substr(prefix.size(), text.size() - prefix.size() - 1) + "}");
        });
        return;
    }
    if (context_)
        context_->showMessage(trs("Unknown sketch plane %1").arg(key), true);
}

void SketchModel::placeResolved(std::string planeJson)
{
    api::OpenDocument* od = document();
    if (od == nullptr || !od->document)
        return;
    const doc::DocStatePtr state = od->document->state();
    const doc::BuildResultPtr build = od->document->build();
    const FeatureId id{Uuid::generate()};
    const QString name = nextName("Sketch", "sketch");
    if (planeJson.find("\"face\"") == std::string::npos) {
        JobContext ctx;
        auto plane = api::sketch_edit::resolvePlane(*state, build.get(), planeJson, ctx);
        if (!plane) {
            if (context_)
                context_->showMessage(trs("The sketch plane cannot be used: %1").arg(qs(plane.error().message)), true);
            return;
        }
        enter(id, name, std::move(planeJson), *plane, true);
        return;
    }
    // A face: kernel queries, on a worker.
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (jobs == nullptr)
        return;
    const std::uint64_t serial = placeSerial_;
    JobHandle<kernel::Plane> job = jobs->submit<kernel::Plane>(
        JobInfo{"Sketch plane", JobPriority::Interactive, false}, [state, build, planeJson](JobContext& ctx) {
            return api::sketch_edit::resolvePlane(*state, build.get(), planeJson, ctx);
        });
    QPointer<SketchModel> self(this);
    job.then([self, serial, id, name, planeJson](Result<kernel::Plane> plane) {
        if (!self || serial != self->placeSerial_)
            return;
        if (!plane) {
            if (self->context_)
                self->context_->showMessage(trs("The sketch plane cannot be used: %1").arg(qs(plane.error().message)),
                                            true);
            return;
        }
        self->enter(id, name, planeJson, *plane, true);
    });
}

bool SketchModel::editFeature(const QString& featureId)
{
    api::OpenDocument* od = app() != nullptr ? app()->active() : nullptr;
    if (od == nullptr || !od->document)
        return false;
    const FeatureId id{Uuid::fromString(featureId.toStdString())};
    const doc::DocStatePtr state = od->document->state();
    auto model = api::sketch_edit::modelOf(*state, id);
    auto planeJson = api::sketch_edit::planeJsonOf(*state, id);
    if (!model || !planeJson)
        return false;
    if (active_)
        leave();
    QString name;
    for (const doc::Feature& f : state->features) {
        if (f.id == id)
            name = qs(f.name.empty() ? f.type : f.name);
    }
    ++placeSerial_;
    if (planeJson->find("\"face\"") == std::string::npos) {
        JobContext ctx;
        auto plane = api::sketch_edit::resolvePlane(*state, od->document->build().get(), *planeJson, ctx);
        if (!plane) {
            if (context_)
                context_->showMessage(trs("The sketch plane cannot be used: %1").arg(qs(plane.error().message)), true);
            return false;
        }
        enter(id, name, *planeJson, *plane, false);
        return true;
    }
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (jobs == nullptr)
        return false;
    const doc::BuildResultPtr build = od->document->build();
    const std::string pj = *planeJson;
    const std::uint64_t serial = placeSerial_;
    JobHandle<kernel::Plane> job = jobs->submit<kernel::Plane>(
        JobInfo{"Sketch plane", JobPriority::Interactive, false},
        [state, build, pj](JobContext& ctx) { return api::sketch_edit::resolvePlane(*state, build.get(), pj, ctx); });
    QPointer<SketchModel> self(this);
    job.then([self, serial, id, name, pj](Result<kernel::Plane> plane) {
        if (!self || serial != self->placeSerial_)
            return;
        if (!plane) {
            if (self->context_)
                self->context_->showMessage(trs("The sketch plane cannot be used: %1").arg(qs(plane.error().message)),
                                            true);
            return;
        }
        self->enter(id, name, pj, *plane, false);
    });
    return true;
}

bool SketchModel::editFeatureAt(int index)
{
    api::OpenDocument* od = app() != nullptr ? app()->active() : nullptr;
    if (od == nullptr || !od->document || index < 0)
        return false;
    const doc::DocStatePtr state = od->document->state();
    if (static_cast<std::size_t>(index) >= state->features.size())
        return false;
    const doc::Feature& f = state->features[static_cast<std::size_t>(index)];
    if (f.type != "sketch")
        return false;
    return editFeature(qs(f.id.value.toString()));
}

void SketchModel::enter(FeatureId id, QString name, std::string planeJson, kernel::Plane plane, bool pending)
{
    placing_ = false;
    active_ = true;
    pending_ = pending;
    created_ = pending;
    feature_ = id;
    name_ = std::move(name);
    planeJson_ = std::move(planeJson);
    plane_ = plane;
    selected_.clear();
    hover_ = {};
    typedText_.clear();
    activeField_ = -1;
    lastGood_.reset();
    subscribe();
    sketch::Sketch model;
    if (!pending) {
        if (doc::Document* d = liveDoc()) {
            if (auto m = api::sketch_edit::modelOf(*d->state(), feature_))
                model = std::move(*m);
        }
    }
    engine_.setKind(pending ? su::ToolKind::Line : su::ToolKind::Select);
    engine_.setChamferDefault(units_ && units_->system() == UnitSystem::Inch ? 0.03 * 25.4 : 0.5);
    setModel(std::move(model));
    if (!pending)
        refreshProjections();
    turnView();
    emit placingChanged();
    emit activeChanged();
    emit toolChanged();
    emit selectionChanged();
    updateHint();
    if (context_)
        context_->setStatusText(trs("Editing %1").arg(name_));
}

void SketchModel::leave()
{
    const bool was = active_;
    if (!operation_.isEmpty()) {
        operation_.clear();
        emit operationChanged();
    }
    drag_.reset();
    dragging_ = false;
    dragSketch_.reset();
    unsubscribe();
    active_ = false;
    pending_ = false;
    created_ = false;
    model_ = {};
    solved_.reset();
    display_ = {};
    selected_.clear();
    hover_ = {};
    typedText_.clear();
    activeField_ = -1;
    engine_.setKind(su::ToolKind::Select);
    status_.clear();
    freeDof_ = 0;
    conflictEntities_.clear();
    overlay_ = {};
    glyphs_.clear();
    lastGood_.reset();
    externalHighlight_.clear();
    hintOverride_.clear();
    if (was) {
        emit activeChanged();
        emit toolChanged();
        emit statusChanged();
        emit modelChanged();
        emit selectionChanged();
        emit draggingChanged();
        emit overlayChanged();
        emit fieldsChanged();
        updateHint();
        if (context_)
            context_->setStatusText(QString());
    }
}

void SketchModel::finish()
{
    if (placing_) {
        cancelPlacing();
        return;
    }
    leave();
}

void SketchModel::turnView()
{
    if (!view_)
        return;
    render::Camera cam = view_->camera();
    const Vec3 n = plane_.normal;
    const Vec3 target = v3sub(cam.target, v3mul(n, v3dot(v3sub(cam.target, plane_.origin), n)));
    double dist = v3len(v3sub(cam.eye, cam.target));
    if (!(dist > 0))
        dist = 100;
    cam.target = target;
    cam.eye = v3add(target, v3mul(n, dist));
    cam.up = yDirOf(plane_);
    if (const auto b = display_.bounds()) {
        Box3 box{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
        for (const Vec2 c : {b->first, b->second, Vec2{b->first.x, b->second.y}, Vec2{b->second.x, b->first.y}}) {
            const Vec3 w = worldOf(plane_, c);
            box.min = {std::min(box.min.x, w.x), std::min(box.min.y, w.y), std::min(box.min.z, w.z)};
            box.max = {std::max(box.max.x, w.x), std::max(box.max.y, w.y), std::max(box.max.z, w.z)};
        }
        cam = view_->framed(cam, box);
    }
    view_->setCamera(cam);
}

// ---------- the model ----------
su::SketchView SketchModel::viewOf(const sketch::Sketch& model) const
{
    return su::SketchView(model, api::sketch_edit::originIdOf(feature_));
}

void SketchModel::setModel(sketch::Sketch model)
{
    model_ = std::move(model);
    ++modelSerial_;
    const su::SketchView view = viewOf(model_);
    engine_.modelChanged(view);
    for (auto it = selected_.begin(); it != selected_.end();) {
        if (view.pointEntry(*it) == nullptr && view.curve(*it) == nullptr)
            it = selected_.erase(it);
        else
            ++it;
    }
    requestSolve();
    refreshDisplay();
    emit modelChanged();
}

std::optional<sketch::Sketch> SketchModel::solved() const
{
    if (solved_ && solvedSerial_ == modelSerial_)
        return solved_->solved;
    return std::nullopt;
}

namespace {
// The same entities (ids and kinds) in the same order: a solved form of one may stand for the other.
bool sameEntities(const sketch::Sketch& a, const sketch::Sketch& b)
{
    if (a.entities.size() != b.entities.size())
        return false;
    for (std::size_t i = 0; i < a.entities.size(); ++i) {
        if (a.entities[i].id != b.entities[i].id || a.entities[i].geom.index() != b.entities[i].geom.index())
            return false;
    }
    return true;
}
} // namespace

void SketchModel::refreshDisplay()
{
    if (dragSketch_)
        display_ = viewOf(*dragSketch_);
    else if (solved_ && solvedSerial_ == modelSerial_ && solved_->status != sketch::SolveStatus::Failed &&
             solved_->status != sketch::SolveStatus::Conflicting)
        display_ = viewOf(solved_->solved);
    else if (lastGood_ && sameEntities(*lastGood_, model_))
        display_ = viewOf(*lastGood_); // T-093: while solving, and after a failed solve, the last good shape
    else
        display_ = viewOf(model_);
    updateOverlay();
}

const sketch::SolveResult* SketchModel::currentSolve() const
{
    return solved_ && solvedSerial_ == modelSerial_ ? &*solved_ : nullptr;
}

std::optional<sketch::Sketch> SketchModel::shownSolved() const
{
    if (const sketch::SolveResult* s = currentSolve();
        s != nullptr && s->status != sketch::SolveStatus::Failed && s->status != sketch::SolveStatus::Conflicting)
        return s->solved;
    if (lastGood_ && sameEntities(*lastGood_, model_))
        return lastGood_;
    return std::nullopt;
}

void SketchModel::setStatus(const QString& status, int dof)
{
    if (status == status_ && dof == freeDof_)
        return;
    status_ = status;
    freeDof_ = dof;
    emit statusChanged();
}

void SketchModel::requestSolve()
{
    const std::uint64_t serial = ++solveSerial_;
    const std::uint64_t modelSerial = modelSerial_;
    if (model_.entities.empty()) {
        solved_.reset();
        solvedSerial_ = modelSerial;
        solveSerial_ = serial;
        conflictEntities_.clear();
        setStatus(active_ ? QStringLiteral("under") : QString(), 0);
        return;
    }
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (jobs == nullptr)
        return;
    setStatus(QStringLiteral("solving"), freeDof_);
    // T-093: dimensions with expressions solve at their values now (the parameters may have changed).
    doc::Document* d = liveDoc();
    doc::DocStatePtr state = d != nullptr ? d->state() : nullptr;
    JobHandle<sketch::SolveResult> job = jobs->submit<sketch::SolveResult>(
        JobInfo{"Sketch solve", JobPriority::Interactive, false},
        [model = model_, state](JobContext& ctx) -> Result<sketch::SolveResult> {
            auto solver = api::sketch_edit::makeSolver();
            if (!solver)
                return tl::unexpected(Error{ErrorCode::Internal, "No solver", {}});
            return solver->solve(state ? api::sketch_edit::withEvaluatedDimensions(*state, model) : model, ctx);
        });
    QPointer<SketchModel> self(this);
    job.then([self, serial, modelSerial](Result<sketch::SolveResult> r) {
        if (!self || serial != self->solveSerial_ || modelSerial != self->modelSerial_)
            return;
        self->solvedSerial_ = modelSerial;
        self->conflictEntities_.clear();
        if (!r) {
            self->solved_.reset();
            self->setStatus(QStringLiteral("failed"), 0);
            self->refreshDisplay();
            emit self->solveFinished();
            return;
        }
        self->solved_ = std::move(*r);
        if (self->solved_->status != sketch::SolveStatus::Failed &&
            self->solved_->status != sketch::SolveStatus::Conflicting)
            self->lastGood_ = self->solved_->solved;
        QString status;
        switch (self->solved_->status) {
        case sketch::SolveStatus::FullyConstrained:
            status = QStringLiteral("full");
            break;
        case sketch::SolveStatus::UnderConstrained:
            status = QStringLiteral("under");
            break;
        case sketch::SolveStatus::OverConstrained:
            status = QStringLiteral("over");
            break;
        case sketch::SolveStatus::Conflicting:
            status = QStringLiteral("conflict");
            break;
        case sketch::SolveStatus::Failed:
            status = QStringLiteral("failed");
            break;
        }
        std::set<Uuid> bad(self->solved_->conflicting.begin(), self->solved_->conflicting.end());
        bad.insert(self->solved_->redundant.begin(), self->solved_->redundant.end());
        for (const sketch::Constraint& c : self->model_.constraints) {
            if (bad.count(c.id))
                self->conflictEntities_.insert(c.refs.begin(), c.refs.end());
        }
        self->setStatus(status, self->solved_->freeDof);
        self->refreshDisplay();
        emit self->solveFinished();
    });
}

QString SketchModel::statusText() const
{
    if (status_ == QLatin1String("full"))
        return trs("Fully constrained");
    if (status_ == QLatin1String("under")) {
        if (model_.entities.empty())
            return trs("Empty: pick a tool and draw");
        return freeDof_ == 1 ? trs("Under-constrained: 1 degree of freedom")
                             : trs("Under-constrained: %1 degrees of freedom").arg(freeDof_);
    }
    if (status_ == QLatin1String("over"))
        return trs("Over-constrained: redundant constraints");
    if (status_ == QLatin1String("conflict"))
        return trs("Conflicting constraints");
    if (status_ == QLatin1String("failed"))
        return trs("The sketch does not solve");
    if (status_ == QLatin1String("solving"))
        return trs("Solving…");
    return {};
}

// ---------- running steps ----------
void SketchModel::run(const QString& actionId, std::string argsJson, const QString& label,
                      std::function<void(bool)> done)
{
    api::IApp* a = app();
    if (a == nullptr) {
        if (done)
            done(false);
        return;
    }
    const QByteArray id = actionId.toUtf8();
    JobHandle<api::ActionResult> job = a->actions().invoke(sv(id), argsJson, api::Caller::User);
    if (!job.valid()) {
        if (context_)
            context_->showMessage(trs("%1 could not be started").arg(label), true);
        if (done)
            done(false);
        return;
    }
    ++inFlight_;
    QPointer<SketchModel> self(this);
    job.then([self, label, done = std::move(done)](Result<api::ActionResult> r) {
        if (!self)
            return;
        --self->inFlight_;
        if (!r && self->context_)
            self->context_->showMessage(trs("%1 failed: %2").arg(label, qs(r.error().message)), true);
        if (self->inFlight_ == 0)
            self->syncFromDocument();
        if (done)
            done(r.has_value());
    });
}

void SketchModel::runStep(const QString& actionId, std::string argsJson, const QString& label,
                          std::function<void(bool)> done)
{
    if (!active_ || pending_) {
        if (done)
            done(false);
        return;
    }
    if (api::OpenDocument* od = document(); od != nullptr && od->readOnly) {
        if (context_)
            context_->showMessage(trs("The document is read-only"), true);
        if (done)
            done(false);
        return;
    }
    run(actionId, std::move(argsJson), label, std::move(done));
}

void SketchModel::selectEntities(const std::vector<SketchEntId>& ids)
{
    std::set<SketchEntId> next;
    for (const SketchEntId& id : ids) {
        if (display_.pointEntry(id) != nullptr || display_.curve(id) != nullptr)
            next.insert(id);
    }
    if (next == selected_)
        return;
    selected_ = std::move(next);
    emit selectionChanged();
    updateOverlay();
}

void SketchModel::setHighlight(const std::vector<SketchEntId>& ids)
{
    std::set<SketchEntId> next(ids.begin(), ids.end());
    if (next == externalHighlight_)
        return;
    externalHighlight_ = std::move(next);
    updateOverlay();
}

void SketchModel::setHintOverride(const QString& hint)
{
    if (hint == hintOverride_)
        return;
    hintOverride_ = hint;
    updateHint();
}

void SketchModel::apply(const su::Action& action)
{
    if (action.kind == su::Action::Kind::None || !active_)
        return;
    api::OpenDocument* od = document();
    if (od != nullptr && od->readOnly) {
        if (context_)
            context_->showMessage(trs("The document is read-only"), true);
        return;
    }
    const QString label = qs(action.label);
    if (action.kind == su::Action::Kind::Add) {
        sketch::Sketch next = model_;
        next.entities.insert(next.entities.end(), action.batch.entities.begin(), action.batch.entities.end());
        next.constraints.insert(next.constraints.end(), action.batch.constraints.begin(),
                                action.batch.constraints.end());
        std::sort(next.entities.begin(), next.entities.end(),
                  [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
        // Drawn from, or lined up with, the origin: it comes into the model (the command adds the same one).
        next = api::sketch_edit::withOriginIfUsed(std::move(next), feature_);
        if (pending_) {
            run(QStringLiteral("feature.sketch.add"),
                api::sketch_edit::sketchAddArgs(feature_, name_.toStdString(), planeJson_, next), trs("New sketch"));
            pending_ = false;
        } else {
            run(QStringLiteral("sketch.entity.add"),
                api::sketch_edit::entityAddArgs(feature_, action.batch.entities, action.batch.constraints), label);
        }
        setModel(std::move(next));
        return;
    }
    if (pending_)
        return; // nothing to act on yet
    std::string args = action.argsJson;
    if (args.size() < 2 || args.front() != '{')
        return;
    args = "{\"id\":\"" + feature_.value.toString() + "\"" + (args.size() > 2 ? "," : "") + args.substr(1);
    run(qs(action.command), std::move(args), label);
}

void SketchModel::deleteSelection()
{
    if (!active_ || selected_.empty() || pending_)
        return;
    const SketchEntId origin = api::sketch_edit::originIdOf(feature_);
    std::string ids;
    for (const SketchEntId& id : selected_) {
        if (id != origin) // the origin stays: deleting it would only take its constraints along
            ids += (ids.empty() ? "\"" : ",\"") + id.value.toString() + "\"";
    }
    if (ids.empty())
        return;
    run(QStringLiteral("sketch.entity.remove"),
        "{\"entities\":[" + ids + "],\"id\":\"" + feature_.value.toString() + "\"}", trs("Delete"));
    selected_.clear();
    emit selectionChanged();
    updateOverlay();
}

void SketchModel::toggleConstruction()
{
    if (!active_)
        return;
    std::vector<SketchEntId> curves;
    bool allConstruction = true;
    for (const SketchEntId& id : selected_) {
        if (const su::ViewCurve* c = display_.curve(id)) {
            curves.push_back(id);
            allConstruction = allConstruction && c->construction;
        }
    }
    if (curves.empty() || pending_) {
        setConstruction(!engine_.construction());
        return;
    }
    std::string ids;
    for (const SketchEntId& id : curves)
        ids += (ids.empty() ? "\"" : ",\"") + id.value.toString() + "\"";
    run(QStringLiteral("sketch.construction"),
        "{\"construction\":" + std::string(allConstruction ? "false" : "true") + ",\"entities\":[" + ids +
            "],\"id\":\"" + feature_.value.toString() + "\"}",
        trs("Construction"));
}

void SketchModel::clearSelection()
{
    if (selected_.empty())
        return;
    selected_.clear();
    emit selectionChanged();
    updateOverlay();
}

QStringList SketchModel::selection() const
{
    QStringList out;
    for (const SketchEntId& id : selected_)
        out << qs(id.value.toString());
    return out;
}

// ---------- tools ----------
void SketchModel::openOperation(const QString& name)
{
    if (!active_)
        return;
    if (engine_.kind() != su::ToolKind::Select)
        setTool(QStringLiteral("select")); // the operation acts on the selection
    if (name == operation_)
        return;
    operation_ = name;
    emit operationChanged();
}

void SketchModel::cancelOperation()
{
    if (operation_.isEmpty())
        return;
    operation_.clear();
    emit operationChanged();
}

QString SketchModel::applyOperation(const QVariantMap& options)
{
    if (!active_ || operation_.isEmpty())
        return trs("Open a sketch first (New Sketch)");
    if (operation_ == QLatin1String("project"))
        return projectSelection();
    if (pending_ || model_.entities.empty())
        return trs("Draw something to copy first");
    if (selected_.empty())
        return trs("Select the geometry first");
    const sketch::Sketch shape = shownSolved().value_or(model_);
    const SketchEntId origin = api::sketch_edit::originIdOf(feature_);
    const int count = options.value(QStringLiteral("count"), 2).toInt();
    su::PatternResult result;
    if (operation_ == QLatin1String("mirror")) {
        result =
            su::mirrorSelection(shape, selected_, origin,
                                options.value(QStringLiteral("axis"), QStringLiteral("y")).toString().toStdString());
    } else if (operation_ == QLatin1String("linearPattern")) {
        const QString text = options.value(QStringLiteral("spacing")).toString();
        const double spacing = units_ ? units_->parseLength(text) : text.toDouble();
        if (!std::isfinite(spacing))
            return trs("The spacing '%1' is not a length").arg(text);
        result = su::linearPattern(
            shape, selected_, origin,
            options.value(QStringLiteral("direction"), QStringLiteral("x")).toString().toStdString(), count, spacing);
    } else if (operation_ == QLatin1String("circularPattern")) {
        const double degrees = options.value(QStringLiteral("angle"), 360.0).toDouble();
        result = su::circularPattern(
            shape, selected_, origin,
            options.value(QStringLiteral("center"), QStringLiteral("origin")).toString().toStdString(), count,
            degrees * su::kPi / 180.0);
    } else {
        return trs("Unknown sketch operation");
    }
    if (!result.error.empty())
        return trs(result.error.c_str());
    su::Action add;
    add.kind = su::Action::Kind::Add;
    add.batch = std::move(result.batch);
    add.label = result.label;
    apply(add);
    operation_.clear();
    emit operationChanged();
    return {};
}

QString SketchModel::projectSelection()
{
    std::vector<api::sketch_edit::ProjectPick> picks;
    if (selection_ && scene_) {
        for (const SelectionEntry& e : selection_->entries()) {
            const api::viewer::Body* body = scene_->body(e.body);
            if (e.pending || !e.sub || body == nullptr)
                continue;
            picks.push_back(api::sketch_edit::ProjectPick{body->id, body->shape, body->map, *e.sub});
        }
    }
    if (picks.empty())
        return trs("Alt+click model edges, faces or vertices in the view first");
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (jobs == nullptr)
        return trs("There is no session");
    const kernel::Plane plane = plane_;
    const FeatureId feature = feature_;
    // A sketch in the document: the picks are found again in the model just before it (it may be early in the
    // history). A new sketch, not in the document yet, goes at the end: the model shown is the one.
    api::IApp* a = app();
    doc::Document* d = pending_ ? nullptr : liveDoc();
    const doc::DocStatePtr state = d != nullptr ? d->state() : nullptr;
    const std::string docId = docId_;
    JobHandle<api::sketch_edit::Projection> job = jobs->submit<api::sketch_edit::Projection>(
        JobInfo{"Project into sketch", JobPriority::Interactive, false},
        [picks = std::move(picks), plane, a, state, docId, feature](JobContext& ctx) {
            if (a != nullptr && state != nullptr)
                return api::sketch_edit::projectPicksInto(*a, docId, state, feature, picks, plane, ctx);
            return api::sketch_edit::projectPicks(picks, plane);
        });
    QPointer<SketchModel> self(this);
    job.then([self, feature](Result<api::sketch_edit::Projection> r) {
        if (!self || !self->active_ || self->feature_ != feature)
            return;
        if (!r) {
            if (self->context_)
                self->context_->showMessage(trs("Project failed: %1").arg(qs(r.error().message)), true);
            return;
        }
        self->commitProjection(std::move(*r));
    });
    operation_.clear();
    emit operationChanged();
    return {};
}

void SketchModel::commitProjection(api::sketch_edit::Projection p)
{
    const QString refused =
        p.refused.empty() ? QString() : trs("%1 not projected: %2").arg(p.refused.size()).arg(qs(p.refused.front()));
    if (p.entities.empty()) {
        if (context_)
            context_->showMessage(refused.isEmpty() ? trs("Nothing to project") : refused, true);
        return;
    }
    api::OpenDocument* od = document();
    if (od != nullptr && od->readOnly) {
        if (context_)
            context_->showMessage(trs("The document is read-only"), true);
        return;
    }
    sketch::Sketch next = model_;
    next.entities.insert(next.entities.end(), p.entities.begin(), p.entities.end());
    next.constraints.insert(next.constraints.end(), p.constraints.begin(), p.constraints.end());
    std::sort(next.entities.begin(), next.entities.end(),
              [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    if (pending_) {
        run(QStringLiteral("feature.sketch.add"),
            api::sketch_edit::sketchAddArgs(feature_, name_.toStdString(), planeJson_, next, p.projectionsJson),
            trs("New sketch"));
        pending_ = false;
    } else {
        run(QStringLiteral("sketch.entity.add"),
            api::sketch_edit::entityAddArgs(feature_, p.entities, p.constraints, p.projectionsJson), trs("Project"));
    }
    setModel(std::move(next));
    if (selection_)
        selection_->clear();
    if (context_ && !refused.isEmpty())
        context_->showMessage(refused, true);
}

void SketchModel::refreshProjections()
{
    // Feature gap A4: projected geometry stored where the model was when it was projected; the rebuild follows the
    // model, and so does the sketch shown here: one step that stores the coordinates as the model is now.
    api::IApp* a = app();
    doc::Document* d = liveDoc();
    IJobSystem* jobs = scene_ ? scene_->jobs() : nullptr;
    if (a == nullptr || d == nullptr || jobs == nullptr || pending_)
        return;
    const doc::DocStatePtr state = d->state();
    const std::string docId = docId_;
    const FeatureId feature = feature_;
    JobHandle<std::optional<sketch::Sketch>> job = jobs->submit<std::optional<sketch::Sketch>>(
        JobInfo{"Projected sketch geometry", JobPriority::Interactive, false},
        [a, docId, state, feature](JobContext& ctx) {
            return api::sketch_edit::refreshedProjections(*a, docId, state, feature, ctx);
        });
    QPointer<SketchModel> self(this);
    job.then([self, feature](Result<std::optional<sketch::Sketch>> r) {
        if (!self || !self->active_ || self->feature_ != feature)
            return;
        if (!r) {
            if (self->context_ && r.error().code != ErrorCode::Cancelled)
                self->context_->showMessage(
                    trs("Projected geometry: %1 (Model > Review References)").arg(qs(r.error().message)), true);
            return;
        }
        if (!*r)
            return;
        self->run(QStringLiteral("sketch.set"), api::sketch_edit::sketchSetArgs(feature, **r),
                  trs("Update projected geometry"));
        self->setModel(std::move(**r));
    });
}

namespace {

struct SketchClip {
    std::vector<sketch::Entity> entities;
    std::vector<sketch::Constraint> constraints;
    FeatureId from;
    SketchEntId origin;
};

SketchClip& sketchClip()
{
    static SketchClip clip; // one for the whole app: copy in one document, paste in another
    return clip;
}

template <class Fn>
void forEachRef(sketch::Entity& e, Fn&& fn)
{
    std::visit(
        [&](auto& g) {
            using T = std::decay_t<decltype(g)>;
            if constexpr (std::is_same_v<T, sketch::Line> || std::is_same_v<T, sketch::Slot>) {
                fn(g.a);
                fn(g.b);
            } else if constexpr (std::is_same_v<T, sketch::Arc>) {
                fn(g.center);
                fn(g.start);
                fn(g.end);
            } else if constexpr (std::is_same_v<T, sketch::Circle>) {
                fn(g.center);
            } else if constexpr (std::is_same_v<T, sketch::Ellipse>) {
                fn(g.center);
                fn(g.majorEnd);
            } else if constexpr (std::is_same_v<T, sketch::EllipseArc>) {
                fn(g.center);
                fn(g.majorEnd);
                fn(g.start);
                fn(g.end);
            } else if constexpr (std::is_same_v<T, sketch::Spline>) {
                for (SketchEntId& p : g.controlPoints)
                    fn(p);
            }
        },
        e.geom);
}

} // namespace

bool SketchModel::canPaste() const
{
    return active_ && !sketchClip().entities.empty();
}

bool SketchModel::copySelection()
{
    if (!active_ || selected_.empty())
        return false;
    const sketch::Sketch shape = shownSolved().value_or(model_);
    const SketchEntId origin = api::sketch_edit::originIdOf(feature_);
    std::set<SketchEntId> take;
    for (const sketch::Entity& e : shape.entities) {
        if (selected_.count(e.id) == 0 || e.id == origin)
            continue;
        take.insert(e.id);
        sketch::Entity copy = e;
        forEachRef(copy, [&](SketchEntId& r) { take.insert(r); });
    }
    SketchClip clip;
    clip.from = feature_;
    clip.origin = origin;
    for (const sketch::Entity& e : shape.entities) {
        if (take.count(e.id) != 0 && e.id != origin)
            clip.entities.push_back(e);
    }
    for (const sketch::Constraint& c : shape.constraints) {
        if (c.id == api::sketch_edit::originFixIdOf(feature_))
            continue;
        const bool inside = std::all_of(c.refs.begin(), c.refs.end(),
                                        [&](const SketchEntId& r) { return take.count(r) != 0 || r == origin; });
        if (inside)
            clip.constraints.push_back(c);
    }
    if (clip.entities.empty())
        return false;
    const std::size_t n = clip.entities.size();
    sketchClip() = std::move(clip);
    if (context_)
        context_->setStatusText(trs("Copied %1 sketch entities").arg(n));
    return true;
}

bool SketchModel::paste()
{
    const SketchClip& clip = sketchClip();
    if (!active_ || clip.entities.empty())
        return false;
    // Into the sketch it came from: moved 10 mm, so the copy is seen (and constraints to the origin are left out,
    // they would pull it back).
    const bool sameSketch = !pending_ && clip.from == feature_;
    const Vec2 offset = sameSketch ? Vec2{10, 10} : Vec2{0, 0};
    const SketchEntId origin = api::sketch_edit::originIdOf(feature_);
    std::map<SketchEntId, SketchEntId> ids;
    ids[clip.origin] = origin;
    for (const sketch::Entity& e : clip.entities)
        ids[e.id] = SketchEntId{Uuid::generate()};
    const auto map = [&](SketchEntId& r) {
        const auto it = ids.find(r);
        if (it != ids.end())
            r = it->second;
    };
    su::Action add;
    add.kind = su::Action::Kind::Add;
    add.label = "Paste";
    std::vector<SketchEntId> pasted;
    for (sketch::Entity e : clip.entities) {
        map(e.id);
        forEachRef(e, map);
        if (auto* p = std::get_if<sketch::Point>(&e.geom))
            p->p = Vec2{p->p.x + offset.x, p->p.y + offset.y};
        pasted.push_back(e.id);
        add.batch.entities.push_back(std::move(e));
    }
    for (sketch::Constraint c : clip.constraints) {
        const bool toOrigin = std::find(c.refs.begin(), c.refs.end(), clip.origin) != c.refs.end();
        if (sameSketch && toOrigin)
            continue;
        c.id = Uuid::generate();
        for (SketchEntId& r : c.refs)
            map(r);
        add.batch.constraints.push_back(std::move(c));
    }
    apply(add);
    selectEntities(pasted);
    return true;
}

void SketchModel::setPolygonSides(int sides)
{
    if (sides == engine_.polygonSides())
        return;
    engine_.setPolygon(sides, engine_.polygonInscribed());
    emit toolChanged();
    updateOverlay();
}

void SketchModel::setPolygonInscribed(bool on)
{
    if (on == engine_.polygonInscribed())
        return;
    engine_.setPolygon(engine_.polygonSides(), on);
    emit toolChanged();
    updateOverlay();
}

// ---------- text (sketch_text.h) ----------
void SketchModel::setTextString(const QString& text)
{
    if (text == textString_)
        return;
    textString_ = text;
    emit textOptionsChanged();
    refreshTextPreview();
}

QString SketchModel::textFamily() const
{
    return textFamily_.isEmpty() ? su::defaultTextFamily() : textFamily_;
}

void SketchModel::setTextFamily(const QString& family)
{
    if (family == textFamily())
        return;
    textFamily_ = family;
    emit textOptionsChanged();
    refreshTextPreview();
}

QString SketchModel::textHeight() const
{
    if (!textHeight_.isEmpty())
        return textHeight_;
    return units_ && units_->system() == UnitSystem::Inch ? QStringLiteral("0.2 in") : QStringLiteral("5 mm");
}

void SketchModel::setTextHeight(const QString& height)
{
    if (height == textHeight())
        return;
    textHeight_ = height;
    emit textOptionsChanged();
    refreshTextPreview();
}

std::optional<double> SketchModel::textHeightMm() const
{
    QString t = textHeight().trimmed();
    t.replace(QLatin1Char(','), QLatin1Char('.'));
    const double mm = units_ ? units_->parseLength(t) : t.toDouble();
    if (!std::isfinite(mm) || !(mm > 0))
        return std::nullopt;
    return mm;
}

void SketchModel::refreshTextPreview()
{
    if (engine_.kind() != su::ToolKind::Text)
        return;
    const auto h = textHeightMm();
    engine_.setTextPreview(h ? su::outlinePolylines(su::textOutline(textString_, textFamily(), *h))
                             : std::vector<std::vector<Vec2>>{});
    if (pointerIn_) {
        if (const auto uv = toPlane(pointer_))
            hoverTool(*uv, snapTolerance(pointer_), true);
    }
    updateOverlay();
}

QString SketchModel::applyText()
{
    if (!active_ || engine_.kind() != su::ToolKind::Text)
        return trs("Pick the text tool first");
    const auto at = engine_.textAnchor();
    if (!at)
        return trs("Click where the text goes first");
    const auto h = textHeightMm();
    if (!h)
        return trs("The height '%1' is not a length").arg(textHeight());
    const su::TextOutline outline = su::textOutline(textString_, textFamily(), *h);
    if (outline.contours.empty())
        return trs("The text has no outline in this font");
    su::Action add;
    add.kind = su::Action::Kind::Add;
    add.batch = su::textBatch(outline, *at, engine_.construction());
    add.label = "Text";
    apply(add);
    engine_.cancel(); // the next click places another text
    if (pointerIn_) {
        if (const auto uv = toPlane(pointer_))
            hoverTool(*uv, snapTolerance(pointer_), true);
    }
    afterToolInput();
    return {};
}

QString SketchModel::tool() const
{
    return qs(su::toolName(engine_.kind()));
}

void SketchModel::setTool(const QString& name)
{
    const su::ToolKind kind = su::toolFromName(name.toStdString());
    if (kind == engine_.kind() && !engine_.busy()) {
        emit toolChanged(); // T-093: picking the tool again still leaves the smart dimension tool
        return;
    }
    engine_.setKind(kind);
    typedText_.clear();
    activeField_ = -1;
    hover_ = {};
    if (kind == su::ToolKind::Text)
        refreshTextPreview();
    if (pointerIn_) {
        if (const auto uv = toPlane(pointer_))
            hoverTool(*uv, snapTolerance(pointer_), true);
    }
    emit toolChanged();
    emit fieldsChanged();
    updateOverlay();
    updateHint();
}

void SketchModel::setConstruction(bool on)
{
    if (on == engine_.construction())
        return;
    engine_.setConstruction(on);
    emit toolChanged();
}

QString SketchModel::hint() const
{
    if (placing_)
        return trs("Pick the plane to sketch on, or select a planar face in the view");
    if (!active_)
        return {};
    if (!hintOverride_.isEmpty())
        return hintOverride_;
    const bool started = engine_.busy();
    switch (engine_.kind()) {
    case su::ToolKind::Select:
        return trs("Click to select, drag a point or curve to move it; Delete removes the selection");
    case su::ToolKind::Point:
        return trs("Click to place a point (on a curve, a midpoint or in line with another point it stays there), "
                   "or type X and Y");
    case su::ToolKind::Line:
        return started ? trs("Click the next point, or type a length (Tab: angle, Enter: place). Esc ends the line")
                       : trs("Click where the line starts");
    case su::ToolKind::Rectangle:
        return started ? trs("Click the opposite corner, or type the width (Tab: height)")
                       : trs("Click the first corner");
    case su::ToolKind::Circle:
        return started ? trs("Click a point on the circle, or type the diameter") : trs("Click the centre");
    case su::ToolKind::Arc3:
        return trs("Click the start, the end, then a point on the arc");
    case su::ToolKind::ArcCenter:
        return trs("Click the centre, the start, then the end (move round the way the arc should go)");
    case su::ToolKind::ArcTangent:
        return started ? trs("Click where the arc ends") : trs("Click the end of a line or arc to continue from");
    case su::ToolKind::Slot:
        return trs("Click the two centres, then the width");
    case su::ToolKind::Spline:
        return trs("Click the control points; Enter or a click on the last point finishes");
    case su::ToolKind::Trim:
        return trs("Click the piece of a curve to remove");
    case su::ToolKind::Extend:
        return trs("Click near the end of a line or arc to extend it to the next curve");
    case su::ToolKind::Offset:
        return engine_.offsetChain().empty() ? trs("Click a curve: its connected chain is offset")
                                             : trs("Click on the side to offset to, or type the distance");
    case su::ToolKind::Fillet:
        return trs("Click the corner of two lines; type the radius first to change it");
    case su::ToolKind::Polygon:
        return started
                   ? trs("Click a corner (inscribed) or the middle of a side (circumscribed), or type the diameter")
                   : trs("Click the polygon's centre; the side count and inscribed or circumscribed are in the panel");
    case su::ToolKind::Chamfer:
        return trs("Click the corner of two lines; type the distance first to change it (Tab: a second distance)");
    case su::ToolKind::SlotCenter:
        return trs("Click the slot's centre, then the centre of one end, then the width");
    case su::ToolKind::SlotArc:
        return trs("Click the arc's centre, its start, then its end (move round the way it should go), then the "
                   "width");
    case su::ToolKind::Text:
        return started ? trs("Set the text, font and height in the panel, then Apply; or click elsewhere to move it. "
                             "The text becomes fixed lines and curves, not editable text")
                       : trs("Click where the text starts (the left end of its baseline)");
    case su::ToolKind::Ellipse:
        return engine_.placed() == 0   ? trs("Click the ellipse's centre")
               : engine_.placed() == 1 ? trs("Click the end of the major axis, or type its radius and angle")
                                       : trs("Click to set the minor radius, or type it");
    }
    return {};
}

void SketchModel::updateHint()
{
    emit hintChanged();
}

QVariantList SketchModel::fields() const
{
    QVariantList out;
    if (!active_)
        return out;
    const std::vector<su::FieldSpec> specs = engine_.fields();
    for (int i = 0; i < static_cast<int>(specs.size()); ++i) {
        const su::FieldSpec& f = specs[static_cast<std::size_t>(i)];
        QVariantMap m;
        m.insert(QStringLiteral("key"), qs(f.key));
        m.insert(QStringLiteral("label"), trs(f.label.c_str()));
        const auto typed = typedText_.find(f.key);
        QString text;
        if (typed != typedText_.end())
            text = typed->second;
        else if (f.angle)
            text = QString::number(f.value * 180 / su::kPi, 'f', 1) + QStringLiteral("°");
        else
            text = units_ ? units_->formatLength(f.value) : QString::number(f.value, 'f', 3);
        m.insert(QStringLiteral("text"), text);
        m.insert(QStringLiteral("typed"), typed != typedText_.end());
        m.insert(QStringLiteral("current"), i == activeField_);
        out << m;
    }
    return out;
}

std::optional<double> SketchModel::parseField(const su::FieldSpec& spec, const QString& text) const
{
    QString t = text.trimmed();
    if (t.isEmpty())
        return std::nullopt;
    if (spec.angle) {
        t.remove(QStringLiteral("°")).remove(QStringLiteral("deg"));
        t.replace(QLatin1Char(','), QLatin1Char('.'));
        bool ok = false;
        const double deg = t.trimmed().toDouble(&ok);
        return ok && std::isfinite(deg) ? std::optional<double>(deg * su::kPi / 180) : std::nullopt;
    }
    t.replace(QLatin1Char(','), QLatin1Char('.'));
    const double mm = units_ ? units_->parseLength(t) : t.toDouble();
    if (!std::isfinite(mm) || !(mm > 0))
        return std::nullopt;
    return mm;
}

void SketchModel::applyTyped()
{
    for (const su::FieldSpec& f : engine_.fields()) {
        const auto it = typedText_.find(f.key);
        engine_.setTyped(f.key, it != typedText_.end() ? parseField(f, it->second) : std::nullopt);
    }
    if (pointerIn_) {
        if (const auto uv = toPlane(pointer_))
            hoverTool(*uv, snapTolerance(pointer_), true);
    }
}

void SketchModel::afterToolInput()
{
    if (engine_.typed().empty()) {
        typedText_.clear();
        activeField_ = -1;
    }
    updateOverlay();
    emit fieldsChanged();
    updateHint();
}

// ---------- pointer ----------
double SketchModel::snapPixels() const
{
    return theme_ ? theme_->spacingS() : 8.0;
}

double SketchModel::snapTolerance(QPointF pos) const
{
    const auto a = toPlane(pos);
    const auto b = toPlane(pos + QPointF(snapPixels(), 0));
    if (!a || !b)
        return 1.0;
    return std::max(1e-9, su::distance(*a, *b));
}

std::optional<Vec2> SketchModel::toPlane(QPointF viewPos) const
{
    if (!view_)
        return std::nullopt;
    const render::Camera cam = view_->camera();
    const int w = std::max(1, static_cast<int>(std::lround(view_->width())));
    const int h = std::max(1, static_cast<int>(std::lround(view_->height())));
    const render::Ray ray = render::cameraRay(cam, viewPos.x(), viewPos.y(), w, h);
    const auto hit = nav::rayPlane(ray, plane_.origin, plane_.normal);
    if (!hit)
        return std::nullopt;
    const Vec3 d = v3sub(*hit, plane_.origin);
    return Vec2{v3dot(d, plane_.xDir), v3dot(d, yDirOf(plane_))};
}

std::optional<QPointF> SketchModel::toView(Vec2 planePoint) const
{
    if (!view_)
        return std::nullopt;
    return nav::project(view_->camera(), worldOf(plane_, planePoint), view_->width(), view_->height());
}

QPointF SketchModel::mapToView(double u, double v) const
{
    return toView(Vec2{u, v}).value_or(QPointF());
}

void SketchModel::pointerMove(QPointF pos, Qt::KeyboardModifiers mods)
{
    if (!active_)
        return;
    if (inputHook_.move && !dragging_ && inputHook_.move(pos, mods))
        return;
    // Qt Quick repeats a hover at the same place after frames: answering it would ask for the next frame.
    if (pointerIn_ && pos == pointer_ && !press_.down && !dragging_)
        return;
    pointer_ = pos;
    pointerIn_ = true;
    const auto uv = toPlane(pos);
    if (!uv)
        return;
    if (dragging_) {
        if (drag_ && !dragFinishing_)
            drag_->move(dragTarget(su::add(*uv, dragGrabOffset_), mods));
        return;
    }
    const double tol = snapTolerance(pos);
    if (press_.down && engine_.kind() == su::ToolKind::Select) {
        if (!press_.moved) {
            const QPointF d = pos - press_.at;
            if (std::hypot(d.x(), d.y()) > snapPixels() / 2) {
                press_.moved = true;
                if (press_.hit.kind != su::SketchView::Hit::Kind::None && !pending_) {
                    const auto start = toPlane(press_.at);
                    startDrag(press_.hit, start.value_or(*uv));
                    if (drag_)
                        drag_->move(dragTarget(su::add(*uv, dragGrabOffset_), mods));
                }
            }
        }
        return;
    }
    if (engine_.kind() == su::ToolKind::Select) {
        const su::SketchView::Hit h = display_.hit(*uv, tol);
        if (h.kind != hover_.kind || h.id != hover_.id) {
            hover_ = h;
            updateOverlay();
        }
        return;
    }
    hoverTool(*uv, tol, !(mods & Qt::AltModifier));
    updateOverlay();
    emit fieldsChanged();
}

void SketchModel::pointerPress(QPointF pos, Qt::KeyboardModifiers mods)
{
    if (!active_)
        return;
    if (inputHook_.press && !dragging_ && inputHook_.press(pos, mods))
        return;
    pointer_ = pos;
    press_ = {};
    press_.down = true;
    press_.at = pos;
    press_.mods = mods;
    if (const auto uv = toPlane(pos))
        press_.hit = display_.hit(*uv, snapTolerance(pos));
}

void SketchModel::pointerRelease(QPointF pos, Qt::KeyboardModifiers mods)
{
    if (!active_)
        return;
    if (inputHook_.release && !dragging_ && !press_.down && inputHook_.release(pos, mods))
        return;
    const Pending press = press_;
    press_ = {};
    if (dragging_) {
        if (drag_ && !dragFinishing_) {
            if (const auto uv = toPlane(pos))
                drag_->move(dragTarget(su::add(*uv, dragGrabOffset_), mods));
            dragFinishing_ = true;
            drag_->finish();
        }
        return;
    }
    if (!press.down)
        return;
    const auto uv = toPlane(pos);
    if (!uv)
        return;
    if (engine_.kind() == su::ToolKind::Select) {
        if (press.moved)
            return;
        const su::SketchView::Hit h = display_.hit(*uv, snapTolerance(pos));
        const bool toggle = mods & Qt::ControlModifier;
        const bool addTo = mods & Qt::ShiftModifier;
        if (h.kind == su::SketchView::Hit::Kind::None) {
            if (!toggle && !addTo)
                selected_.clear();
        } else if (toggle) {
            if (!selected_.erase(h.id))
                selected_.insert(h.id);
        } else if (addTo) {
            selected_.insert(h.id);
        } else {
            selected_ = {h.id};
        }
        emit selectionChanged();
        updateOverlay();
        return;
    }
    hoverTool(*uv, snapTolerance(pos), !(mods & Qt::AltModifier));
    apply(engine_.click(display_));
    afterToolInput();
}

void SketchModel::pointerDoubleClick(QPointF pos, Qt::KeyboardModifiers mods)
{
    if (active_ && inputHook_.doubleClick && inputHook_.doubleClick(pos, mods))
        return;
    if (!active_ || engine_.kind() != su::ToolKind::Select)
        return;
    const auto uv = toPlane(pos);
    if (!uv)
        return;
    const su::SketchView::Hit h = display_.hit(*uv, snapTolerance(pos));
    if (h.kind == su::SketchView::Hit::Kind::None)
        return;
    for (const sketch::Constraint& c : model_.constraints) {
        const bool dimension =
            c.type == sketch::ConstraintType::Distance || c.type == sketch::ConstraintType::DistanceX ||
            c.type == sketch::ConstraintType::DistanceY || c.type == sketch::ConstraintType::Radius ||
            c.type == sketch::ConstraintType::Diameter || c.type == sketch::ConstraintType::Angle;
        if (dimension && std::find(c.refs.begin(), c.refs.end(), h.id) != c.refs.end()) {
            emit constraintEditRequested(qs(c.id.toString()));
            return;
        }
    }
}

void SketchModel::pointerLeave()
{
    pointerIn_ = false;
    if (hover_.kind != su::SketchView::Hit::Kind::None) {
        hover_ = {};
        updateOverlay();
    }
}

// ---------- dragging ----------
void SketchModel::startDrag(const su::SketchView::Hit& hit, Vec2 at)
{
    if (model_.entities.empty())
        return;
    if (const su::ViewPoint* o = display_.origin();
        o != nullptr && hit.kind == su::SketchView::Hit::Kind::Point && hit.id == o->id)
        return; // the origin is fixed: nothing to drag
    sketch::Sketch model = model_;
    if (doc::Document* d = liveDoc()) // T-093: dimension expressions at their values now
        model = api::sketch_edit::withEvaluatedDimensions(*d->state(), std::move(model));
    SketchEntId point;
    dragTempPoint_.reset();
    dragTempConstraint_.reset();
    if (hit.kind == su::SketchView::Hit::Kind::Point) {
        point = hit.id;
        dragGrabOffset_ = su::sub(hit.at, at);
    } else {
        const su::ViewCurve* c = display_.curve(hit.id);
        if (c == nullptr || (c->kind != su::ViewCurve::Kind::Line && c->kind != su::ViewCurve::Kind::Arc &&
                             c->kind != su::ViewCurve::Kind::Circle))
            return;
        point = SketchEntId{Uuid::generate()};
        model.entities.push_back(sketch::Entity{point, sketch::Point{hit.at}, false});
        sketch::Constraint on;
        on.id = Uuid::generate();
        on.type = sketch::ConstraintType::PointOnCurve;
        on.refs = {point, hit.id};
        model.constraints.push_back(on);
        dragTempPoint_ = point;
        dragTempConstraint_ = on.id;
        dragGrabOffset_ = su::sub(hit.at, at);
        std::sort(model.entities.begin(), model.entities.end(),
                  [](const sketch::Entity& x, const sketch::Entity& y) { return x.id < y.id; });
    }
    // Start from the geometry shown (the solved one), so the drag does not jump.
    if (const auto s = solved()) {
        for (sketch::Entity& e : model.entities) {
            if (auto* p = std::get_if<sketch::Point>(&e.geom)) {
                if (const auto q = display_.point(e.id))
                    p->p = *q;
            }
        }
        (void)s;
    }
    dragSteps_ = 0;
    slowestStepMs_ = 0;
    dragFinishing_ = false;
    dragging_ = true;
    selected_.clear();
    emit selectionChanged();
    drag_ = std::make_unique<su::SketchDrag>(this, ++dragSerial_, std::move(model), point,
                                             [this](const su::SketchDrag::Update& u) { onDrag(u); });
    emit draggingChanged();
}

void SketchModel::onDrag(const su::SketchDrag::Update& update)
{
    if (!drag_ || update.serial != drag_->serial())
        return;
    const auto strip = [this](sketch::Sketch s) {
        if (dragTempPoint_) {
            s.entities.erase(std::remove_if(s.entities.begin(), s.entities.end(),
                                            [&](const sketch::Entity& e) { return e.id == *dragTempPoint_; }),
                             s.entities.end());
        }
        if (dragTempConstraint_) {
            s.constraints.erase(
                std::remove_if(s.constraints.begin(), s.constraints.end(),
                               [&](const sketch::Constraint& c) { return c.id == *dragTempConstraint_; }),
                s.constraints.end());
        }
        return s;
    };
    switch (update.kind) {
    case su::SketchDrag::Update::Kind::Started:
        return;
    case su::SketchDrag::Update::Kind::Step:
        ++dragSteps_;
        slowestStepMs_ = std::max(slowestStepMs_, update.stepMs);
        dragSketch_ = strip(update.sketch);
        refreshDisplay();
        return;
    case su::SketchDrag::Update::Kind::Final: {
        sketch::Sketch result = strip(update.sketch);
        drag_.reset();
        dragging_ = false;
        dragFinishing_ = false;
        dragSketch_.reset();
        emit draggingChanged();
        if (!result.entities.empty() && !pending_) {
            run(QStringLiteral("sketch.set"), api::sketch_edit::sketchSetArgs(feature_, result), trs("Drag"));
            lastGood_ = result; // shown until its solve is back, not the shape before the drag
            setModel(std::move(result));
        } else {
            refreshDisplay();
        }
        return;
    }
    case su::SketchDrag::Update::Kind::Failed:
        drag_.reset();
        dragging_ = false;
        dragFinishing_ = false;
        dragSketch_.reset();
        emit draggingChanged();
        if (context_)
            context_->showMessage(trs("The geometry cannot be dragged: %1").arg(qs(update.error)), true);
        refreshDisplay();
        return;
    }
}

// ---------- keyboard ----------
bool SketchModel::wantsKey(const QKeyEvent* e) const
{
    if (!active_)
        return false;
    if (inputHook_.wantsKey && inputHook_.wantsKey(e))
        return true;
    const int key = e->key();
    const bool typing = activeField_ >= 0;
    const bool hasFields = !engine_.fields().empty();
    if (typing && (isPrintable(e) || key == Qt::Key_Backspace || key == Qt::Key_Tab || key == Qt::Key_Backtab))
        return true;
    if (hasFields && startsNumber(e))
        return true;
    if ((key == Qt::Key_Return || key == Qt::Key_Enter) && !(e->modifiers() & Qt::ControlModifier) &&
        (typing || engine_.busy()))
        return true;
    if (key == Qt::Key_Escape)
        return typing || engine_.busy() || engine_.kind() != su::ToolKind::Select || !selected_.empty();
    if ((key == Qt::Key_Delete || key == Qt::Key_Backspace) && !selected_.empty())
        return true;
    // B10: Ctrl+C and Ctrl+V copy the sketch's selection and paste it, in this sketch or another document's.
    if ((e->modifiers() & Qt::ControlModifier) && !typing &&
        ((key == Qt::Key_C && !selected_.empty()) || (key == Qt::Key_V && canPaste())))
        return true;
    return false;
}

bool SketchModel::keyPress(QKeyEvent* e)
{
    if (!active_)
        return false;
    if (inputHook_.keyPress && inputHook_.keyPress(e))
        return true;
    const int key = e->key();
    const std::vector<su::FieldSpec> specs = engine_.fields();
    const bool typing = activeField_ >= 0;
    if ((e->modifiers() & Qt::ControlModifier) && !typing && (key == Qt::Key_C || key == Qt::Key_V))
        return key == Qt::Key_C ? copySelection() : paste();
    if (key == Qt::Key_Escape) {
        if (typing || !typedText_.empty()) {
            typedText_.clear();
            activeField_ = -1;
            applyTyped();
        } else if (engine_.busy()) {
            engine_.cancel();
        } else if (engine_.kind() != su::ToolKind::Select) {
            setTool(QStringLiteral("select"));
            return true;
        } else if (!selected_.empty()) {
            clearSelection();
            return true;
        } else {
            return false;
        }
        afterToolInput();
        return true;
    }
    if ((key == Qt::Key_Tab || key == Qt::Key_Backtab) && !specs.empty() && typing) {
        const int n = static_cast<int>(specs.size());
        activeField_ = (activeField_ + (key == Qt::Key_Tab ? 1 : n - 1)) % n;
        applyTyped();
        emit fieldsChanged();
        return true;
    }
    if ((key == Qt::Key_Return || key == Qt::Key_Enter) && !(e->modifiers() & Qt::ControlModifier)) {
        if (!typing && !engine_.busy())
            return false;
        applyTyped();
        apply(engine_.enter(display_));
        typedText_.clear();
        activeField_ = -1;
        for (const su::FieldSpec& f : engine_.fields())
            engine_.setTyped(f.key, std::nullopt);
        if (pointerIn_) {
            if (const auto uv = toPlane(pointer_))
                hoverTool(*uv, snapTolerance(pointer_), true);
        }
        afterToolInput();
        return true;
    }
    if (key == Qt::Key_Backspace && typing) {
        if (activeField_ < static_cast<int>(specs.size())) {
            const std::string k = specs[static_cast<std::size_t>(activeField_)].key;
            QString& t = typedText_[k];
            t.chop(1);
            if (t.isEmpty())
                typedText_.erase(k);
        }
        applyTyped();
        updateOverlay();
        emit fieldsChanged();
        return true;
    }
    if ((key == Qt::Key_Delete || key == Qt::Key_Backspace) && !selected_.empty()) {
        deleteSelection();
        return true;
    }
    if (!specs.empty() && ((typing && isPrintable(e)) || startsNumber(e))) {
        if (activeField_ < 0 || activeField_ >= static_cast<int>(specs.size()))
            activeField_ = 0;
        typedText_[specs[static_cast<std::size_t>(activeField_)].key] += e->text();
        applyTyped();
        updateOverlay();
        emit fieldsChanged();
        return true;
    }
    return false;
}

// ---------- the overlay ----------
void SketchModel::updateOverlay()
{
    SketchOverlayScene scene;
    scene.revision = overlay_.revision + 1;
    if (!active_ || !view_) {
        overlay_ = std::move(scene);
        glyphs_.clear();
        emit overlayChanged();
        return;
    }
    const render::Camera cam = view_->camera();
    const double w = view_->width(), h = view_->height();
    const auto project = [&](Vec2 p) {
        return nav::project(cam, worldOf(plane_, p), w, h);
    };
    const auto polyline = [&](const std::vector<Vec2>& pts, SketchOverlayScene::Style style, bool dashed) {
        SketchOverlayScene::Line line{style, {}, dashed};
        line.points.reserve(pts.size());
        for (const Vec2& p : pts) {
            const auto q = project(p);
            if (!q)
                return;
            line.points.push_back(*q);
        }
        scene.lines.push_back(std::move(line));
    };
    using S = SketchOverlayScene::Style;
    const S base = status_ == QLatin1String("full")                                           ? S::Constrained
                   : status_ == QLatin1String("over") || status_ == QLatin1String("conflict") ? S::Conflict
                                                                                              : S::Geometry;
    const su::Draft& draft = engine_.draft();
    const std::set<SketchEntId> highlight(draft.highlight.begin(), draft.highlight.end());
    const auto styleOf = [&](const SketchEntId& id, bool construction) {
        if (selected_.count(id))
            return S::Selected;
        if (hover_.kind != su::SketchView::Hit::Kind::None && hover_.id == id)
            return S::Hovered;
        if (highlight.count(id) || externalHighlight_.count(id))
            return S::Highlight;
        if (conflictEntities_.count(id))
            return S::Conflict;
        return construction ? S::Construction : base;
    };
    // The sketch grid (view.sketchGrid): behind everything, through the origin along its axes, spaced as
    // sketch_geom.h gridSpacing says (the step Snap to Grid snaps to). Display only.
    gridDrawn_ = gridOn();
    if (const auto g = gridDrawn_ ? gridNow() : std::nullopt) {
        constexpr double kMaxLines = 400; // per direction; past that (a plane seen edge on) no grid
        std::optional<Vec2> c[4] = {toPlane(QPointF(0, 0)), toPlane(QPointF(w, 0)), toPlane(QPointF(0, h)),
                                    toPlane(QPointF(w, h))};
        if (c[0] && c[1] && c[2] && c[3]) {
            Vec2 lo = *c[0], hi = *c[0];
            for (const auto& p : c) {
                lo = {std::min(lo.x, p->x), std::min(lo.y, p->y)};
                hi = {std::max(hi.x, p->x), std::max(hi.y, p->y)};
            }
            const double s = g->minor;
            const long long x0 = static_cast<long long>(std::ceil(lo.x / s)),
                            x1 = static_cast<long long>(std::floor(hi.x / s));
            const long long y0 = static_cast<long long>(std::ceil(lo.y / s)),
                            y1 = static_cast<long long>(std::floor(hi.y / s));
            if (x1 - x0 < kMaxLines && y1 - y0 < kMaxLines) {
                for (long long i = x0; i <= x1; ++i)
                    polyline({{double(i) * s, lo.y}, {double(i) * s, hi.y}},
                             i % g->majorEvery == 0 ? S::GridMajor : S::GridMinor, false);
                for (long long i = y0; i <= y1; ++i)
                    polyline({{lo.x, double(i) * s}, {hi.x, double(i) * s}},
                             i % g->majorEvery == 0 ? S::GridMajor : S::GridMinor, false);
            }
        }
    }
    // The sketch's origin: its x and y axes, short and of one length on screen, in the axis colours.
    if (const su::ViewPoint* o = display_.origin()) {
        const auto q0 = project(o->p), qx = project(su::add(o->p, {1, 0})), qy = project(su::add(o->p, {0, 1}));
        const double len = theme_ ? theme_->spacingS() * 4.0 : 32.0;
        const auto axis = [&](const std::optional<QPointF>& q, S style) {
            if (!q0 || !q)
                return;
            const QPointF d = *q - *q0;
            const double n = std::hypot(d.x(), d.y());
            if (n > 1e-9)
                scene.lines.push_back({style, {*q0, *q0 + d * (len / n)}, false});
        };
        axis(qx, S::OriginX);
        axis(qy, S::OriginY);
    }
    // Construction control points inside a spline (sketch text's Bezier handles) are not drawn unless picked: a word
    // would be covered in dots.
    std::set<SketchEntId> handles;
    for (const su::ViewCurve& c : display_.curves()) {
        polyline(c.poly, styleOf(c.id, c.construction), c.construction);
        if (c.kind == su::ViewCurve::Kind::Spline && c.points.size() > 2)
            handles.insert(c.points.begin() + 1, c.points.end() - 1);
    }
    for (const su::ViewPoint& p : display_.points()) {
        if (p.construction && handles.count(p.id) && !selected_.count(p.id) &&
            !(hover_.kind != su::SketchView::Hit::Kind::None && hover_.id == p.id))
            continue;
        if (const auto q = project(p.p)) {
            S s = styleOf(p.id, p.construction);
            if (s == S::Construction)
                s = p.origin ? S::Constrained : base; // the origin is fixed
            scene.points.push_back({s, *q});
        }
    }
    for (const auto& pts : draft.curves)
        polyline(pts, S::Preview, engine_.construction());
    for (const auto& [a, b] : draft.guides)
        polyline({a, b}, S::Guide, true);
    for (const Vec2& p : draft.points) {
        if (const auto q = project(p))
            scene.points.push_back({S::Preview, *q});
    }
    overlay_ = std::move(scene);
    // Glyphs and the chips' anchor.
    QVariantList glyphs;
    for (const su::Glyph& g : draft.glyphs) {
        if (const auto q = project(g.at)) {
            QVariantMap m;
            m.insert(QStringLiteral("px"), q->x());
            m.insert(QStringLiteral("py"), q->y());
            m.insert(QStringLiteral("kind"), QString::fromLatin1(su::glyphName(g.kind)));
            glyphs << m;
        }
    }
    glyphs_ = glyphs;
    if (draft.labelAt) {
        if (const auto q = project(*draft.labelAt))
            fieldsAt_ = *q;
    }
    emit overlayChanged();
}

QObject* SketchModel::view() const
{
    return view_.data();
}

void SketchModel::setView(QObject* view)
{
    auto* v = qobject_cast<ViewportItem*>(view);
    if (v == view_)
        return;
    for (const auto& c : viewConnections_)
        disconnect(c);
    viewConnections_.clear();
    view_ = v;
    if (view_) {
        viewConnections_ << connect(view_, &ViewportItem::cameraChanged, this, [this] {
            if (active_)
                updateOverlay();
        });
        viewConnections_ << connect(view_, &QQuickItem::widthChanged, this, [this] {
            if (active_)
                updateOverlay();
        });
        viewConnections_ << connect(view_, &QQuickItem::heightChanged, this, [this] {
            if (active_)
                updateOverlay();
        });
    }
    emit viewChanged();
}

std::optional<FeatureId> SketchModel::featureId() const
{
    return active_ ? std::optional<FeatureId>(feature_) : std::nullopt;
}

// ---------- commands ----------
QString SketchModel::commandReason(const QString& id) const
{
    if (id.startsWith(QLatin1String("view.toggleSketchGrid"))) // the grid and Snap to Grid
        return active_ ? QString() : trs("Open a sketch first (New Sketch)");
    api::IApp* a = app();
    if (id == QLatin1String("sketch.file.importDxf") || id == QLatin1String("sketch.file.exportDxf")) {
        if (files_ == nullptr || a == nullptr)
            return trs("There is no session");
        api::OpenDocument* od = a->active();
        if (id == QLatin1String("sketch.file.exportDxf")) {
            if (od == nullptr)
                return trs("Open or create a document first");
            return sketchToExport() ? QString() : trs("Edit or select a sketch first");
        }
        if (od != nullptr && od->readOnly)
            return trs("The document is read-only");
        return {};
    }
    if (id == QLatin1String("feature.sketch.add") || id == QLatin1String("sketch.mode.new")) {
        if (a == nullptr)
            return trs("There is no session");
        api::OpenDocument* od = a->active();
        if (od == nullptr)
            return trs("Open or create a document first");
        if (od->readOnly)
            return trs("The document is read-only");
        if (active_)
            return trs("A sketch is open; finish it first");
        return {};
    }
    if (!active_)
        return trs("Open a sketch first (New Sketch)");
    if (id == QLatin1String("sketch.mode.finish"))
        return {};
    if (id == QLatin1String("sketch.edit.copy"))
        return selected_.empty() ? trs("Select sketch geometry first") : QString();
    if (id == QLatin1String("sketch.edit.paste"))
        return canPaste() ? QString() : trs("Copy sketch geometry first");
    if (id.startsWith(QLatin1String("sketch.tool.")))
        return {};
    return trs("Unknown sketch command");
}

bool SketchModel::runCommand(const QString& id)
{
    if (id == QLatin1String("view.toggleSketchGrid")) {
        if (!active_ || !settings_)
            return false;
        settings_->set(QStringLiteral("view.sketchGrid"), !gridOn());
        return true;
    }
    if (id == QLatin1String("view.toggleSketchGridSnap")) {
        if (!active_ || !settings_)
            return false;
        settings_->set(QStringLiteral("view.sketchGridSnap"), !gridSnapOn());
        return true;
    }
    if (id == QLatin1String("feature.sketch.add") || id == QLatin1String("sketch.mode.new")) {
        newSketch();
        return true;
    }
    if (id == QLatin1String("sketch.mode.finish")) {
        finish();
        return true;
    }
    if (id == QLatin1String("sketch.edit.copy"))
        return copySelection();
    if (id == QLatin1String("sketch.edit.paste"))
        return paste();
    if (id == QLatin1String("sketch.file.importDxf")) {
        if (!files_)
            return false;
        files_->requestImport();
        return true;
    }
    if (id == QLatin1String("sketch.file.exportDxf")) {
        if (!files_)
            return false;
        files_->requestExport(QStringLiteral("dxf"));
        return true;
    }
    if (id == QLatin1String("sketch.tool.construction")) {
        toggleConstruction();
        return true;
    }
    if (id == QLatin1String("sketch.tool.mirror") || id == QLatin1String("sketch.tool.linearPattern") ||
        id == QLatin1String("sketch.tool.circularPattern") || id == QLatin1String("sketch.tool.project")) {
        openOperation(id.mid(12));
        return true;
    }
    if (id.startsWith(QLatin1String("sketch.tool."))) {
        cancelOperation(); // a drawing tool closes the mirror / pattern options
        setTool(id.mid(12));
        return true;
    }
    return false;
}

} // namespace ray::ui
