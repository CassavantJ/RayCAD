// Views and sheets in the drawing view (drawing_model.h, "Views" and "Sheets"): the section and detail view tools,
// the grips that edit a section's cutting line and a detail's circle on the parent, the views' labels, and the
// drawing's sheets (tabs: add, rename, delete, reorder, size, orientation). Every change is one undo step through
// drawing.set, named after the view or sheet it changed ("Add View Section A-A", "Move Cutting Line A-A",
// "Add Sheet 2").
//
// The view tools (one model for both; their clicks go through drawing_annotate.cpp's queue, picked on a worker):
//   Section  click the view to cut (a view selected when the tool starts is taken), click the cutting line's two
//            ends (snapped to the part's points and edges in that view; the line is kept horizontal or vertical,
//            Ctrl frees it), then click where the section goes: through a horizontal or vertical cut it lines up
//            with its parent like a projected view. It looks the way the projection angle puts a view on that side
//            of its parent; Shift+F (or the panel's button) looks the other way.
//   Detail   click the view, click the circle's centre (snapped), click or drag out its radius, click where the
//            detail goes. Its scale is twice its parent's until set.
//   Auxiliary click the view (base, projected or auxiliary), click the straight edge an inclined face is seen on (its
//            persistent reference is kept, so the view follows the model; or click two points along it, which it
//            keeps as they are), then click where the view goes: it looks square to the edge from the side the
//            projection angle puts it on (Shift+F: the other side), stays on the line through its parent square to the
//            edge (sheet.h alignment), and its parent shows an arrow and its letter ("VIEW A" under it).
//   Break    click the view to break (base, projected, section or auxiliary), then its two break lines (upright,
//            the view shortened along x, or level, along y: the tool's "breakAxis" option, which starts as the view's
//            longer side); the geometry between them is left out and the rest closed up to the break gap. The break
//            lines of the selected view have grips (drag one to move it); its panel lists the breaks, their style and
//            gap.
//   The next free letter (A, B, ...; not I, O or Q) names them. Esc steps back to picking the view, then ends.
#include "drawing_model.h"

#include "../app_context.h"

#include <QtCore/QCoreApplication>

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

double length(Vec2 v)
{
    return std::hypot(v.x, v.y);
}

std::string uniqueName(const Sheet& s, const std::string& base)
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

std::string sectionName(const std::string& letter)
{
    return "Section " + letter + "-" + letter;
}

std::string detailName(const std::string& letter)
{
    return "Detail " + letter;
}

// The cutting line's other end kept level with `from` (horizontal or vertical, whichever is nearer).
Vec2 locked(Vec2 from, Vec2 to)
{
    return std::abs(to.x - from.x) >= std::abs(to.y - from.y) ? Vec2{to.x, from.y} : Vec2{from.x, to.y};
}

std::string auxiliaryName(const std::string& letter)
{
    return "Auxiliary View " + letter;
}

// The name a view of its kind takes by default for a letter.
std::string letterName(ViewKind kind, const std::string& letter)
{
    return kind == ViewKind::Section  ? sectionName(letter)
           : kind == ViewKind::Detail ? detailName(letter)
                                      : auxiliaryName(letter);
}

// Whether the tool may take `v` as its parent: a section cuts a base, projected or auxiliary view; an auxiliary view
// looks at one of those; a detail enlarges those or a section.
bool canBeParent(const QString& tool, const View& v)
{
    if (tool == QLatin1String("break"))
        return canBreak(v.kind);
    const bool plain = v.kind == ViewKind::Base || v.kind == ViewKind::Projected || v.kind == ViewKind::Auxiliary;
    if (tool == QLatin1String("section") || tool == QLatin1String("auxiliary"))
        return plain;
    return plain || v.kind == ViewKind::Section;
}

Prim linePrim(Pen pen, Vec2 a, Vec2 b)
{
    Prim p;
    p.kind = Prim::Kind::Line;
    p.pen = pen;
    p.pts = {a, b};
    return p;
}

Prim circlePrim(Pen pen, Vec2 c, double r)
{
    Prim p;
    p.kind = Prim::Kind::Arc;
    p.pen = pen;
    p.centre = c;
    p.radius = r;
    p.start = 0;
    p.sweep = 2 * std::numbers::pi;
    return p;
}

} // namespace

// ---------- sheets: properties ----------
QVariantList DrawingModel::sheets() const
{
    QVariantList out;
    if (const Drawing* d = drawing()) {
        for (const Sheet& s : d->sheets)
            out << QVariantMap{{QStringLiteral("id"), idText(s.id.value)}, {QStringLiteral("name"), qs(s.name)}};
    }
    return out;
}

QString DrawingModel::sheetName() const
{
    const Sheet* s = sheet();
    return s != nullptr ? qs(s->name) : QString();
}

QString DrawingModel::sheetOrientation() const
{
    const Sheet* s = sheet();
    return s != nullptr && s->orientation == Orientation::Portrait ? QStringLiteral("portrait")
                                                                   : QStringLiteral("landscape");
}

QString DrawingModel::unit() const
{
    const Drawing* d = drawing();
    return d != nullptr && d->units == UnitSystem::Inch ? QStringLiteral("in") : QStringLiteral("mm");
}

double DrawingModel::sheetWidth() const
{
    const Drawing* d = drawing();
    const Sheet* s = sheet();
    if (d == nullptr || s == nullptr)
        return 0;
    return sheetSizeMm(*s).x / (d->units == UnitSystem::Inch ? 25.4 : 1.0);
}

double DrawingModel::sheetHeight() const
{
    const Drawing* d = drawing();
    const Sheet* s = sheet();
    if (d == nullptr || s == nullptr)
        return 0;
    return sheetSizeMm(*s).y / (d->units == UnitSystem::Inch ? 25.4 : 1.0);
}

void DrawingModel::syncSheet()
{
    const Drawing* d = drawing();
    if (d == nullptr || d->sheets.empty())
        return;
    const auto indexOf = [d](const SheetId& id) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < d->sheets.size(); ++i) {
            if (d->sheets[i].id == id)
                return i;
        }
        return std::nullopt;
    };
    std::optional<std::size_t> want;
    if (showSheet_) {
        want = indexOf(*showSheet_); // a sheet just added (or a view just moved there) is shown once it is there
        if (want)
            showSheet_.reset();
    }
    if (!want && sheetId_)
        want = indexOf(*sheetId_);
    if (!want) // the sheet shown is gone (deleted, or its adding undone): the one now in its place
        want = std::min(sheet_, d->sheets.size() - 1);
    const bool other = !sheetId_ || d->sheets[*want].id != *sheetId_;
    sheet_ = *want;
    sheetId_ = d->sheets[sheet_].id;
    if (other) {
        endTool();
        selected_.clear();
        selectedAnnotations_.clear();
        emit selectionChanged();
    }
}

// ---------- sheets: edits ----------
bool DrawingModel::addSheet()
{
    const Drawing* cur = drawing();
    if (cur == nullptr || sheet_ >= cur->sheets.size())
        return false;
    Drawing d = *cur;
    const Sheet& from = d.sheets[sheet_];
    Sheet s;
    s.id = SheetId{Uuid::generate()};
    std::set<std::string> taken;
    for (const Sheet& x : d.sheets)
        taken.insert(x.name);
    for (std::size_t n = d.sheets.size() + 1;; ++n) {
        s.name = "Sheet " + std::to_string(n);
        if (!taken.count(s.name))
            break;
    }
    s.size = from.size;
    s.orientation = from.orientation;
    s.width = from.width;
    s.height = from.height;
    s.scale = from.scale;
    s.projection = from.projection;
    d.sheets.push_back(s);
    if (!setDrawing(d, tr("Add %1").arg(qs(s.name))))
        return false;
    showSheet_ = s.id;
    return true;
}

bool DrawingModel::renameSheet(int index, const QString& name)
{
    const Drawing* cur = drawing();
    const QString n = name.trimmed().left(200);
    if (cur == nullptr || index < 0 || static_cast<std::size_t>(index) >= cur->sheets.size() || n.isEmpty())
        return false;
    Drawing d = *cur;
    Sheet& s = d.sheets[static_cast<std::size_t>(index)];
    if (qs(s.name) == n)
        return true;
    const QString was = qs(s.name);
    s.name = n.toStdString();
    return setDrawing(d, tr("Rename %1 to %2").arg(was, n));
}

bool DrawingModel::removeSheet(int index)
{
    const Drawing* cur = drawing();
    if (cur == nullptr || index < 0 || static_cast<std::size_t>(index) >= cur->sheets.size())
        return false;
    if (cur->sheets.size() < 2) {
        showMessage(tr("A drawing keeps at least one sheet"), false);
        return false;
    }
    Drawing d = *cur;
    const QString name = qs(d.sheets[static_cast<std::size_t>(index)].name);
    d.sheets.erase(d.sheets.begin() + index);
    return setDrawing(d, tr("Delete %1").arg(name));
}

bool DrawingModel::moveSheet(int index, int to)
{
    const Drawing* cur = drawing();
    if (cur == nullptr || index < 0 || static_cast<std::size_t>(index) >= cur->sheets.size())
        return false;
    to = std::clamp(to, 0, static_cast<int>(cur->sheets.size()) - 1);
    if (to == index)
        return true;
    Drawing d = *cur;
    const QString name = qs(d.sheets[static_cast<std::size_t>(index)].name);
    Sheet moved = std::move(d.sheets[static_cast<std::size_t>(index)]);
    d.sheets.erase(d.sheets.begin() + index);
    d.sheets.insert(d.sheets.begin() + to, std::move(moved));
    const QString label = to == index - 1   ? tr("Move %1 Left").arg(name)
                          : to == index + 1 ? tr("Move %1 Right").arg(name)
                                            : tr("Move %1").arg(name);
    return setDrawing(d, label);
}

bool DrawingModel::setSheetOrientation(const QString& orientation)
{
    const Drawing* cur = drawing();
    if (cur == nullptr || sheet_ >= cur->sheets.size())
        return false;
    const Orientation want = orientation == QLatin1String("portrait") ? Orientation::Portrait : Orientation::Landscape;
    Drawing d = *cur;
    Sheet& s = d.sheets[sheet_];
    if (s.orientation == want)
        return true;
    if (s.size == SheetSize::Custom) {
        // A custom sheet has its own width and height: turning it swaps them.
        std::swap(s.width, s.height);
    }
    s.orientation = want;
    return setDrawing(d, want == Orientation::Portrait ? tr("Make %1 Portrait").arg(qs(s.name))
                                                       : tr("Make %1 Landscape").arg(qs(s.name)));
}

bool DrawingModel::setSheetCustomSize(double width, double height)
{
    const Drawing* cur = drawing();
    if (cur == nullptr || sheet_ >= cur->sheets.size() || !std::isfinite(width) || !std::isfinite(height))
        return false;
    const double k = cur->units == UnitSystem::Inch ? 25.4 : 1.0;
    const double w = width * k, h = height * k;
    if (w < 10 || h < 10 || w > 10000 || h > 10000) {
        showMessage(cur->units == UnitSystem::Inch ? tr("A sheet is from 0.4 to 393 in on each side")
                                                   : tr("A sheet is from 10 to 10000 mm on each side"),
                    true);
        return false;
    }
    Drawing d = *cur;
    Sheet& s = d.sheets[sheet_];
    if (s.size == SheetSize::Custom && std::abs(s.width - w) < 1e-9 && std::abs(s.height - h) < 1e-9)
        return true;
    s.size = SheetSize::Custom;
    s.width = w;
    s.height = h;
    s.orientation = w >= h ? Orientation::Landscape : Orientation::Portrait;
    const auto text = [](double v) {
        return QString::number(v, 'g', 6);
    };
    return setDrawing(d, tr("Sheet Size %1 x %2 %3").arg(text(width), text(height), unit()));
}

bool DrawingModel::moveViewToSheet(const QString& id, int sheetIndex)
{
    const Drawing* cur = drawing();
    if (cur == nullptr || sheet_ >= cur->sheets.size() || sheetIndex < 0 ||
        static_cast<std::size_t>(sheetIndex) >= cur->sheets.size() || static_cast<std::size_t>(sheetIndex) == sheet_)
        return false;
    Drawing d = *cur;
    Sheet& from = d.sheets[sheet_];
    const View* v = findView(from, ViewId{Uuid::fromString(id.toStdString())});
    if (v == nullptr)
        return false;
    if (v->kind != ViewKind::Base) {
        showMessage(tr("A view made from another moves with it: move its base view"), false);
        return false;
    }
    // The view, the views made from it at any depth, and the annotations on them.
    std::set<ViewId> family{v->id};
    for (bool grew = true; grew;) {
        grew = false;
        for (const View& x : from.views) {
            if (x.parent && family.count(*x.parent) && family.insert(x.id).second)
                grew = true;
        }
    }
    Sheet& to = d.sheets[static_cast<std::size_t>(sheetIndex)];
    const Vec2 size = sheetSizeMm(to);
    const QString name = qs(v->name);
    const ViewId moved = v->id;
    for (const View& x : from.views) {
        if (!family.count(x.id))
            continue;
        View copy = x;
        copy.position.x = std::clamp(copy.position.x, 15.0, std::max(15.0, size.x - 15));
        copy.position.y = std::clamp(copy.position.y, 15.0, std::max(15.0, size.y - 15));
        to.views.push_back(std::move(copy));
    }
    for (const Annotation& a : from.annotations) {
        if (family.count(a.view))
            to.annotations.push_back(a);
    }
    std::erase_if(from.views, [&](const View& x) { return family.count(x.id) != 0; });
    std::erase_if(from.annotations, [&](const Annotation& a) { return family.count(a.view) != 0; });
    if (!setDrawing(d, tr("Move View %1 to %2").arg(name, qs(to.name))))
        return false;
    showSheet_ = to.id;
    pendingSelect_ = idText(moved.value);
    return true;
}

// ---------- view edits ----------
bool DrawingModel::editView(const QString& id, const std::function<bool(View&)>& change, const QString& label)
{
    const Drawing* cur = drawing();
    if (cur == nullptr)
        return false;
    Drawing d = *cur;
    View* v = findViewIn(d, id);
    if (v == nullptr)
        return false;
    if (!change(*v))
        return true; // nothing changed: no undo step
    return setDrawing(d, label);
}

bool DrawingModel::setViewName(const QString& id, const QString& name)
{
    const QString n = name.trimmed().left(200);
    const QString was = viewName(id);
    if (n.isEmpty() || was.isEmpty())
        return false;
    return editView(
        id,
        [&](View& v) {
            if (qs(v.name) == n)
                return false;
            v.name = n.toStdString();
            return true;
        },
        tr("Rename View %1 to %2").arg(was, n));
}

bool DrawingModel::setViewLetter(const QString& id, const QString& letter)
{
    const Drawing* d = drawing();
    const Sheet* s = sheet();
    const QString l = letter.trimmed().toUpper().left(3);
    const View* v = s != nullptr ? findView(*s, ViewId{Uuid::fromString(id.toStdString())}) : nullptr;
    if (d == nullptr || v == nullptr || l.isEmpty() || !hasLetter(v->kind))
        return false;
    if (qs(v->label) == l)
        return true;
    for (const Sheet& other : d->sheets) {
        for (const View& x : other.views) {
            if (x.id != v->id && hasLetter(x.kind) && qs(x.label) == l) {
                showMessage(tr("%1 already uses the letter %2").arg(qs(x.name), l), true);
                return false;
            }
        }
    }
    const std::string was = v->name;
    return editView(
        id,
        [&](View& x) {
            // A name that was the default for its letter follows the letter.
            if (x.name == letterName(x.kind, x.label))
                x.name = letterName(x.kind, l.toStdString());
            x.label = l.toStdString();
            return true;
        },
        tr("Letter %1 for %2").arg(l, qs(was)));
}

bool DrawingModel::setViewCaption(const QString& id, const QString& text)
{
    const QString t = text.trimmed().left(200);
    const QString name = viewName(id);
    if (name.isEmpty())
        return false;
    return editView(
        id,
        [&](View& v) {
            if (qs(v.caption) == t)
                return false;
            v.caption = t.toStdString();
            return true;
        },
        tr("Edit Label of %1").arg(name));
}

bool DrawingModel::flipSection(const QString& id)
{
    const QString name = viewName(id);
    return editView(
        id,
        [](View& v) {
            if (v.kind != ViewKind::Section && v.kind != ViewKind::Auxiliary)
                return false;
            v.flip = !v.flip;
            return true;
        },
        tr("Flip %1").arg(name));
}

bool DrawingModel::setDetailRadius(const QString& id, double radius)
{
    const Drawing* d = drawing();
    if (d == nullptr || !std::isfinite(radius) || radius <= 0)
        return false;
    const double mm = radius * (d->units == UnitSystem::Inch ? 25.4 : 1.0);
    if (mm < 1e-3 || mm > 1e6)
        return false;
    return editView(
        id,
        [&](View& v) {
            if (v.kind != ViewKind::Detail || std::abs(v.detailRadius - mm) < 1e-9)
                return false;
            v.detailRadius = mm;
            return true;
        },
        tr("Resize Detail Circle %1").arg(viewName(id).section(QLatin1Char(' '), -1)));
}

// ---------- placements ----------
const PlacedView* DrawingModel::placedView(const ViewId& id) const
{
    if (!graphics_)
        return nullptr;
    for (const PlacedView& p : graphics_->views) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

std::optional<Vec2> DrawingModel::toParent(const ViewId& parent, Vec2 s) const
{
    const PlacedView* p = placedView(parent);
    if (p == nullptr || p->missing || p->scale <= 0)
        return std::nullopt;
    return p->map.unmap(s); // through its breaks, if it has any
}

std::optional<Vec2> DrawingModel::toSheet(const ViewId& parent, Vec2 v) const
{
    const PlacedView* p = placedView(parent);
    if (p == nullptr || p->missing)
        return std::nullopt;
    return p->map.map(v);
}

// ---------- grips ----------
std::vector<DrawingModel::Grip> DrawingModel::grips() const
{
    std::vector<Grip> out;
    const Sheet* s = sheet();
    if (const auto line = dimLineGrip())
        out.push_back(*line);
    if (s == nullptr || selected_.isEmpty() || !tool_.name.isEmpty())
        return out;
    const View* v = findView(*s, ViewId{Uuid::fromString(selected_.toStdString())});
    if (v == nullptr)
        return out;
    // A broken view's break lines: a grip on each, in the middle of the view.
    const PlacedView* placed = placedView(v->id);
    if (placed != nullptr && !boxEmpty(placed->box) && canBreak(v->kind)) {
        const Vec2 middle{(placed->box.min.x + placed->box.max.x) / 2, (placed->box.min.y + placed->box.max.y) / 2};
        for (std::size_t i = 0; i < v->breaks.size(); ++i) {
            const ViewBreak& b = v->breaks[i];
            for (const bool from : {true, false}) {
                const double k = from ? b.from : b.to;
                const bool upright = b.axis == BreakAxis::X;
                const Vec2 at = placed->map.map(upright ? Vec2{k, placed->anchor.y} : Vec2{placed->anchor.x, k});
                Grip g{from ? Grip::Kind::BreakFrom : Grip::Kind::BreakTo, v->id,
                       upright ? Vec2{at.x, middle.y} : Vec2{middle.x, at.y}};
                g.index = static_cast<int>(i);
                out.push_back(g);
            }
        }
    }
    if (!v->parent)
        return out;
    if (v->kind == ViewKind::Section) {
        const auto a = toSheet(*v->parent, v->cutA), b = toSheet(*v->parent, v->cutB);
        if (a && b) {
            out.push_back({Grip::Kind::CutA, v->id, *a});
            out.push_back({Grip::Kind::CutB, v->id, *b});
        }
    } else if (v->kind == ViewKind::Detail) {
        const auto c = toSheet(*v->parent, v->detailCentre);
        const auto rim = toSheet(*v->parent, {v->detailCentre.x + v->detailRadius, v->detailCentre.y});
        if (c && rim) {
            out.push_back({Grip::Kind::DetailCentre, v->id, *c});
            out.push_back({Grip::Kind::DetailRim, v->id, *rim});
        }
    }
    return out;
}

std::optional<DrawingModel::GripShape> DrawingModel::gripPreview(const Grip& grip, Vec2 at, bool free) const
{
    if (grip.kind == Grip::Kind::DimLine)
        return dimLinePreview(grip, at);
    if (grip.kind == Grip::Kind::BreakFrom || grip.kind == Grip::Kind::BreakTo) {
        // The break line where it would go, across the view.
        const PlacedView* p = placedView(grip.view);
        const Sheet* s = sheet();
        const View* v = s != nullptr ? findView(*s, grip.view) : nullptr;
        if (p == nullptr || v == nullptr || grip.index < 0 || static_cast<std::size_t>(grip.index) >= v->breaks.size())
            return std::nullopt;
        GripShape out;
        if (v->breaks[static_cast<std::size_t>(grip.index)].axis == BreakAxis::X) {
            out.a = {at.x, p->box.min.y - 3};
            out.b = {at.x, p->box.max.y + 3};
        } else {
            out.a = {p->box.min.x - 3, at.y};
            out.b = {p->box.max.x + 3, at.y};
        }
        return out;
    }
    const Sheet* s = sheet();
    const View* v = s != nullptr ? findView(*s, grip.view) : nullptr;
    if (v == nullptr || !v->parent)
        return std::nullopt;
    const auto p = toParent(*v->parent, at);
    const PlacedView* parent = placedView(*v->parent);
    if (!p || parent == nullptr)
        return std::nullopt;
    GripShape out;
    switch (grip.kind) {
    case Grip::Kind::CutA:
    case Grip::Kind::CutB: {
        const Vec2 other = grip.kind == Grip::Kind::CutA ? v->cutB : v->cutA;
        const Vec2 end = free ? *p : locked(other, *p);
        const auto a = toSheet(*v->parent, end), b = toSheet(*v->parent, other);
        if (!a || !b)
            return std::nullopt;
        out.a = grip.kind == Grip::Kind::CutA ? *a : *b;
        out.b = grip.kind == Grip::Kind::CutA ? *b : *a;
        return out;
    }
    case Grip::Kind::DetailCentre:
        out.circle = true;
        out.centre = at;
        out.radius = v->detailRadius * parent->scale;
        return out;
    case Grip::Kind::DetailRim: {
        const auto c = toSheet(*v->parent, v->detailCentre);
        if (!c)
            return std::nullopt;
        out.circle = true;
        out.centre = *c;
        out.radius = length({at.x - c->x, at.y - c->y});
        return out;
    }
    case Grip::Kind::DimLine:
    case Grip::Kind::BreakFrom:
    case Grip::Kind::BreakTo:
        break;
    }
    return std::nullopt;
}

bool DrawingModel::dropGrip(const Grip& grip, Vec2 at, bool free)
{
    if (grip.kind == Grip::Kind::DimLine)
        return dropDimLine(grip, at);
    if (grip.kind == Grip::Kind::BreakFrom || grip.kind == Grip::Kind::BreakTo) {
        // The view point under the pointer, through the view's breaks as they are.
        const PlacedView* p = placedView(grip.view);
        const Sheet* s = sheet();
        const View* v = s != nullptr ? findView(*s, grip.view) : nullptr;
        if (p == nullptr || v == nullptr || grip.index < 0 || static_cast<std::size_t>(grip.index) >= v->breaks.size())
            return false;
        const ViewBreak b = v->breaks[static_cast<std::size_t>(grip.index)];
        const Vec2 q = p->map.unmap(at);
        const double k = b.axis == BreakAxis::X ? q.x : q.y;
        const double from = grip.kind == Grip::Kind::BreakFrom ? k : b.from;
        const double to = grip.kind == Grip::Kind::BreakTo ? k : b.to;
        const double perMm = drawing() != nullptr && drawing()->units == UnitSystem::Inch ? 1 / 25.4 : 1.0;
        return setBreak(idText(v->id.value), grip.index, from * perMm, to * perMm);
    }
    const Sheet* s = sheet();
    const View* v = s != nullptr ? findView(*s, grip.view) : nullptr;
    if (v == nullptr || !v->parent)
        return false;
    const auto p = toParent(*v->parent, at);
    if (!p)
        return false;
    const QString id = idText(v->id.value);
    const QString letter = qs(v->label);
    switch (grip.kind) {
    case Grip::Kind::CutA:
    case Grip::Kind::CutB: {
        const bool first = grip.kind == Grip::Kind::CutA;
        const Vec2 other = first ? v->cutB : v->cutA;
        const Vec2 end = free ? *p : locked(other, *p);
        if (length({end.x - other.x, end.y - other.y}) < 1e-3) {
            showMessage(tr("A cutting line needs two different ends"), true);
            return false;
        }
        return editView(
            id,
            [&](View& x) {
                (first ? x.cutA : x.cutB) = end;
                return true;
            },
            tr("Move Cutting Line %1-%1").arg(letter));
    }
    case Grip::Kind::DetailCentre:
        return editView(
            id,
            [&](View& x) {
                x.detailCentre = *p;
                return true;
            },
            tr("Move Detail Circle %1").arg(letter));
    case Grip::Kind::DetailRim: {
        const double r = length({p->x - v->detailCentre.x, p->y - v->detailCentre.y});
        if (r < 1e-3)
            return false;
        return editView(
            id,
            [&](View& x) {
                x.detailRadius = r;
                return true;
            },
            tr("Resize Detail Circle %1").arg(letter));
    }
    case Grip::Kind::DimLine:
    case Grip::Kind::BreakFrom:
    case Grip::Kind::BreakTo:
        break;
    }
    return false;
}

// ---------- breaks ----------
bool DrawingModel::addBreak(const QString& id, const QString& axis, double from, double to)
{
    const Drawing* d = drawing();
    if (d == nullptr || !std::isfinite(from) || !std::isfinite(to) ||
        (axis != QLatin1String("x") && axis != QLatin1String("y")))
        return false;
    const double k = d->units == UnitSystem::Inch ? 25.4 : 1.0;
    const ViewBreak b{axis == QLatin1String("x") ? BreakAxis::X : BreakAxis::Y, std::min(from, to) * k,
                      std::max(from, to) * k};
    if (b.to - b.from < 1e-3 || std::abs(b.from) > 1e6 || std::abs(b.to) > 1e6)
        return false;
    return editView(
        id,
        [&](View& v) {
            if (!canBreak(v.kind))
                return false;
            v.breaks.push_back(b);
            return true;
        },
        tr("Add Break to %1").arg(viewName(id)));
}

bool DrawingModel::setBreak(const QString& id, int index, double from, double to)
{
    const Drawing* d = drawing();
    if (d == nullptr || index < 0 || !std::isfinite(from) || !std::isfinite(to))
        return false;
    const double k = d->units == UnitSystem::Inch ? 25.4 : 1.0;
    const double a = from * k, b = to * k;
    if (b - a < 1e-3 || std::abs(a) > 1e6 || std::abs(b) > 1e6) {
        showMessage(tr("A break's second line must be past its first"), true);
        return false;
    }
    return editView(
        id,
        [&](View& v) {
            if (static_cast<std::size_t>(index) >= v.breaks.size())
                return false;
            ViewBreak& x = v.breaks[static_cast<std::size_t>(index)];
            if (std::abs(x.from - a) < 1e-9 && std::abs(x.to - b) < 1e-9)
                return false;
            x.from = a;
            x.to = b;
            return true;
        },
        tr("Move Break in %1").arg(viewName(id)));
}

bool DrawingModel::removeBreak(const QString& id, int index)
{
    if (index < 0)
        return false;
    return editView(
        id,
        [&](View& v) {
            if (static_cast<std::size_t>(index) >= v.breaks.size())
                return false;
            v.breaks.erase(v.breaks.begin() + index);
            return true;
        },
        tr("Delete Break from %1").arg(viewName(id)));
}

bool DrawingModel::setBreakStyle(const QString& id, const QString& style)
{
    if (style != QLatin1String("zigzag") && style != QLatin1String("straight"))
        return false;
    const BreakStyle want = style == QLatin1String("straight") ? BreakStyle::Straight : BreakStyle::Zigzag;
    return editView(
        id,
        [&](View& v) {
            if (v.breakStyle == want)
                return false;
            v.breakStyle = want;
            return true;
        },
        want == BreakStyle::Straight ? tr("Straight Break Lines in %1").arg(viewName(id))
                                     : tr("Zigzag Break Lines in %1").arg(viewName(id)));
}

bool DrawingModel::setBreakGap(const QString& id, double mm)
{
    if (!std::isfinite(mm) || mm < 0 || mm > 100)
        return false;
    return editView(
        id,
        [&](View& v) {
            if (std::abs(v.breakGap - mm) < 1e-9)
                return false;
            v.breakGap = mm;
            return true;
        },
        tr("Break Gap %1 mm in %2").arg(QString::number(mm, 'g', 4), viewName(id)));
}

bool DrawingModel::moveCutEnd(const QString& id, int end, double x, double y, bool free)
{
    if (!std::isfinite(x) || !std::isfinite(y) || (end != 0 && end != 1))
        return false;
    return dropGrip({end == 0 ? Grip::Kind::CutA : Grip::Kind::CutB, ViewId{Uuid::fromString(id.toStdString())}, {}},
                    {x, y}, free);
}

bool DrawingModel::moveDetailCircle(const QString& id, double x, double y)
{
    if (!std::isfinite(x) || !std::isfinite(y))
        return false;
    return dropGrip({Grip::Kind::DetailCentre, ViewId{Uuid::fromString(id.toStdString())}, {}}, {x, y}, true);
}

bool DrawingModel::resizeDetailCircle(const QString& id, double x, double y)
{
    if (!std::isfinite(x) || !std::isfinite(y))
        return false;
    return dropGrip({Grip::Kind::DetailRim, ViewId{Uuid::fromString(id.toStdString())}, {}}, {x, y}, true);
}

// ---------- the view tools ----------
bool DrawingModel::isViewTool() const
{
    return tool_.name == QLatin1String("section") || tool_.name == QLatin1String("detail") ||
           tool_.name == QLatin1String("auxiliary") || tool_.name == QLatin1String("break");
}

int DrawingModel::toolStage() const
{
    return isViewTool() ? tool_.stage : 0;
}

bool DrawingModel::startViewTool(const QString& name)
{
    if (!isOpen())
        return false;
    if (tool_.name == name) {
        endTool(); // the same tool again ends it
        return true;
    }
    const QString why = commandReason(QStringLiteral("drawings.tool.") + name);
    if (!why.isEmpty()) {
        showMessage(tr("Cannot place it: %1").arg(why), true);
        return false;
    }
    const QString keep = selected_;
    endTool();
    tool_.name = name;
    setSelectedAnnotations({});
    setSelectedView(QString());
    // A view selected when the tool starts is the one it works on, when it can.
    if (const Sheet* s = sheet(); s != nullptr && !keep.isEmpty()) {
        const View* v = findView(*s, ViewId{Uuid::fromString(keep.toStdString())});
        const PlacedView* p = v != nullptr ? placedView(v->id) : nullptr;
        if (v != nullptr && p != nullptr && !p->missing && canBeParent(name, *v)) {
            tool_.parent = v->id;
            tool_.stage = 1;
        }
    }
    if (name == QLatin1String("break"))
        defaultBreakAxis();
    toolUpdated();
    return true;
}

void DrawingModel::defaultBreakAxis()
{
    // Across the view's longer side, until chosen.
    const PlacedView* p = tool_.parent ? placedView(*tool_.parent) : nullptr;
    QString axis = QStringLiteral("x");
    if (p != nullptr && !boxEmpty(p->box) && p->box.max.y - p->box.min.y > p->box.max.x - p->box.min.x)
        axis = QStringLiteral("y");
    if (toolOptions_.value(QStringLiteral("breakAxis")).toString() != axis) {
        toolOptions_[QStringLiteral("breakAxis")] = axis;
        emit toolOptionsChanged();
    }
}

BreakAxis DrawingModel::toolBreakAxis() const
{
    return toolOptions_.value(QStringLiteral("breakAxis")).toString() == QLatin1String("y") ? BreakAxis::Y
                                                                                            : BreakAxis::X;
}

QString DrawingModel::viewToolPrompt() const
{
    const bool section = tool_.name == QLatin1String("section");
    if (tool_.name == QLatin1String("break")) {
        const bool upright = toolBreakAxis() == BreakAxis::X;
        switch (tool_.stage) {
        case 0:
            return tr("Click the view to break");
        case 1:
            return upright ? tr("Click where the first break line goes (upright: the view is shortened across)")
                           : tr("Click where the first break line goes (level: the view is shortened up and down)");
        default:
            return tr("Click where the second break line goes: what is between them is left out");
        }
    }
    if (tool_.name == QLatin1String("auxiliary")) {
        switch (tool_.stage) {
        case 0:
            return tr("Click the view the inclined face is seen edge on in");
        case 1:
            return tr("Click the straight edge the inclined face is seen on (or the first of two points along it)");
        case 2:
            return tr("Click a second point along the edge");
        default:
            return tr("Click where the view goes: it lines up square to the edge; Shift+F looks from the other side");
        }
    }
    switch (tool_.stage) {
    case 0:
        return section ? tr("Click the view to cut") : tr("Click the view to show a detail of");
    case 1:
        return section ? tr("Click one end of the cutting line: it snaps to the part, and stays horizontal or "
                            "vertical (hold Ctrl for any angle)")
                       : tr("Click the centre of the detail's circle");
    case 2:
        return section ? tr("Click the other end of the cutting line (hold Ctrl for any angle)")
                       : tr("Click, or drag out, the circle's radius");
    default:
        return section ? tr("Click where the section goes; Shift+F looks the other way")
                       : tr("Click where the detail view goes");
    }
}

void DrawingModel::setToolFree(bool free)
{
    if (free == toolFree_)
        return;
    toolFree_ = free;
    if (isViewTool() && tool_.stage == 2)
        viewToolPreview();
}

bool DrawingModel::toolTakesDrag() const
{
    return tool_.name == QLatin1String("detail") && tool_.stage <= 2;
}

bool DrawingModel::canFlip() const
{
    if (tool_.name == QLatin1String("section") || tool_.name == QLatin1String("auxiliary"))
        return tool_.stage == 3;
    if (!tool_.name.isEmpty() || selected_.isEmpty())
        return false;
    const Sheet* s = sheet();
    const View* v = s != nullptr ? findView(*s, ViewId{Uuid::fromString(selected_.toStdString())}) : nullptr;
    return v != nullptr && (v->kind == ViewKind::Section || v->kind == ViewKind::Auxiliary);
}

void DrawingModel::flip()
{
    if (!canFlip())
        return;
    if (tool_.name == QLatin1String("section") || tool_.name == QLatin1String("auxiliary")) {
        tool_.flipped = !tool_.flipped;
        emit toolChanged();
        viewToolPreview();
        return;
    }
    flipSection(selected_);
}

std::optional<View> DrawingModel::buildToolView(Vec2 at) const
{
    const Drawing* d = drawing();
    const Sheet* s = sheet();
    const View* parent = s != nullptr && tool_.parent ? findView(*s, *tool_.parent) : nullptr;
    const PlacedView* placed = parent != nullptr ? placedView(parent->id) : nullptr;
    if (d == nullptr || parent == nullptr || placed == nullptr || tool_.stage < 3)
        return std::nullopt;
    View v;
    v.id = ViewId{Uuid::generate()};
    v.parent = parent->id;
    v.label = nextViewLetter(*d);
    v.position = at;
    if (tool_.name == QLatin1String("section")) {
        v.kind = ViewKind::Section;
        v.name = uniqueName(*s, sectionName(v.label));
        v.cutA = tool_.a;
        v.cutB = tool_.b;
        // It looks the way a view placed on that side of its parent looks (third angle: towards the parent; first
        // angle: away from it), unless turned round.
        const Vec2 t{tool_.b.x - tool_.a.x, tool_.b.y - tool_.a.y};
        const Vec2 look{-t.y, t.x}; // where the section looks unflipped (model.cpp's frame)
        const Vec2 away{at.x - placed->position.x, at.y - placed->position.y};
        const double side = look.x * away.x + look.y * away.y;
        const bool towards = s->projection == ProjectionAngle::Third;
        v.flip = (towards ? side > 0 : side < 0) != tool_.flipped;
        v.showHidden = false;
    } else if (tool_.name == QLatin1String("auxiliary")) {
        v.kind = ViewKind::Auxiliary;
        v.name = uniqueName(*s, auxiliaryName(v.label));
        v.edgeA = tool_.a;
        v.edgeB = tool_.b;
        v.edgeRef = tool_.edgeRef;
        // It looks from the side the projection angle puts it on (third angle: the side it is placed on; first
        // angle: the other), unless turned round.
        const Vec2 look = auxiliaryLook(tool_.a, tool_.b, false);
        const Vec2 away{at.x - placed->position.x, at.y - placed->position.y};
        const double side = look.x * away.x + look.y * away.y;
        const bool towards = s->projection == ProjectionAngle::Third;
        v.flip = (towards ? side < 0 : side > 0) != tool_.flipped;
        v.bodies = parent->bodies;
        v.showHidden = false;
        v.showTangent = parent->showTangent;
        v.showCentreLines = parent->showCentreLines;
    } else {
        v.kind = ViewKind::Detail;
        v.name = uniqueName(*s, detailName(v.label));
        v.detailCentre = tool_.a;
        v.detailRadius = tool_.radius;
        v.showHidden = parent->showHidden;
        v.showTangent = parent->showTangent;
        v.showCentreLines = parent->showCentreLines;
    }
    return v;
}

void DrawingModel::viewToolPreview()
{
    if (!isViewTool() || !graphics_)
        return;
    auto g = std::make_shared<SheetGraphics>();
    g->size = graphics_->size;
    const Sheet* s = sheet();
    const std::optional<Vec2> cursor = tool_.cursor;
    if (tool_.stage == 0 && cursor) {
        // The view the click would take.
        const QString id = viewAt(cursor->x, cursor->y);
        const View* v =
            s != nullptr && !id.isEmpty() ? findView(*s, ViewId{Uuid::fromString(id.toStdString())}) : nullptr;
        const PlacedView* p = v != nullptr ? placedView(v->id) : nullptr;
        if (v != nullptr && p != nullptr && canBeParent(tool_.name, *v) && !boxEmpty(p->box)) {
            Prim r;
            r.kind = Prim::Kind::Polyline;
            r.pen = Pen::Thin;
            const double m = 2;
            r.pts = {{p->box.min.x - m, p->box.min.y - m},
                     {p->box.max.x + m, p->box.min.y - m},
                     {p->box.max.x + m, p->box.max.y + m},
                     {p->box.min.x - m, p->box.max.y + m},
                     {p->box.min.x - m, p->box.min.y - m}};
            g->prims.push_back(std::move(r));
        }
    } else if (tool_.name == QLatin1String("break") && tool_.stage >= 1 && cursor && tool_.parent) {
        // The break lines across the view: where the first went, and where the pointer is.
        const PlacedView* p = placedView(*tool_.parent);
        if (p != nullptr && !boxEmpty(p->box)) {
            const bool upright = toolBreakAxis() == BreakAxis::X;
            std::vector<double> at{upright ? cursor->x : cursor->y};
            if (tool_.stage == 2) {
                const Vec2 first = p->map.map(tool_.a);
                at.push_back(upright ? first.x : first.y);
            }
            for (const double k : at) {
                g->prims.push_back(upright ? linePrim(Pen::Thin, {k, p->box.min.y - 3}, {k, p->box.max.y + 3})
                                           : linePrim(Pen::Thin, {p->box.min.x - 3, k}, {p->box.max.x + 3, k}));
            }
        }
    } else if (tool_.stage == 2 && cursor && tool_.parent) {
        const auto p = toParent(*tool_.parent, *cursor);
        if (p) {
            if (tool_.name == QLatin1String("section")) {
                const Vec2 end = toolFree_ ? *p : locked(tool_.a, *p);
                const auto a = toSheet(*tool_.parent, tool_.a), b = toSheet(*tool_.parent, end);
                if (a && b)
                    g->prims.push_back(linePrim(Pen::Cutting, *a, *b));
            } else if (tool_.name == QLatin1String("auxiliary")) {
                const auto a = toSheet(*tool_.parent, tool_.a);
                if (a)
                    g->prims.push_back(linePrim(Pen::Thin, *a, *cursor));
            } else {
                const auto c = toSheet(*tool_.parent, tool_.a);
                if (c)
                    g->prims.push_back(circlePrim(Pen::Thin, *c, length({cursor->x - c->x, cursor->y - c->y})));
            }
        }
    } else if (tool_.stage == 3 && cursor && s != nullptr) {
        // The view as it would be added: what it marks on its parent and its label, composed with no lines (the
        // parent's geometry stands in empty, at its anchor).
        const std::optional<View> v = buildToolView(*cursor);
        const PlacedView* parent = tool_.parent ? placedView(*tool_.parent) : nullptr;
        if (v && parent != nullptr) {
            Drawing d = *drawing();
            d.sheets[sheet_].views.push_back(*v);
            SheetState state;
            auto empty = std::make_shared<ViewGeometry>();
            empty->anchor = parent->anchor;
            state.geometry[*tool_.parent] = empty;
            SheetGraphics all = composeSheet(d, sheet_, state);
            for (Prim& p : all.prims) {
                if (p.view && (*p.view == *tool_.parent || *p.view == v->id) && !p.annotation)
                    g->prims.push_back(std::move(p));
            }
            if (v->kind == ViewKind::Detail) {
                // The detail's own circle where it goes, at its scale.
                const Sheet& withIt = d.sheets[sheet_];
                const double k = viewScale(withIt, withIt.views.back()).value();
                g->prims.push_back(circlePrim(Pen::Thin, *cursor, v->detailRadius * k));
            } else if (alignment(d.sheets[sheet_], d.sheets[sheet_].views.back()) != AlignAxis::Free) {
                // Lined up with its parent: a thin line from the parent to where it goes.
                const std::map<ViewId, Vec2> anchors{{*tool_.parent, parent->anchor}};
                const Vec2 to = alignedPosition(d.sheets[sheet_], d.sheets[sheet_].views.back(), &anchors);
                g->prims.push_back(linePrim(Pen::Thin, parent->position, to));
            }
        }
    }
    preview_ = g->prims.empty() ? nullptr : std::shared_ptr<const SheetGraphics>(g);
    previewOf_.reset();
    emit previewChanged();
}

void DrawingModel::applyViewClick(const PendingClick& click)
{
    const Sheet* s = sheet();
    if (s == nullptr || !isViewTool())
        return;
    const bool section = tool_.name == QLatin1String("section");
    // The point the click means: the snapped point of the part in the parent view, else where it was.
    Vec2 at = click.at;
    if (click.picked && click.picked->chosen && tool_.parent && click.picked->chosen->view == *tool_.parent)
        at = click.picked->chosen->at;
    switch (tool_.stage) {
    case 0: {
        const QString id = viewAt(click.at.x, click.at.y);
        const View* v = id.isEmpty() ? nullptr : findView(*s, ViewId{Uuid::fromString(id.toStdString())});
        const PlacedView* p = v != nullptr ? placedView(v->id) : nullptr;
        if (v == nullptr) {
            showMessage(viewToolPrompt(), false);
            return;
        }
        if (!canBeParent(tool_.name, *v)) {
            showMessage(section ? tr("A section is cut from a base, projected or auxiliary view")
                        : tool_.name == QLatin1String("detail")
                            ? tr("A detail is taken from a base, projected, section or auxiliary view")
                        : tool_.name == QLatin1String("break")
                            ? tr("A detail view cannot be broken: break its parent")
                            : tr("An auxiliary view looks at a base, projected or auxiliary view"),
                        true);
            return;
        }
        if (p == nullptr || p->missing) {
            showMessage(tr("%1 is still being made: wait for it").arg(qs(v->name)), false);
            return;
        }
        tool_.parent = v->id;
        tool_.stage = 1;
        if (tool_.name == QLatin1String("break"))
            defaultBreakAxis();
        break;
    }
    case 1: {
        if (tool_.name == QLatin1String("auxiliary") && click.picked && click.picked->chosen && tool_.parent &&
            click.picked->chosen->view == *tool_.parent && click.picked->chosen->shape == PickCandidate::Shape::Line) {
            // A straight edge: its ends, and its reference so the view follows it.
            const auto a = toParent(*tool_.parent, click.picked->chosen->a);
            const auto b = toParent(*tool_.parent, click.picked->chosen->b);
            if (!a || !b)
                return;
            if (length({b->x - a->x, b->y - a->y}) < 1e-6) {
                showMessage(tr("That edge is seen end on: pick one seen along its length"), false);
                return;
            }
            tool_.a = *a;
            tool_.b = *b;
            tool_.edgeRef.reset();
            if (click.picked->ref && click.picked->ref->topo)
                tool_.edgeRef = click.picked->ref->topo;
            else if (!click.picked->error.empty())
                showMessage(tr("The view will not follow that edge: %1").arg(qs(click.picked->error)), false);
            tool_.stage = 3;
            break;
        }
        const auto p = tool_.parent ? toParent(*tool_.parent, at) : std::nullopt;
        if (!p)
            return;
        tool_.a = *p;
        tool_.stage = 2;
        break;
    }
    case 2: {
        const auto p = tool_.parent ? toParent(*tool_.parent, at) : std::nullopt;
        if (!p)
            return;
        if (tool_.name == QLatin1String("break")) {
            const bool upright = toolBreakAxis() == BreakAxis::X;
            const double a = upright ? tool_.a.x : tool_.a.y, b = upright ? p->x : p->y;
            const PlacedView* pv = placedView(*tool_.parent);
            if (pv == nullptr || std::abs(b - a) * pv->scale < 1) {
                showMessage(tr("Click the second line away from the first"), false);
                return;
            }
            const QString id = idText(tool_.parent->value);
            const QString name = viewName(id);
            const ViewBreak vb{upright ? BreakAxis::X : BreakAxis::Y, std::min(a, b), std::max(a, b)};
            if (editView(
                    id,
                    [&](View& x) {
                        x.breaks.push_back(vb);
                        return true;
                    },
                    tr("Add Break to %1").arg(name)))
                pendingSelect_ = id;
            endTool();
            return;
        }
        if (tool_.name == QLatin1String("auxiliary")) {
            if (length({p->x - tool_.a.x, p->y - tool_.a.y}) < 1e-3) {
                showMessage(tr("Click the second point away from the first"), false);
                return;
            }
            tool_.b = *p;
            tool_.edgeRef.reset();
        } else if (section) {
            // Ctrl as it was at the click: the pick comes back later, when the key may be up already.
            const Vec2 end = click.free ? *p : locked(tool_.a, *p);
            if (length({end.x - tool_.a.x, end.y - tool_.a.y}) < 1e-3) {
                showMessage(tr("Click the other end away from the first"), false);
                return;
            }
            tool_.b = end;
        } else {
            // The radius from where the pointer is, not the snap (a snap would pull it to an edge of the part).
            const auto r = toParent(*tool_.parent, click.at);
            const PlacedView* parent = placedView(*tool_.parent);
            const double radius = r ? length({r->x - tool_.a.x, r->y - tool_.a.y}) : 0;
            if (parent == nullptr || radius * parent->scale < 1) {
                showMessage(tr("Click, or drag out, the radius away from the centre"), false);
                return;
            }
            tool_.radius = radius;
        }
        tool_.stage = 3;
        break;
    }
    default: {
        const std::optional<View> v = buildToolView(click.at);
        const Drawing* cur = drawing();
        if (!v || cur == nullptr)
            return;
        Drawing d = *cur;
        d.sheets[sheet_].views.push_back(*v);
        if (setDrawing(d, tr("Add View %1").arg(qs(v->name))))
            pendingSelect_ = idText(v->id.value);
        endTool();
        return;
    }
    }
    emit toolChanged();
    viewToolPreview();
}

} // namespace ray::ui
