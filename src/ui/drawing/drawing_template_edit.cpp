// The title block template editor (drawing_model.h, qml/drawing/TitleTemplateEditor.qml): the sheet's template edited
// cell by cell, each change one undo step through drawing.titleblock.template (the sheet's own template, else the
// drawing's with the sheets' own kept), checked first as strictly as a template file. Pictures (logos) are read here,
// in src/ui: a PNG or JPEG that Qt decodes, at most 512 KB, kept in the template as the file's bytes.
#include "drawing_model.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtGui/QImage>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ray::ui {

using namespace ray::drawing;

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("ray::ui::Drawings", text);
}

QString qs(const std::string& s)
{
    return QString::fromStdString(s);
}

QString localFile(const QVariant& pathOrUrl)
{
    if (pathOrUrl.typeId() == QMetaType::QUrl)
        return pathOrUrl.toUrl().toLocalFile();
    QString s = pathOrUrl.toString();
    if (s.startsWith(QLatin1String("file:")))
        s = QUrl(s).toLocalFile();
    return s;
}

const char* alignName(TextAlign a)
{
    return a == TextAlign::Centre ? "centre" : a == TextAlign::Right ? "right" : "left";
}

QString contentOf(const TitleCell& c)
{
    if (!c.image.empty())
        return QStringLiteral("image");
    if (c.projectionSymbol)
        return QStringLiteral("symbol");
    if (!c.field.empty())
        return QStringLiteral("field");
    if (!c.text.empty())
        return QStringLiteral("text");
    return QStringLiteral("none");
}

// The fields a cell can show, in the panel's order (DrawingModel::fieldLabel words them).
constexpr const char* kFieldKeys[] = {"title",     "partNumber",    "company",  "material",   "drawnBy",
                                      "checkedBy", "approvedBy",    "date",     "revision",   "scale",
                                      "sheet",     "size",          "units",    "projection", "tolerance",
                                      "unitsNote", "toleranceNote", "edgeNote", "finishNote", "standardNote"};

// The revision table and notes block a template gets when they are switched on.
RevisionTable defaultRevisions()
{
    return *defaultTitleTemplate().revisions;
}

constexpr double kMinCell = 2; // mm

bool sameNumber(double a, double b)
{
    return std::abs(a - b) < 1e-9;
}

} // namespace

// ---------- reading ----------
const TitleTemplate* DrawingModel::editedTemplate() const
{
    if (templateEditsPending_ > 0 && templateSent_)
        return &*templateSent_;
    const Drawing* d = drawing();
    if (d == nullptr || sheet_ >= d->sheets.size())
        return nullptr;
    return &titleTemplateOf(*d, sheet_);
}

QString DrawingModel::templateCellTitle(const TitleTemplate& t, std::size_t index) const
{
    if (index >= t.cells.size())
        return {};
    const TitleCell& c = t.cells[index];
    if (!c.label.empty())
        return qs(c.label);
    if (!c.field.empty())
        return fieldLabel(c.field);
    if (!c.text.empty())
        return qs(c.text.size() > 24 ? c.text.substr(0, 24) + "..." : c.text);
    if (!c.image.empty())
        return tr("Logo");
    if (c.projectionSymbol)
        return tr("Projection");
    return tr("Cell %1").arg(index + 1);
}

QVariantList DrawingModel::templateFieldChoices() const
{
    QVariantList out;
    for (const char* key : kFieldKeys)
        out << QVariantMap{{QStringLiteral("key"), QString::fromLatin1(key)},
                           {QStringLiteral("label"), fieldLabel(key)}};
    return out;
}

QVariantMap DrawingModel::templateEdit() const
{
    const Drawing* d = drawing();
    if (d == nullptr || sheet_ >= d->sheets.size())
        return {};
    const TitleTemplate& t = titleTemplateOf(*d, sheet_);
    const Vec2 size = sheetSizeMm(d->sheets[sheet_]);
    const double ox = size.x - t.margins.right - t.width, oy = t.margins.bottom;
    // The region the canvas shows: the block, the notes block and a revision table on the block, 4 mm around.
    double x0 = ox, y0 = oy, x1 = ox + t.width, y1 = oy + t.height;
    if (const std::shared_ptr<const SheetGraphics> g = templateGraphics()) {
        for (const PlacedTitleCell& c : g->titleCells) {
            if (c.box.min.x <= c.box.max.x) {
                x0 = std::min(x0, c.box.min.x);
                y0 = std::min(y0, c.box.min.y);
                x1 = std::max(x1, c.box.max.x);
                y1 = std::max(y1, c.box.max.y);
            }
        }
    }
    if (t.notes) {
        const NotesBlock& n = *t.notes;
        const double lines = static_cast<double>(n.lines.size());
        const double h = n.textHeight * (1.2 + n.lineSpacing * std::max(0.0, lines - 1)) + n.textHeight;
        x0 = std::min(x0, ox + n.x);
        y0 = std::min(y0, oy + n.y);
        x1 = std::max(x1, ox + n.x + n.width);
        y1 = std::max(y1, oy + n.y + h);
    }
    if (t.revisions && t.revisions->anchor == RevisionTable::Anchor::AboveTitle) {
        const double rows = 1 + (t.revisions->title.empty() ? 0 : 1) + std::min<double>(2, t.revisions->maxRows);
        x0 = std::min(x0, ox + t.width - t.revisions->width());
        y1 = std::max(y1, oy + t.height + rows * t.revisions->rowHeight);
    }
    constexpr double pad = 4;
    x0 = std::max(0.0, x0 - pad);
    y0 = std::max(0.0, y0 - pad);
    x1 = std::min(size.x, x1 + pad);
    y1 = std::min(size.y, y1 + pad);

    QVariantList cells;
    for (std::size_t i = 0; i < t.cells.size(); ++i) {
        const TitleCell& c = t.cells[i];
        QString image;
        if (!c.image.empty())
            image = tr("%1 x %2 px, %3 KB")
                        .arg(c.image.width)
                        .arg(c.image.height)
                        .arg((c.image.bytes->size() + 1023) / 1024);
        cells << QVariantMap{{QStringLiteral("index"), static_cast<int>(i)},
                             {QStringLiteral("title"), templateCellTitle(t, i)},
                             {QStringLiteral("x"), c.x},
                             {QStringLiteral("y"), c.y},
                             {QStringLiteral("width"), c.w},
                             {QStringLiteral("height"), c.h},
                             {QStringLiteral("label"), qs(c.label)},
                             {QStringLiteral("labelHeight"), c.labelHeight},
                             {QStringLiteral("content"), contentOf(c)},
                             {QStringLiteral("field"), qs(c.field)},
                             {QStringLiteral("text"), qs(c.text)},
                             {QStringLiteral("textHeight"), c.textHeight},
                             {QStringLiteral("align"), QString::fromLatin1(alignName(c.align))},
                             {QStringLiteral("thick"), c.lineWeight == LineWeight::Thick},
                             {QStringLiteral("wrap"), c.wrap},
                             {QStringLiteral("minTextHeight"), c.minTextHeight},
                             {QStringLiteral("image"), image}};
    }
    QVariantMap zones{{QStringLiteral("on"), t.zones.has_value()}};
    const ZoneMarkers z = t.zones.value_or(ZoneMarkers{});
    zones[QStringLiteral("size")] = z.size;
    zones[QStringLiteral("textHeight")] = z.textHeight;
    zones[QStringLiteral("from")] =
        z.from == ZoneMarkers::From::TopLeft ? QStringLiteral("topLeft") : QStringLiteral("bottomRight");
    const RevisionTable r = t.revisions.value_or(defaultRevisions());
    const QVariantMap revisions{{QStringLiteral("on"), t.revisions.has_value()},
                                {QStringLiteral("anchor"), r.anchor == RevisionTable::Anchor::AboveTitle
                                                               ? QStringLiteral("aboveTitle")
                                                               : QStringLiteral("topRight")},
                                {QStringLiteral("title"), qs(r.title)},
                                {QStringLiteral("rowHeight"), r.rowHeight},
                                {QStringLiteral("textHeight"), r.textHeight},
                                {QStringLiteral("maxRows"), r.maxRows},
                                {QStringLiteral("showEmpty"), r.showEmpty}};
    NotesBlock n;
    if (t.notes)
        n = *t.notes;
    const QVariantMap notes{{QStringLiteral("on"), t.notes.has_value()},
                            {QStringLiteral("x"), n.x},
                            {QStringLiteral("y"), n.y},
                            {QStringLiteral("width"), n.width},
                            {QStringLiteral("textHeight"), n.textHeight},
                            {QStringLiteral("lineSpacing"), n.lineSpacing},
                            {QStringLiteral("frame"), n.frame}};
    return QVariantMap{{QStringLiteral("id"), qs(t.id)},
                       {QStringLiteral("name"), qs(t.name)},
                       {QStringLiteral("sheetOwn"), d->sheets[sheet_].titleBlock.has_value()},
                       {QStringLiteral("width"), t.width},
                       {QStringLiteral("height"), t.height},
                       {QStringLiteral("origin"), QVariantMap{{QStringLiteral("x"), ox}, {QStringLiteral("y"), oy}}},
                       {QStringLiteral("region"), QVariantMap{{QStringLiteral("x"), x0},
                                                              {QStringLiteral("y"), y0},
                                                              {QStringLiteral("width"), x1 - x0},
                                                              {QStringLiteral("height"), y1 - y0}}},
                       {QStringLiteral("sheetWidth"), size.x},
                       {QStringLiteral("sheetHeight"), size.y},
                       {QStringLiteral("margins"), QVariantMap{{QStringLiteral("left"), t.margins.left},
                                                               {QStringLiteral("bottom"), t.margins.bottom},
                                                               {QStringLiteral("right"), t.margins.right},
                                                               {QStringLiteral("top"), t.margins.top}}},
                       {QStringLiteral("zones"), zones},
                       {QStringLiteral("revisions"), revisions},
                       {QStringLiteral("notes"), notes},
                       {QStringLiteral("cells"), cells}};
}

std::shared_ptr<const SheetGraphics> DrawingModel::templateGraphics() const
{
    const Drawing* d = drawing();
    if (d == nullptr || sheet_ >= d->sheets.size())
        return nullptr;
    // The drawing as it is, its sheet without views or annotations: only the border, zones and title block.
    Drawing plain = *d;
    plain.sheets[sheet_].views.clear();
    plain.sheets[sheet_].annotations.clear();
    SheetState state;
    if (shown_)
        state.fromDocument = shown_->sheetState.fromDocument;
    return std::make_shared<const SheetGraphics>(composeSheet(plain, sheet_, state));
}

int DrawingModel::templateCellAt(double x, double y) const
{
    const TitleTemplate* t = editedTemplate();
    if (t == nullptr)
        return -1;
    int best = -1;
    double area = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < t->cells.size(); ++i) {
        const TitleCell& c = t->cells[i];
        if (x >= c.x && x <= c.x + c.w && y >= c.y && y <= c.y + c.h && c.w * c.h < area) {
            best = static_cast<int>(i);
            area = c.w * c.h;
        }
    }
    return best;
}

QVariantMap DrawingModel::snapTemplateRect(int index, double x, double y, double w, double h, const QString& edges,
                                           double tolerance) const
{
    const TitleTemplate* t = editedTemplate();
    QVariantMap out{{QStringLiteral("x"), x},
                    {QStringLiteral("y"), y},
                    {QStringLiteral("width"), w},
                    {QStringLiteral("height"), h}};
    if (t == nullptr || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w) || !std::isfinite(h))
        return out;
    const double tol = std::isfinite(tolerance) ? std::max(0.0, tolerance) : 0.0;
    // The other cells' edges and the block's.
    std::vector<double> xs{0, t->width}, ys{0, t->height};
    for (std::size_t i = 0; i < t->cells.size(); ++i) {
        if (static_cast<int>(i) == index)
            continue;
        const TitleCell& c = t->cells[i];
        xs.insert(xs.end(), {c.x, c.x + c.w});
        ys.insert(ys.end(), {c.y, c.y + c.h});
    }
    // How far an edge at `v` moves to snap: to the nearest target within the tolerance, else to the 1 mm grid.
    const auto snapOf = [&](double v, const std::vector<double>& targets, bool* onTarget) {
        double best = std::numeric_limits<double>::infinity();
        for (const double k : targets) {
            if (std::abs(k - v) <= tol && std::abs(k - v) < std::abs(best))
                best = k - v;
        }
        if (onTarget != nullptr)
            *onTarget = std::isfinite(best);
        return std::isfinite(best) ? best : std::round(v) - v;
    };
    double minH = kMinCell;
    if (index >= 0 && static_cast<std::size_t>(index) < t->cells.size() && !t->cells[index].label.empty())
        minH = std::max(minH, t->cells[index].labelHeight + 1);
    double l = x, r = x + w, b = y, top = y + h;
    if (edges == QLatin1String("move")) {
        // The edge nearer a target wins (one on a target before the grid).
        bool lOn = false, rOn = false, bOn = false, tOn = false;
        const double dl = snapOf(l, xs, &lOn), dr = snapOf(r, xs, &rOn);
        const double db = snapOf(b, ys, &bOn), dt = snapOf(top, ys, &tOn);
        const double dx = lOn && rOn ? (std::abs(dl) <= std::abs(dr) ? dl : dr) : lOn ? dl : rOn ? dr : dl;
        const double dy = bOn && tOn ? (std::abs(db) <= std::abs(dt) ? db : dt) : bOn ? db : tOn ? dt : db;
        w = std::max(w, kMinCell);
        h = std::max(h, minH);
        l = std::clamp(l + dx, 0.0, std::max(0.0, t->width - w));
        b = std::clamp(b + dy, 0.0, std::max(0.0, t->height - h));
        r = l + w;
        top = b + h;
    } else {
        if (edges.contains(QLatin1Char('l')))
            l = std::clamp(l + snapOf(l, xs, nullptr), 0.0, r - kMinCell);
        if (edges.contains(QLatin1Char('r')))
            r = std::clamp(r + snapOf(r, xs, nullptr), l + kMinCell, t->width);
        if (edges.contains(QLatin1Char('b')))
            b = std::clamp(b + snapOf(b, ys, nullptr), 0.0, top - minH);
        if (edges.contains(QLatin1Char('t')))
            top = std::clamp(top + snapOf(top, ys, nullptr), b + minH, t->height);
        l = std::max(0.0, l);
        b = std::max(0.0, b);
        r = std::min(t->width, std::max(r, l + kMinCell));
        top = std::min(t->height, std::max(top, b + minH));
    }
    out[QStringLiteral("x")] = l;
    out[QStringLiteral("y")] = b;
    out[QStringLiteral("width")] = r - l;
    out[QStringLiteral("height")] = top - b;
    return out;
}

// ---------- editing ----------
void DrawingModel::setTemplateError(const QString& text)
{
    if (templateError_ == text)
        return;
    templateError_ = text;
    emit templateErrorChanged();
}

void DrawingModel::clearTemplateError()
{
    setTemplateError({});
}

bool DrawingModel::editTemplate(const std::function<bool(TitleTemplate&)>& change, const QString& label)
{
    const Drawing* d = drawing();
    const TitleTemplate* base = editedTemplate();
    if (d == nullptr || base == nullptr || sheet_ >= d->sheets.size())
        return false;
    TitleTemplate t = *base;
    if (!change(t) || t == *base)
        return false;
    // Checked as a file is (the reader's words for what is wrong); the edit is refused when it is not one.
    auto checked = titleTemplateFromJson(titleTemplateToJson(t));
    if (!checked) {
        setTemplateError(tr("Not changed: %1").arg(qs(checked.error().message)));
        return false;
    }
    setTemplateError({});
    const bool sheetOwn = d->sheets[sheet_].titleBlock.has_value();
    const doc::Command cmd = api::drawing::titleTemplateCommand(
        d->id, t, sheetOwn ? std::optional<SheetId>(d->sheets[sheet_].id) : std::nullopt, "", !sheetOwn);
    ++templateEditsPending_;
    templateSent_ = t;
    QPointer<DrawingModel> self(this);
    const bool started = runEdit(cmd.name, cmd.argsJson, label, [self](bool) {
        if (!self)
            return;
        if (--self->templateEditsPending_ <= 0) {
            self->templateEditsPending_ = 0;
            self->templateSent_.reset();
        }
    });
    if (!started && --templateEditsPending_ <= 0) {
        templateEditsPending_ = 0;
        templateSent_.reset();
    }
    return started;
}

int DrawingModel::addTemplateCell()
{
    const TitleTemplate* base = editedTemplate();
    if (base == nullptr)
        return -1;
    const int index = static_cast<int>(base->cells.size());
    const bool ok = editTemplate(
        [](TitleTemplate& t) {
            TitleCell c;
            c.w = std::min(30.0, t.width);
            c.h = std::min(10.0, t.height);
            c.label = tr("Label").toStdString();
            c.labelHeight = 1.8;
            if (c.h < c.labelHeight + 1)
                c.label.clear();
            c.text = tr("Text").toStdString();
            // The first place, in 5 mm steps from the lower-left corner, where it overlaps no cell.
            const auto free = [&](double x, double y) {
                return std::none_of(t.cells.begin(), t.cells.end(), [&](const TitleCell& o) {
                    return x < o.x + o.w - 1e-9 && o.x < x + c.w - 1e-9 && y < o.y + o.h - 1e-9 && o.y < y + c.h - 1e-9;
                });
            };
            bool placed = false;
            for (double y = 0; !placed && y + c.h <= t.height + 1e-9; y += 5) {
                for (double x = 0; !placed && x + c.w <= t.width + 1e-9; x += 5) {
                    if (free(x, y)) {
                        c.x = x;
                        c.y = y;
                        placed = true;
                    }
                }
            }
            t.cells.push_back(std::move(c));
            return true;
        },
        tr("Add Template Cell"));
    return ok ? index : -1;
}

bool DrawingModel::removeTemplateCell(int index)
{
    const TitleTemplate* base = editedTemplate();
    if (base == nullptr || index < 0 || static_cast<std::size_t>(index) >= base->cells.size())
        return false;
    return editTemplate(
        [index](TitleTemplate& t) {
            t.cells.erase(t.cells.begin() + index);
            return true;
        },
        tr("Delete Template Cell %1").arg(templateCellTitle(*base, static_cast<std::size_t>(index))));
}

bool DrawingModel::setTemplateCellRect(int index, double x, double y, double width, double height)
{
    const TitleTemplate* base = editedTemplate();
    if (base == nullptr || index < 0 || static_cast<std::size_t>(index) >= base->cells.size() || !std::isfinite(x) ||
        !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height))
        return false;
    const TitleCell& old = base->cells[static_cast<std::size_t>(index)];
    // Kept in the block, at least 2 mm, with room for its label; at 0.001 mm (no float noise in the file).
    const auto tidy = [](double v) {
        return std::round(v * 1000) / 1000;
    };
    double minH = kMinCell;
    if (!old.label.empty())
        minH = std::max(minH, old.labelHeight + 1);
    const double w = tidy(std::clamp(width, kMinCell, base->width));
    const double h = tidy(std::clamp(height, minH, base->height));
    const double nx = tidy(std::clamp(x, 0.0, base->width - w));
    const double ny = tidy(std::clamp(y, 0.0, base->height - h));
    const bool resized = !sameNumber(w, old.w) || !sameNumber(h, old.h);
    const QString title = templateCellTitle(*base, static_cast<std::size_t>(index));
    return editTemplate(
        [&](TitleTemplate& t) {
            TitleCell& c = t.cells[static_cast<std::size_t>(index)];
            c.x = nx;
            c.y = ny;
            c.w = w;
            c.h = h;
            return true;
        },
        resized ? tr("Resize Template Cell %1").arg(title) : tr("Move Template Cell %1").arg(title));
}

bool DrawingModel::setTemplateCell(int index, const QString& key, const QVariant& value)
{
    const TitleTemplate* base = editedTemplate();
    if (base == nullptr || index < 0 || static_cast<std::size_t>(index) >= base->cells.size())
        return false;
    const QString title = templateCellTitle(*base, static_cast<std::size_t>(index));
    QString what;
    std::function<bool(TitleCell&)> change;
    const double number = value.toDouble();
    const std::string text = value.toString().trimmed().toStdString();
    if (key == QLatin1String("label")) {
        what = tr("Label");
        change = [&](TitleCell& c) {
            c.label = text;
            return true;
        };
    } else if (key == QLatin1String("labelHeight")) {
        what = tr("Label Height");
        change = [&](TitleCell& c) {
            c.labelHeight = number;
            return std::isfinite(number);
        };
    } else if (key == QLatin1String("content")) {
        what = tr("Content");
        const QString to = value.toString();
        change = [to](TitleCell& c) {
            const std::string field = c.field, fixed = c.text;
            c.field.clear();
            c.text.clear();
            c.projectionSymbol = false;
            c.image = {};
            if (to == QLatin1String("field")) {
                c.field = !field.empty() ? field : std::string("title");
            } else if (to == QLatin1String("text")) {
                c.text = !fixed.empty() ? fixed : tr("Text").toStdString();
            } else if (to == QLatin1String("symbol")) {
                c.projectionSymbol = true;
                c.wrap = false;
                c.minTextHeight = 0;
            } else if (to != QLatin1String("none")) {
                return false;
            }
            return true;
        };
    } else if (key == QLatin1String("field")) {
        what = tr("Field");
        change = [&](TitleCell& c) {
            if (text.empty())
                return false;
            c.field = text;
            c.text.clear();
            c.projectionSymbol = false;
            c.image = {};
            return true;
        };
    } else if (key == QLatin1String("text")) {
        what = tr("Text");
        change = [&](TitleCell& c) {
            c.text = text;
            c.field.clear();
            c.projectionSymbol = false;
            c.image = {};
            return true;
        };
    } else if (key == QLatin1String("textHeight")) {
        what = tr("Text Height");
        change = [&](TitleCell& c) {
            if (!std::isfinite(number))
                return false;
            c.textHeight = number;
            if (c.minTextHeight > number)
                c.minTextHeight = number;
            return true;
        };
    } else if (key == QLatin1String("align")) {
        what = tr("Alignment");
        const QString a = value.toString();
        change = [a](TitleCell& c) {
            c.align = a == QLatin1String("centre")  ? TextAlign::Centre
                      : a == QLatin1String("right") ? TextAlign::Right
                                                    : TextAlign::Left;
            return true;
        };
    } else if (key == QLatin1String("thick")) {
        what = tr("Outline");
        change = [&](TitleCell& c) {
            c.lineWeight = value.toBool() ? LineWeight::Thick : LineWeight::Thin;
            return true;
        };
    } else if (key == QLatin1String("wrap")) {
        what = tr("Wrap");
        change = [&](TitleCell& c) {
            c.wrap = value.toBool();
            if (!c.wrap)
                c.minTextHeight = 0;
            return true;
        };
    } else if (key == QLatin1String("minTextHeight")) {
        what = tr("Least Text Height");
        change = [&](TitleCell& c) {
            if (!std::isfinite(number))
                return false;
            c.minTextHeight = number <= 0 || sameNumber(number, c.textHeight) ? 0 : number;
            return true;
        };
    } else if (key == QLatin1String("clearImage")) {
        what = tr("Logo");
        change = [&](TitleCell& c) {
            c.image = {};
            return true;
        };
    } else {
        return false;
    }
    return editTemplate([&](TitleTemplate& t) { return change(t.cells[static_cast<std::size_t>(index)]); },
                        tr("Edit Template Cell %1: %2").arg(title, what));
}

bool DrawingModel::setTemplateValue(const QString& key, const QVariant& value)
{
    const double number = value.toDouble();
    const bool on = value.toBool();
    QString what;
    std::function<bool(TitleTemplate&)> change;
    // Each key: what the undo step says, and the change.
    if (key == QLatin1String("width") || key == QLatin1String("height")) {
        const bool width = key == QLatin1String("width");
        what = width ? tr("Block Width") : tr("Block Height");
        change = [=](TitleTemplate& t) {
            if (!std::isfinite(number))
                return false;
            (width ? t.width : t.height) = number;
            return true;
        };
    } else if (key.startsWith(QLatin1String("margins."))) {
        const QString side = key.mid(8);
        what = side == QLatin1String("left")     ? tr("Left Margin")
               : side == QLatin1String("bottom") ? tr("Bottom Margin")
               : side == QLatin1String("right")  ? tr("Right Margin")
                                                 : tr("Top Margin");
        change = [=](TitleTemplate& t) {
            double* m = side == QLatin1String("left")     ? &t.margins.left
                        : side == QLatin1String("bottom") ? &t.margins.bottom
                        : side == QLatin1String("right")  ? &t.margins.right
                        : side == QLatin1String("top")    ? &t.margins.top
                                                          : nullptr;
            if (m == nullptr || !std::isfinite(number))
                return false;
            *m = number;
            return true;
        };
    } else if (key.startsWith(QLatin1String("zones."))) {
        const QString k = key.mid(6);
        what = k == QLatin1String("on") ? tr("Zones") : tr("Zones %1").arg(k);
        change = [=](TitleTemplate& t) {
            if (k == QLatin1String("on")) {
                if (on == t.zones.has_value())
                    return false;
                t.zones = on ? std::optional<ZoneMarkers>(ZoneMarkers{}) : std::nullopt;
                return true;
            }
            if (!t.zones)
                return false;
            if (k == QLatin1String("size"))
                t.zones->size = number;
            else if (k == QLatin1String("textHeight"))
                t.zones->textHeight = number;
            else if (k == QLatin1String("from"))
                t.zones->from = value.toString() == QLatin1String("bottomRight") ? ZoneMarkers::From::BottomRight
                                                                                 : ZoneMarkers::From::TopLeft;
            else
                return false;
            return true;
        };
        if (k == QLatin1String("size"))
            what = tr("Zone Size");
        else if (k == QLatin1String("textHeight"))
            what = tr("Zone Text Height");
        else if (k == QLatin1String("from"))
            what = tr("Zones Counted From");
    } else if (key.startsWith(QLatin1String("revisions."))) {
        const QString k = key.mid(10);
        what = k == QLatin1String("on") ? tr("Revision Table") : tr("Revision Table %1").arg(k);
        change = [=](TitleTemplate& t) {
            if (k == QLatin1String("on")) {
                if (on == t.revisions.has_value())
                    return false;
                t.revisions = on ? std::optional<RevisionTable>(defaultRevisions()) : std::nullopt;
                return true;
            }
            if (!t.revisions)
                return false;
            RevisionTable& r = *t.revisions;
            if (k == QLatin1String("anchor"))
                r.anchor = value.toString() == QLatin1String("topRight") ? RevisionTable::Anchor::TopRight
                                                                         : RevisionTable::Anchor::AboveTitle;
            else if (k == QLatin1String("title"))
                r.title = value.toString().trimmed().toStdString();
            else if (k == QLatin1String("rowHeight"))
                r.rowHeight = number;
            else if (k == QLatin1String("textHeight"))
                r.textHeight = number;
            else if (k == QLatin1String("maxRows"))
                r.maxRows = static_cast<int>(std::lround(number));
            else if (k == QLatin1String("showEmpty"))
                r.showEmpty = on;
            else
                return false;
            return true;
        };
        if (k == QLatin1String("anchor"))
            what = tr("Revision Table Place");
        else if (k == QLatin1String("title"))
            what = tr("Revision Table Title");
        else if (k == QLatin1String("rowHeight"))
            what = tr("Revision Row Height");
        else if (k == QLatin1String("textHeight"))
            what = tr("Revision Text Height");
        else if (k == QLatin1String("maxRows"))
            what = tr("Revision Rows");
        else if (k == QLatin1String("showEmpty"))
            what = tr("Revision Table When Empty");
    } else if (key.startsWith(QLatin1String("notes."))) {
        const QString k = key.mid(6);
        what = k == QLatin1String("on") ? tr("Notes Block") : tr("Notes %1").arg(k);
        change = [=](TitleTemplate& t) {
            if (k == QLatin1String("on")) {
                if (on == t.notes.has_value())
                    return false;
                if (on) {
                    // The general notes RayCAD's metric template has, above the block, as wide as it.
                    NotesBlock n = *metricNotesTitleTemplate().notes;
                    n.x = 0;
                    n.y = t.height + 2;
                    n.width = t.width;
                    t.notes = n;
                } else {
                    t.notes.reset();
                }
                return true;
            }
            if (!t.notes)
                return false;
            NotesBlock& n = *t.notes;
            if (k == QLatin1String("x"))
                n.x = number;
            else if (k == QLatin1String("y"))
                n.y = number;
            else if (k == QLatin1String("width"))
                n.width = number;
            else if (k == QLatin1String("textHeight"))
                n.textHeight = number;
            else if (k == QLatin1String("lineSpacing"))
                n.lineSpacing = number;
            else if (k == QLatin1String("frame"))
                n.frame = on;
            else
                return false;
            return std::isfinite(number) || k == QLatin1String("frame");
        };
        if (k == QLatin1String("x"))
            what = tr("Notes Position");
        else if (k == QLatin1String("y"))
            what = tr("Notes Position");
        else if (k == QLatin1String("width"))
            what = tr("Notes Width");
        else if (k == QLatin1String("textHeight"))
            what = tr("Notes Text Height");
        else if (k == QLatin1String("lineSpacing"))
            what = tr("Notes Line Spacing");
        else if (k == QLatin1String("frame"))
            what = tr("Notes Frame");
    } else {
        return false;
    }
    return editTemplate(change, tr("Edit Template: %1").arg(what));
}

void DrawingModel::chooseTemplateCellImage(int index)
{
    const TitleTemplate* base = editedTemplate();
    if (base == nullptr || index < 0 || static_cast<std::size_t>(index) >= base->cells.size())
        return;
    const QString folder = lastExportFolder_.isEmpty() ? exportFolder() : lastExportFolder_;
    emit templateImageRequested(index, folder.isEmpty() ? QUrl() : QUrl::fromLocalFile(folder));
}

bool DrawingModel::setTemplateCellImage(int index, const QVariant& pathOrUrl)
{
    const TitleTemplate* base = editedTemplate();
    if (base == nullptr || index < 0 || static_cast<std::size_t>(index) >= base->cells.size())
        return false;
    const QString path = localFile(pathOrUrl);
    const auto refuse = [&](const QString& why) {
        setTemplateError(tr("The logo %1 cannot be used: %2").arg(QFileInfo(path).fileName(), why));
        showMessage(templateError_, true);
        return false;
    };
    QFile f(path);
    if (path.isEmpty() || !f.exists())
        return refuse(tr("the file is not there"));
    if (f.size() > static_cast<qint64>(kMaxRasterImageBytes))
        return refuse(tr("it is %1 KB; a logo may be at most %2 KB")
                          .arg((f.size() + 1023) / 1024)
                          .arg(kMaxRasterImageBytes / 1024));
    if (!f.open(QIODevice::ReadOnly))
        return refuse(tr("the file cannot be read: %1").arg(f.errorString()));
    const QByteArray bytes = f.readAll();
    // It must decode here (the screen and PDF draw it with Qt), not only look like a PNG or JPEG.
    QImage check;
    if (!check.loadFromData(bytes))
        return refuse(tr("it is not a PNG or JPEG picture that can be read"));
    auto image = rasterImageFromBytes(std::string(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    if (!image)
        return refuse(qs(image.error().message));
    const QString title = templateCellTitle(*base, static_cast<std::size_t>(index));
    return editTemplate(
        [&](TitleTemplate& t) {
            TitleCell& c = t.cells[static_cast<std::size_t>(index)];
            c.image = *image;
            c.field.clear();
            c.text.clear();
            c.projectionSymbol = false;
            c.wrap = false;
            c.minTextHeight = 0;
            return true;
        },
        tr("Edit Template Cell %1: Logo").arg(title));
}

} // namespace ray::ui
