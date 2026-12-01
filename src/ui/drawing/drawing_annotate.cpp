// Dimensions and annotations in the drawing view (drawing_model.h, "Annotate"): the tools that place them, the
// selection, edits, moves, deletes and re-attaching, and the dimension style. Every pick and preview is made on a
// worker from the snapshot the sheet on screen was made from (DrawingModel::Refreshed), so the UI thread never reads
// the kernel; every change is one undo step through the document's drawing.* actions, named after what it changed.
//
// The tool interaction (one model for all tools):
//   - hover    the pointer's sheet point is picked on a worker (api::drawing::pickGeometry within the snap tolerance
//              the sheet item gives: its snap radius in pixels at the current zoom); the first candidate the tool
//              takes (points before whole edges, nearest first) is the snap the sheet item marks. Once the tool has
//              what it needs, the hover moves the live preview of the annotation instead (composed on a worker).
//   - click    picks the snap as the next reference while the tool takes more; otherwise (no snap, or the tool has
//              all it takes) it places the text there and adds the annotation (the tool then starts again). A
//              note's clicks are leader points (on the part or free) until Enter; then a click places the text and
//              its text is typed (Enter adds it). Centre marks and centre lines are added on their last pick.
//   - Enter    finishes a set (ordinate, baseline, chain) or a re-attach of one at the pointer, ends a note's leaders,
//              adds the typed note.
//   - Esc      drops the picks; with none, ends the tool.
// Clicks are queued in order while their picks are made; Esc and a new tool drop the queued ones.
#include "drawing_model.h"

#include "../app_context.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QTimer>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>

namespace ray::ui {

using namespace ray::drawing;
using api::drawing::PickCandidate;

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("ray::ui::Drawings", text);
}

QString qs(const std::string& s)
{
    return QString::fromStdString(s);
}

QString idText(const Uuid& u)
{
    return QString::fromStdString(u.toString());
}

bool boxEmpty(const Box3& b)
{
    return b.min.x > b.max.x || b.min.y > b.max.y;
}

// What a tool's next pick may be.
enum class Accept : std::uint8_t { Any, Circle, Line, Edge, CircleOrLine };

bool accepts(Accept a, const PickCandidate& c)
{
    using S = PickCandidate::Shape;
    switch (a) {
    case Accept::Any:
        return true;
    case Accept::Circle:
        return c.shape == S::Circle || c.shape == S::Arc;
    case Accept::Line:
        return c.shape == S::Line;
    case Accept::Edge:
        return c.shape != S::Point;
    case Accept::CircleOrLine:
        return c.shape == S::Circle || c.shape == S::Arc || c.shape == S::Line;
    }
    return false;
}

bool isRound(const PickCandidate& c)
{
    return c.shape == PickCandidate::Shape::Circle || c.shape == PickCandidate::Shape::Arc;
}

struct ToolSpec {
    const char* id;
    const char* title;
    const char* icon;
    AnnotationKind kind;
    LinearDir dir;
    Arrangement arrangement;
    int minRefs;
    int maxRefs; // -1: any number
    Accept accept;
    bool placesText; // a click places its text; otherwise it is added on its last pick
    bool smart;      // the kind and direction from the picks (suggestDimension)
};

// clang-format off
constexpr ToolSpec kTools[] = {
    {"smart", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Smart Dimension"), "dim-smart", AnnotationKind::Linear, LinearDir::Horizontal, Arrangement::Single, 1, 2, Accept::Any, true, true},
    {"horizontal", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Horizontal Dimension"), "dim-horizontal", AnnotationKind::Linear, LinearDir::Horizontal, Arrangement::Single, 1, 2, Accept::Any, true, false},
    {"vertical", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Vertical Dimension"), "dim-vertical", AnnotationKind::Linear, LinearDir::Vertical, Arrangement::Single, 1, 2, Accept::Any, true, false},
    {"aligned", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Aligned Dimension"), "dim-aligned", AnnotationKind::Linear, LinearDir::Aligned, Arrangement::Single, 1, 2, Accept::Any, true, false},
    {"diameter", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Diameter Dimension"), "dim-diameter", AnnotationKind::Diameter, LinearDir::Horizontal, Arrangement::Single, 1, 1, Accept::Circle, true, false},
    {"radius", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Radius Dimension"), "dim-radius", AnnotationKind::Radius, LinearDir::Horizontal, Arrangement::Single, 1, 1, Accept::Circle, true, false},
    {"angular", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Angle Dimension"), "dim-angular", AnnotationKind::Angular, LinearDir::Horizontal, Arrangement::Single, 2, 2, Accept::Line, true, false},
    {"ordinate", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Ordinate Dimensions"), "dim-ordinate", AnnotationKind::Ordinate, LinearDir::Horizontal, Arrangement::Single, 2, -1, Accept::Any, true, false},
    {"baseline", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Baseline Dimensions"), "dim-baseline", AnnotationKind::Linear, LinearDir::Horizontal, Arrangement::Baseline, 2, -1, Accept::Any, true, false},
    {"chain", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Chain Dimensions"), "dim-chain", AnnotationKind::Linear, LinearDir::Horizontal, Arrangement::Chain, 2, -1, Accept::Any, true, false},
    {"holeCallout", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Hole Callout"), "dim-hole", AnnotationKind::HoleCallout, LinearDir::Horizontal, Arrangement::Single, 1, 1, Accept::Edge, true, false},
    {"note", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Note"), "dim-note", AnnotationKind::Note, LinearDir::Horizontal, Arrangement::Single, 0, -1, Accept::Any, true, false},
    {"surfaceFinish", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Surface Finish"), "dim-finish", AnnotationKind::SurfaceFinish, LinearDir::Horizontal, Arrangement::Single, 0, 1, Accept::Any, true, false},
    {"datum", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Datum Feature"), "dim-datum", AnnotationKind::Datum, LinearDir::Horizontal, Arrangement::Single, 1, 1, Accept::Edge, true, false},
    {"featureControl", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Feature Control Frame"), "dim-fcf", AnnotationKind::FeatureControl, LinearDir::Horizontal, Arrangement::Single, 0, 1, Accept::Any, true, false},
    {"centreMark", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Centre Mark"), "dim-centreMark", AnnotationKind::CentreMark, LinearDir::Horizontal, Arrangement::Single, 1, 1, Accept::Circle, false, false},
    {"centreLine", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Centre Line"), "dim-centreLine", AnnotationKind::CentreLine, LinearDir::Horizontal, Arrangement::Single, 2, 2, Accept::CircleOrLine, false, false},
};

constexpr const char* kGdtNames[] = {
    QT_TRANSLATE_NOOP("ray::ui::Drawings", "Straightness"), QT_TRANSLATE_NOOP("ray::ui::Drawings", "Flatness"),
    QT_TRANSLATE_NOOP("ray::ui::Drawings", "Circularity"), QT_TRANSLATE_NOOP("ray::ui::Drawings", "Cylindricity"),
    QT_TRANSLATE_NOOP("ray::ui::Drawings", "Profile of a line"), QT_TRANSLATE_NOOP("ray::ui::Drawings", "Profile of a surface"),
    QT_TRANSLATE_NOOP("ray::ui::Drawings", "Perpendicularity"), QT_TRANSLATE_NOOP("ray::ui::Drawings", "Parallelism"),
    QT_TRANSLATE_NOOP("ray::ui::Drawings", "Angularity"), QT_TRANSLATE_NOOP("ray::ui::Drawings", "Position"),
    QT_TRANSLATE_NOOP("ray::ui::Drawings", "Concentricity"), QT_TRANSLATE_NOOP("ray::ui::Drawings", "Symmetry"),
    QT_TRANSLATE_NOOP("ray::ui::Drawings", "Circular runout"), QT_TRANSLATE_NOOP("ray::ui::Drawings", "Total runout"),
};
// clang-format on
constexpr int kGdtCount = static_cast<int>(std::size(kGdtNames));

struct ViewToolSpec {
    const char* id;
    const char* title;
    const char* icon;
};
constexpr ViewToolSpec kViewTools[] = {
    {"section", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Section View"), "view-section"},
    {"detail", QT_TRANSLATE_NOOP("ray::ui::Drawings", "Detail View"), "view-detail"},
};

const ToolSpec* findTool(const QString& name)
{
    for (const ToolSpec& t : kTools) {
        if (name == QLatin1String(t.id))
            return &t;
    }
    return nullptr;
}

const char* kindName(AnnotationKind k)
{
    switch (k) {
    case AnnotationKind::Linear:
        return "linear";
    case AnnotationKind::Diameter:
        return "diameter";
    case AnnotationKind::Radius:
        return "radius";
    case AnnotationKind::Angular:
        return "angular";
    case AnnotationKind::Ordinate:
        return "ordinate";
    case AnnotationKind::HoleCallout:
        return "holeCallout";
    case AnnotationKind::Note:
        return "note";
    case AnnotationKind::SurfaceFinish:
        return "surfaceFinish";
    case AnnotationKind::Datum:
        return "datum";
    case AnnotationKind::FeatureControl:
        return "featureControl";
    case AnnotationKind::CentreMark:
        return "centreMark";
    case AnnotationKind::CentreLine:
        return "centreLine";
    }
    return "linear";
}

// A dimension: a measured value with tolerances (a hole callout too has prefix and suffix).
bool isDimension(AnnotationKind k)
{
    return k == AnnotationKind::Linear || k == AnnotationKind::Diameter || k == AnnotationKind::Radius ||
           k == AnnotationKind::Angular || k == AnnotationKind::Ordinate;
}

// The tool that places an annotation like `a` (re-attach).
QString toolFor(const Annotation& a)
{
    switch (a.kind) {
    case AnnotationKind::Linear:
        if (a.arrangement == Arrangement::Baseline)
            return QStringLiteral("baseline");
        if (a.arrangement == Arrangement::Chain)
            return QStringLiteral("chain");
        return a.dir == LinearDir::Vertical  ? QStringLiteral("vertical")
               : a.dir == LinearDir::Aligned ? QStringLiteral("aligned")
                                             : QStringLiteral("horizontal");
    default:
        return QString::fromLatin1(kindName(a.kind));
    }
}

const char* toleranceName(Tolerance::Kind k)
{
    switch (k) {
    case Tolerance::Kind::None:
        return "none";
    case Tolerance::Kind::Symmetric:
        return "symmetric";
    case Tolerance::Kind::Deviation:
        return "deviation";
    case Tolerance::Kind::Limits:
        return "limits";
    case Tolerance::Kind::Fit:
        return "fit";
    }
    return "none";
}

std::optional<Tolerance::Kind> toleranceKind(const QString& s)
{
    for (const Tolerance::Kind k : {Tolerance::Kind::None, Tolerance::Kind::Symmetric, Tolerance::Kind::Deviation,
                                    Tolerance::Kind::Limits, Tolerance::Kind::Fit}) {
        if (s == QLatin1String(toleranceName(k)))
            return k;
    }
    return std::nullopt;
}

const char* processName(FinishProcess p)
{
    return p == FinishProcess::RemovalRequired     ? "required"
           : p == FinishProcess::RemovalProhibited ? "prohibited"
                                                   : "any";
}

FinishProcess processOf(const QString& s)
{
    if (s == QLatin1String("required"))
        return FinishProcess::RemovalRequired;
    if (s == QLatin1String("prohibited"))
        return FinishProcess::RemovalProhibited;
    return FinishProcess::Any;
}

const char* modifierName(MaterialModifier m)
{
    return m == MaterialModifier::Mmc ? "mmc" : m == MaterialModifier::Lmc ? "lmc" : "none";
}

MaterialModifier modifierOf(const QString& s)
{
    if (s == QLatin1String("mmc"))
        return MaterialModifier::Mmc;
    if (s == QLatin1String("lmc"))
        return MaterialModifier::Lmc;
    return MaterialModifier::None;
}

// The next datum letter the sheet does not use (I, O and Q are skipped: they read as numbers).
QString nextDatumLetter(const Sheet* s)
{
    std::set<std::string> used;
    if (s != nullptr) {
        for (const Annotation& a : s->annotations) {
            if (a.kind == AnnotationKind::Datum)
                used.insert(a.label);
        }
    }
    for (char c = 'A'; c <= 'Z'; ++c) {
        if (c == 'I' || c == 'O' || c == 'Q')
            continue;
        if (!used.count(std::string(1, c)))
            return QString(QChar::fromLatin1(c));
    }
    return QStringLiteral("A");
}

// The annotation `a` alone resolved and drawn on a copy of the snapshot's drawing: only its prims are kept.
struct Composed {
    SheetGraphics graphics;
    std::string text; // its text, one line
    AnnotationStatus status = AnnotationStatus::Pending;
};
Result<Composed> composeOne(const doc::DocState& state, const doc::BuildResult& build, const DrawingId& drawingId,
                            std::size_t sheetIndex, const SheetState& sheetState, const Annotation& a,
                            const CancelToken& cancel, bool draw)
{
    const Drawing* found = state.drawings ? state.drawings->find(drawingId) : nullptr;
    if (found == nullptr || sheetIndex >= found->sheets.size())
        return tl::unexpected(Error{ErrorCode::NotFound, "The drawing is gone", {}});
    Drawing d = *found;
    Sheet& s = d.sheets[sheetIndex];
    s.annotations = {a};
    auto resolved = api::drawing::resolveAnnotations(state, build, d, sheetIndex, &cancel);
    if (!resolved)
        return tl::unexpected(resolved.error());
    Composed out;
    if (auto it = resolved->find(a.id); it != resolved->end()) {
        out.status = it->second.status;
        for (const std::string& line : it->second.text)
            out.text += (out.text.empty() ? "" : " ") + line;
    }
    if (!draw)
        return out;
    SheetState only;
    if (auto g = sheetState.geometry.find(a.view); g != sheetState.geometry.end())
        only.geometry.emplace(g->first, g->second);
    only.stale = sheetState.stale;
    only.annotations = std::move(*resolved);
    SheetGraphics all = composeSheet(d, sheetIndex, only);
    out.graphics.size = all.size;
    for (Prim& p : all.prims) {
        if (p.annotation && *p.annotation == a.id)
            out.graphics.prims.push_back(std::move(p));
    }
    out.graphics.annotations = std::move(all.annotations);
    return out;
}

// `a` with its text placed clear of the sheet (api::drawing::placeText) when `clear`; as it is otherwise or when that
// cannot be done.
Annotation placedClear(const doc::DocState& state, const doc::BuildResult& build, const DrawingId& drawingId,
                       std::size_t sheetIndex, const SheetGraphics& graphics, const SheetState& sheetState,
                       const Annotation& a, bool clear, const CancelToken& cancel)
{
    if (!clear)
        return a;
    const Drawing* d = state.drawings ? state.drawings->find(drawingId) : nullptr;
    if (d == nullptr)
        return a;
    Annotation out = a;
    if (auto at = api::drawing::placeText(state, build, *d, sheetIndex, graphics, sheetState, a, &cancel))
        out.textPos = *at;
    return out;
}

} // namespace

// ---------- properties ----------
QVariantList DrawingModel::tools() const
{
    QVariantList out;
    // The view tools (drawing_views.cpp) first.
    for (const auto& [id, title, icon] : kViewTools)
        out << QVariantMap{{QStringLiteral("id"), QString::fromLatin1(id)},
                           {QStringLiteral("title"), tr(title)},
                           {QStringLiteral("icon"), QString::fromLatin1(icon)},
                           {QStringLiteral("command"), QStringLiteral("drawings.tool.") + QString::fromLatin1(id)}};
    for (const ToolSpec& t : kTools)
        out << QVariantMap{{QStringLiteral("id"), QString::fromLatin1(t.id)},
                           {QStringLiteral("title"), tr(t.title)},
                           {QStringLiteral("icon"), QString::fromLatin1(t.icon)},
                           {QStringLiteral("command"), QStringLiteral("drawings.tool.") + QString::fromLatin1(t.id)}};
    return out;
}

QStringList DrawingModel::gdtNames() const
{
    QStringList out;
    for (const char* n : kGdtNames)
        out << tr(n);
    return out;
}

const Annotation* DrawingModel::findAnnotationById(const QString& id) const
{
    const Sheet* s = sheet();
    return s != nullptr ? findAnnotation(*s, AnnotationId{Uuid::fromString(id.toStdString())}) : nullptr;
}

QString DrawingModel::annotationTitle(const Annotation& a, const std::string& text) const
{
    const QString value = qs(text).trimmed();
    const bool known = !value.isEmpty() && !value.contains(QLatin1Char('?'));
    switch (a.kind) {
    case AnnotationKind::Linear:
        if (a.arrangement == Arrangement::Baseline)
            return tr("Baseline Dimensions");
        if (a.arrangement == Arrangement::Chain)
            return tr("Chain Dimensions");
        [[fallthrough]];
    case AnnotationKind::Diameter:
    case AnnotationKind::Radius:
    case AnnotationKind::Angular:
        return known ? tr("Dimension %1").arg(value) : tr("Dimension");
    case AnnotationKind::Ordinate:
        return tr("Ordinate Dimensions");
    case AnnotationKind::HoleCallout:
        return known ? tr("Hole Callout %1").arg(value.section(QLatin1Char(' '), 0, 1)) : tr("Hole Callout");
    case AnnotationKind::Note:
        return tr("Note");
    case AnnotationKind::SurfaceFinish:
        return tr("Surface Finish");
    case AnnotationKind::Datum:
        return a.label.empty() ? tr("Datum") : tr("Datum %1").arg(qs(a.label));
    case AnnotationKind::FeatureControl:
        return tr("Feature Control Frame");
    case AnnotationKind::CentreMark:
        return tr("Centre Mark");
    case AnnotationKind::CentreLine:
        return tr("Centre Line");
    }
    return tr("Annotation");
}

QVariantList DrawingModel::annotations() const
{
    QVariantList out;
    const Sheet* s = sheet();
    if (!graphics_ || !shown_ || s == nullptr || !isOpen())
        return out;
    for (const PlacedAnnotation& p : graphics_->annotations) {
        const Annotation* a = findAnnotation(*s, p.id);
        if (a == nullptr)
            continue;
        std::string text;
        if (auto r = shown_->sheetState.annotations.find(p.id); r != shown_->sheetState.annotations.end()) {
            for (const std::string& line : r->second.text)
                text += (text.empty() ? "" : " ") + line;
        }
        const bool empty = boxEmpty(p.box);
        out << QVariantMap{
            {QStringLiteral("id"), idText(p.id.value)},
            {QStringLiteral("kind"), QString::fromLatin1(kindName(a->kind))},
            {QStringLiteral("title"), annotationTitle(*a, p.status == AnnotationStatus::Broken ? "?" : text)},
            {QStringLiteral("view"), idText(p.view.value)},
            {QStringLiteral("status"), p.status == AnnotationStatus::Ok       ? QStringLiteral("ok")
                                       : p.status == AnnotationStatus::Broken ? QStringLiteral("broken")
                                                                              : QStringLiteral("pending")},
            {QStringLiteral("reason"), qs(p.reason)},
            {QStringLiteral("text"), qs(text)},
            {QStringLiteral("x"), empty ? p.textAt.x : p.box.min.x},
            {QStringLiteral("y"), empty ? p.textAt.y : p.box.min.y},
            {QStringLiteral("width"), empty ? 0.0 : p.box.max.x - p.box.min.x},
            {QStringLiteral("height"), empty ? 0.0 : p.box.max.y - p.box.min.y},
        };
    }
    return out;
}

QString DrawingModel::brokenText() const
{
    if (brokenCount_ <= 0)
        return {};
    return brokenCount_ == 1 ? tr("1 dimension needs attention") : tr("%1 dimensions need attention").arg(brokenCount_);
}

void DrawingModel::setSelectedAnnotations(const QStringList& ids)
{
    if (ids == selectedAnnotations_)
        return;
    selectedAnnotations_ = ids;
    if (!ids.isEmpty() && !selected_.isEmpty())
        selected_.clear(); // a view and annotations are not selected together
    emit selectionChanged();
}

QVariantMap DrawingModel::annotation() const
{
    if (selectedAnnotations_.size() != 1)
        return {};
    const Annotation* a = findAnnotationById(selectedAnnotations_.front());
    const Drawing* d = drawing();
    if (a == nullptr || d == nullptr)
        return {};
    QVariantMap m;
    for (const QVariant& v : annotations()) {
        if (v.toMap().value(QStringLiteral("id")).toString() == selectedAnnotations_.front())
            m = v.toMap();
    }
    if (m.isEmpty())
        return {};
    const bool angle = a->kind == AnnotationKind::Angular;
    const double perMm = d->units == UnitSystem::Inch ? 1.0 / 25.4 : 1.0;
    const double k = angle ? 180.0 / std::numbers::pi : perMm;
    m[QStringLiteral("shown")] = m.value(QStringLiteral("text")); // as written on the sheet
    m[QStringLiteral("text")] = qs(a->text);                      // its own: the note, or the value written
    m[QStringLiteral("prefix")] = qs(a->prefix);
    m[QStringLiteral("suffix")] = qs(a->suffix);
    m[QStringLiteral("tolerance")] = QString::fromLatin1(toleranceName(a->tolerance.kind));
    m[QStringLiteral("upper")] = a->tolerance.upper * k;
    m[QStringLiteral("lower")] = a->tolerance.lower * k;
    m[QStringLiteral("fit")] = qs(a->tolerance.fit);
    // Its own decimal places, -1 for the style's (styleDecimals) and the tolerance's, -1 for the value's.
    m[QStringLiteral("decimals")] = a->decimals ? *a->decimals : -1;
    m[QStringLiteral("tolDecimals")] = a->tolerance.decimals ? *a->tolerance.decimals : -1;
    m[QStringLiteral("styleDecimals")] = angle ? d->style.angleDecimals : d->style.decimals;
    m[QStringLiteral("roughness")] = a->roughness;
    m[QStringLiteral("process")] = QString::fromLatin1(processName(a->process));
    m[QStringLiteral("label")] = qs(a->label);
    m[QStringLiteral("characteristic")] = static_cast<int>(a->characteristic);
    m[QStringLiteral("tolValue")] = a->tolValue * perMm;
    m[QStringLiteral("diameterZone")] = a->diameterZone;
    m[QStringLiteral("modifier")] = QString::fromLatin1(modifierName(a->modifier));
    QStringList datums;
    for (std::size_t i = 0; i < 3; ++i)
        datums << (i < a->datums.size() ? qs(a->datums[i]) : QString());
    m[QStringLiteral("datums")] = datums;
    QStringList last;
    for (const std::string& line : a->lastGood)
        last << qs(line);
    m[QStringLiteral("lastGood")] = last.join(QLatin1Char(' ')); // kept while broken ("" none)
    m[QStringLiteral("isValue")] = isDimension(a->kind);
    m[QStringLiteral("angle")] = angle;
    m[QStringLiteral("unit")] = angle                          ? QStringLiteral("°")
                                : d->units == UnitSystem::Inch ? QStringLiteral("in")
                                                               : QStringLiteral("mm");
    return m;
}

QVariantMap DrawingModel::dimStyle() const
{
    const Drawing* d = drawing();
    if (d == nullptr)
        return {};
    return {{QStringLiteral("standard"),
             d->style.standard == DimStandard::Asme ? QStringLiteral("asme") : QStringLiteral("iso")},
            {QStringLiteral("decimals"), d->style.decimals},
            {QStringLiteral("angleDecimals"), d->style.angleDecimals},
            {QStringLiteral("textHeight"), d->style.textHeight},
            {QStringLiteral("arrowLength"), d->style.arrowLength},
            {QStringLiteral("unit"), d->units == UnitSystem::Inch ? QStringLiteral("in") : QStringLiteral("mm")}};
}

void DrawingModel::updateAnnotationState()
{
    int broken = 0;
    std::set<QString> there;
    if (graphics_) {
        for (const PlacedAnnotation& p : graphics_->annotations) {
            there.insert(idText(p.id.value));
            if (p.status == AnnotationStatus::Broken)
                ++broken;
        }
    }
    brokenCount_ = broken;
    QStringList keep;
    for (const QString& id : selectedAnnotations_) {
        if (there.count(id))
            keep << id;
    }
    selectedAnnotations_ = keep;
    // A dragged annotation's preview goes once the sheet shows it where it was dropped.
    if (pendingMove_) {
        const Sheet* s = sheet();
        const Annotation* a = s != nullptr ? findAnnotation(*s, pendingMove_->first) : nullptr;
        if (a == nullptr || (std::abs(a->textPos.x - pendingMove_->second.x) < 1e-6 &&
                             std::abs(a->textPos.y - pendingMove_->second.y) < 1e-6)) {
            pendingMove_.reset();
            if (tool_.name.isEmpty() && previewOf_) {
                preview_.reset();
                previewOf_.reset();
                emit previewChanged();
            }
        }
    }
}

void DrawingModel::keepLastValues(const Refreshed& r)
{
    doc::Document* d = liveDoc();
    const Drawing* dr = r.state && r.state->drawings ? r.state->drawings->find(r.drawingId) : nullptr;
    // Only a sheet made from the document's state and its own build says what measures now.
    if (d == nullptr || dr == nullptr || r.sheetIndex >= dr->sheets.size() || !r.build || r.state != d->state() ||
        d->builtState() != r.state)
        return;
    // A new step (not an undo or redo, nor a document just opened) may keep or clear values; any other only notes them.
    const bool fresh = d->undoCount() > 0 && d->redoCount() == 0 && keptFor_ != r.state;
    std::vector<std::pair<AnnotationId, std::vector<std::string>>> changes;
    int kept = 0;
    for (const Annotation& a : dr->sheets[r.sheetIndex].annotations) {
        const auto res = r.sheetState.annotations.find(a.id);
        if (res == r.sheetState.annotations.end())
            continue;
        if (res->second.status == AnnotationStatus::Ok) {
            lastOk_[a.id] = res->second.text;
            if (!a.lastGood.empty())
                changes.emplace_back(a.id, std::vector<std::string>{}); // it measures again: the old one goes
        } else if (res->second.status == AnnotationStatus::Broken) {
            const auto was = lastOk_.find(a.id);
            if (was != lastOk_.end()) {
                if (!was->second.empty() && was->second != a.lastGood) {
                    changes.emplace_back(a.id, was->second);
                    ++kept;
                }
                lastOk_.erase(was); // kept once: an undo of the keep step is not done again
            }
        }
    }
    api::IApp* a = app();
    const api::OpenDocument* od = a != nullptr ? a->findDocument(docId_) : nullptr;
    if (!fresh || changes.empty() || od == nullptr || od->readOnly)
        return;
    keptFor_ = r.state;
    const int n = static_cast<int>(changes.size());
    QString label;
    if (kept == 0)
        label = n == 1 ? tr("Clear Last Value of Dimension") : tr("Clear Last Values of %1 Dimensions").arg(n);
    else
        label = n == 1 ? tr("Keep Last Value of Broken Dimension") : tr("Keep Last Values of %1 Dimensions").arg(n);
    const doc::Command cmd = api::drawing::annotationRememberCommand(r.drawingId, changes);
    runEdit(cmd.name, cmd.argsJson, label);
}

// ---------- selection ----------
QString DrawingModel::annotationAt(double x, double y, double tol) const
{
    if (!graphics_)
        return {};
    QString best;
    double bestArea = 0;
    for (const PlacedAnnotation& p : graphics_->annotations) {
        if (boxEmpty(p.box) || x < p.box.min.x - tol || x > p.box.max.x + tol || y < p.box.min.y - tol ||
            y > p.box.max.y + tol)
            continue;
        const double area = (p.box.max.x - p.box.min.x + 2 * tol) * (p.box.max.y - p.box.min.y + 2 * tol);
        if (best.isEmpty() || area < bestArea) {
            best = idText(p.id.value);
            bestArea = area;
        }
    }
    return best;
}

void DrawingModel::selectAnnotation(const QString& id, bool add)
{
    if (id.isEmpty()) {
        setSelectedAnnotations({});
        return;
    }
    QStringList next = add ? selectedAnnotations_ : QStringList();
    if (add && next.contains(id))
        next.removeAll(id);
    else
        next << id;
    setSelectedAnnotations(next);
}

void DrawingModel::clearSelection()
{
    setSelectedView(QString());
    setSelectedAnnotations({});
}

bool DrawingModel::selectNextBroken()
{
    if (!graphics_)
        return false;
    std::vector<QString> broken;
    for (const PlacedAnnotation& p : graphics_->annotations) {
        if (p.status == AnnotationStatus::Broken)
            broken.push_back(idText(p.id.value));
    }
    if (broken.empty())
        return false;
    std::size_t next = 0;
    if (selectedAnnotations_.size() == 1) {
        auto it = std::find(broken.begin(), broken.end(), selectedAnnotations_.front());
        if (it != broken.end())
            next = (static_cast<std::size_t>(it - broken.begin()) + 1) % broken.size();
    }
    setSelectedAnnotations({broken[next]});
    return true;
}

// ---------- the dimension line's grip ----------
namespace {
const PlacedAnnotation* placedIn(const SheetGraphics* g, const AnnotationId& id)
{
    if (g == nullptr)
        return nullptr;
    for (const PlacedAnnotation& p : g->annotations) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}
} // namespace

std::optional<DrawingModel::Grip> DrawingModel::dimLineGrip() const
{
    if (!graphics_ || selectedAnnotations_.size() != 1 || !tool_.name.isEmpty())
        return std::nullopt;
    const AnnotationId id{Uuid::fromString(selectedAnnotations_.front().toStdString())};
    const PlacedAnnotation* p = placedIn(graphics_.get(), id);
    if (p == nullptr || !p->line || p->status != AnnotationStatus::Ok)
        return std::nullopt;
    // A quarter of the line in from the end farther from the text, so the grip is clear of it.
    const Vec2 a = p->line->a, b = p->line->b;
    const Vec2 ab{b.x - a.x, b.y - a.y};
    const double l2 = ab.x * ab.x + ab.y * ab.y;
    const double t = l2 > 1e-12 ? ((p->textAt.x - a.x) * ab.x + (p->textAt.y - a.y) * ab.y) / l2 : 0.5;
    const double k = t >= 0.5 ? 0.25 : 0.75;
    Grip g;
    g.kind = Grip::Kind::DimLine;
    g.view = p->view;
    g.at = Vec2{a.x + ab.x * k, a.y + ab.y * k};
    g.annotation = p->id;
    return g;
}

std::optional<DrawingModel::GripShape> DrawingModel::dimLinePreview(const Grip& grip, Vec2 at) const
{
    const PlacedAnnotation* p = grip.annotation ? placedIn(graphics_.get(), *grip.annotation) : nullptr;
    if (p == nullptr || !p->line)
        return std::nullopt;
    const Vec2 n = p->line->normal;
    const double delta = (at.x - grip.at.x) * n.x + (at.y - grip.at.y) * n.y;
    GripShape out;
    out.a = Vec2{p->line->a.x + n.x * delta, p->line->a.y + n.y * delta};
    out.b = Vec2{p->line->b.x + n.x * delta, p->line->b.y + n.y * delta};
    return out;
}

bool DrawingModel::dropDimLine(const Grip& grip, Vec2 at)
{
    const PlacedAnnotation* p = grip.annotation ? placedIn(graphics_.get(), *grip.annotation) : nullptr;
    const Annotation* cur = grip.annotation ? findAnnotationById(idText(grip.annotation->value)) : nullptr;
    if (p == nullptr || !p->line || cur == nullptr || !drawing_)
        return false;
    const Vec2 n = p->line->normal;
    const double delta = (at.x - grip.at.x) * n.x + (at.y - grip.at.y) * n.y;
    if (!std::isfinite(delta) || std::abs(delta) < 1e-6)
        return false;
    Annotation a = *cur;
    a.lineOffset = p->line->offset + delta; // the text rides on the line, where it is along it
    std::string text;
    if (shown_) {
        if (auto r = shown_->sheetState.annotations.find(a.id); r != shown_->sheetState.annotations.end())
            text = r->second.text.empty() ? std::string() : r->second.text.front();
    }
    const doc::Command cmd = api::drawing::annotationEditCommand(*drawing_, a);
    return runEdit(cmd.name, cmd.argsJson, tr("Move Line of %1").arg(annotationTitle(*cur, text)));
}

Annotation DrawingModel::textMoved(const Annotation& a, double dx, double dy) const
{
    Annotation moved = a;
    moved.textPos = Vec2{a.textPos.x + dx, a.textPos.y + dy};
    // A dimension whose line has its own place: the text moves along the line, and across it takes the line along
    // (a text drag still moves the whole dimension; the line's grip moves the line alone).
    if (a.lineOffset) {
        if (const PlacedAnnotation* p = placedIn(graphics_.get(), a.id); p != nullptr && p->line)
            moved.lineOffset = *a.lineOffset + dx * p->line->normal.x + dy * p->line->normal.y;
    }
    return moved;
}

// ---------- edits ----------
bool DrawingModel::moveAnnotation(const QString& id, double dx, double dy)
{
    const Annotation* a = findAnnotationById(id);
    if (a == nullptr || !std::isfinite(dx) || !std::isfinite(dy) || (dx == 0 && dy == 0))
        return false;
    const Annotation shifted = textMoved(*a, dx, dy);
    const Vec2 to = shifted.textPos;
    std::string text;
    if (shown_) {
        if (auto r = shown_->sheetState.annotations.find(a->id); r != shown_->sheetState.annotations.end())
            text = r->second.text.empty() ? std::string() : r->second.text.front();
    }
    const doc::Command cmd = shifted.lineOffset != a->lineOffset
                                 ? api::drawing::annotationEditCommand(*drawing_, shifted)
                                 : api::drawing::annotationMoveCommand(*drawing_, a->id, to);
    pendingMove_ = std::make_pair(a->id, to);
    const AnnotationId moved = a->id;
    QPointer<DrawingModel> self(this);
    QTimer::singleShot(3000, this, [self, moved] {
        // Should the move fail, its preview goes after a moment.
        if (self && self->pendingMove_ && self->pendingMove_->first == moved) {
            self->pendingMove_.reset();
            if (self->tool_.name.isEmpty() && self->previewOf_) {
                self->preview_.reset();
                self->previewOf_.reset();
                emit self->previewChanged();
            }
        }
    });
    return runEdit(cmd.name, cmd.argsJson, tr("Move %1").arg(annotationTitle(*a, text)));
}

bool DrawingModel::removeAnnotations(const QStringList& ids)
{
    const Sheet* s = sheet();
    if (s == nullptr || ids.isEmpty())
        return false;
    std::vector<AnnotationId> list;
    QString title;
    for (const QString& id : ids) {
        if (const Annotation* a = findAnnotationById(id)) {
            list.push_back(a->id);
            std::string text;
            if (shown_) {
                if (auto r = shown_->sheetState.annotations.find(a->id); r != shown_->sheetState.annotations.end())
                    text = r->second.text.empty() ? std::string() : r->second.text.front();
            }
            title = annotationTitle(*a, text);
        }
    }
    if (list.empty())
        return false;
    const QString label =
        list.size() == 1 ? tr("Delete %1").arg(title) : tr("Delete %1 Annotations").arg(static_cast<int>(list.size()));
    const doc::Command cmd = api::drawing::annotationRemoveCommand(*drawing_, list);
    setSelectedAnnotations({});
    return runEdit(cmd.name, cmd.argsJson, label);
}

bool DrawingModel::removeSelected()
{
    if (!selectedAnnotations_.isEmpty())
        return removeAnnotations(selectedAnnotations_);
    if (!selected_.isEmpty())
        return removeView(selected_);
    return false;
}

bool DrawingModel::editAnnotation(const QString& id, const QString& field, const QVariant& value)
{
    const Annotation* cur = findAnnotationById(id);
    const Drawing* d = drawing();
    if (cur == nullptr || d == nullptr)
        return false;
    Annotation a = *cur;
    const bool angle = a.kind == AnnotationKind::Angular;
    const double mmPer = d->units == UnitSystem::Inch ? 25.4 : 1.0;
    const double k = angle ? std::numbers::pi / 180.0 : mmPer;
    const auto number = [&](double* out, double scale) {
        bool ok = false;
        const double v = value.toDouble(&ok);
        if (!ok || !std::isfinite(v))
            return false;
        *out = v * scale;
        return true;
    };
    const std::string text = value.toString().toStdString();
    if (field == QLatin1String("text")) {
        a.text = text;
    } else if (field == QLatin1String("prefix")) {
        a.prefix = text;
    } else if (field == QLatin1String("suffix")) {
        a.suffix = text;
    } else if (field == QLatin1String("tolerance")) {
        const auto kind = toleranceKind(value.toString());
        if (!kind)
            return false;
        a.tolerance.kind = *kind;
        // A fit tolerance needs its class (a stored one without is refused): it starts as H7, to be typed over.
        if (*kind == Tolerance::Kind::Fit && a.tolerance.fit.empty())
            a.tolerance.fit = "H7";
    } else if (field == QLatin1String("upper")) {
        if (!number(&a.tolerance.upper, k))
            return false;
    } else if (field == QLatin1String("lower")) {
        if (!number(&a.tolerance.lower, k))
            return false;
    } else if (field == QLatin1String("fit")) {
        a.tolerance.fit = value.toString().trimmed().toStdString();
    } else if (field == QLatin1String("decimals") || field == QLatin1String("tolDecimals")) {
        // 0 to 8 places; anything else (-1, "") goes back to the style's (the value's for the tolerance).
        bool ok = false;
        const int n = value.toInt(&ok);
        std::optional<int>& slot = field == QLatin1String("decimals") ? a.decimals : a.tolerance.decimals;
        slot = ok && n >= 0 && n <= 8 ? std::optional<int>(n) : std::nullopt;
    } else if (field == QLatin1String("roughness")) {
        if (!number(&a.roughness, 1.0) || a.roughness < 0)
            return false;
    } else if (field == QLatin1String("process")) {
        a.process = processOf(value.toString());
    } else if (field == QLatin1String("label")) {
        const QString l = value.toString().trimmed().toUpper();
        if (l.isEmpty())
            return false;
        a.label = l.toStdString();
    } else if (field == QLatin1String("characteristic")) {
        const int c = value.toInt();
        if (c < 0 || c >= kGdtCount)
            return false;
        a.characteristic = static_cast<Gdt>(c);
    } else if (field == QLatin1String("tolValue")) {
        if (!number(&a.tolValue, mmPer) || a.tolValue < 0)
            return false;
    } else if (field == QLatin1String("diameterZone")) {
        a.diameterZone = value.toBool();
    } else if (field == QLatin1String("modifier")) {
        a.modifier = modifierOf(value.toString());
    } else if (field.startsWith(QLatin1String("datum")) && field.size() == 6 && field[5].isDigit()) {
        const int i = field[5].digitValue();
        if (i < 0 || i > 2)
            return false;
        a.datums.resize(3);
        a.datums[static_cast<std::size_t>(i)] = value.toString().trimmed().toUpper().toStdString();
        while (!a.datums.empty() && a.datums.back().empty())
            a.datums.pop_back();
    } else {
        return false;
    }
    // One that measures keeps no old value: an edit of it takes the old one away.
    if (shown_) {
        if (auto r = shown_->sheetState.annotations.find(a.id);
            r != shown_->sheetState.annotations.end() && r->second.status == AnnotationStatus::Ok)
            a.lastGood.clear();
    }
    // Nothing changed: no undo step.
    const std::string before = api::drawing::annotationEditCommand(*drawing_, *cur).argsJson;
    const doc::Command cmd = api::drawing::annotationEditCommand(*drawing_, a);
    if (cmd.argsJson == before)
        return true;
    std::string shownText;
    if (shown_) {
        if (auto r = shown_->sheetState.annotations.find(a.id); r != shown_->sheetState.annotations.end())
            shownText = r->second.text.empty() ? std::string() : r->second.text.front();
    }
    return runEdit(cmd.name, cmd.argsJson, tr("Edit %1").arg(annotationTitle(*cur, shownText)));
}

bool DrawingModel::setDimStyle(const QString& field, const QVariant& value)
{
    const Drawing* cur = drawing();
    if (cur == nullptr)
        return false;
    Drawing d = *cur;
    DimStyle& st = d.style;
    if (field == QLatin1String("standard")) {
        const DimStandard want = value.toString() == QLatin1String("asme") ? DimStandard::Asme : DimStandard::Iso;
        if (want == st.standard)
            return true;
        const std::string extra = st.extraJson;
        st = defaultDimStyle(want, d.units);
        st.extraJson = extra;
    } else if (field == QLatin1String("decimals") || field == QLatin1String("angleDecimals")) {
        bool ok = false;
        const int v = value.toInt(&ok);
        if (!ok)
            return false;
        (field == QLatin1String("decimals") ? st.decimals : st.angleDecimals) = std::clamp(v, 0, 8);
    } else if (field == QLatin1String("textHeight") || field == QLatin1String("arrowLength")) {
        bool ok = false;
        const double v = value.toDouble(&ok);
        if (!ok || !std::isfinite(v))
            return false;
        (field == QLatin1String("textHeight") ? st.textHeight : st.arrowLength) = std::clamp(v, 0.5, 20.0);
    } else {
        return false;
    }
    if (st == cur->style)
        return true;
    return setDrawing(d, tr("Edit Dimension Style"));
}

// ---------- the tools ----------
QString DrawingModel::toolTitle() const
{
    for (const auto& [id, title, icon] : kViewTools) {
        if (tool_.name == QLatin1String(id))
            return tr(title);
    }
    const ToolSpec* t = findTool(tool_.name);
    if (t == nullptr)
        return {};
    return tool_.reattach ? tr("Re-attach: %1").arg(tr(t->title)) : tr(t->title);
}

bool DrawingModel::toolBusy() const
{
    return !clicks_.empty() || commitsPending_ > 0 || previewBusy_;
}

bool DrawingModel::startTool(const QString& name)
{
    if (name == QLatin1String("section") || name == QLatin1String("detail"))
        return startViewTool(name);
    const ToolSpec* t = findTool(name);
    if (t == nullptr || !isOpen())
        return false;
    if (tool_.name == name && !tool_.reattach) {
        endTool(); // the same tool again ends it
        return true;
    }
    const QString why = commandReason(QStringLiteral("drawings.tool.") + name);
    if (!why.isEmpty()) {
        showMessage(tr("Cannot place it: %1").arg(why), true);
        return false;
    }
    endTool();
    tool_.name = name;
    setSelectedAnnotations({});
    setSelectedView(QString());
    // The options' defaults, kept from one use to the next; the datum takes the next free letter.
    const auto byDefault = [this](const char* key, const QVariant& v) {
        if (!toolOptions_.contains(QLatin1String(key)))
            toolOptions_[QLatin1String(key)] = v;
    };
    byDefault("text", QString());
    byDefault("roughness", 3.2);
    byDefault("process", QStringLiteral("required"));
    byDefault("characteristic", static_cast<int>(Gdt::Position));
    byDefault("tolValue", drawing() != nullptr && drawing()->units == UnitSystem::Inch ? 0.005 : 0.1);
    byDefault("diameterZone", true);
    byDefault("modifier", QStringLiteral("none"));
    byDefault("datum0", QStringLiteral("A"));
    byDefault("datum1", QString());
    byDefault("datum2", QString());
    if (t->kind == AnnotationKind::Datum)
        toolOptions_[QStringLiteral("label")] = nextDatumLetter(sheet());
    if (t->kind == AnnotationKind::Note)
        toolOptions_[QStringLiteral("text")] = QString();
    emit toolOptionsChanged();
    toolUpdated();
    return true;
}

bool DrawingModel::reattach(const QString& id)
{
    const Annotation* a = findAnnotationById(id);
    if (a == nullptr)
        return false;
    const AnnotationId target = a->id;
    const QString name = toolFor(*a);
    if (!startTool(name))
        return false;
    if (tool_.name != name) // it was the tool in use: started again
        startTool(name);
    tool_.reattach = target;
    toolUpdated();
    return true;
}

void DrawingModel::endTool()
{
    ++toolSerial_;
    clicks_.clear();
    hoverJob_.cancel();
    ++hoverSerial_;
    previewJob_.cancel();
    ++previewSerial_;
    previewBusy_ = false;
    const bool had = !tool_.name.isEmpty();
    tool_ = ToolState{};
    if (snap_) {
        snap_.reset();
        emit snapChanged();
    }
    if (preview_ && !pendingMove_) {
        preview_.reset();
        previewOf_.reset();
        emit previewChanged();
    }
    if (had)
        emit toolChanged();
}

void DrawingModel::toolUpdated()
{
    emit toolChanged();
    requestPreview();
}

void DrawingModel::cancelTool()
{
    if (tool_.name.isEmpty())
        return;
    if (isViewTool()) {
        // Back to picking the view; from there, the tool ends.
        if (tool_.stage == 0 && clicks_.empty()) {
            endTool();
            return;
        }
        ++toolSerial_;
        clicks_.clear();
        const QString name = tool_.name;
        const auto cursor = tool_.cursor;
        tool_ = ToolState{};
        tool_.name = name;
        tool_.cursor = cursor;
        if (snap_) {
            snap_.reset();
            emit snapChanged();
        }
        emit toolChanged();
        viewToolPreview();
        return;
    }
    if (tool_.picks.empty() && !tool_.typing && !tool_.leadersDone && clicks_.empty()) {
        endTool();
        return;
    }
    // Drop the picks (and the clicks on their way); the tool stays.
    ++toolSerial_;
    clicks_.clear();
    const auto reattachOf = tool_.reattach;
    const auto cursor = tool_.cursor;
    const QString name = tool_.name;
    tool_ = ToolState{};
    tool_.name = name;
    tool_.reattach = reattachOf;
    tool_.cursor = cursor;
    if (preview_) {
        preview_.reset();
        previewOf_.reset();
        emit previewChanged();
    }
    emit toolChanged();
}

void DrawingModel::setToolOption(const QString& key, const QVariant& value)
{
    if (toolOptions_.value(key) == value)
        return;
    toolOptions_[key] = value;
    emit toolOptionsChanged();
    requestPreview();
}

QString DrawingModel::toolPrompt() const
{
    if (isViewTool())
        return viewToolPrompt();
    const ToolSpec* t = findTool(tool_.name);
    if (t == nullptr)
        return {};
    const std::size_t n = tool_.picks.size();
    if (tool_.typing)
        return tr("Type the note's text, then press Enter (Shift+Enter starts a new line)");
    if (tool_.reattach) {
        const Annotation* a = findAnnotationById(idText(tool_.reattach->value));
        const int need = a != nullptr ? static_cast<int>(a->refs.size()) : 0;
        if (t->minRefs != t->maxRefs && (t->maxRefs < 0 || t->kind == AnnotationKind::Note))
            return tr("Pick the references again in order (%1 picked); Enter finishes").arg(n);
        return tr("Pick reference %1 of %2 again").arg(n + 1).arg(need);
    }
    const bool firstIsPoint =
        n > 0 && tool_.picks[0].candidate && tool_.picks[0].candidate->shape == PickCandidate::Shape::Point;
    const QString place = tr("click where the dimension goes");
    switch (t->kind) {
    case AnnotationKind::Linear:
        if (t->arrangement != Arrangement::Single) {
            if (n == 0)
                return t->arrangement == Arrangement::Baseline ? tr("Pick the base point or edge")
                                                               : tr("Pick the first point");
            if (n == 1)
                return tr("Pick the next point");
            return tr("Pick the next point; Enter, or a click away from the part, places the set");
        }
        if (n == 0)
            return t->smart ? tr("Pick an edge, a point or a circle to dimension")
                            : tr("Pick a line, or the first of two points");
        if (n == 1)
            return firstIsPoint ? tr("Pick the second point") : tr("Pick a second point or edge, or %1").arg(place);
        return tr("Now %1").arg(place);
    case AnnotationKind::Diameter:
    case AnnotationKind::Radius:
        return n == 0 ? tr("Pick a circle or an arc") : tr("Now %1").arg(place);
    case AnnotationKind::Angular:
        return n == 0   ? tr("Pick the first line")
               : n == 1 ? tr("Pick the second line")
                        : tr("Click where the angle goes");
    case AnnotationKind::Ordinate:
        return n == 0 ? tr("Pick the origin")
                      : tr("Pick the next point; Enter, or a click away from the part, places the values");
    case AnnotationKind::HoleCallout:
        return n == 0 ? tr("Pick an edge of a hole, in any view") : tr("Click where the callout goes");
    case AnnotationKind::Note:
        return tool_.leadersDone ? tr("Click where the note goes")
                                 : tr("Click where a leader points (on the part, or free); Enter when the leaders "
                                      "are done");
    case AnnotationKind::SurfaceFinish:
        return n == 0 ? tr("Pick the edge it applies to, or click where the symbol goes")
                      : tr("Click where the symbol goes");
    case AnnotationKind::Datum:
        return n == 0 ? tr("Pick the datum feature's edge") : tr("Click where the datum symbol goes");
    case AnnotationKind::FeatureControl:
        return n == 0 ? tr("Pick the feature for a leader, or click where the frame goes")
                      : tr("Click where the frame goes");
    case AnnotationKind::CentreMark:
        return tr("Pick a circle or an arc");
    case AnnotationKind::CentreLine:
        return n == 0 ? tr("Pick the first circle or line") : tr("Pick the second circle or line");
    }
    return {};
}

bool DrawingModel::toolCanFinish() const
{
    const ToolSpec* t = findTool(tool_.name);
    if (t == nullptr)
        return false;
    const int n = static_cast<int>(tool_.picks.size());
    if (tool_.typing)
        return true;
    if (t->kind == AnnotationKind::Note && !tool_.leadersDone)
        return true;
    if (tool_.reattach)
        return t->maxRefs < 0 && n >= t->minRefs;
    return t->placesText && n >= t->minRefs && tool_.cursor.has_value() && t->kind != AnnotationKind::Note;
}

std::optional<ViewId> DrawingModel::viewFor(Vec2 at) const
{
    if (!graphics_)
        return std::nullopt;
    std::optional<ViewId> best;
    double bestScore = 0;
    for (const PlacedView& p : graphics_->views) {
        if (boxEmpty(p.box))
            continue;
        const double dx = std::max({p.box.min.x - at.x, 0.0, at.x - p.box.max.x});
        const double dy = std::max({p.box.min.y - at.y, 0.0, at.y - p.box.max.y});
        // Inside: the smallest box; outside: the nearest.
        const double area = (p.box.max.x - p.box.min.x) * (p.box.max.y - p.box.min.y);
        const double score = dx == 0 && dy == 0 ? -1e12 + area : std::hypot(dx, dy);
        if (!best || score < bestScore) {
            best = p.id;
            bestScore = score;
        }
    }
    return best;
}

std::optional<Annotation> DrawingModel::buildAnnotation(Vec2 textAt, QString* why) const
{
    const ToolSpec* t = findTool(tool_.name);
    const Drawing* d = drawing();
    if (t == nullptr || d == nullptr || !graphics_)
        return std::nullopt;
    const std::vector<ToolPick>& picks = tool_.picks;
    const auto refFor = [](const ToolPick& p, bool centre) {
        return centre ? p.centre : p.ref;
    };
    const auto say = [why](const QString& s) {
        if (why != nullptr)
            *why = s;
        return std::nullopt;
    };
    // A dimension measures to a circle's centre (a single line: its length).
    const auto dimensionRefs = [&](AnnotationKind kind) {
        std::vector<GeomRef> refs;
        for (const ToolPick& p : picks) {
            const bool round = p.candidate && isRound(*p.candidate);
            refs.push_back(refFor(p, round && (kind == AnnotationKind::Linear || kind == AnnotationKind::Ordinate)));
        }
        return refs;
    };
    if (tool_.reattach) {
        const Annotation* original = findAnnotationById(idText(tool_.reattach->value));
        if (original == nullptr)
            return say(tr("The annotation is gone"));
        Annotation a = *original;
        if (picks.size() < static_cast<std::size_t>(std::max(1, t->minRefs)))
            return say(toolPrompt());
        a.view = picks.front().view;
        a.lastGood.clear(); // its new references measure afresh
        a.refs = isDimension(a.kind) ? dimensionRefs(a.kind) : std::vector<GeomRef>{};
        if (!isDimension(a.kind)) {
            for (const ToolPick& p : picks)
                a.refs.push_back(p.ref);
        }
        return a;
    }
    if (static_cast<int>(picks.size()) < t->minRefs)
        return say(toolPrompt());
    Annotation a;
    a.id = AnnotationId{Uuid::generate()};
    a.kind = t->kind;
    a.dir = t->dir;
    a.arrangement = t->arrangement;
    std::optional<ViewId> view = picks.empty() ? viewFor(textAt) : std::optional<ViewId>(picks.front().view);
    if (!view)
        return say(tr("The sheet has no view to put it on"));
    a.view = *view;
    std::vector<PickCandidate> cands;
    for (const ToolPick& p : picks) {
        if (p.candidate)
            cands.push_back(*p.candidate);
    }
    const bool allModel = cands.size() == picks.size();
    if (t->smart) {
        const auto s = allModel ? api::drawing::suggestDimension(cands, textAt) : std::nullopt;
        if (!s)
            return say(picks.size() == 1 ? tr("Pick a second point") : tr("These cannot be dimensioned together"));
        a.kind = s->kind;
        a.dir = s->dir;
    } else if (t->kind == AnnotationKind::Linear && t->arrangement == Arrangement::Single && picks.size() == 1) {
        if (!allModel || cands[0].shape != PickCandidate::Shape::Line)
            return say(tr("Pick a second point"));
    } else if (t->kind == AnnotationKind::Ordinate || t->arrangement != Arrangement::Single) {
        // The direction of a set: by where its text goes from its first two points.
        const auto s =
            allModel && cands.size() >= 2 ? api::drawing::suggestDimension({cands[0], cands[1]}, textAt) : std::nullopt;
        LinearDir dir = LinearDir::Horizontal;
        if (s && s->kind == AnnotationKind::Linear && s->dir != LinearDir::Aligned) {
            dir = s->dir;
        } else if (cands.size() >= 2) {
            const Vec2 p = isRound(cands[0]) ? cands[0].centre : cands[0].at;
            const Vec2 q = isRound(cands[1]) ? cands[1].centre : cands[1].at;
            dir = std::abs(q.x - p.x) >= std::abs(q.y - p.y) ? LinearDir::Horizontal : LinearDir::Vertical;
        }
        a.dir = dir;
    }
    if (a.kind == AnnotationKind::CentreLine && picks.size() == 2 && allModel && isRound(cands[0]) != isRound(cands[1]))
        return say(tr("A centre line goes through two circles, or between two lines"));
    if (isDimension(a.kind)) {
        a.refs = dimensionRefs(a.kind);
        if (a.kind == AnnotationKind::Linear && a.arrangement == Arrangement::Single && picks.size() == 1)
            a.refs = {picks[0].ref}; // a line: its length
    } else {
        for (const ToolPick& p : picks)
            a.refs.push_back(p.ref);
    }
    // Where the text goes, from the view's position; a centre mark or line sits on what it marks.
    Vec2 at = textAt;
    if (a.kind == AnnotationKind::CentreMark && !picks.empty())
        at = picks[0].at;
    else if (a.kind == AnnotationKind::CentreLine && picks.size() == 2)
        at = Vec2{(picks[0].at.x + picks[1].at.x) / 2, (picks[0].at.y + picks[1].at.y) / 2};
    auto pos = api::drawing::textPosition(*graphics_, a.view, at);
    if (!pos)
        return say(qs(pos.error().message));
    a.textPos = *pos;
    // The tool's options.
    const double mmPer = d->units == UnitSystem::Inch ? 25.4 : 1.0;
    switch (a.kind) {
    case AnnotationKind::Note:
        a.text = toolOptions_.value(QStringLiteral("text")).toString().toStdString();
        break;
    case AnnotationKind::SurfaceFinish:
        a.roughness = std::max(0.0, toolOptions_.value(QStringLiteral("roughness")).toDouble());
        a.process = processOf(toolOptions_.value(QStringLiteral("process")).toString());
        break;
    case AnnotationKind::Datum:
        a.label = toolOptions_.value(QStringLiteral("label")).toString().trimmed().toUpper().toStdString();
        if (a.label.empty())
            a.label = "A";
        break;
    case AnnotationKind::FeatureControl: {
        const int c = toolOptions_.value(QStringLiteral("characteristic")).toInt();
        a.characteristic = static_cast<Gdt>(std::clamp(c, 0, kGdtCount - 1));
        a.tolValue = std::max(0.0, toolOptions_.value(QStringLiteral("tolValue")).toDouble() * mmPer);
        a.diameterZone = toolOptions_.value(QStringLiteral("diameterZone")).toBool();
        a.modifier = modifierOf(toolOptions_.value(QStringLiteral("modifier")).toString());
        for (const char* key : {"datum0", "datum1", "datum2"}) {
            const QString v = toolOptions_.value(QLatin1String(key)).toString().trimmed().toUpper();
            if (!v.isEmpty())
                a.datums.push_back(v.toStdString());
        }
        break;
    }
    default:
        break;
    }
    return a;
}

void DrawingModel::startPick(PendingClick* click, Vec2 at, double tol)
{
    api::IApp* a = app();
    const ToolSpec* t = findTool(tool_.name);
    const std::shared_ptr<const Refreshed> snapshot = shown_;
    // A view tool snaps its points (stages 1 and 2) in the view it works on; picking the view, and placing it, need
    // no pick.
    const bool viewPoint = isViewTool() && (tool_.stage == 1 || tool_.stage == 2);
    if (a == nullptr || (t == nullptr && !viewPoint) || !snapshot || !snapshot->build) {
        click->picked = std::make_shared<Picked>();
        return;
    }
    Accept accept = t != nullptr ? t->accept : Accept::Any;
    std::optional<ViewId> only;
    if (viewPoint)
        only = tool_.parent;
    else if (!tool_.picks.empty())
        only = tool_.picks.front().view;
    const std::uint64_t serial = toolSerial_;
    const bool makeRefs = !viewPoint; // a view tool takes the point, not a reference
    JobHandle<std::shared_ptr<const Picked>> job = a->jobs().submit<std::shared_ptr<const Picked>>(
        JobInfo{"Picking on the drawing", JobPriority::Interactive, false},
        [snapshot, at, tol, accept, only, makeRefs](JobContext&) -> Result<std::shared_ptr<const Picked>> {
            auto out = std::make_shared<Picked>();
            const Drawing* d =
                snapshot->state->drawings ? snapshot->state->drawings->find(snapshot->drawingId) : nullptr;
            if (d == nullptr)
                return std::shared_ptr<const Picked>(out);
            out->candidates = api::drawing::pickGeometry(*snapshot->state, *snapshot->build, *d, snapshot->sheetIndex,
                                                         snapshot->graphics, snapshot->sheetState, at, tol, only);
            for (const PickCandidate& c : out->candidates) {
                if (accepts(accept, c)) {
                    out->chosen = c;
                    break;
                }
            }
            if (out->chosen && makeRefs) {
                auto ref = api::drawing::makeReference(*snapshot->build, *out->chosen);
                if (!ref) {
                    out->error = ref.error().message;
                } else {
                    out->ref = *ref;
                    out->centre = *ref;
                    if (isRound(*out->chosen) && out->chosen->point == RefPoint::Edge) {
                        PickCandidate c = *out->chosen;
                        c.point = RefPoint::Centre;
                        if (auto centre = api::drawing::makeReference(*snapshot->build, c))
                            out->centre = *centre;
                    }
                }
            }
            return std::shared_ptr<const Picked>(out);
        });
    QPointer<DrawingModel> self(this);
    job.then([self, serial, click](Result<std::shared_ptr<const Picked>> r) {
        if (!self || serial != self->toolSerial_)
            return; // dropped (Esc, another tool): `click` is gone
        click->picked = r ? *r : std::make_shared<Picked>();
        self->processClicks();
    });
}

void DrawingModel::toolClick(double x, double y, double tol)
{
    if (tool_.name.isEmpty() || !std::isfinite(x) || !std::isfinite(y))
        return;
    auto click = std::make_unique<PendingClick>();
    click->at = Vec2{x, y};
    click->free = toolFree_;
    tool_.cursor = click->at;
    PendingClick* raw = click.get();
    clicks_.push_back(std::move(click));
    if (tool_.typing)
        raw->picked = std::make_shared<Picked>(); // nothing to pick: the note is being typed
    else
        startPick(raw, raw->at, std::max(0.0, tol));
    processClicks();
}

bool DrawingModel::finishTool()
{
    if (tool_.name.isEmpty())
        return false;
    if (!clicks_.empty()) {
        // After the clicks before it.
        auto finish = std::make_unique<PendingClick>();
        finish->finish = true;
        finish->picked = std::make_shared<Picked>();
        clicks_.push_back(std::move(finish));
        return true;
    }
    return applyFinish();
}

void DrawingModel::processClicks()
{
    while (!clicks_.empty() && clicks_.front()->picked) {
        const std::unique_ptr<PendingClick> c = std::move(clicks_.front());
        clicks_.pop_front();
        const std::uint64_t serial = toolSerial_;
        if (c->finish)
            applyFinish();
        else
            applyClick(*c);
        if (serial != toolSerial_)
            return; // the tool changed under it: the queue was dropped
    }
}

void DrawingModel::applyClick(const PendingClick& click)
{
    if (isViewTool()) {
        applyViewClick(click);
        return;
    }
    const ToolSpec* t = findTool(tool_.name);
    if (t == nullptr || tool_.typing)
        return;
    const Picked& p = *click.picked;
    const std::size_t n = tool_.picks.size();
    const Annotation* original = tool_.reattach ? findAnnotationById(idText(tool_.reattach->value)) : nullptr;
    if (tool_.reattach && original == nullptr) {
        endTool();
        return;
    }
    const bool variable = t->minRefs != t->maxRefs;
    const std::size_t need = original != nullptr ? original->refs.size() : 0;
    bool canPick = t->maxRefs < 0 || n < static_cast<std::size_t>(t->maxRefs);
    if (t->kind == AnnotationKind::Note && tool_.leadersDone)
        canPick = false;
    if (original != nullptr && !(variable && t->maxRefs < 0))
        canPick = n < need;
    if (canPick && p.chosen && !p.ref) {
        showMessage(tr("That cannot be referenced: %1").arg(qs(p.error)), true);
        return;
    }
    if (canPick && p.chosen && p.ref) {
        if (n > 0 && p.chosen->view != tool_.picks.front().view) {
            showMessage(tr("Pick in the same view as the first reference"), true);
            return;
        }
        ToolPick pick;
        pick.candidate = p.chosen;
        pick.ref = *p.ref;
        pick.centre = p.centre ? *p.centre : *p.ref;
        pick.at = isRound(*p.chosen) ? p.chosen->centre : p.chosen->at;
        pick.view = p.chosen->view;
        tool_.picks.push_back(std::move(pick));
        if (original != nullptr && !(variable && t->maxRefs < 0) && tool_.picks.size() == need) {
            QString why;
            if (auto a = buildAnnotation(click.at, &why))
                commitAnnotation(*a, true, tr("Re-attach"));
            else
                showMessage(why, true);
            endTool();
            return;
        }
        if (!t->placesText && static_cast<int>(tool_.picks.size()) == t->maxRefs) {
            QString why;
            if (auto a = buildAnnotation(click.at, &why))
                commitAnnotation(*a, false, tr("Add"));
            else
                showMessage(why, true);
            tool_.picks.clear();
        }
        toolUpdated();
        return;
    }
    // Nothing the tool takes here.
    if (t->kind == AnnotationKind::Note && !tool_.leadersDone) {
        // A leader that ends on nothing: a free point of the view.
        const std::optional<ViewId> view = n > 0 ? std::optional<ViewId>(tool_.picks.front().view) : viewFor(click.at);
        if (!view || !graphics_)
            return;
        auto ref = api::drawing::freeReference(*graphics_, *view, click.at);
        if (!ref)
            return;
        ToolPick pick;
        pick.ref = *ref;
        pick.centre = *ref;
        pick.at = click.at;
        pick.view = *view;
        tool_.picks.push_back(std::move(pick));
        toolUpdated();
        return;
    }
    if (original != nullptr) {
        showMessage(toolPrompt(), false);
        return;
    }
    if (static_cast<int>(n) < t->minRefs || !t->placesText) {
        showMessage(toolPrompt(), false);
        return;
    }
    if (t->kind == AnnotationKind::Note) {
        tool_.typing = true;
        tool_.textAt = click.at;
        toolUpdated();
        return;
    }
    QString why;
    if (auto a = buildAnnotation(click.at, &why)) {
        commitAnnotation(*a, false, tr("Add"), placesClear(*a, click.at));
        tool_.picks.clear();
        tool_.leadersDone = false;
        toolUpdated();
    } else {
        showMessage(why, true);
    }
}

bool DrawingModel::applyFinish()
{
    const ToolSpec* t = findTool(tool_.name);
    if (t == nullptr)
        return false;
    const int n = static_cast<int>(tool_.picks.size());
    if (tool_.typing) {
        if (toolOptions_.value(QStringLiteral("text")).toString().trimmed().isEmpty()) {
            showMessage(tr("Type the note's text first"), false);
            return false;
        }
        QString why;
        if (auto a = buildAnnotation(tool_.textAt, &why)) {
            commitAnnotation(*a, false, tr("Add"));
            tool_.picks.clear();
            tool_.typing = false;
            tool_.leadersDone = false;
            toolOptions_[QStringLiteral("text")] = QString();
            emit toolOptionsChanged();
            toolUpdated();
            return true;
        }
        showMessage(why, true);
        return false;
    }
    if (t->kind == AnnotationKind::Note && !tool_.leadersDone && !tool_.reattach) {
        tool_.leadersDone = true;
        toolUpdated();
        return true;
    }
    if (tool_.reattach) {
        if (n < std::max(1, t->minRefs))
            return false;
        QString why;
        if (auto a = buildAnnotation(tool_.cursor.value_or(Vec2{}), &why))
            commitAnnotation(*a, true, tr("Re-attach"));
        else
            showMessage(why, true);
        endTool();
        return true;
    }
    if (!t->placesText || n < t->minRefs || !tool_.cursor)
        return false;
    QString why;
    if (auto a = buildAnnotation(*tool_.cursor, &why)) {
        commitAnnotation(*a, false, tr("Add"), placesClear(*a, *tool_.cursor));
        tool_.picks.clear();
        toolUpdated();
        return true;
    }
    showMessage(why, true);
    return false;
}

void DrawingModel::toolHover(double x, double y, double tol)
{
    if (tool_.name.isEmpty() || !std::isfinite(x) || !std::isfinite(y))
        return;
    tool_.cursor = Vec2{x, y};
    const ToolSpec* t = findTool(tool_.name);
    const std::size_t n = tool_.picks.size();
    const Annotation* original = tool_.reattach ? findAnnotationById(idText(tool_.reattach->value)) : nullptr;
    bool canPick = t != nullptr && !tool_.typing && (t->maxRefs < 0 || n < static_cast<std::size_t>(t->maxRefs));
    if (t != nullptr && t->kind == AnnotationKind::Note && tool_.leadersDone)
        canPick = false;
    if (original != nullptr && t != nullptr && !(t->minRefs != t->maxRefs && t->maxRefs < 0))
        canPick = n < original->refs.size();
    // A view tool snaps its cut line's ends and its circle's centre (not a radius: that is where the pointer is).
    const bool viewTool = isViewTool();
    if (viewTool)
        canPick = tool_.parent && (tool_.stage == 1 || (tool_.stage == 2 && tool_.name == QLatin1String("section")));
    api::IApp* a = app();
    const std::shared_ptr<const Refreshed> snapshot = shown_;
    if (!canPick || a == nullptr || !snapshot || !snapshot->build) {
        if (snap_) {
            snap_.reset();
            emit snapChanged();
        }
    } else {
        hoverJob_.cancel();
        const std::uint64_t serial = ++hoverSerial_;
        const Accept accept = t != nullptr ? t->accept : Accept::Any;
        std::optional<ViewId> only;
        if (viewTool)
            only = tool_.parent;
        else if (n > 0)
            only = tool_.picks.front().view;
        const Vec2 at{x, y};
        hoverJob_ = a->jobs().submit<std::shared_ptr<const Picked>>(
            JobInfo{"Snapping on the drawing", JobPriority::Interactive, false},
            [snapshot, at, tol, accept, only](JobContext&) -> Result<std::shared_ptr<const Picked>> {
                auto out = std::make_shared<Picked>();
                const Drawing* d =
                    snapshot->state->drawings ? snapshot->state->drawings->find(snapshot->drawingId) : nullptr;
                if (d == nullptr)
                    return std::shared_ptr<const Picked>(out);
                const auto all =
                    api::drawing::pickGeometry(*snapshot->state, *snapshot->build, *d, snapshot->sheetIndex,
                                               snapshot->graphics, snapshot->sheetState, at, tol, only);
                for (const PickCandidate& c : all) {
                    if (accepts(accept, c)) {
                        out->chosen = c;
                        break;
                    }
                }
                return std::shared_ptr<const Picked>(out);
            });
        QPointer<DrawingModel> self(this);
        hoverJob_.then([self, serial](Result<std::shared_ptr<const Picked>> r) {
            if (!self || serial != self->hoverSerial_ || self->tool_.name.isEmpty())
                return;
            std::optional<PickCandidate> next = r && *r ? (*r)->chosen : std::nullopt;
            const bool same = next.has_value() == self->snap_.has_value() &&
                              (!next || (next->sub == self->snap_->sub && next->point == self->snap_->point &&
                                         next->view == self->snap_->view && next->body == self->snap_->body &&
                                         next->at.x == self->snap_->at.x && next->at.y == self->snap_->at.y));
            if (!same) {
                self->snap_ = std::move(next);
                emit self->snapChanged();
            }
        });
    }
    if (viewTool)
        viewToolPreview();
    else
        requestPreview();
}

void DrawingModel::requestPreview()
{
    if (tool_.name.isEmpty())
        return;
    if (isViewTool()) {
        viewToolPreview();
        return;
    }
    const ToolSpec* t = findTool(tool_.name);
    std::optional<Annotation> a;
    bool clear = false;
    if (t != nullptr && (tool_.typing || tool_.cursor)) {
        const Vec2 at = tool_.typing ? tool_.textAt : *tool_.cursor;
        // The preview shows once the tool has what it needs (a note: once placed or its leaders done).
        const bool ready = tool_.typing || (t->kind != AnnotationKind::Note && t->placesText &&
                                            static_cast<int>(tool_.picks.size()) >= t->minRefs);
        if (ready && !tool_.reattach) {
            a = buildAnnotation(at, nullptr);
            if (a && a->kind == AnnotationKind::Note && a->text.empty())
                a->text = tr("Note").toStdString(); // the placeholder until something is typed
            clear = a && placesClear(*a, at);
        }
    }
    if (!a) {
        previewJob_.cancel();
        ++previewSerial_;
        previewBusy_ = false;
        if (preview_ && !pendingMove_) {
            preview_.reset();
            previewOf_.reset();
            emit previewChanged();
        }
        return;
    }
    runPreview(*a, std::nullopt, clear);
}

void DrawingModel::runPreview(const Annotation& ann, std::optional<AnnotationId> standsFor, bool clear)
{
    api::IApp* ap = app();
    const std::shared_ptr<const Refreshed> snapshot = shown_;
    if (ap == nullptr || !snapshot || !snapshot->build)
        return;
    previewJob_.cancel();
    const std::uint64_t serial = ++previewSerial_;
    previewBusy_ = true;
    previewJob_ = ap->jobs().submit<std::shared_ptr<const SheetGraphics>>(
        JobInfo{"Previewing a dimension", JobPriority::Interactive, false},
        [snapshot, ann, clear](JobContext& ctx) -> Result<std::shared_ptr<const SheetGraphics>> {
            const Annotation placed =
                placedClear(*snapshot->state, *snapshot->build, snapshot->drawingId, snapshot->sheetIndex,
                            snapshot->graphics, snapshot->sheetState, ann, clear, ctx.cancel);
            auto made = composeOne(*snapshot->state, *snapshot->build, snapshot->drawingId, snapshot->sheetIndex,
                                   snapshot->sheetState, placed, ctx.cancel, true);
            if (!made)
                return tl::unexpected(made.error());
            return std::make_shared<const SheetGraphics>(std::move(made->graphics));
        });
    QPointer<DrawingModel> self(this);
    previewJob_.then([self, serial, standsFor](Result<std::shared_ptr<const SheetGraphics>> r) {
        if (!self || serial != self->previewSerial_)
            return;
        self->previewBusy_ = false;
        if (!r)
            return;
        self->preview_ = *r;
        self->previewOf_ = standsFor;
        emit self->previewChanged();
    });
}

void DrawingModel::dragPreview(const QString& id, double dx, double dy)
{
    const Annotation* a = findAnnotationById(id);
    if (a == nullptr || !tool_.name.isEmpty())
        return;
    runPreview(textMoved(*a, dx, dy), a->id);
}

void DrawingModel::endDragPreview()
{
    if (!tool_.name.isEmpty() || pendingMove_)
        return;
    previewJob_.cancel();
    ++previewSerial_;
    previewBusy_ = false;
    if (preview_) {
        preview_.reset();
        previewOf_.reset();
        emit previewChanged();
    }
}

bool DrawingModel::placesClear(const Annotation& a, Vec2 at) const
{
    // Text a click put on the part (inside its view's box): RayCAD finds it a place clear of the part instead.
    if (a.kind == AnnotationKind::Note || a.kind == AnnotationKind::CentreMark ||
        a.kind == AnnotationKind::CentreLine || tool_.reattach || !graphics_)
        return false;
    const double margin = 1;
    for (const PlacedView& p : graphics_->views) {
        if (p.id == a.view && !boxEmpty(p.box))
            return at.x >= p.box.min.x - margin && at.x <= p.box.max.x + margin && at.y >= p.box.min.y - margin &&
                   at.y <= p.box.max.y + margin;
    }
    return false;
}

void DrawingModel::commitAnnotation(const Annotation& ann, bool edit, const QString& verb, bool clear)
{
    api::IApp* a = app();
    const std::shared_ptr<const Refreshed> snapshot = shown_;
    const Sheet* s = sheet();
    if (a == nullptr || !snapshot || !snapshot->build || s == nullptr || !drawing_)
        return;
    // The label needs the value as written: the annotation alone is resolved on a worker first (its text placed
    // clear of the sheet first, when asked).
    ++commitsPending_;
    const SheetId sheetId = s->id;
    const DrawingId drawingId = *drawing_;
    using Made = std::pair<std::string, Annotation>;
    JobHandle<Made> job = a->jobs().submit<Made>(
        JobInfo{"Measuring a dimension", JobPriority::Interactive, false},
        [snapshot, ann, clear](JobContext& ctx) -> Result<Made> {
            const Annotation placed =
                placedClear(*snapshot->state, *snapshot->build, snapshot->drawingId, snapshot->sheetIndex,
                            snapshot->graphics, snapshot->sheetState, ann, clear, ctx.cancel);
            auto made = composeOne(*snapshot->state, *snapshot->build, snapshot->drawingId, snapshot->sheetIndex,
                                   snapshot->sheetState, placed, ctx.cancel, false);
            if (!made)
                return tl::unexpected(made.error());
            return Made{made->status == AnnotationStatus::Broken ? std::string("?") : made->text, placed};
        });
    QPointer<DrawingModel> self(this);
    job.then([self, original = ann, edit, verb, sheetId, drawingId](Result<Made> r) {
        if (!self)
            return;
        --self->commitsPending_;
        if (!self->drawing_ || *self->drawing_ != drawingId)
            return;
        const Annotation ann = r ? r->second : original;
        const QString label = verb + QLatin1Char(' ') + self->annotationTitle(ann, r ? r->first : std::string());
        const doc::Command cmd = edit ? api::drawing::annotationEditCommand(drawingId, ann)
                                      : api::drawing::annotationAddCommand(drawingId, sheetId, ann);
        self->runEdit(cmd.name, cmd.argsJson, label);
        if (!edit)
            self->setSelectedAnnotations({});
        emit self->toolChanged(); // toolBusy
    });
}

} // namespace ray::ui
