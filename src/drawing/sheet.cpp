// A drawing sheet as vector graphics (sheet.h).
#include <ray_drawing/sheet.h>

#include "annotate.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ray::drawing {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kCentreOvershoot = 2.5; // mm on the sheet past a hole or an axis end
constexpr double kHatchSpacing = 2.5;    // mm on the sheet
constexpr double kArrowLength = 3.5, kArrowWidth = 1.2;
constexpr double kLabelHeight = 3.5;
constexpr double kCellLabelHeight = 1.8;

double dot3(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Box3 emptyBox()
{
    return Box3{{1, 1, 0}, {-1, -1, 0}};
}
void grow(Box3& b, Vec2 p)
{
    if (b.min.x > b.max.x) {
        b.min = {p.x, p.y, 0};
        b.max = {p.x, p.y, 0};
        return;
    }
    b.min.x = std::min(b.min.x, p.x);
    b.min.y = std::min(b.min.y, p.y);
    b.max.x = std::max(b.max.x, p.x);
    b.max.y = std::max(b.max.y, p.y);
}

Prim line(Pen pen, Vec2 a, Vec2 b, std::optional<ViewId> view = {})
{
    Prim p;
    p.kind = Prim::Kind::Line;
    p.pen = pen;
    p.pts = {a, b};
    p.view = view;
    return p;
}

Prim text(std::string s, Vec2 at, double height, HAlign h, VAlign v, std::optional<ViewId> view = {})
{
    Prim p;
    p.kind = Prim::Kind::Text;
    p.pen = Pen::Text;
    p.pts = {at};
    p.text = std::move(s);
    p.height = height;
    p.halign = h;
    p.valign = v;
    p.view = view;
    return p;
}

void rect(std::vector<Prim>& out, Pen pen, double x0, double y0, double x1, double y1)
{
    Prim p;
    p.kind = Prim::Kind::Polyline;
    p.pen = pen;
    p.pts = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}};
    out.push_back(std::move(p));
}

void arrow(std::vector<Prim>& out, Vec2 tip, Vec2 dir, std::optional<ViewId> view)
{
    const double n = std::hypot(dir.x, dir.y);
    if (n <= 0) {
        return;
    }
    const Vec2 d{dir.x / n, dir.y / n};
    const Vec2 base{tip.x - d.x * kArrowLength, tip.y - d.y * kArrowLength};
    const Vec2 side{-d.y * kArrowWidth / 2, d.x * kArrowWidth / 2};
    Prim p;
    p.kind = Prim::Kind::Fill;
    p.pen = Pen::Thin;
    p.pts = {tip, {base.x + side.x, base.y + side.y}, {base.x - side.x, base.y - side.y}};
    p.view = view;
    out.push_back(std::move(p));
}

// Hatch lines at 45 degrees through the loops (even-odd), in view coordinates, `spacing` apart.
std::vector<std::pair<Vec2, Vec2>> hatchLines(const std::vector<Loop>& loops, double spacing)
{
    std::vector<std::pair<Vec2, Vec2>> out;
    if (loops.empty() || !(spacing > 0)) {
        return out;
    }
    // Rotate by -45 degrees so the hatch lines are horizontal: u = (x + y) / sqrt2 along, v = (y - x) / sqrt2 across.
    const double k = 1 / std::sqrt(2.0);
    auto toUV = [k](Vec2 p) {
        return Vec2{(p.x + p.y) * k, (p.y - p.x) * k};
    };
    auto fromUV = [k](Vec2 q) {
        return Vec2{(q.x - q.y) * k, (q.x + q.y) * k};
    };
    double vMin = 1e300, vMax = -1e300;
    std::vector<std::vector<Vec2>> uv;
    for (const Loop& l : loops) {
        std::vector<Vec2> pts;
        for (const Vec2& p : l) {
            pts.push_back(toUV(p));
            vMin = std::min(vMin, pts.back().y);
            vMax = std::max(vMax, pts.back().y);
        }
        uv.push_back(std::move(pts));
    }
    if (!(vMax > vMin) || (vMax - vMin) / spacing > 20000) {
        return out;
    }
    const double first = std::ceil(vMin / spacing) * spacing;
    for (double v = first; v <= vMax; v += spacing) {
        std::vector<double> xs;
        for (const auto& pts : uv) {
            const std::size_t n = pts.size();
            for (std::size_t i = 0; i < n; ++i) {
                const Vec2 a = pts[i];
                const Vec2 b = pts[(i + 1) % n];
                if ((a.y <= v && b.y > v) || (b.y <= v && a.y > v)) {
                    xs.push_back(a.x + (v - a.y) * (b.x - a.x) / (b.y - a.y));
                }
            }
        }
        std::sort(xs.begin(), xs.end());
        for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
            if (xs[i + 1] - xs[i] > 1e-9) {
                out.emplace_back(fromUV({xs[i], v}), fromUV({xs[i + 1], v}));
            }
        }
    }
    return out;
}

// The part of segment a-b inside the circle (c, r), in place; false when none is.
bool clipToCircle(Vec2& a, Vec2& b, Vec2 c, double r)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double fx = a.x - c.x, fy = a.y - c.y;
    const double A = dx * dx + dy * dy, B = 2 * (fx * dx + fy * dy), C = fx * fx + fy * fy - r * r;
    const double disc = B * B - 4 * A * C;
    if (A <= 0 || disc <= 0) {
        return false;
    }
    const double s = std::sqrt(disc);
    const double t0 = std::max(0.0, (-B - s) / (2 * A)), t1 = std::min(1.0, (-B + s) / (2 * A));
    if (t1 <= t0) {
        return false;
    }
    const Vec2 p{a.x + t0 * dx, a.y + t0 * dy}, q{a.x + t1 * dx, a.y + t1 * dy};
    a = p;
    b = q;
    return true;
}

// The kernel's arc (start and end points, direction) as a sheet arc.
void addCurve(std::vector<Prim>& out, const kernel::HlrCurve& c, const Placement& at, Pen pen, const ViewId& view,
              Box3& box)
{
    Prim p;
    p.pen = pen;
    p.view = view;
    if (c.kind == kernel::HlrCurve::Kind::Arc) {
        p.kind = Prim::Kind::Arc;
        p.centre = at.map(c.centre);
        p.radius = c.radius * at.scale;
        const double a0 = std::atan2(c.pts[0].y - c.centre.y, c.pts[0].x - c.centre.x);
        const double a1 = std::atan2(c.pts[1].y - c.centre.y, c.pts[1].x - c.centre.x);
        double sweep = c.ccw ? a1 - a0 : a0 - a1;
        while (sweep <= 1e-12) {
            sweep += 2 * kPi;
        }
        // Counter-clockwise from the start: a clockwise arc starts at its end.
        p.start = c.ccw ? a0 : a1;
        p.sweep = sweep;
        for (int i = 0; i <= 16; ++i) {
            const double a = p.start + p.sweep * i / 16;
            grow(box, {p.centre.x + p.radius * std::cos(a), p.centre.y + p.radius * std::sin(a)});
        }
    } else {
        p.kind = c.kind == kernel::HlrCurve::Kind::Line ? Prim::Kind::Line : Prim::Kind::Polyline;
        for (const Vec2& q : c.pts) {
            p.pts.push_back(at.map(q));
            grow(box, p.pts.back());
        }
    }
    out.push_back(std::move(p));
}

Pen penOf(const kernel::HlrCurve& c)
{
    if (!c.visible) {
        return Pen::Hidden;
    }
    return c.cls == kernel::HlrClass::Smooth ? Pen::Tangent : Pen::Visible;
}

std::string upper(std::string s)
{
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }
    return s;
}

} // namespace

double penWidthMm(Pen pen)
{
    switch (pen) {
    case Pen::Visible:
        return 0.5;
    case Pen::Border:
        return 0.7;
    case Pen::Cutting:
        return 0.35;
    default:
        return 0.25;
    }
}

Dash penDash(Pen pen)
{
    switch (pen) {
    case Pen::Hidden:
    case Pen::Broken:
        return Dash::Dashed;
    case Pen::Centre:
    case Pen::Cutting:
        return Dash::Chain;
    default:
        return Dash::Solid;
    }
}

const char* penLayer(Pen pen)
{
    switch (pen) {
    case Pen::Visible:
        return "VISIBLE";
    case Pen::Hidden:
        return "HIDDEN";
    case Pen::Tangent:
        return "TANGENT";
    case Pen::Centre:
        return "CENTER";
    case Pen::Hatch:
        return "HATCH";
    case Pen::Cutting:
        return "CUTTING";
    case Pen::Thin:
        return "THIN";
    case Pen::Border:
        return "BORDER";
    case Pen::Text:
        return "TEXT";
    case Pen::Dimension:
        return "DIMENSION";
    case Pen::Broken:
        return "BROKEN";
    }
    return "0";
}

TitleTemplate defaultTitleTemplate()
{
    TitleTemplate t;
    t.name = "RayCAD default";
    t.width = 180;
    t.height = 40;
    t.margin = 10;
    t.cells = {
        {0, 30, 180, 10, "Company", "company", 3.5, false},
        {0, 20, 125, 10, "Title", "title", 5, false},
        {125, 20, 25, 10, "Units", "units", 3.5, false},
        {150, 20, 30, 10, "Tolerances", "tolerance", 2.5, false},
        {0, 10, 70, 10, "Material", "material", 3.5, false},
        {70, 10, 55, 10, "Part number", "partNumber", 3.5, false},
        {125, 10, 25, 10, "Revision", "revision", 3.5, false},
        {150, 0, 30, 20, "Projection", "", 3.5, true},
        {0, 0, 40, 10, "Drawn by", "drawnBy", 3.5, false},
        {40, 0, 30, 10, "Date", "date", 3.5, false},
        {70, 0, 25, 10, "Scale", "scale", 3.5, false},
        {95, 0, 30, 10, "Sheet", "sheet", 3.5, false},
        {125, 0, 25, 10, "Size", "size", 3.5, false},
    };
    return t;
}

std::string fieldText(const Drawing& d, std::size_t sheetIndex, const std::string& field)
{
    if (auto it = d.fields.find(field); it != d.fields.end() && !it->second.empty()) {
        return it->second;
    }
    const Sheet* sheet = sheetIndex < d.sheets.size() ? &d.sheets[sheetIndex] : nullptr;
    if (field == "title") {
        return d.name;
    }
    if (field == "units") {
        return d.units == UnitSystem::Inch ? "in" : "mm";
    }
    if (sheet == nullptr) {
        return {};
    }
    if (field == "scale") {
        return scaleText(sheet->scale);
    }
    if (field == "sheet") {
        return std::to_string(sheetIndex + 1) + " of " + std::to_string(d.sheets.size());
    }
    if (field == "size") {
        return sheetSizeName(sheet->size);
    }
    if (field == "projection") {
        return sheet->projection == ProjectionAngle::Third ? "Third angle" : "First angle";
    }
    return {};
}

AlignAxis alignment(const Sheet& sheet, const View& view)
{
    if (!view.parent || findView(sheet, *view.parent) == nullptr) {
        return AlignAxis::Free;
    }
    if (view.kind == ViewKind::Projected) {
        const Side side = placementSide(view.side, sheet.projection);
        return side == Side::Left || side == Side::Right ? AlignAxis::X : AlignAxis::Y;
    }
    if (view.kind == ViewKind::Section) {
        // Through a horizontal cut the section looks up or down: its x is its parent's (model.cpp's frame keeps the
        // parent's right); through a vertical one it looks sideways and keeps the parent's up.
        const double dx = std::abs(view.cutB.x - view.cutA.x), dy = std::abs(view.cutB.y - view.cutA.y);
        if (dy <= 1e-9 * std::max(dx, 1.0)) {
            return AlignAxis::Y;
        }
        if (dx <= 1e-9 * std::max(dy, 1.0)) {
            return AlignAxis::X;
        }
    }
    return AlignAxis::Free;
}

Vec2 alignedPosition(const Sheet& sheet, const View& view)
{
    Vec2 p = view.position;
    const AlignAxis axis = alignment(sheet, view);
    if (axis == AlignAxis::Free) {
        return p;
    }
    // A cycle of parents has no frames (viewFrames refuses it); the depth guard keeps this from recursing for ever.
    static thread_local int depth = 0;
    if (depth > 64) {
        return p;
    }
    ++depth;
    const Vec2 pp = alignedPosition(sheet, *findView(sheet, *view.parent));
    --depth;
    if (axis == AlignAxis::X) {
        p.y = pp.y;
    } else {
        p.x = pp.x;
    }
    return p;
}

void projectionSymbol(ProjectionAngle angle, Vec2 at, double size, std::vector<Prim>& out)
{
    // A truncated cone lying along x, small end on the left (its side view), and its end view seen from the small end
    // (two circles): third angle puts the end view on the left, first angle on the right.
    const double big = size / 2, small = size / 4, len = size * 0.9, gap = size * 0.35;
    const double total = len + gap + 2 * big;
    double coneX0 = at.x - total / 2, circleX = 0;
    if (angle == ProjectionAngle::Third) {
        circleX = at.x - total / 2 + big;
        coneX0 = circleX + big + gap;
    } else {
        circleX = at.x + total / 2 - big;
    }
    const double coneX1 = coneX0 + len;
    Prim cone;
    cone.kind = Prim::Kind::Polyline;
    cone.pen = Pen::Visible;
    cone.pts = {{coneX0, at.y - small},
                {coneX1, at.y - big},
                {coneX1, at.y + big},
                {coneX0, at.y + small},
                {coneX0, at.y - small}};
    out.push_back(cone);
    out.push_back(line(Pen::Centre, {coneX0 - 1.5, at.y}, {coneX1 + 1.5, at.y}));
    for (const double r : {big, small}) {
        Prim c;
        c.kind = Prim::Kind::Arc;
        c.pen = Pen::Visible;
        c.centre = {circleX, at.y};
        c.radius = r;
        c.start = 0;
        c.sweep = 2 * kPi;
        out.push_back(c);
    }
    out.push_back(line(Pen::Centre, {circleX - big - 1.5, at.y}, {circleX + big + 1.5, at.y}));
    out.push_back(line(Pen::Centre, {circleX, at.y - big - 1.5}, {circleX, at.y + big + 1.5}));
}

SheetGraphics composeSheet(const Drawing& drawing, std::size_t sheetIndex, const SheetState& state,
                           const TitleTemplate& title)
{
    SheetGraphics g;
    if (sheetIndex >= drawing.sheets.size()) {
        return g;
    }
    const Sheet& sheet = drawing.sheets[sheetIndex];
    g.size = sheetSizeMm(sheet);
    std::vector<Prim>& out = g.prims;

    // Border and title block.
    const double m = title.margin;
    rect(out, Pen::Border, m, m, g.size.x - m, g.size.y - m);
    const double tx = g.size.x - m - title.width, ty = m;
    for (const TitleCell& c : title.cells) {
        rect(out, Pen::Thin, tx + c.x, ty + c.y, tx + c.x + c.w, ty + c.y + c.h);
        if (!c.label.empty()) {
            out.push_back(
                text(c.label, {tx + c.x + 1, ty + c.y + c.h - 1}, kCellLabelHeight, HAlign::Left, VAlign::Top));
        }
        const double body = c.h - (c.label.empty() ? 0 : kCellLabelHeight + 1);
        if (c.projectionSymbol) {
            projectionSymbol(sheet.projection, {tx + c.x + c.w / 2, ty + c.y + body / 2},
                             std::min(body * 0.6, c.w * 0.3), out);
        } else if (!c.field.empty()) {
            const std::string s = fieldText(drawing, sheetIndex, c.field);
            if (!s.empty()) {
                out.push_back(text(s, {tx + c.x + 2, ty + c.y + body / 2}, c.textHeight, HAlign::Left, VAlign::Middle));
            }
        }
    }
    rect(out, Pen::Border, tx, ty, tx + title.width, ty + title.height);

    auto frames = viewFrames(sheet);
    // The placement of each view that has geometry.
    std::map<ViewId, Placement> placed;
    for (const View& v : sheet.views) {
        const auto it = state.geometry.find(v.id);
        Placement at;
        at.position = alignedPosition(sheet, v);
        at.scale = viewScale(sheet, v).value();
        if (it != state.geometry.end() && it->second) {
            at.anchor = it->second->anchor;
        }
        placed[v.id] = at;
    }

    for (const View& v : sheet.views) {
        const Placement& at = placed[v.id];
        PlacedView pv;
        pv.id = v.id;
        pv.name = v.name;
        pv.scale = at.scale;
        pv.position = at.position;
        pv.anchor = at.anchor;
        pv.box = emptyBox();
        pv.stale = state.stale.count(v.id) != 0;
        if (auto e = state.errors.find(v.id); e != state.errors.end()) {
            pv.error = e->second;
        }
        const auto it = state.geometry.find(v.id);
        const ViewGeometry* geo = it != state.geometry.end() ? it->second.get() : nullptr;
        pv.missing = geo == nullptr;
        if (geo != nullptr) {
            for (const kernel::HlrCurve& c : geo->hlr.curves) {
                if (!c.visible && !v.showHidden) {
                    continue;
                }
                if (c.cls == kernel::HlrClass::Smooth && !v.showTangent) {
                    continue;
                }
                addCurve(out, c, at, penOf(c), v.id, pv.box);
            }
            if (v.showCentreLines) {
                for (const kernel::HlrCentreMark& mk : geo->hlr.marks) {
                    const Vec2 c = at.map(mk.centre);
                    const double r = mk.radius * at.scale + kCentreOvershoot;
                    out.push_back(line(Pen::Centre, {c.x - r, c.y}, {c.x + r, c.y}, v.id));
                    out.push_back(line(Pen::Centre, {c.x, c.y - r}, {c.x, c.y + r}, v.id));
                }
                for (const kernel::HlrCentreLine& ax : geo->hlr.axes) {
                    Vec2 a = at.map(ax.a), b = at.map(ax.b);
                    const double len = std::hypot(b.x - a.x, b.y - a.y);
                    if (len > 0) {
                        const Vec2 d{(b.x - a.x) / len * kCentreOvershoot, (b.y - a.y) / len * kCentreOvershoot};
                        a = {a.x - d.x, a.y - d.y};
                        b = {b.x + d.x, b.y + d.y};
                    }
                    out.push_back(line(Pen::Centre, a, b, v.id));
                }
            }
            for (auto [a, b] : hatchLines(geo->hatch, kHatchSpacing / at.scale)) {
                // A detail of a section: the hatching inside its circle only.
                if (v.kind == ViewKind::Detail && !clipToCircle(a, b, v.detailCentre, v.detailRadius)) {
                    continue;
                }
                out.push_back(line(Pen::Hatch, at.map(a), at.map(b), v.id));
            }
            if (v.kind == ViewKind::Detail) {
                Prim c;
                c.kind = Prim::Kind::Arc;
                c.pen = Pen::Thin;
                c.centre = at.position;
                c.radius = v.detailRadius * at.scale;
                c.sweep = 2 * kPi;
                c.view = v.id;
                out.push_back(c);
                grow(pv.box, {at.position.x - c.radius, at.position.y - c.radius});
                grow(pv.box, {at.position.x + c.radius, at.position.y + c.radius});
            }
        }
        // The label under the view (a section's or detail's by default, any view's when asked), and the scale when it
        // is not the sheet's: the same for every kind of view.
        std::vector<std::pair<std::string, double>> lines; // text, height
        if (labelShown(v)) {
            if (const std::string caption = viewCaption(v); !caption.empty()) {
                lines.emplace_back(caption, kLabelHeight);
            }
        }
        const Scale vs = viewScale(sheet, v);
        if (vs != sheet.scale && v.showScale) {
            lines.emplace_back("SCALE " + scaleText(vs), lines.empty() ? kLabelHeight : 2.5);
        }
        if (!lines.empty()) {
            // Under the box, or under the position before the view has lines.
            const bool hasBox = pv.box.min.x <= pv.box.max.x;
            double y = hasBox ? pv.box.min.y - 4 : at.position.y - 10;
            for (const auto& [s, h] : lines) {
                out.push_back(text(s, {at.position.x, y}, h, HAlign::Centre, VAlign::Top, v.id));
                y -= kLabelHeight + 2;
            }
        }
        g.views.push_back(std::move(pv));
    }

    // What a section or detail view marks on its parent: the cutting line with arrows and letters, the detail circle.
    for (const View& v : sheet.views) {
        if ((v.kind != ViewKind::Section && v.kind != ViewKind::Detail) || !v.parent) {
            continue;
        }
        const View* parent = findView(sheet, *v.parent);
        if (parent == nullptr || state.geometry.count(parent->id) == 0 || !state.geometry.at(parent->id)) {
            continue;
        }
        const Placement& pa = placed[parent->id];
        if (v.kind == ViewKind::Detail) {
            Prim c;
            c.kind = Prim::Kind::Arc;
            c.pen = Pen::Thin;
            c.centre = pa.map(v.detailCentre);
            c.radius = v.detailRadius * pa.scale;
            c.sweep = 2 * kPi;
            c.view = parent->id;
            out.push_back(c);
            out.push_back(text(v.label, {c.centre.x + c.radius * 0.75 + 1, c.centre.y + c.radius * 0.75 + 1},
                               kLabelHeight, HAlign::Left, VAlign::Bottom, parent->id));
            continue;
        }
        if (!frames || frames->count(v.id) == 0 || frames->count(parent->id) == 0) {
            continue;
        }
        const ViewFrame& sf = frames->at(v.id);
        const ViewFrame& pf = frames->at(parent->id);
        const Vec2 look{dot3(sf.dir, pf.right()), dot3(sf.dir, pf.up)}; // the arrows' direction on the parent
        Vec2 a = pa.map(v.cutA), b = pa.map(v.cutB);
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        if (len <= 0) {
            continue;
        }
        const Vec2 t{(b.x - a.x) / len, (b.y - a.y) / len};
        a = {a.x - t.x * 5, a.y - t.y * 5};
        b = {b.x + t.x * 5, b.y + t.y * 5};
        out.push_back(line(Pen::Cutting, a, b, parent->id));
        // Thick short ends, the arrows pointing the way the section looks, and the letters.
        for (const Vec2& end : {a, b}) {
            const Vec2 inward = end.x == a.x && end.y == a.y ? t : Vec2{-t.x, -t.y};
            out.push_back(line(Pen::Visible, end, {end.x + inward.x * 6, end.y + inward.y * 6}, parent->id));
            const Vec2 tail{end.x - look.x * 1.5, end.y - look.y * 1.5};
            const Vec2 tip{tail.x + look.x * 8, tail.y + look.y * 8};
            out.push_back(line(Pen::Thin, end, tail, parent->id));
            out.push_back(line(Pen::Thin, end, tip, parent->id));
            arrow(out, tip, look, parent->id);
            out.push_back(text(v.label, {tip.x + look.x * 2.5 - t.x * 0, tip.y + look.y * 2.5}, kLabelHeight,
                               HAlign::Centre, VAlign::Middle, parent->id));
        }
    }

    // Dimensions and annotations, over the views they belong to.
    composeAnnotations(drawing, sheet, placed, state, g);
    return g;
}

} // namespace ray::drawing
