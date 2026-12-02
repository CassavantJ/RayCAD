// Drawing dimensions and annotations onto a sheet (annotate.h). Every line here is drawn from the standards' geometric
// conventions as generally known (ISO 129, ISO 1101, ISO 1302, ASME Y14.5): arrowheads, extension lines, the surface
// texture tick, the datum triangle, feature control frames and their characteristic symbols are constructed from
// their definitions, not copied from any product's artwork.
#include "annotate.h"

#include "dimgeom.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ray::drawing {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kCentreOvershoot = 2.5; // mm past a circle, as the views' own centre marks
constexpr double kLineGap = 1.6;         // between lines of text, in text heights

Vec2 add(Vec2 a, Vec2 b)
{
    return {a.x + b.x, a.y + b.y};
}
Vec2 sub(Vec2 a, Vec2 b)
{
    return {a.x - b.x, a.y - b.y};
}
Vec2 mul(Vec2 a, double k)
{
    return {a.x * k, a.y * k};
}
double dot(Vec2 a, Vec2 b)
{
    return a.x * b.x + a.y * b.y;
}
double len(Vec2 a)
{
    return std::hypot(a.x, a.y);
}
Vec2 unit(Vec2 a, Vec2 fallback = {1, 0})
{
    const double n = len(a);
    return n > 1e-12 ? Vec2{a.x / n, a.y / n} : fallback;
}
Vec2 perp(Vec2 a)
{
    return {-a.y, a.x};
}
Vec2 rot(Vec2 a, double angle)
{
    const double c = std::cos(angle), s = std::sin(angle);
    return {a.x * c - a.y * s, a.x * s + a.y * c};
}
Vec2 polar(double angle)
{
    return {std::cos(angle), std::sin(angle)};
}
// An angle made readable (ISO: from the bottom or the right of the sheet): in (-90, 90] degrees.
double readable(double angle)
{
    while (angle > kPi / 2 + 1e-9) {
        angle -= kPi;
    }
    while (angle <= -kPi / 2 + 1e-9) {
        angle += kPi;
    }
    return angle;
}

bool isSymbol(std::uint32_t cp)
{
    return cp == 0x2334 || cp == 0x2335 || cp == 0x21A7;
}

// A block of text in its own frame: x to the right, the first line's baseline at y = 0.
struct Item {
    std::string s;
    Vec2 at{};
    double h = 3.5;
};
struct Block {
    std::vector<Item> items;
    double width = 0, top = 0, bottom = 0;
    bool empty() const { return items.empty(); }
};

Block lines(const std::vector<std::string>& text, double h)
{
    Block b;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const double y = -static_cast<double>(i) * kLineGap * h;
        b.items.push_back({text[i], {0, y}, h});
        b.width = std::max(b.width, textWidth(text[i], h));
        b.bottom = y;
    }
    b.top = text.empty() ? 0 : h;
    return b;
}

Block valueBlock(const ValueText& v, double h)
{
    Block b;
    const double small = 0.7 * h;
    if (v.limits) {
        b.items = {{v.upper, {0, 0.6 * h}, small}, {v.lower, {0, -0.4 * h}, small}};
        b.width = std::max(textWidth(v.upper, small), textWidth(v.lower, small));
        b.top = 0.6 * h + small;
        b.bottom = -0.4 * h;
        return b;
    }
    b.items.push_back({v.text, {0, 0}, h});
    b.width = textWidth(v.text, h);
    b.top = h;
    if (!v.upper.empty() || !v.lower.empty()) {
        const double x = b.width + 0.25 * h;
        b.items.push_back({v.upper, {x, 0.55 * h}, small});
        b.items.push_back({v.lower, {x, -0.3 * h}, small});
        b.width = x + std::max(textWidth(v.upper, small), textWidth(v.lower, small));
        b.top = std::max(h, 0.55 * h + small);
        b.bottom = -0.3 * h;
    }
    return b;
}

struct Ctx {
    std::vector<Prim>& out;
    const DimStyle& s;
    Pen pen;
    ViewId view;
    AnnotationId ann;
    Box3 box{{1, 1, 0}, {-1, -1, 0}};
    std::int32_t dim = -1;        // the DIMENSION entity the prims draw (Prim::dimension)
    Vec2 textMid{};               // the middle of the last block of text placed
    const ViewMap* map = nullptr; // the view's mapping (a broken view's dimensions mark its breaks)

    Prim prim(Prim::Kind kind, Pen p) const
    {
        Prim x;
        x.kind = kind;
        x.pen = pen == Pen::Broken ? Pen::Broken : p;
        x.view = view;
        x.annotation = ann;
        x.dimension = dim;
        return x;
    }
    void line(Vec2 a, Vec2 b, Pen p = Pen::Dimension)
    {
        if (len(sub(b, a)) < 1e-9) {
            return;
        }
        Prim x = prim(Prim::Kind::Line, p);
        x.pts = {a, b};
        out.push_back(std::move(x));
    }
    void poly(std::vector<Vec2> pts)
    {
        Prim x = prim(Prim::Kind::Polyline, Pen::Dimension);
        x.pts = std::move(pts);
        out.push_back(std::move(x));
    }
    void fill(std::vector<Vec2> pts)
    {
        Prim x = prim(Prim::Kind::Fill, Pen::Dimension);
        x.pts = std::move(pts);
        out.push_back(std::move(x));
    }
    void arc(Vec2 c, double r, double start, double sweep, Pen p = Pen::Dimension)
    {
        if (!(r > 0) || !(sweep > 1e-9)) {
            return;
        }
        Prim x = prim(Prim::Kind::Arc, p);
        x.centre = c;
        x.radius = r;
        x.start = start;
        x.sweep = sweep;
        out.push_back(std::move(x));
    }
    void text(std::string t, Vec2 at, double h, HAlign ha, VAlign va, double angle)
    {
        Prim x = prim(Prim::Kind::Text, Pen::Dimension);
        x.pts = {at};
        x.text = std::move(t);
        x.height = h;
        x.halign = ha;
        x.valign = va;
        x.angle = angle;
        out.push_back(std::move(x));
    }
    void grow(Vec2 p)
    {
        if (box.min.x > box.max.x) {
            box.min = {p.x, p.y, 0};
            box.max = {p.x, p.y, 0};
            return;
        }
        box.min.x = std::min(box.min.x, p.x);
        box.min.y = std::min(box.min.y, p.y);
        box.max.x = std::max(box.max.x, p.x);
        box.max.y = std::max(box.max.y, p.y);
    }

    void arrow(Vec2 tip, Vec2 dir)
    {
        const Vec2 d = unit(dir);
        const Vec2 n = perp(d);
        const double L = s.arrowLength, w = s.arrowLength / 6;
        const Vec2 base = sub(tip, mul(d, L));
        switch (s.arrow) {
        case ArrowStyle::Filled:
            fill({tip, add(base, mul(n, w)), sub(base, mul(n, w))});
            break;
        case ArrowStyle::Open:
            line(tip, add(base, mul(n, w)));
            line(tip, sub(base, mul(n, w)));
            break;
        case ArrowStyle::Oblique: {
            const Vec2 e = rot(d, kPi / 4);
            line(sub(tip, mul(e, L / 2)), add(tip, mul(e, L / 2)));
            break;
        }
        case ArrowStyle::Dot: {
            std::vector<Vec2> pts;
            for (int i = 0; i < 16; ++i) {
                pts.push_back(add(tip, mul(polar(2 * kPi * i / 16), L / 5)));
            }
            fill(std::move(pts));
            break;
        }
        }
    }

    // One line of text, `h` tall, its baseline starting at `at`, turned by `angle`; the counterbore, countersink and
    // depth signs drawn as lines (fonts often lack them).
    void item(const std::string& t, Vec2 at, double h, double angle)
    {
        std::vector<std::pair<std::string, std::uint32_t>> runs; // text, then the symbol after it (0: none)
        std::string run;
        for (std::size_t i = 0; i < t.size();) {
            const std::size_t from = i;
            const std::uint32_t cp = dimgeom::codePoint(t, i);
            if (isSymbol(cp)) {
                runs.emplace_back(run, cp);
                run.clear();
            } else {
                run += t.substr(from, i - from);
            }
        }
        runs.emplace_back(run, 0);
        double x = 0;
        auto toSheet = [&](double lx, double ly) {
            return add(at, rot({lx, ly}, angle));
        };
        for (const auto& [r, sym] : runs) {
            if (!r.empty()) {
                text(r, toSheet(x, 0), h, HAlign::Left, VAlign::Bottom, angle);
                x += textWidth(r, h);
            }
            if (sym == 0x2334) { // counterbore: a square open at the top
                Prim p = prim(Prim::Kind::Polyline, Pen::Dimension);
                p.pts = {toSheet(x + 0.15 * h, 0.75 * h), toSheet(x + 0.15 * h, 0), toSheet(x + 0.95 * h, 0),
                         toSheet(x + 0.95 * h, 0.75 * h)};
                out.push_back(std::move(p));
            } else if (sym == 0x2335) { // countersink: a 90 degree V
                Prim p = prim(Prim::Kind::Polyline, Pen::Dimension);
                p.pts = {toSheet(x + 0.1 * h, 0.75 * h), toSheet(x + 0.55 * h, 0.3 * h), toSheet(x + h, 0.75 * h)};
                out.push_back(std::move(p));
            } else if (sym == 0x21A7) { // depth: an arrow down onto a line
                line(toSheet(x + 0.45 * h, h), toSheet(x + 0.45 * h, 0));
                line(toSheet(x + 0.1 * h, 0), toSheet(x + 0.8 * h, 0));
                line(toSheet(x + 0.25 * h, 0.35 * h), toSheet(x + 0.45 * h, 0));
                line(toSheet(x + 0.65 * h, 0.35 * h), toSheet(x + 0.45 * h, 0));
            }
            if (sym != 0) {
                x += textWidth(sym == 0x21A7 ? "\xE2\x86\xA7" : sym == 0x2334 ? "\xE2\x8C\xB4" : "\xE2\x8C\xB5", h);
            }
        }
    }

    // Places a block: its own point (hx * width, oy) lands on `at` (hx 0 left, 0.5 centre, 1 right; oy along y),
    // turned by `angle`. Returns the box's corners (sheet).
    std::vector<Vec2> place(const Block& b, Vec2 at, double angle, double hx, double oy)
    {
        const Vec2 o{-hx * b.width, -oy};
        if (b.items.size() == 1 && b.items[0].at.x == 0 && b.items[0].at.y == 0) {
            const Item& it = b.items[0];
            bool plain = true;
            for (std::size_t i = 0; i < it.s.size();) {
                plain = plain && !isSymbol(dimgeom::codePoint(it.s, i));
            }
            const HAlign ha = hx == 0 ? HAlign::Left : hx == 1 ? HAlign::Right : HAlign::Centre;
            std::optional<VAlign> va;
            if (std::abs(oy) < 1e-12) {
                va = VAlign::Bottom;
            } else if (std::abs(oy - it.h / 2) < 1e-12) {
                va = VAlign::Middle;
            } else if (std::abs(oy - it.h) < 1e-12) {
                va = VAlign::Top;
            }
            if (plain && va && (hx == 0 || hx == 0.5 || hx == 1)) {
                text(it.s, at, it.h, ha, *va, angle);
            } else {
                item(it.s, add(at, rot(o, angle)), it.h, angle);
            }
        } else {
            for (const Item& it : b.items) {
                item(it.s, add(at, rot(add(o, it.at), angle)), it.h, angle);
            }
        }
        std::vector<Vec2> corners = {
            add(at, rot({o.x, o.y + b.bottom}, angle)), add(at, rot({o.x + b.width, o.y + b.bottom}, angle)),
            add(at, rot({o.x + b.width, o.y + b.top}, angle)), add(at, rot({o.x, o.y + b.top}, angle))};
        for (const Vec2& c : corners) {
            grow(c);
        }
        textMid = mul(add(corners[0], corners[2]), 0.5);
        return corners;
    }
    // A block centred on `at`.
    std::vector<Vec2> centred(const Block& b, Vec2 at, double angle)
    {
        return place(b, at, angle, 0.5, (b.top + b.bottom) / 2);
    }
    // Half the block's extent along the unit direction `d` (sheet) when turned by `angle`.
    static double halfExtent(const Block& b, double angle, Vec2 d)
    {
        const Vec2 r = polar(angle), u = perp(r);
        return std::abs(dot(d, r)) * b.width / 2 + std::abs(dot(d, u)) * (b.top - b.bottom) / 2;
    }
};

// ---------- Dimension lines ----------
// The dimension line from D1 to D2 (along unit u, D2 - D1 along u or against it) with arrows and the text block, its
// text at the point of the line nearest T (or the middle when `middle`). `startArrow` false: no arrow at D1 (a radius
// from its centre).
void dimLine(Ctx& c, Vec2 D1, Vec2 D2, Vec2 u, Vec2 T, const Block& block, bool middle, bool startArrow = true)
{
    const DimStyle& s = c.s;
    const double t2 = dot(sub(D2, D1), u);
    const double lo = std::min(0.0, t2), hi = std::max(0.0, t2);
    auto at = [&](double t) {
        return add(D1, mul(u, t));
    };
    const double tt = middle ? (lo + hi) / 2 : dot(sub(T, D1), u);
    const double angle = s.unidirectional ? 0 : readable(std::atan2(u.y, u.x));
    const double halfAlong = Ctx::halfExtent(block, angle, u);
    const bool inside = hi - lo >= 2 * s.arrowLength + 1;
    double a0 = lo, a1 = hi;
    if (!inside) {
        a0 = lo - 2 * s.arrowLength;
        a1 = hi + 2 * s.arrowLength;
    }
    // Text beyond an end of the line: the line reaches under it.
    a0 = std::min(a0, tt - halfAlong - 1);
    a1 = std::max(a1, tt + halfAlong + 1);
    if (s.placement == TextPlacement::InLine) {
        const double b0 = tt - halfAlong - 1, b1 = tt + halfAlong + 1;
        if (b0 > a0) {
            c.line(at(a0), at(std::min(b0, a1)));
        }
        if (b1 < a1) {
            c.line(at(std::max(b1, a0)), at(a1));
        }
        c.centred(block, at(tt), angle);
    } else {
        c.line(at(a0), at(a1));
        // Above the line: on the side the text's up points to.
        Vec2 side = perp(u);
        if (dot(side, perp(polar(angle))) < -1e-9 || (std::abs(dot(side, perp(polar(angle)))) <= 1e-9 && side.x > 0)) {
            side = mul(side, -1);
        }
        const double off = 0.3 * s.textHeight + Ctx::halfExtent(block, angle, side);
        c.centred(block, add(at(tt), mul(side, off)), angle);
    }
    // Arrows at both ends pointing out (inside) or in from outside; a radius has none at the centre (D1).
    for (const double t : {0.0, t2}) {
        if (t == 0.0 && !startArrow) {
            continue;
        }
        const Vec2 out = t <= (lo + hi) / 2 ? mul(u, -1) : u;
        c.arrow(at(t), inside || !startArrow ? out : mul(out, -1));
    }
}

// Where a dimension line from D1 to D2 (along u) crosses a break of its broken view: a small zigzag on it there, the
// break symbol that says the length written is more than the line drawn.
void breakSymbols(Ctx& c, Vec2 D1, Vec2 D2, Vec2 u)
{
    if (c.map == nullptr || !c.map->broken()) {
        return;
    }
    const Vec2 n = perp(u);
    for (const ViewMap::Gap& gap : c.map->gaps()) {
        const bool upright = gap.axis == BreakAxis::X;
        const double k = (gap.from + gap.to) / 2; // the middle of the gap
        const double a = upright ? D1.x : D1.y, b = upright ? D2.x : D2.y;
        const double ua = upright ? u.x : u.y;
        if (std::abs(ua) < 1e-6 || (a - k) * (b - k) >= 0) {
            continue;
        }
        const Vec2 P = add(D1, mul(sub(D2, D1), (k - a) / (b - a)));
        const double h = 0.6 * c.s.arrowLength;
        c.poly({sub(P, mul(u, h)), add(sub(P, mul(u, h / 3)), mul(n, h)), sub(add(P, mul(u, h / 3)), mul(n, h)),
                add(P, mul(u, h))});
    }
}

// A linear dimension between the extension lines' origins P1 and P2 (sheet), measured along u; its line through T.
void linearDim(Ctx& c, Vec2 P1, Vec2 P2, Vec2 u, Vec2 T, const Block& block, bool middle)
{
    const DimStyle& s = c.s;
    const Vec2 n = perp(u);
    const Vec2 D1 = add(P1, mul(n, dot(sub(T, P1), n)));
    const Vec2 D2 = add(P2, mul(n, dot(sub(T, P2), n)));
    for (const auto& [P, D] : {std::pair{P1, D1}, std::pair{P2, D2}}) {
        const Vec2 v = sub(D, P);
        const double l = len(v);
        if (l > s.extensionGap) {
            const Vec2 e = mul(v, 1 / l);
            c.line(add(P, mul(e, s.extensionGap)), add(D, mul(e, s.extensionOvershoot)));
        }
    }
    dimLine(c, D1, D2, u, T, block, middle);
    breakSymbols(c, D1, D2, u);
}

// The horizontal shoulder of a leader from its knee K to T, and the text: ISO writes it above a reference line that
// runs under the whole text; ASME at the shoulder's end, its first line's middle level with it. `side` +1: the text
// runs right.
void shoulderText(Ctx& c, Vec2 K, Vec2 T, int side, const Block& block)
{
    const double hx = side > 0 ? 0 : 1;
    if (c.s.standard == DimStandard::Iso) {
        c.line(K, {T.x + side * (block.width + 1.6), T.y});
        c.place(block, {T.x + side * 0.8, T.y + 0.8}, 0, hx, block.bottom);
    } else {
        c.line(K, T);
        const double h = block.items.empty() ? c.s.textHeight : block.items[0].h;
        c.place(block, {T.x + side * 0.8, T.y}, 0, hx,
                block.items.size() == 1 ? (block.top + block.bottom) / 2 : h / 2);
    }
}

// A leader from each tip to a knee beside the text at T, the shoulder and the text (shoulderText).
void leader(Ctx& c, const std::vector<Vec2>& tips, Vec2 T, const Block& block, bool arrows)
{
    double sx = 0;
    for (const Vec2& t : tips) {
        sx += t.x;
    }
    const int side = tips.empty() || sx / static_cast<double>(tips.size()) <= T.x ? 1 : -1;
    const double shoulder = std::max(c.s.arrowLength, 2.0);
    const Vec2 K{T.x - side * shoulder, T.y};
    for (const Vec2& tip : tips) {
        c.line(tip, K);
        if (arrows) {
            c.arrow(tip, sub(tip, K));
        }
    }
    shoulderText(c, K, T, side, block);
}

// ---------- Symbols ----------
// A geometric characteristic's symbol, `s` mm across, centred at `at`.
void characteristic(Ctx& c, Gdt g, Vec2 at, double s)
{
    auto p = [&](double x, double y) {
        return Vec2{at.x + x * s, at.y + y * s};
    };
    const double r30 = std::sqrt(3.0) / 2;
    switch (g) {
    case Gdt::Straightness:
        c.line(p(-0.5, 0), p(0.5, 0));
        break;
    case Gdt::Flatness:
        c.poly({p(-0.5, -0.22), p(0.25, -0.22), p(0.5, 0.22), p(-0.25, 0.22), p(-0.5, -0.22)});
        break;
    case Gdt::Circularity:
        c.arc(at, 0.4 * s, 0, 2 * kPi);
        break;
    case Gdt::Cylindricity: {
        c.arc(at, 0.3 * s, 0, 2 * kPi);
        const Vec2 d = polar(kPi / 3), n = perp(d);
        for (const double k : {-0.3, 0.3}) {
            const Vec2 o = mul(n, k * s);
            c.line(add(add(at, o), mul(d, -0.55 * s)), add(add(at, o), mul(d, 0.55 * s)));
        }
        break;
    }
    case Gdt::LineProfile:
        c.arc(p(0, -0.25), 0.45 * s, 0, kPi);
        break;
    case Gdt::SurfaceProfile:
        c.arc(p(0, -0.25), 0.45 * s, 0, kPi);
        c.line(p(-0.45, -0.25), p(0.45, -0.25));
        break;
    case Gdt::Perpendicularity:
        c.line(p(-0.45, -0.4), p(0.45, -0.4));
        c.line(p(0, -0.4), p(0, 0.45));
        break;
    case Gdt::Parallelism:
        for (const double k : {-0.2, 0.2}) {
            c.line(p(k - 0.22, -0.4), p(k + 0.22, 0.4));
        }
        break;
    case Gdt::Angularity:
        c.line(p(-0.45, -0.35), p(0.45, -0.35));
        c.line(p(-0.45, -0.35), p(-0.45 + 0.9 * r30, -0.35 + 0.9 * 0.5));
        break;
    case Gdt::Position:
        c.arc(at, 0.28 * s, 0, 2 * kPi);
        c.line(p(-0.48, 0), p(0.48, 0));
        c.line(p(0, -0.48), p(0, 0.48));
        break;
    case Gdt::Concentricity:
        c.arc(at, 0.42 * s, 0, 2 * kPi);
        c.arc(at, 0.2 * s, 0, 2 * kPi);
        break;
    case Gdt::Symmetry:
        c.line(p(-0.45, 0), p(0.45, 0));
        c.line(p(-0.28, 0.25), p(0.28, 0.25));
        c.line(p(-0.28, -0.25), p(0.28, -0.25));
        break;
    case Gdt::CircularRunout:
    case Gdt::TotalRunout: {
        // Arrows at 45 degrees pointing up and right; total runout: two, their tails joined by a line.
        const std::vector<double> xs = g == Gdt::CircularRunout ? std::vector<double>{0.0} : std::vector{-0.2, 0.25};
        for (const double x : xs) {
            const Vec2 tail = p(x - 0.25, -0.4), tip = p(x + 0.25, 0.4);
            c.line(tail, tip);
            const Vec2 d = unit(sub(tip, tail)), n = perp(d);
            const Vec2 base = sub(tip, mul(d, 0.3 * s));
            c.fill({tip, add(base, mul(n, 0.1 * s)), sub(base, mul(n, 0.1 * s))});
        }
        if (g == Gdt::TotalRunout) {
            c.line(p(-0.45, -0.4), p(0.0, -0.4));
        }
        break;
    }
    }
}

// The surface texture symbol (ISO 1302 proportions): its tip at V, the short leg up-left and the long leg up-right at
// 60 degrees; a bar for material removal required, a circle for removal prohibited; the value under a line from the
// long leg's top.
void surfaceSymbol(Ctx& c, Vec2 V, FinishProcess process, const std::vector<std::string>& value)
{
    const double h = c.s.textHeight;
    const double h1 = 1.4 * h, h2 = 3 * h;
    const double k = 1 / std::tan(kPi / 3);
    const Vec2 left{V.x - h1 * k, V.y + h1}, right{V.x + h2 * k, V.y + h2};
    c.line(V, left);
    c.line(V, right);
    c.grow(left);
    c.grow(right);
    c.grow(V);
    if (process == FinishProcess::RemovalRequired) {
        c.line(left, {V.x + h1 * k, V.y + h1});
    } else if (process == FinishProcess::RemovalProhibited) {
        const double r = h1 / 3.2;
        c.arc({V.x, V.y + 2 * r}, r, 0, 2 * kPi);
    }
    if (!value.empty()) {
        const Block b = lines(value, 0.8 * h);
        c.line(right, {right.x + b.width + 1.5, right.y});
        c.place(b, {right.x + 0.75, right.y - 0.8}, 0, 0, b.top);
    }
}

// ---------- One annotation ----------
RefGeom toSheet(const RefGeom& g, const ViewMap& at)
{
    RefGeom out = g;
    if (g.kind == RefGeom::Kind::Free) {
        out.kind = RefGeom::Kind::Point;
        out.p = at.offsetToSheet(g.p);
        return out;
    }
    out.p = at.map(g.p);
    out.a = at.map(g.a);
    out.b = at.map(g.b);
    out.centre = at.map(g.centre);
    out.radius = g.radius * at.scale;
    for (Vec2& q : out.pts) {
        q = at.map(q);
    }
    return out;
}

Vec2 originOf(const RefGeom& g, Vec2 T)
{
    if (g.kind == RefGeom::Kind::Point) {
        return g.p;
    }
    if (g.kind == RefGeom::Kind::Circle) {
        return g.centre;
    }
    if (g.kind == RefGeom::Kind::Line) {
        return len(sub(g.a, T)) <= len(sub(g.b, T)) ? g.a : g.b;
    }
    return T;
}

// Where a linear dimension's line goes: through T, or (Annotation::lineOffset) at that distance from P1 square to u,
// with T moved onto it (its place along the line kept). Also what the line's grip needs.
Vec2 lineThrough(const Annotation& a, Vec2 P1, Vec2 P2, Vec2 u, Vec2 T, std::optional<PlacedAnnotation::DimLine>& line)
{
    const Vec2 n = perp(u);
    const Vec2 onLine = a.lineOffset ? add(T, mul(n, dot(sub(P1, T), n) + *a.lineOffset)) : T;
    PlacedAnnotation::DimLine l;
    l.normal = n;
    l.offset = dot(sub(onLine, P1), n);
    l.a = add(P1, mul(n, l.offset));
    l.b = add(P2, mul(n, dot(sub(onLine, P2), n)));
    line = l;
    return onLine;
}

void drawOk(Ctx& c, const Annotation& a, const ResolvedAnnotation& r, const std::vector<RefGeom>& g, Vec2 T,
            UnitSystem units, double scale, std::vector<Vec2>& grips, std::optional<PlacedAnnotation::DimLine>& line,
            std::vector<DimEntity>& dims)
{
    const DimStyle& s = c.s;
    const double h = s.textHeight;
    auto vblock = [&](std::size_t i, bool angle) {
        return valueBlock(
            valueText(a, i < r.values.size() ? std::optional(r.values[i]) : std::nullopt, angle, s, units), h);
    };
    // The DIMENSION entities (DimEntity): the prims drawn between begin() and finish() draw value i.
    const auto begin = [&] {
        c.dim = static_cast<std::int32_t>(dims.size());
    };
    const auto finish = [&](DimEntity e, std::size_t i, const Annotation& of, bool angle, bool autoSymbol) {
        c.dim = -1;
        if (i >= r.values.size()) {
            return;
        }
        const bool byStyle = !angle && (of.tolerance.kind == Tolerance::Kind::Symmetric ||
                                        of.tolerance.kind == Tolerance::Kind::Deviation ||
                                        (of.tolerance.kind == Tolerance::Kind::Limits && of.text.empty()));
        e.p11 = c.textMid;
        e.value = r.values[i];
        e.lengthFactor = scale > 0 ? 1 / scale : 1;
        if (c.map != nullptr && c.map->broken() && !angle) {
            // Across a break the points are closer on the sheet than the model's length: the factor that gives it.
            double d = 0;
            if (e.type == DimEntity::Type::Rotated) {
                d = std::abs(dot(sub(e.p14, e.p13), polar(e.rotation)));
            } else if (e.type == DimEntity::Type::Aligned) {
                d = len(sub(e.p14, e.p13));
            } else if (e.type == DimEntity::Type::Ordinate) {
                d = std::abs(e.ordinateX ? e.p13.x - e.p10.x : e.p13.y - e.p10.y);
            }
            if (d > 1e-9 && std::abs(r.values[i]) > 1e-12) {
                e.lengthFactor = std::abs(r.values[i]) / d;
            }
        }
        e.decimals = of.decimals;
        e.text = dimensionTextOverride(of, r.values[i], angle, autoSymbol, byStyle, s, units);
        if (byStyle) {
            e.tolerance = of.tolerance;
        }
        dims.push_back(std::move(e));
    };
    // A linear one from P1 to P2 measured along u, its line through `at`: aligned when it measures from P1 to P2.
    const auto linearEntity = [&](Vec2 P1, Vec2 P2, Vec2 u, Vec2 at, bool aligned) {
        DimEntity e;
        const Vec2 n = perp(u), d = sub(P2, P1);
        e.p13 = P1;
        e.p14 = P2;
        e.p10 = add(P2, mul(n, dot(sub(at, P2), n)));
        e.rotation = std::atan2(u.y, u.x);
        e.type = aligned && std::abs(d.x * u.y - d.y * u.x) <= 1e-12 * std::max(len(d), 1.0) ? DimEntity::Type::Aligned
                                                                                             : DimEntity::Type::Rotated;
        return e;
    };
    switch (a.kind) {
    case AnnotationKind::Linear: {
        if (a.arrangement == Arrangement::Single) {
            auto lg = g.size() == 1 ? dimgeom::edgeLength(g[0], a.dir, T) : dimgeom::linearPair(g[0], g[1], a.dir, T);
            if (lg) {
                const Vec2 at = lineThrough(a, lg->p1, lg->p2, lg->u, T, line);
                begin();
                linearDim(c, lg->p1, lg->p2, lg->u, at, vblock(0, false), false);
                finish(linearEntity(lg->p1, lg->p2, lg->u, at, a.dir == LinearDir::Aligned), 0, a, false, true);
                grips.insert(grips.end(), {lg->p1, lg->p2});
            }
            break;
        }
        // A set: the first line through T (or at its line offset), a baseline set's further lines baselineSpacing
        // apart away from the part.
        double sideSign = 1;
        Vec2 at = T;
        for (std::size_t i = 0; i + 1 < g.size(); ++i) {
            const RefGeom& from = a.arrangement == Arrangement::Chain ? g[i] : g[0];
            auto lg = dimgeom::linearPair(from, g[i + 1], a.dir, T);
            if (!lg) {
                continue;
            }
            const Vec2 n = perp(lg->u);
            if (i == 0) {
                at = lineThrough(a, lg->p1, lg->p2, lg->u, T, line);
                sideSign = dot(sub(at, lg->p1), n) >= 0 ? 1 : -1;
                grips.push_back(lg->p1);
            }
            const double k = a.arrangement == Arrangement::Baseline ? static_cast<double>(i) * s.baselineSpacing : 0;
            const Vec2 lineAt = add(at, mul(n, sideSign * k));
            begin();
            linearDim(c, lg->p1, lg->p2, lg->u, lineAt, vblock(i, false), true);
            finish(linearEntity(lg->p1, lg->p2, lg->u, lineAt, a.dir == LinearDir::Aligned), i, a, false, true);
            grips.push_back(lg->p2);
        }
        break;
    }
    case AnnotationKind::Diameter:
    case AnnotationKind::Radius: {
        const RefGeom& cg = g[0];
        const Vec2 C = cg.centre;
        const double R = cg.radius;
        const Block b = vblock(0, false);
        const bool diameter = a.kind == AnnotationKind::Diameter;
        begin();
        if (!cg.endOn) {
            // Seen edge on: across the diameter, as a linear dimension.
            const Vec2 m = unit(cg.major);
            const Vec2 P1 = sub(C, mul(m, R)), P2 = diameter ? add(C, mul(m, R)) : C;
            linearDim(c, P1, P2, m, T, b, false);
            finish(linearEntity(P1, P2, m, T, false), 0, a, false, false);
            grips.insert(grips.end(), {P1, P2});
            break;
        }
        // On the circle: where the leader or the line meets it (p15), and across from it or the centre (p10).
        DimEntity e;
        e.type = diameter ? DimEntity::Type::Diameter : DimEntity::Type::Radius;
        if (len(sub(T, C)) > R + 0.5) {
            const int side = C.x <= T.x ? 1 : -1;
            const Vec2 K{T.x - side * std::max(s.arrowLength, 2.0), T.y};
            const Vec2 w = unit(sub(K, C));
            const Vec2 tip = add(C, mul(w, R));
            if (a.kind == AnnotationKind::Radius) {
                c.line(C, K);
                c.arrow(tip, w);
            } else {
                c.line(tip, K);
                c.arrow(tip, mul(w, -1));
            }
            shoulderText(c, K, T, side, b);
            e.p15 = tip;
            e.p10 = diameter ? sub(C, mul(w, R)) : C;
            e.leader = len(sub(K, tip));
            grips.push_back(tip);
        } else {
            const Vec2 w = unit(sub(T, C));
            const Vec2 tip = add(C, mul(w, R));
            // Inside: across the diameter, or from the centre to the arc, the text by the line.
            dimLine(c, diameter ? sub(C, mul(w, R)) : C, tip, w, T, b, false, diameter);
            e.p15 = tip;
            e.p10 = diameter ? sub(C, mul(w, R)) : C;
            grips.push_back(tip);
        }
        finish(e, 0, a, false, true);
        break;
    }
    case AnnotationKind::Angular: {
        auto sec = dimgeom::angleSector(g[0], g[1], T);
        if (!sec) {
            break;
        }
        const Vec2 C = sec->centre;
        const double rho = std::max(len(sub(T, C)), 2 * s.arrowLength);
        const double e = sec->start + sec->sweep;
        double ta = std::atan2(T.y - C.y, T.x - C.x);
        while (ta < sec->start) {
            ta += 2 * kPi;
        }
        const Block b = vblock(0, true);
        begin();
        const double angle = s.unidirectional ? 0 : readable(ta - kPi / 2);
        const Vec2 wT = polar(ta);
        const double half = Ctx::halfExtent(b, angle, perp(wT)) + 1;
        if (s.placement == TextPlacement::InLine && ta <= e && rho * sec->sweep > 2 * (half + s.arrowLength)) {
            // In a break of the arc, when the arc is long enough to hold it; else outside it, as above.
            const double d = half / rho;
            c.arc(C, rho, sec->start, std::max(0.0, ta - d - sec->start));
            c.arc(C, rho, ta + d, std::max(0.0, e - ta - d));
            c.centred(b, add(C, mul(wT, rho)), angle);
        } else {
            c.arc(C, rho, sec->start, sec->sweep);
            c.centred(b, add(C, mul(wT, rho + 0.3 * h + Ctx::halfExtent(b, angle, wT))), angle);
        }
        const bool inside = rho * sec->sweep >= 2 * s.arrowLength + 1;
        const Vec2 p0 = add(C, mul(polar(sec->start), rho)), p1 = add(C, mul(polar(e), rho));
        const Vec2 t0{std::sin(sec->start), -std::cos(sec->start)}, t1{-std::sin(e), std::cos(e)};
        c.arrow(p0, inside ? t0 : mul(t0, -1));
        c.arrow(p1, inside ? t1 : mul(t1, -1));
        // Extension lines along each line out to the arc.
        for (int k = 0; k < 2; ++k) {
            const Vec2 ray = polar(k == 0 ? sec->start : e);
            const RefGeom& l = dot(unit(sub(g[0].b, g[0].a)), ray) * dot(unit(sub(g[0].b, g[0].a)), ray) >
                                       dot(unit(sub(g[1].b, g[1].a)), ray) * dot(unit(sub(g[1].b, g[1].a)), ray)
                                   ? g[0]
                                   : g[1];
            const double ta0 = dot(sub(l.a, C), ray), tb0 = dot(sub(l.b, C), ray);
            const double tmin = std::min(ta0, tb0), tmax = std::max(ta0, tb0);
            if (rho > tmax) {
                c.line(add(C, mul(ray, std::max(tmax, 0.0) + s.extensionGap)),
                       add(C, mul(ray, rho + s.extensionOvershoot)));
            } else if (rho < tmin) {
                c.line(add(C, mul(ray, tmin - s.extensionGap)), add(C, mul(ray, rho - s.extensionOvershoot)));
            }
            grips.push_back(len(sub(l.a, C)) >= len(sub(l.b, C)) ? l.a : l.b);
        }
        // The two lines as picked, and a point of the arc in the middle of the sector measured.
        DimEntity ent;
        ent.type = DimEntity::Type::Angular;
        ent.p13 = g[0].a;
        ent.p14 = g[0].b;
        ent.p15 = g[1].a;
        ent.p10 = g[1].b;
        ent.p16 = add(C, mul(polar(sec->start + sec->sweep / 2), rho));
        finish(ent, 0, a, true, true);
        break;
    }
    case AnnotationKind::Ordinate: {
        const bool xAxis = a.dir != LinearDir::Vertical;
        Annotation plain = a;
        plain.tolerance = {};
        const Vec2 origin = g.empty() ? T : originOf(g[0], T);
        for (std::size_t i = 0; i < g.size(); ++i) {
            const Vec2 P = originOf(g[i], T);
            const Block b = valueBlock(
                valueText(plain, i < r.values.size() ? std::optional(r.values[i]) : std::nullopt, false, s, units), h);
            grips.push_back(P);
            begin();
            DimEntity e;
            e.type = DimEntity::Type::Ordinate;
            e.ordinateX = xAxis;
            e.p10 = origin;
            e.p13 = P;
            if (xAxis) {
                const double sgn = T.y >= P.y ? 1 : -1;
                c.line({P.x, P.y + sgn * s.extensionGap}, {P.x, T.y});
                if (s.unidirectional) {
                    c.place(b, {P.x, T.y + sgn * 0.8}, 0, 0.5, sgn > 0 ? b.bottom : b.top);
                } else {
                    c.place(b, {P.x, T.y + sgn * 0.8}, kPi / 2, sgn > 0 ? 0 : 1, (b.top + b.bottom) / 2);
                }
                e.p14 = {P.x, T.y};
            } else {
                const double sgn = T.x >= P.x ? 1 : -1;
                c.line({P.x + sgn * s.extensionGap, P.y}, {T.x, P.y});
                c.place(b, {T.x + sgn * 0.8, P.y}, 0, sgn > 0 ? 0 : 1, (b.top + b.bottom) / 2);
                e.p14 = {T.x, P.y};
            }
            finish(e, i, plain, false, true);
        }
        break;
    }
    case AnnotationKind::HoleCallout: {
        const Vec2 tip = dimgeom::nearestOn(g[0], T);
        leader(c, {tip}, T, lines(r.text, h), true);
        grips.push_back(tip);
        break;
    }
    case AnnotationKind::Note: {
        std::vector<Vec2> tips;
        for (const RefGeom& x : g) {
            tips.push_back(dimgeom::nearestOn(x, T));
        }
        const Block b = lines(r.text, h);
        if (tips.empty()) {
            c.place(b, T, 0, 0, h / 2);
        } else {
            leader(c, tips, T, b, true);
        }
        grips.insert(grips.end(), tips.begin(), tips.end());
        break;
    }
    case AnnotationKind::SurfaceFinish:
        if (!g.empty()) {
            const Vec2 tip = dimgeom::nearestOn(g[0], T);
            c.line(tip, T);
            c.arrow(tip, sub(tip, T));
            grips.push_back(tip);
        }
        surfaceSymbol(c, T, a.process, r.text);
        break;
    case AnnotationKind::Datum: {
        const double B = 1.8 * h;
        if (!g.empty()) {
            const Vec2 P = dimgeom::nearestOn(g[0], T);
            Vec2 e = g[0].kind == RefGeom::Kind::Line ? unit(sub(g[0].b, g[0].a)) : perp(unit(sub(T, P)));
            Vec2 n = perp(e);
            if (dot(n, sub(T, P)) < 0) {
                n = mul(n, -1);
            }
            const Vec2 apex = add(P, mul(n, 0.9 * h));
            c.fill({add(P, mul(e, 0.55 * h)), sub(P, mul(e, 0.55 * h)), apex});
            // The leader from the triangle to the box's edge.
            const Vec2 d = sub(apex, T);
            const double k = std::min(std::abs(d.x) > 1e-12 ? B / 2 / std::abs(d.x) : 1e300,
                                      std::abs(d.y) > 1e-12 ? B / 2 / std::abs(d.y) : 1e300);
            if (k < 1) {
                c.line(apex, add(T, mul(d, k)));
            }
            grips.push_back(P);
        }
        c.poly({{T.x - B / 2, T.y - B / 2},
                {T.x + B / 2, T.y - B / 2},
                {T.x + B / 2, T.y + B / 2},
                {T.x - B / 2, T.y + B / 2},
                {T.x - B / 2, T.y - B / 2}});
        c.text(a.label, T, h, HAlign::Centre, VAlign::Middle, 0);
        c.grow({T.x - B / 2, T.y - B / 2});
        c.grow({T.x + B / 2, T.y + B / 2});
        break;
    }
    case AnnotationKind::FeatureControl: {
        const double H = 2 * h;
        const std::string tol = (a.diameterZone ? "Ø" : "") + formatLength(a.tolValue, valueStyle(a, s), units);
        const double modW = a.modifier == MaterialModifier::None ? 0 : 1.6 * h;
        std::vector<double> widths{H, textWidth(tol, h) + h + modW};
        for (const std::string& d : a.datums) {
            widths.push_back(std::max(H, textWidth(d, h) + h));
        }
        double total = 0;
        for (const double w : widths) {
            total += w;
        }
        const double x0 = T.x, y0 = T.y - H / 2, y1 = T.y + H / 2;
        c.poly({{x0, y0}, {x0 + total, y0}, {x0 + total, y1}, {x0, y1}, {x0, y0}});
        double x = x0;
        for (std::size_t i = 0; i < widths.size(); ++i) {
            if (i > 0) {
                c.line({x, y0}, {x, y1});
            }
            const Vec2 mid{x + widths[i] / 2, T.y};
            if (i == 0) {
                characteristic(c, a.characteristic, mid, 0.6 * H);
            } else if (i == 1) {
                c.text(tol, {x + 0.5 * h, T.y}, h, HAlign::Left, VAlign::Middle, 0);
                if (a.modifier != MaterialModifier::None) {
                    const Vec2 m{x + widths[i] - 0.5 * h - modW / 2, T.y};
                    c.arc(m, 0.65 * h, 0, 2 * kPi);
                    c.text(a.modifier == MaterialModifier::Mmc ? "M" : "L", m, 0.75 * h, HAlign::Centre, VAlign::Middle,
                           0);
                }
            } else {
                c.text(a.datums[i - 2], mid, h, HAlign::Centre, VAlign::Middle, 0);
            }
            x += widths[i];
        }
        c.grow({x0, y0});
        c.grow({x0 + total, y1});
        if (!g.empty()) {
            // The leader leaves the frame's end nearer what it points at.
            const Vec2 tip = dimgeom::nearestOn(g[0], T);
            const Vec2 from = tip.x > x0 + total / 2 ? Vec2{x0 + total, T.y} : T;
            c.line(tip, from);
            c.arrow(tip, sub(tip, from));
            grips.push_back(tip);
        }
        break;
    }
    case AnnotationKind::CentreMark: {
        const Vec2 C = g[0].centre;
        const double R = (g[0].endOn ? g[0].radius : 0) + kCentreOvershoot;
        c.line({C.x - R, C.y}, {C.x + R, C.y}, Pen::Centre);
        c.line({C.x, C.y - R}, {C.x, C.y + R}, Pen::Centre);
        c.grow({C.x - R, C.y - R});
        c.grow({C.x + R, C.y + R});
        grips.push_back(C);
        break;
    }
    case AnnotationKind::CentreLine: {
        Vec2 A, B;
        double ra = 0, rb = 0;
        if (g[0].kind == RefGeom::Kind::Circle) {
            A = g[0].centre;
            B = g[1].centre;
            ra = g[0].endOn ? g[0].radius : 0;
            rb = g[1].endOn ? g[1].radius : 0;
        } else {
            const bool swap = len(sub(g[0].a, g[1].a)) > len(sub(g[0].a, g[1].b));
            const Vec2 a2 = swap ? g[1].b : g[1].a, b2 = swap ? g[1].a : g[1].b;
            A = mul(add(g[0].a, a2), 0.5);
            B = mul(add(g[0].b, b2), 0.5);
        }
        const Vec2 d = unit(sub(B, A));
        const Vec2 from = sub(A, mul(d, ra + kCentreOvershoot)), to = add(B, mul(d, rb + kCentreOvershoot));
        c.line(from, to, Pen::Centre);
        c.grow(from);
        c.grow(to);
        grips.insert(grips.end(), {A, B});
        break;
    }
    }
}

} // namespace

void composeAnnotations(const Drawing& drawing, const Sheet& sheet, const std::map<ViewId, ViewMap>& placed,
                        const SheetState& state, SheetGraphics& g)
{
    for (const Annotation& a : sheet.annotations) {
        PlacedAnnotation pa;
        pa.id = a.id;
        pa.view = a.view;
        pa.kind = a.kind;
        pa.box = Box3{{1, 1, 0}, {-1, -1, 0}};
        const View* view = findView(sheet, a.view);
        const auto at = placed.find(a.view);
        const auto res = state.annotations.find(a.id);
        const bool hasGeometry = state.geometry.count(a.view) != 0 && state.geometry.at(a.view) != nullptr;
        if (view != nullptr && at != placed.end()) {
            pa.textAt = at->second.offsetToSheet(a.textPos);
        } else if (view != nullptr) {
            pa.textAt = add(alignedPosition(sheet, *view), a.textPos);
        }
        if (view == nullptr || at == placed.end() || res == state.annotations.end() || !hasGeometry ||
            res->second.status == AnnotationStatus::Pending) {
            pa.status = AnnotationStatus::Pending;
            g.annotations.push_back(std::move(pa));
            continue;
        }
        const ResolvedAnnotation& r = res->second;
        pa.status = r.status;
        pa.reason = r.reason;
        const Vec2 T = pa.textAt;
        Ctx c{g.prims, drawing.style, r.status == AnnotationStatus::Ok ? Pen::Dimension : Pen::Broken, a.view, a.id};
        c.map = &at->second;
        if (r.status == AnnotationStatus::Ok && r.refs.size() == a.refs.size()) {
            std::vector<RefGeom> geo;
            for (const RefGeom& x : r.refs) {
                geo.push_back(toSheet(x, at->second));
            }
            drawOk(c, a, r, geo, T, drawing.units, at->second.scale, pa.grips, pa.line, pa.dimensions);
        } else {
            // Broken: the text with "?" for each value, in a box, at the text position; no lines to geometry that
            // may no longer be there. The value it last measured (Annotation::lastGood), when it kept one, follows
            // under it as stale: in parentheses and struck through, never as a value.
            pa.status = AnnotationStatus::Broken;
            std::vector<std::string> text =
                r.text.empty() ? annotationText(a, r, drawing.style, drawing.units) : r.text;
            if (text.empty()) {
                text.push_back("?");
            }
            const std::size_t live = text.size();
            for (const std::string& s : a.lastGood) {
                text.push_back("(" + s + ")");
            }
            const double h = drawing.style.textHeight;
            const Block b = lines(text, h);
            const auto corners = c.centred(b, T, 0);
            // The block's own frame on the sheet: its first line's baseline starts at `o`.
            const Vec2 o{corners[0].x, corners[0].y - b.bottom};
            for (std::size_t i = live; i < b.items.size(); ++i) {
                const Item& it = b.items[i];
                const Vec2 base = add(o, it.at);
                c.line({base.x, base.y + 0.4 * it.h}, {base.x + textWidth(it.s, it.h), base.y + 0.4 * it.h});
            }
            std::vector<Vec2> frame;
            for (const Vec2& k : corners) {
                frame.push_back(k);
            }
            const double m = 0.8;
            c.poly({{frame[0].x - m, frame[0].y - m},
                    {frame[1].x + m, frame[1].y - m},
                    {frame[2].x + m, frame[2].y + m},
                    {frame[3].x - m, frame[3].y + m},
                    {frame[0].x - m, frame[0].y - m}});
            c.grow({frame[0].x - m, frame[0].y - m});
            c.grow({frame[2].x + m, frame[2].y + m});
        }
        pa.box = c.box;
        g.annotations.push_back(std::move(pa));
    }
}

} // namespace ray::drawing
