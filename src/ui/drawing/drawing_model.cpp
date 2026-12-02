#include "drawing_model.h"

#include "../app_context.h"
#include "../palette_commands.h"
#include "../session.h"
#include "../ui_commands.h"
#include "sheet_painter.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QStandardPaths>
#include <QtGui/QDesktopServices>

#include <algorithm>
#include <cmath>
#include <set>

namespace ray::ui {

using namespace ray::drawing;

namespace {

// clang-format off
constexpr UiCommand kDrawingCommands[] = {
    {"drawings.new", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "New Drawing from Part"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Makes a 2D drawing of the part: front, top, right and isometric views on one sheet, scaled to fit"), "", CommandContext::Global, "drawing.add"},
    {"drawings.open", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Open Drawing..."),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens one of the document's 2D drawings"), "", CommandContext::Global, ""},
    {"drawings.exportPdf", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Export Drawing as PDF..."),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Writes the open drawing's sheets to a PDF file, one page per sheet, at their true size"), "", CommandContext::Global, ""},
    {"drawings.exportDxf", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Export Drawing Sheet as DXF..."),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Writes the drawing's sheet shown to a DXF file, one layer per line type"), "", CommandContext::Global, ""},
    {"drawings.exportDxfAll", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Export All Drawing Sheets as DXF..."),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Writes every sheet of the drawing to its own DXF file, named after the file you choose with -Sheet1, -Sheet2 and so on"), "", CommandContext::Global, ""},
    {"drawings.print", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Print Drawing..."),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Opens the drawing as a PDF in the system's PDF viewer, to print from there"), "", CommandContext::Global, ""},
    {"drawings.close", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Close Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "File"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Closes the drawing view; the drawing stays in the document"), "", CommandContext::Global, ""},
    // The view tools and sheets (drawing_views.cpp), their keys while a drawing is open.
    {"drawings.tool.section", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing Section View"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Cuts a view along a line you draw on it and places the section, aligned with the view"), "S", CommandContext::Drawing, ""},
    {"drawings.tool.detail", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing Detail View"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Shows a circle of a view enlarged: pick the view, the circle's centre and radius, then where it goes"), "E", CommandContext::Drawing, ""},
    {"drawings.tool.auxiliary", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing Auxiliary View"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Shows an inclined face at its true size: pick the view, the edge the face is seen on, then where the view goes along its normal"), "U", CommandContext::Drawing, ""},
    {"drawings.tool.break", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing Broken View"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Shortens a long view: pick the view, then the two lines between which its middle is left out"), "K", CommandContext::Drawing, ""},
    {"drawings.sheet.add", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Add Drawing Sheet"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Adds a sheet to the drawing, the size, scale and projection of the one shown"), "", CommandContext::Drawing, ""},
    // The dimension and annotation tools (drawing_annotate.cpp), their keys while a drawing is open.
    {"drawings.tool.smart", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing Dimension"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions what you pick on the drawing: a circle's diameter, an arc's radius, a line's length, the angle of two lines or the distance of two points"), "D", CommandContext::Drawing, "drawing.annotation.add"},
    {"drawings.tool.horizontal", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Horizontal Dimension"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions the horizontal distance of two points, or a line's horizontal length"), "H", CommandContext::Drawing, ""},
    {"drawings.tool.vertical", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Vertical Dimension"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions the vertical distance of two points, or a line's vertical length"), "V", CommandContext::Drawing, ""},
    {"drawings.tool.aligned", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Aligned Dimension"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions the true distance of two points, or a line's length, along them"), "A", CommandContext::Drawing, ""},
    {"drawings.tool.diameter", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Diameter Dimension"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions the diameter of a circle or an arc"), "Shift+D", CommandContext::Drawing, ""},
    {"drawings.tool.radius", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Radius Dimension"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions the radius of an arc or a circle"), "R", CommandContext::Drawing, ""},
    {"drawings.tool.angular", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Angle Dimension"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions the angle between two lines, in the sector where you put the text"), "Shift+A", CommandContext::Drawing, ""},
    {"drawings.tool.ordinate", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Ordinate Dimensions"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions points from an origin you pick first, along one direction; Enter finishes"), "O", CommandContext::Drawing, ""},
    {"drawings.tool.baseline", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Baseline Dimensions"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions points from a base you pick first, one line above another; Enter finishes"), "B", CommandContext::Drawing, ""},
    {"drawings.tool.chain", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Chain Dimensions"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Dimensions points one after another in one line; Enter finishes"), "C", CommandContext::Drawing, ""},
    {"drawings.tool.holeCallout", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Hole Callout"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Writes a hole's size, depth, thread and count from its hole feature, by an edge of the hole in any view"), "Shift+H", CommandContext::Drawing, ""},
    {"drawings.tool.note", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Note"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Adds text with leaders: click where they point, Enter, then where the text goes, and type it"), "N", CommandContext::Drawing, ""},
    {"drawings.tool.surfaceFinish", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Surface Finish"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Adds a surface texture symbol with its roughness, on an edge or free"), "Shift+S", CommandContext::Drawing, ""},
    {"drawings.tool.datum", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Datum Feature"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Marks an edge as a datum feature with its letter"), "Shift+T", CommandContext::Drawing, ""},
    {"drawings.tool.featureControl", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Feature Control Frame"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Adds a geometric tolerance: its characteristic, tolerance zone, modifier and datums"), "G", CommandContext::Drawing, ""},
    {"drawings.tool.centreMark", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Centre Mark"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Marks the centre of a circle or arc you pick"), "Shift+C", CommandContext::Drawing, ""},
    {"drawings.tool.centreLine", QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Centre Line"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Drawing"),
     QT_TRANSLATE_NOOP("ray::ui::CommandCatalog", "Draws a centre line through two circles, or between two lines"), "Shift+L", CommandContext::Drawing, ""},
};
// clang-format on

QString tr(const char* text)
{
    return QCoreApplication::translate("ray::ui::Drawings", text);
}

QString qs(const std::string& s)
{
    return QString::fromStdString(s);
}

QString localPath(const QVariant& pathOrUrl)
{
    if (pathOrUrl.typeId() == QMetaType::QUrl)
        return pathOrUrl.toUrl().toLocalFile();
    QString s = pathOrUrl.toString();
    if (s.startsWith(QStringLiteral("file:")))
        s = QUrl(s).toLocalFile();
    return s;
}

// A command's {"...": ...} arguments with the document named first.
std::string withDocument(const std::string& argsJson, const std::string& docId)
{
    const std::string head = R"({"document":")" + docId + "\"";
    if (argsJson.size() <= 2)
        return head + "}";
    return head + "," + argsJson.substr(1);
}

// The same with the undo step's name (the document command actions' "label" argument), when there is one.
std::string withLabel(const std::string& argsJson, const QString& label)
{
    const QString l = label.trimmed().left(200);
    if (l.isEmpty() || argsJson.size() < 2)
        return argsJson;
    const QByteArray quoted = QJsonDocument(QJsonArray{l}).toJson(QJsonDocument::Compact); // ["..."]
    const std::string value = quoted.mid(1, quoted.size() - 2).toStdString();
    if (argsJson.size() == 2)
        return R"({"label":)" + value + "}";
    return R"({"label":)" + value + "," + argsJson.substr(1);
}

std::string number(double v)
{
    return QString::number(std::round(v * 10000.0) / 10000.0, 'f', 4).toStdString();
}

const char* kindName(ViewKind k)
{
    switch (k) {
    case ViewKind::Base:
        return "base";
    case ViewKind::Projected:
        return "projected";
    case ViewKind::Section:
        return "section";
    case ViewKind::Detail:
        return "detail";
    case ViewKind::Auxiliary:
        return "auxiliary";
    }
    return "base";
}

std::optional<Scale> parseScale(const QString& text)
{
    const QStringList parts = text.trimmed().split(QLatin1Char(':'));
    if (parts.size() != 2)
        return std::nullopt;
    bool okA = false, okB = false;
    const int a = parts[0].trimmed().toInt(&okA), b = parts[1].trimmed().toInt(&okB);
    if (!okA || !okB || a < 1 || b < 1 || a > 1000 || b > 1000)
        return std::nullopt;
    return Scale{a, b};
}

std::optional<Side> parseSide(const QString& s)
{
    if (s == QLatin1String("right"))
        return Side::Right;
    if (s == QLatin1String("left"))
        return Side::Left;
    if (s == QLatin1String("top"))
        return Side::Top;
    if (s == QLatin1String("bottom"))
        return Side::Bottom;
    return std::nullopt;
}

std::string sideName(Side s)
{
    switch (s) {
    case Side::Right:
        return "Right";
    case Side::Left:
        return "Left";
    case Side::Top:
        return "Top";
    case Side::Bottom:
        return "Bottom";
    }
    return "View";
}

std::string uniqueViewName(const Sheet& s, const std::string& base)
{
    std::set<std::string> taken;
    for (const View& v : s.views)
        taken.insert(v.name);
    if (!taken.count(base))
        return base;
    for (int i = 2;; ++i) {
        const std::string n = base + " " + std::to_string(i);
        if (!taken.count(n))
            return n;
    }
}

bool boxEmpty(const Box3& b)
{
    return b.min.x > b.max.x || b.min.y > b.max.y;
}

constexpr SheetSize kSizes[] = {SheetSize::A4,    SheetSize::A3,    SheetSize::A2,    SheetSize::A1,
                                SheetSize::A0,    SheetSize::AnsiA, SheetSize::AnsiB, SheetSize::AnsiC,
                                SheetSize::AnsiD, SheetSize::AnsiE};

QString safeFileName(QString s)
{
    static const QString bad = QStringLiteral("<>:\"/\\|?*");
    for (QChar& c : s) {
        if (bad.contains(c) || c.unicode() < 32)
            c = QLatin1Char('_');
    }
    s = s.trimmed();
    return s.isEmpty() ? QStringLiteral("Drawing") : s;
}

} // namespace

std::span<const UiCommand> drawingUiCommands()
{
    return kDrawingCommands;
}

DrawingModel::DrawingModel(AppContext* context, Session* session, QObject* parent)
    : QObject(parent), context_(context), session_(session), cache_(std::make_shared<api::drawing::ViewCache>())
{
    refreshTimer_.setSingleShot(true);
    refreshTimer_.setInterval(0);
    connect(&refreshTimer_, &QTimer::timeout, this, [this] { refresh(); });
    if (session_)
        connect(session_, &Session::documentChanged, this, [this] { attach(); });
    if (context_)
        connect(context_, &AppContext::sessionChanged, this, [this] { attach(); });
    attach();
}

DrawingModel::~DrawingModel()
{
    if (commands_) {
        commands_->setUiHandler(QStringLiteral("drawings."), {});
        commands_->setDrawingProbe({});
    }
    hoverJob_.cancel();
    previewJob_.cancel();
    templatesJob_.cancel();
    clicks_.clear();
    cancelJobs();
    exportJob_.cancel();
    detach();
}

DrawingModel* DrawingModel::create(QQmlEngine* qml, QJSEngine*)
{
    AppContext* context = nullptr;
    Session* session = nullptr;
    CommandCatalog* commands = nullptr;
    if (qml != nullptr) {
        const QString uri = QStringLiteral("RayCad.Ui");
        context = qml->singletonInstance<AppContext*>(uri, QStringLiteral("AppContext"));
        session = qml->singletonInstance<Session*>(uri, QStringLiteral("Session"));
        commands = qml->singletonInstance<CommandCatalog*>(uri, QStringLiteral("Commands"));
    }
    auto* model = new DrawingModel(context, session);
    model->setCommands(commands);
    return model; // owned by the engine
}

void DrawingModel::setCommands(CommandCatalog* commands)
{
    commands_ = commands;
    if (!commands_)
        return;
    QPointer<DrawingModel> self(this);
    commands_->setUiHandler(
        QStringLiteral("drawings."),
        CommandCatalog::UiHandler{
            [self](const QString& id) { return self ? self->commandReason(id) : tr("Not available"); },
            [self](const QString& id) { return self && self->runCommand(id); }});
    // While a drawing is open its view takes the keys: the annotation tools' (CommandContext::Drawing).
    commands_->setDrawingProbe([self] { return self && self->isOpen(); });
}

// ---------- the document ----------
api::IApp* DrawingModel::app() const
{
    return context_ ? context_->app() : nullptr;
}

doc::Document* DrawingModel::liveDoc() const
{
    api::IApp* a = app();
    if (a == nullptr || docId_.empty() || doc_ == nullptr)
        return nullptr;
    api::OpenDocument* od = a->findDocument(docId_);
    return od != nullptr && od->document.get() == doc_ ? doc_ : nullptr;
}

void DrawingModel::attach()
{
    api::IApp* a = app();
    api::OpenDocument* od = a != nullptr ? a->active() : nullptr;
    doc::Document* d = od != nullptr ? od->document.get() : nullptr;
    if (od != nullptr && od->id == docId_ && d == doc_ && liveDoc() != nullptr)
        return; // the same document
    if (isOpen())
        close(); // the document closed or another became active
    detach();
    if (choosing_) {
        choosing_ = false;
        emit choosingChanged();
    }
    if (d != nullptr) {
        docId_ = od->id;
        doc_ = d;
        const std::uint64_t generation = ++docGeneration_;
        QPointer<DrawingModel> self(this);
        listener_ = doc_->subscribe([self, generation](doc::DocStatePtr, doc::BuildResultPtr) {
            if (self && self->docGeneration_ == generation)
                self->onDocument();
        });
    }
    updateDrawingsList();
}

void DrawingModel::detach()
{
    if (doc::Document* d = liveDoc(); d != nullptr && listener_ != 0)
        d->unsubscribe(listener_);
    listener_ = 0;
    doc_ = nullptr;
    docId_.clear();
    ++docGeneration_;
    failed_.clear();
    if (cache_)
        cache_->clear();
}

void DrawingModel::onDocument()
{
    updateDrawingsList();
    if (!isOpen())
        return;
    if (drawing() == nullptr) {
        close(); // undone, or deleted
        return;
    }
    syncSheet();
    emit drawingChanged();
    scheduleRefresh();
}

void DrawingModel::updateDrawingsList()
{
    QVariantList list;
    if (doc::Document* d = liveDoc()) {
        const doc::DocStatePtr state = d->state();
        if (state && state->drawings) {
            for (const Drawing& dr : state->drawings->drawings)
                list << QVariantMap{{QStringLiteral("id"), qs(dr.id.value.toString())},
                                    {QStringLiteral("name"), qs(dr.name)}};
        }
    }
    if (list != drawingsList_) {
        drawingsList_ = list;
        emit drawingsChanged();
    }
}

const Drawing* DrawingModel::drawing() const
{
    doc::Document* d = liveDoc();
    if (d == nullptr || !drawing_)
        return nullptr;
    const doc::DocStatePtr state = d->state();
    return state && state->drawings ? state->drawings->find(*drawing_) : nullptr;
}

const Sheet* DrawingModel::sheet() const
{
    const Drawing* d = drawing();
    return d != nullptr && sheet_ < d->sheets.size() ? &d->sheets[sheet_] : nullptr;
}

// ---------- properties ----------
QString DrawingModel::drawingId() const
{
    return drawing_ ? qs(drawing_->value.toString()) : QString();
}

QString DrawingModel::name() const
{
    const Drawing* d = drawing();
    return d != nullptr ? qs(d->name) : QString();
}

void DrawingModel::setSheetIndex(int index)
{
    const Drawing* d = drawing();
    if (d == nullptr || index < 0 || static_cast<std::size_t>(index) >= d->sheets.size() ||
        static_cast<std::size_t>(index) == sheet_)
        return;
    endTool();
    sheet_ = static_cast<std::size_t>(index);
    sheetId_ = d->sheets[sheet_].id;
    setSelectedView(QString());
    setSelectedAnnotations({});
    emit drawingChanged();
    refresh();
}

int DrawingModel::sheetCount() const
{
    const Drawing* d = drawing();
    return d != nullptr ? static_cast<int>(d->sheets.size()) : 0;
}

QSizeF DrawingModel::sheetSize() const
{
    if (const Sheet* s = sheet()) {
        const Vec2 v = sheetSizeMm(*s);
        return QSizeF(v.x, v.y);
    }
    return {};
}

QString DrawingModel::sheetSizeName() const
{
    const Sheet* s = sheet();
    return s != nullptr ? QString::fromLatin1(drawing::sheetSizeName(s->size)) : QString();
}

QStringList DrawingModel::sheetSizeNames() const
{
    QStringList out;
    for (const SheetSize s : kSizes)
        out << QString::fromLatin1(drawing::sheetSizeName(s));
    out << QString::fromLatin1(drawing::sheetSizeName(SheetSize::Custom));
    return out;
}

QString DrawingModel::sheetScale() const
{
    const Sheet* s = sheet();
    return s != nullptr ? qs(scaleText(s->scale)) : QString();
}

QStringList DrawingModel::scaleChoices() const
{
    return {QStringLiteral("10:1"), QStringLiteral("5:1"),  QStringLiteral("2:1"),  QStringLiteral("1:1"),
            QStringLiteral("1:2"),  QStringLiteral("1:5"),  QStringLiteral("1:10"), QStringLiteral("1:20"),
            QStringLiteral("1:50"), QStringLiteral("1:100")};
}

QString DrawingModel::projection() const
{
    const Sheet* s = sheet();
    return s != nullptr && s->projection == ProjectionAngle::First ? QStringLiteral("first") : QStringLiteral("third");
}

QVariantMap DrawingModel::viewEntry(const PlacedView& placed) const
{
    const Sheet* s = sheet();
    const View* v = s != nullptr ? findView(*s, placed.id) : nullptr;
    QVariantMap m;
    m[QStringLiteral("id")] = qs(placed.id.value.toString());
    m[QStringLiteral("name")] = qs(placed.name);
    const bool empty = boxEmpty(placed.box);
    m[QStringLiteral("x")] = empty ? placed.position.x : placed.box.min.x;
    m[QStringLiteral("y")] = empty ? placed.position.y : placed.box.min.y;
    m[QStringLiteral("width")] = empty ? 0.0 : placed.box.max.x - placed.box.min.x;
    m[QStringLiteral("height")] = empty ? 0.0 : placed.box.max.y - placed.box.min.y;
    m[QStringLiteral("posX")] = placed.position.x;
    m[QStringLiteral("posY")] = placed.position.y;
    m[QStringLiteral("stale")] = placed.stale;
    m[QStringLiteral("missing")] = placed.missing;
    m[QStringLiteral("error")] = qs(placed.error);
    m[QStringLiteral("brokenRef")] = qs(placed.brokenRef);
    QString axis = QStringLiteral("free");
    if (v != nullptr) {
        m[QStringLiteral("kind")] = QString::fromLatin1(kindName(v->kind));
        m[QStringLiteral("scale")] = qs(scaleText(viewScale(*s, *v)));
        m[QStringLiteral("ownScale")] = v->scale.has_value();
        m[QStringLiteral("showHidden")] = v->showHidden;
        m[QStringLiteral("showTangent")] = v->showTangent;
        m[QStringLiteral("showCentreLines")] = v->showCentreLines;
        m[QStringLiteral("parent")] = v->parent ? qs(v->parent->value.toString()) : QString();
        const AlignAxis align = alignment(*s, *v);
        if (align != AlignAxis::Free)
            axis = align == AlignAxis::X   ? QStringLiteral("x")
                   : align == AlignAxis::Y ? QStringLiteral("y")
                                           : QStringLiteral("along");
        View own = *v;
        own.scale.reset();
        m[QStringLiteral("defaultScale")] = qs(scaleText(viewScale(*s, own)));
        m[QStringLiteral("letter")] = qs(v->label);
        m[QStringLiteral("showLabel")] = labelShown(*v);
        m[QStringLiteral("caption")] = qs(v->caption);
        View plain = *v;
        plain.caption.clear();
        m[QStringLiteral("defaultCaption")] = qs(viewCaption(plain));
        m[QStringLiteral("showScale")] = v->showScale;
        m[QStringLiteral("scaleDiffers")] = viewScale(*s, *v) != s->scale;
        m[QStringLiteral("flip")] = v->flip;
        const Drawing* d = drawing();
        const double perMm = d != nullptr && d->units == UnitSystem::Inch ? 1.0 / 25.4 : 1.0;
        m[QStringLiteral("radius")] = v->detailRadius * perMm;
        m[QStringLiteral("canMove")] = v->kind == ViewKind::Base;
        m[QStringLiteral("canBreak")] = canBreak(v->kind);
        QVariantList breaks;
        for (const ViewBreak& b : v->breaks)
            breaks << QVariantMap{
                {QStringLiteral("axis"), b.axis == BreakAxis::X ? QStringLiteral("x") : QStringLiteral("y")},
                {QStringLiteral("from"), b.from * perMm},
                {QStringLiteral("to"), b.to * perMm}};
        m[QStringLiteral("breaks")] = breaks;
        m[QStringLiteral("breakStyle")] =
            v->breakStyle == BreakStyle::Straight ? QStringLiteral("straight") : QStringLiteral("zigzag");
        m[QStringLiteral("breakGap")] = v->breakGap;
    }
    m[QStringLiteral("axis")] = axis;
    return m;
}

QVariantList DrawingModel::views() const
{
    QVariantList out;
    if (!graphics_ || !isOpen())
        return out;
    for (const PlacedView& p : graphics_->views)
        out << viewEntry(p);
    return out;
}

void DrawingModel::setSelectedView(const QString& id)
{
    if (id == selected_)
        return;
    selected_ = id;
    if (!id.isEmpty())
        selectedAnnotations_.clear(); // a view and annotations are not selected together
    emit selectionChanged();
}

QVariantMap DrawingModel::selected() const
{
    if (selected_.isEmpty() || !graphics_)
        return {};
    for (const PlacedView& p : graphics_->views) {
        if (qs(p.id.value.toString()) == selected_)
            return viewEntry(p);
    }
    return {};
}

bool DrawingModel::busy() const
{
    return (refreshJob_.valid() && !refreshJob_.done()) || !viewJobs_.empty() || refreshTimer_.isActive();
}

QString DrawingModel::statusText() const
{
    if (!isOpen())
        return {};
    if (staleCount_ > 0 || !viewJobs_.empty())
        return staleCount_ == 1 ? tr("Updating views: 1 view is being made from the model")
                                : tr("Updating views: %1 views are being made from the model")
                                      .arg(std::max<int>(staleCount_, static_cast<int>(viewJobs_.size())));
    return {};
}

QString DrawingModel::viewAt(double x, double y) const
{
    if (!graphics_)
        return {};
    QString best;
    double bestArea = 0;
    for (const PlacedView& p : graphics_->views) {
        if (boxEmpty(p.box) || x < p.box.min.x || x > p.box.max.x || y < p.box.min.y || y > p.box.max.y)
            continue;
        const double area = (p.box.max.x - p.box.min.x) * (p.box.max.y - p.box.min.y);
        if (best.isEmpty() || area < bestArea) {
            best = qs(p.id.value.toString());
            bestArea = area;
        }
    }
    return best;
}

// ---------- commands ----------
QString DrawingModel::commandReason(const QString& id) const
{
    api::IApp* a = app();
    if (a == nullptr)
        return tr("No session");
    api::OpenDocument* od = a->active();
    if (id == QLatin1String("drawings.new") || id == QLatin1String("drawings.open")) {
        if (od == nullptr || !od->document)
            return tr("No document is open");
        if (id == QLatin1String("drawings.open"))
            return drawingsList_.isEmpty() ? tr("The document has no drawings yet") : QString();
        if (od->readOnly)
            return tr("The document is read-only");
        const doc::DocStatePtr state = od->document->state();
        const doc::BuildResultPtr build = od->document->build();
        if (!state || !build || api::drawing::partShapes(*state, *build).empty())
            return tr("The document has no part to draw yet");
        return {};
    }
    if (!isOpen())
        return tr("No drawing is open");
    if (id != QLatin1String("drawings.close") && exporting_)
        return tr("The drawing is being exported");
    if (id.startsWith(QLatin1String("drawings.tool.")) || id == QLatin1String("drawings.sheet.add")) {
        if (api::OpenDocument* o = a->findDocument(docId_); o == nullptr || o->readOnly)
            return tr("The document is read-only");
    }
    return {};
}

bool DrawingModel::runCommand(const QString& id)
{
    if (id == QLatin1String("drawings.new"))
        return newFromPart();
    if (id == QLatin1String("drawings.open")) {
        if (drawingsList_.size() == 1)
            return openDrawing(drawingsList_.front().toMap().value(QStringLiteral("id")).toString());
        chooseOpen();
        return true;
    }
    if (id == QLatin1String("drawings.exportPdf")) {
        chooseExportPdf();
        return true;
    }
    if (id == QLatin1String("drawings.exportDxf") || id == QLatin1String("drawings.exportDxfAll")) {
        chooseExportDxf(id == QLatin1String("drawings.exportDxfAll"));
        return true;
    }
    if (id == QLatin1String("drawings.sheet.add"))
        return addSheet();
    if (id == QLatin1String("drawings.print"))
        return print();
    if (id == QLatin1String("drawings.close")) {
        close();
        return true;
    }
    if (id.startsWith(QLatin1String("drawings.tool.")))
        return startTool(id.mid(static_cast<int>(qstrlen("drawings.tool."))));
    return false;
}

void DrawingModel::showMessage(const QString& text, bool error)
{
    if (context_)
        context_->showMessage(text, error);
}

// ---------- open and close ----------
bool DrawingModel::newFromPart()
{
    const QString why = commandReason(QStringLiteral("drawings.new"));
    if (!why.isEmpty()) {
        showMessage(tr("Cannot make a drawing: %1").arg(why), true);
        return false;
    }
    api::IApp* a = app();
    api::OpenDocument* od = a->active();
    const doc::DocStatePtr state = od->document->state();
    const doc::BuildResultPtr build = od->document->build();
    api::drawing::NewDrawingOptions o;
    std::set<std::string> names;
    if (state->drawings) {
        for (const Drawing& d : state->drawings->drawings)
            names.insert(d.name);
    }
    for (int i = 1;; ++i) {
        o.name = "Drawing " + std::to_string(i);
        if (!names.count(o.name))
            break;
    }
    o.units = state->settings.units;
    o.date = QDate::currentDate().toString(Qt::ISODate).toStdString();
    auto made = api::drawing::newDrawing(*state, *build, o);
    if (!made) {
        showMessage(tr("Cannot make a drawing: %1").arg(qs(made.error().message)), true);
        return false;
    }
    const doc::Command cmd = api::drawing::addCommand(*made, "New Drawing");
    const std::string docId = od->id;
    const DrawingId id = made->id;
    JobHandle<api::ActionResult> job = a->actions().invoke(
        "drawing.add", withLabel(withDocument(cmd.argsJson, docId), tr("New %1").arg(qs(o.name))), api::Caller::User);
    QPointer<DrawingModel> self(this);
    job.then([self, id, docId](Result<api::ActionResult> r) {
        if (!self)
            return;
        if (!r) {
            self->showMessage(tr("Could not add the drawing: %1").arg(qs(r.error().message)), true);
            return;
        }
        self->attach();
        if (self->docId_ == docId)
            self->openDrawing(qs(id.value.toString()));
    });
    return true;
}

bool DrawingModel::openDrawing(const QString& id)
{
    attach();
    doc::Document* d = liveDoc();
    const doc::DocStatePtr state = d != nullptr ? d->state() : nullptr;
    const DrawingId want{Uuid::fromString(id.toStdString())};
    if (!state || !state->drawings || state->drawings->find(want) == nullptr) {
        showMessage(tr("That drawing is not in the document"), true);
        return false;
    }
    if (choosing_) {
        choosing_ = false;
        emit choosingChanged();
    }
    if (isOpen() && *drawing_ == want)
        return true;
    endTool();
    cancelJobs();
    drawing_ = want;
    sheet_ = 0;
    sheetId_ = state->drawings->find(want)->sheets.front().id;
    showSheet_.reset();
    pendingSelect_.clear();
    selected_.clear();
    selectedAnnotations_.clear();
    brokenCount_ = 0;
    graphics_.reset();
    shown_.reset();
    staleCount_ = 0;
    emit openChanged();
    emit drawingChanged();
    emit selectionChanged();
    refresh();
    return true;
}

void DrawingModel::chooseOpen()
{
    attach();
    if (drawingsList_.isEmpty()) {
        showMessage(tr("The document has no drawings yet"), false);
        return;
    }
    if (!choosing_) {
        choosing_ = true;
        emit choosingChanged();
    }
}

void DrawingModel::cancelChoose()
{
    if (choosing_) {
        choosing_ = false;
        emit choosingChanged();
    }
}

void DrawingModel::close()
{
    if (!isOpen())
        return;
    endTool();
    cancelJobs();
    drawing_.reset();
    sheet_ = 0;
    sheetId_.reset();
    showSheet_.reset();
    pendingSelect_.clear();
    selected_.clear();
    selectedAnnotations_.clear();
    brokenCount_ = 0;
    graphics_.reset();
    shown_.reset();
    staleCount_ = 0;
    ++revision_;
    emit openChanged();
    emit drawingChanged();
    emit sheetChanged();
    emit selectionChanged();
    emit progressChanged();
}

// ---------- the sheet ----------
void DrawingModel::cancelJobs()
{
    ++refreshSerial_;
    refreshJob_.cancel();
    refreshTimer_.stop();
    for (auto& [key, vj] : viewJobs_)
        vj.job.cancel();
    viewJobs_.clear();
}

void DrawingModel::scheduleRefresh()
{
    if (!refreshTimer_.isActive())
        refreshTimer_.start();
}

void DrawingModel::refresh()
{
    refreshTimer_.stop();
    if (!isOpen())
        return;
    doc::Document* d = liveDoc();
    api::IApp* a = app();
    if (d == nullptr || a == nullptr) {
        close();
        return;
    }
    const doc::DocStatePtr state = d->state();
    const doc::BuildResultPtr build = d->build();
    const Drawing* dr = state && state->drawings ? state->drawings->find(*drawing_) : nullptr;
    if (dr == nullptr) {
        close();
        return;
    }
    if (sheet_ >= dr->sheets.size())
        sheet_ = 0;
    refreshJob_.cancel();
    const std::uint64_t serial = ++refreshSerial_;
    const DrawingId id = *drawing_;
    const std::size_t sheetIndex = sheet_;
    const std::shared_ptr<api::drawing::ViewCache> cache = cache_;
    const std::map<Hash256, std::string> failed = failed_;
    refreshJob_ = a->jobs().submit<std::shared_ptr<const Refreshed>>(
        JobInfo{"Laying out the drawing sheet", JobPriority::Interactive, false},
        [state, build, id, sheetIndex, cache, failed](JobContext& ctx) -> Result<std::shared_ptr<const Refreshed>> {
            auto out = std::make_shared<Refreshed>();
            out->state = state;
            out->build = build;
            out->drawingId = id;
            out->sheetIndex = sheetIndex;
            const Drawing* dr = state->drawings ? state->drawings->find(id) : nullptr;
            if (dr == nullptr)
                return tl::unexpected(Error{ErrorCode::NotFound, "The drawing is gone", {}});
            if (!build) {
                SheetState none;
                none.fromDocument = api::drawing::documentFields(*state);
                out->graphics = composeSheet(*dr, sheetIndex, none);
                return std::shared_ptr<const Refreshed>(out);
            }
            const SheetInputs inputs = api::drawing::sheetInputs(*state, *build, *dr, sheetIndex);
            api::drawing::ViewCache::Lookup look = cache->lookup(inputs);
            for (auto& [view, input] : look.missing) {
                const Hash256 key = input.key();
                if (auto f = failed.find(key); f != failed.end()) {
                    look.state.errors[view] = f->second;
                    look.state.stale.erase(view);
                    look.state.geometry.erase(view);
                } else {
                    out->missing.push_back({view, std::move(input), key});
                }
            }
            // The annotations measured from the model as it is now (a broken reference marks its annotation, never a
            // value measured from something else).
            auto resolved = api::drawing::resolveAnnotations(*state, *build, *dr, sheetIndex, &ctx.cancel);
            if (!resolved && resolved.error().code == ErrorCode::Cancelled)
                return tl::unexpected(resolved.error());
            if (resolved)
                look.state.annotations = std::move(*resolved);
            look.state.fromDocument = api::drawing::documentFields(*state);
            // Auxiliary views whose edge cannot be found in the model (they keep the direction they had).
            look.state.brokenRefs = api::drawing::brokenViewReferences(*build, *dr, sheetIndex);
            out->graphics = composeSheet(*dr, sheetIndex, look.state);
            out->sheetState = std::move(look.state);
            return std::shared_ptr<const Refreshed>(out);
        });
    emit progressChanged();
    QPointer<DrawingModel> self(this);
    refreshJob_.then([self, serial](Result<std::shared_ptr<const Refreshed>> r) {
        if (!self || serial != self->refreshSerial_)
            return;
        if (r)
            self->applyRefresh(*r);
        else
            emit self->progressChanged();
    });
}

void DrawingModel::applyRefresh(std::shared_ptr<const Refreshed> r)
{
    api::IApp* a = app();
    if (a == nullptr || !isOpen())
        return;
    graphics_ = std::shared_ptr<const SheetGraphics>(r, &r->graphics);
    shown_ = r;
    // One job per view input key still wanted; the others are cancelled.
    std::set<Hash256> wanted;
    for (const Refreshed::Missing& m : r->missing)
        wanted.insert(m.key);
    for (auto it = viewJobs_.begin(); it != viewJobs_.end();) {
        if (!wanted.count(it->first)) {
            it->second.job.cancel();
            it = viewJobs_.erase(it);
        } else {
            ++it;
        }
    }
    QPointer<DrawingModel> self(this);
    for (const Refreshed::Missing& m : r->missing) {
        if (viewJobs_.count(m.key))
            continue;
        ViewJob vj;
        vj.view = m.view;
        vj.serial = ++viewSerial_;
        const ViewInput input = m.input;
        vj.job = a->jobs().submit<ViewGeometryPtr>(
            JobInfo{"Making a drawing view", JobPriority::Normal, false},
            [input](JobContext& ctx) -> Result<ViewGeometryPtr> { return makeViewGeometry(input, ctx); });
        const Hash256 key = m.key;
        const std::uint64_t serial = vj.serial;
        const ViewId view = m.view;
        vj.job.then([self, key, serial, view](Result<ViewGeometryPtr> g) {
            if (!self)
                return;
            auto it = self->viewJobs_.find(key);
            if (it == self->viewJobs_.end() || it->second.serial != serial)
                return;
            self->viewJobs_.erase(it);
            if (g)
                self->cache_->store(view, *g);
            else if (g.error().code != ErrorCode::Cancelled)
                self->failed_[key] = g.error().message;
            self->scheduleRefresh();
            emit self->progressChanged();
        });
        viewJobs_.emplace(key, std::move(vj));
    }
    int stale = 0;
    bool selectedThere = selected_.isEmpty();
    for (const PlacedView& p : graphics_->views) {
        if ((p.stale || p.missing) && p.error.empty())
            ++stale;
        if (!pendingSelect_.isEmpty() && qs(p.id.value.toString()) == pendingSelect_) {
            // A view just added is selected once it is on the sheet.
            selected_ = pendingSelect_;
            selectedAnnotations_.clear();
            pendingSelect_.clear();
            selectedThere = true;
        }
        if (!selectedThere && qs(p.id.value.toString()) == selected_)
            selectedThere = true;
    }
    staleCount_ = stale;
    if (!selectedThere)
        selected_.clear();
    updateAnnotationState();
    ++revision_;
    emit sheetChanged();
    emit selectionChanged();
    emit progressChanged();
}

// ---------- edits ----------
bool DrawingModel::runEdit(const std::string& action, const std::string& argsJson, const QString& label,
                           std::function<void(bool)> done)
{
    api::IApp* a = app();
    if (a == nullptr || liveDoc() == nullptr || !isOpen())
        return false;
    api::OpenDocument* od = a->findDocument(docId_);
    if (od == nullptr || od->readOnly) {
        showMessage(tr("The document is read-only"), true);
        return false;
    }
    JobHandle<api::ActionResult> job =
        a->actions().invoke(action, withLabel(withDocument(argsJson, docId_), label), api::Caller::User);
    QPointer<DrawingModel> self(this);
    job.then([self, done = std::move(done)](Result<api::ActionResult> r) {
        if (self && !r)
            self->showMessage(tr("Could not change the drawing: %1").arg(qs(r.error().message)), true);
        if (self && done)
            done(r.has_value());
    });
    return true;
}

bool DrawingModel::setDrawing(const Drawing& d, const QString& label)
{
    return runEdit("drawing.set", api::drawing::setCommand(d, "Edit Drawing").argsJson, label);
}

QString DrawingModel::viewName(const QString& id) const
{
    const Sheet* s = sheet();
    const View* v = s != nullptr ? findView(*s, ViewId{Uuid::fromString(id.toStdString())}) : nullptr;
    return v != nullptr ? qs(v->name) : QString();
}

View* DrawingModel::findViewIn(Drawing& d, const QString& id) const
{
    if (sheet_ >= d.sheets.size())
        return nullptr;
    const ViewId want{Uuid::fromString(id.toStdString())};
    for (View& v : d.sheets[sheet_].views) {
        if (v.id == want)
            return &v;
    }
    return nullptr;
}

bool DrawingModel::moveView(const QString& id, double x, double y)
{
    const Sheet* s = sheet();
    if (s == nullptr || !std::isfinite(x) || !std::isfinite(y))
        return false;
    const View* v = findView(*s, ViewId{Uuid::fromString(id.toStdString())});
    if (v == nullptr)
        return false;
    const std::string args = R"({"drawing":")" + drawing_->value.toString() + R"(","view":")" + v->id.value.toString() +
                             R"(","position":[)" + number(x) + "," + number(y) + "]}";
    return runEdit("drawing.view.move", args, tr("Move View %1").arg(qs(v->name)));
}

bool DrawingModel::setViewOption(const QString& id, const QString& option, bool on)
{
    const Drawing* cur = drawing();
    if (cur == nullptr)
        return false;
    Drawing d = *cur;
    View* v = findViewIn(d, id);
    if (v == nullptr)
        return false;
    QString label;
    if (option == QLatin1String("hidden")) {
        v->showHidden = on;
        label = on ? tr("Show Hidden Lines in %1") : tr("Hide Hidden Lines in %1");
    } else if (option == QLatin1String("tangent")) {
        v->showTangent = on;
        label = on ? tr("Show Tangent Edges in %1") : tr("Hide Tangent Edges in %1");
    } else if (option == QLatin1String("centreLines")) {
        v->showCentreLines = on;
        label = on ? tr("Show Centre Lines in %1") : tr("Hide Centre Lines in %1");
    } else if (option == QLatin1String("label")) {
        if (labelShown(*v) == on)
            return true;
        // The default again when it matches it (a section's and a detail's are on, others' off): nothing stored.
        const bool byDefault = hasLetter(v->kind);
        v->showLabel = on == byDefault ? std::nullopt : std::optional<bool>(on);
        label = on ? tr("Show Label of %1") : tr("Hide Label of %1");
    } else if (option == QLatin1String("scaleNote")) {
        if (v->showScale == on)
            return true;
        v->showScale = on;
        label = on ? tr("Show Scale of %1") : tr("Hide Scale of %1");
    } else {
        return false;
    }
    return setDrawing(d, label.arg(qs(v->name)));
}

bool DrawingModel::setViewScale(const QString& id, const QString& scale)
{
    const Drawing* cur = drawing();
    if (cur == nullptr)
        return false;
    Drawing d = *cur;
    View* v = findViewIn(d, id);
    if (v == nullptr)
        return false;
    if (scale.trimmed().isEmpty()) {
        v->scale.reset();
    } else {
        const std::optional<Scale> sc = parseScale(scale);
        if (!sc)
            return false;
        v->scale = *sc;
    }
    const QString label = v->scale ? tr("Scale View %1 %2").arg(qs(v->name), qs(scaleText(*v->scale)))
                                   : tr("Scale View %1 as the Sheet").arg(qs(v->name));
    return setDrawing(d, label);
}

bool DrawingModel::setSheetScale(const QString& scale)
{
    const Drawing* cur = drawing();
    const std::optional<Scale> sc = parseScale(scale);
    if (cur == nullptr || !sc || sheet_ >= cur->sheets.size())
        return false;
    Drawing d = *cur;
    if (d.sheets[sheet_].scale == *sc)
        return true;
    d.sheets[sheet_].scale = *sc;
    return setDrawing(d, tr("Sheet Scale %1").arg(qs(scaleText(*sc))));
}

bool DrawingModel::setSheetSize(const QString& name)
{
    const Drawing* cur = drawing();
    if (cur == nullptr || sheet_ >= cur->sheets.size())
        return false;
    for (const SheetSize s : kSizes) {
        if (name == QString::fromLatin1(drawing::sheetSizeName(s))) {
            Drawing d = *cur;
            if (d.sheets[sheet_].size == s)
                return true;
            d.sheets[sheet_].size = s;
            return setDrawing(d, tr("Sheet Size %1").arg(name));
        }
    }
    if (name == QString::fromLatin1(drawing::sheetSizeName(SheetSize::Custom))) {
        // Custom starts from the size it has now (orientation applied).
        Drawing d = *cur;
        Sheet& s = d.sheets[sheet_];
        if (s.size == SheetSize::Custom)
            return true;
        const Vec2 now = sheetSizeMm(s);
        s.size = SheetSize::Custom;
        s.width = now.x;
        s.height = now.y;
        return setDrawing(d, tr("Sheet Size Custom"));
    }
    return false;
}

bool DrawingModel::setProjection(const QString& angle)
{
    const Drawing* cur = drawing();
    if (cur == nullptr || sheet_ >= cur->sheets.size())
        return false;
    const ProjectionAngle want = angle == QLatin1String("first") ? ProjectionAngle::First : ProjectionAngle::Third;
    Drawing d = *cur;
    Sheet& s = d.sheets[sheet_];
    if (s.projection == want)
        return true;
    // Each projected view goes to the other side of its parent (mirrored about the parent's anchor); an auxiliary
    // view likewise, along its edge's normal.
    const Sheet before = s;
    for (View& v : s.views) {
        if ((v.kind != ViewKind::Projected && v.kind != ViewKind::Auxiliary) || !v.parent)
            continue;
        const View* parent = findView(before, *v.parent);
        if (parent == nullptr)
            continue;
        const Vec2 p = alignedPosition(before, *parent);
        if (v.kind == ViewKind::Auxiliary) {
            const Vec2 n = auxiliaryLook(v.edgeA, v.edgeB, v.flip);
            const double k = 2 * ((v.position.x - p.x) * n.x + (v.position.y - p.y) * n.y);
            v.position = {v.position.x - k * n.x, v.position.y - k * n.y};
        } else if (v.side == Side::Left || v.side == Side::Right)
            v.position.x = 2 * p.x - v.position.x;
        else
            v.position.y = 2 * p.y - v.position.y;
    }
    s.projection = want;
    return setDrawing(d, want == ProjectionAngle::First ? tr("First Angle Projection") : tr("Third Angle Projection"));
}

bool DrawingModel::addProjectedView(const QString& parentId, const QString& sideText)
{
    const Drawing* cur = drawing();
    const std::optional<Side> side = parseSide(sideText);
    if (cur == nullptr || !side || sheet_ >= cur->sheets.size())
        return false;
    Drawing d = *cur;
    Sheet& s = d.sheets[sheet_];
    const View* parent = findView(s, ViewId{Uuid::fromString(parentId.toStdString())});
    if (parent == nullptr)
        return false;
    // Beside the parent's box, on the side the projection angle puts it, 20 mm clear (the new view's own size is not
    // known before its lines are made: the parent's is taken).
    const Vec2 at = alignedPosition(s, *parent);
    Box3 box{{at.x - 20, at.y - 20, 0}, {at.x + 20, at.y + 20, 0}};
    if (graphics_) {
        for (const PlacedView& p : graphics_->views) {
            if (p.id == parent->id && !boxEmpty(p.box))
                box = p.box;
        }
    }
    const double w = box.max.x - box.min.x, h = box.max.y - box.min.y, gap = 20;
    View v;
    v.id = ViewId{Uuid::generate()};
    v.kind = ViewKind::Projected;
    v.parent = parent->id;
    v.side = *side;
    v.name = uniqueViewName(s, sideName(*side));
    v.position = at;
    switch (placementSide(*side, s.projection)) {
    case Side::Right:
        v.position.x = box.max.x + gap + w / 2;
        break;
    case Side::Left:
        v.position.x = box.min.x - gap - w / 2;
        break;
    case Side::Top:
        v.position.y = box.max.y + gap + h / 2;
        break;
    case Side::Bottom:
        v.position.y = box.min.y - gap - h / 2;
        break;
    }
    const Vec2 size = sheetSizeMm(s);
    v.position.x = std::clamp(v.position.x, 15.0, std::max(15.0, size.x - 15));
    v.position.y = std::clamp(v.position.y, 15.0, std::max(15.0, size.y - 15));
    s.views.push_back(v);
    if (setDrawing(d, tr("Add View %1").arg(qs(v.name)))) {
        setSelectedView(qs(v.id.value.toString()));
        return true;
    }
    return false;
}

bool DrawingModel::addIsoView()
{
    const Drawing* cur = drawing();
    if (cur == nullptr || sheet_ >= cur->sheets.size())
        return false;
    Drawing d = *cur;
    Sheet& s = d.sheets[sheet_];
    View v;
    v.id = ViewId{Uuid::generate()};
    v.kind = ViewKind::Base;
    v.orient = Orient::Iso;
    v.name = uniqueViewName(s, "Isometric");
    v.showHidden = false;
    v.showTangent = false;
    const Vec2 size = sheetSizeMm(s);
    v.position = {size.x * 0.78, size.y * 0.7};
    s.views.push_back(v);
    if (setDrawing(d, tr("Add View %1").arg(qs(v.name)))) {
        setSelectedView(qs(v.id.value.toString()));
        return true;
    }
    return false;
}

bool DrawingModel::removeView(const QString& id)
{
    const Sheet* s = sheet();
    if (s == nullptr)
        return false;
    const View* v = findView(*s, ViewId{Uuid::fromString(id.toStdString())});
    if (v == nullptr)
        return false;
    const std::string args =
        R"({"drawing":")" + drawing_->value.toString() + R"(","view":")" + v->id.value.toString() + "\"}";
    if (selected_ == id)
        setSelectedView(QString());
    return runEdit("drawing.view.remove", args, tr("Delete View %1").arg(qs(v->name)));
}

// ---------- exports ----------
QString DrawingModel::exportFolder() const
{
    if (!lastExportFolder_.isEmpty())
        return lastExportFolder_;
    if (api::IApp* a = app()) {
        if (api::OpenDocument* od = a->findDocument(docId_); od != nullptr && !od->path.empty())
            return QFileInfo(qs(od->path)).absolutePath();
    }
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString DrawingModel::baseFileName() const
{
    return safeFileName(name());
}

void DrawingModel::chooseExportPdf()
{
    if (!isOpen())
        return;
    emit exportDialogRequested(QStringLiteral("pdf"), QUrl::fromLocalFile(exportFolder()),
                               baseFileName() + QStringLiteral(".pdf"));
}

void DrawingModel::chooseExportDxf(bool allSheets)
{
    if (!isOpen())
        return;
    QString file = baseFileName();
    if (sheetCount() > 1 && !allSheets)
        file += QStringLiteral(" sheet %1").arg(sheet_ + 1);
    emit exportDialogRequested(allSheets ? QStringLiteral("dxfAll") : QStringLiteral("dxf"),
                               QUrl::fromLocalFile(exportFolder()), file + QStringLiteral(".dxf"));
}

bool DrawingModel::exportPdf(const QVariant& pathOrUrl)
{
    return startExport(QStringLiteral("pdf"), localPath(pathOrUrl), false);
}

bool DrawingModel::exportDxf(const QVariant& pathOrUrl, bool allSheets)
{
    return startExport(allSheets ? QStringLiteral("dxfAll") : QStringLiteral("dxf"), localPath(pathOrUrl), false);
}

void DrawingModel::setDxfDimensionEntities(bool entities)
{
    if (dxfDimensionEntities_ == entities)
        return;
    dxfDimensionEntities_ = entities;
    emit dxfOptionsChanged();
}

QStringList DrawingModel::dxfSheetPaths(const QString& path) const
{
    QStringList out;
    const QFileInfo info(path);
    QString stem = info.fileName();
    if (stem.endsWith(QLatin1String(".dxf"), Qt::CaseInsensitive))
        stem.chop(4);
    for (int i = 1; i <= sheetCount(); ++i)
        out << info.dir().filePath(QStringLiteral("%1-Sheet%2.dxf").arg(stem).arg(i));
    return out;
}

bool DrawingModel::print()
{
    if (!isOpen())
        return false;
    // A new name each time: the viewer may still hold the last one open.
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    const QString file =
        QStringLiteral("RayCAD %1 %2.pdf")
            .arg(baseFileName(), QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    return startExport(QStringLiteral("pdf"), QDir(dir).filePath(file), true);
}

bool DrawingModel::startExport(const QString& kind, const QString& path, bool openAfter)
{
    api::IApp* a = app();
    doc::Document* d = liveDoc();
    const Drawing* dr = drawing();
    if (a == nullptr || d == nullptr || dr == nullptr || path.isEmpty())
        return false;
    if (exporting_) {
        showMessage(tr("The drawing is being exported already"), false);
        return false;
    }
    const doc::DocStatePtr state = d->state();
    const doc::BuildResultPtr build = d->build();
    if (d->rebuildPending() || !build) {
        // The views would be made from a model older than the one shown: wait for the rebuild.
        showMessage(tr("The model is still being rebuilt: export the drawing when it has finished"), true);
        return false;
    }
    const DrawingId id = dr->id;
    const bool oneSheet = kind == QLatin1String("dxf");
    const std::size_t first = oneSheet ? sheet_ : 0;
    const std::size_t last = oneSheet ? sheet_ + 1 : dr->sheets.size();
    const UnitSystem units = dr->units;
    const QString title = qs(dr->name);
    const std::shared_ptr<api::drawing::ViewCache> cache = cache_;
    const bool dxf = kind != QLatin1String("pdf");
    // DXF holds one sheet: every sheet goes to its own file (dxfSheetPaths).
    const QStringList dxfPaths = oneSheet ? QStringList{path} : dxfSheetPaths(path);
    drawing::DxfOptions dxfOptions;
    dxfOptions.dimensions =
        dxfDimensionEntities_ ? drawing::DxfDimensionForm::Entities : drawing::DxfDimensionForm::Exploded;
    exportJob_ = a->jobs().submit<QString>(
        JobInfo{dxf ? "Writing the drawing sheet as DXF" : "Writing the drawing as PDF", JobPriority::Normal, true},
        [state, build, id, first, last, units, title, cache, dxf, path, dxfPaths,
         dxfOptions](JobContext& ctx) -> Result<QString> {
            std::vector<SheetGraphics> sheets;
            int failedViews = 0;
            for (std::size_t i = first; i < last; ++i) {
                // Every view made from the model as it is now (those out of date first).
                auto s = api::drawing::makeSheet(*state, *build, id, i, ctx, cache.get());
                if (!s)
                    return tl::unexpected(s.error());
                for (const PlacedView& v : s->views)
                    failedViews += v.error.empty() ? 0 : 1;
                sheets.push_back(std::move(*s));
            }
            // The pictures a DXF refers to, written beside it (a title block's logo).
            QStringList pictures;
            if (dxf) {
                for (std::size_t i = 0; i < sheets.size() && i < static_cast<std::size_t>(dxfPaths.size()); ++i) {
                    const QString file = dxfPaths[static_cast<qsizetype>(i)];
                    std::vector<std::string> written;
                    if (Status st = exportSheetDxf(file.toUtf8().toStdString(), sheets[i], units, dxfOptions, &written);
                        !st)
                        return tl::unexpected(st.error());
                    for (const std::string& w : written)
                        pictures << QString::fromStdString(w);
                }
            } else {
                QString error;
                if (!writePdf(sheets, path, title, &error))
                    return tl::unexpected(Error{ErrorCode::IoError, error.toStdString(), {}});
            }
            return QString::number(failedViews) + QLatin1Char('\n') + pictures.join(QStringLiteral(", "));
        });
    exporting_ = true;
    emit exportingChanged();
    emit progressChanged();
    if (!openAfter)
        lastExportFolder_ = QFileInfo(path).absolutePath();
    QPointer<DrawingModel> self(this);
    const QString written =
        oneSheet || !dxf
            ? QDir::toNativeSeparators(path)
            : tr("%1 files (%2 ...)").arg(dxfPaths.size()).arg(QDir::toNativeSeparators(dxfPaths.value(0)));
    exportJob_.then([self, path, openAfter, written](Result<QString> r) {
        if (!self)
            return;
        self->exporting_ = false;
        emit self->exportingChanged();
        emit self->progressChanged();
        if (!r) {
            const QString msg = r.error().code == ErrorCode::Cancelled
                                    ? tr("The drawing export was cancelled")
                                    : tr("Could not export the drawing: %1").arg(qs(r.error().message));
            self->showMessage(msg, r.error().code != ErrorCode::Cancelled);
            emit self->exportFinished(false, path, msg);
            return;
        }
        const int failed = r->section(QLatin1Char('\n'), 0, 0).toInt();
        const QString pictures = r->section(QLatin1Char('\n'), 1);
        QString msg = openAfter ? tr("The drawing is open in the system's PDF viewer: print it from there")
                                : tr("Exported the drawing to %1").arg(written);
        if (!pictures.isEmpty())
            msg += tr(" with its logo beside it (%1: keep it with the DXF)").arg(pictures);
        if (failed > 0)
            msg += failed == 1 ? tr(" (1 view could not be made and shows its error)")
                               : tr(" (%1 views could not be made and show their errors)").arg(failed);
        bool ok = true;
        const QUrl file = QUrl::fromLocalFile(path);
        if (openAfter && !(self->pdfOpener_ ? self->pdfOpener_(file) : QDesktopServices::openUrl(file))) {
            msg = tr("No PDF viewer opened %1: open it to print").arg(QDir::toNativeSeparators(path));
            ok = false;
        }
        self->showMessage(msg, failed > 0 || !ok);
        emit self->exportFinished(ok, path, msg);
        self->scheduleRefresh(); // the export made the views it needed: the sheet takes them from the cache
    });
    return true;
}

} // namespace ray::ui
