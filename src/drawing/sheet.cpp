// A drawing sheet as vector graphics (sheet.h).
#include <ray_drawing/sheet.h>

#include "annotate.h"
#include "dimgeom.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>

namespace ray::drawing {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kCentreOvershoot = 2.5; // mm on the sheet past a hole or an axis end
constexpr double kHatchSpacing = 2.5;    // mm on the sheet
constexpr double kArrowLength = 3.5, kArrowWidth = 1.2;
constexpr double kLabelHeight = 3.5;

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

// The pieces of a polyline (view coordinates) a broken view draws, on the sheet: consecutive drawn pieces joined.
std::vector<std::vector<Vec2>> clippedPolyline(const std::vector<Vec2>& pts, const ViewMap& at)
{
    std::vector<std::vector<Vec2>> out;
    bool open = false; // the last piece ends where the next drawn one starts
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        const auto pieces = at.clip(pts[i], pts[i + 1]);
        for (std::size_t k = 0; k < pieces.size(); ++k) {
            const bool continues = open && k == 0 && pieces[k].first.x == pts[i].x && pieces[k].first.y == pts[i].y;
            if (!continues) {
                out.push_back({at.map(pieces[k].first)});
            }
            out.back().push_back(at.map(pieces[k].second));
        }
        open = !pieces.empty() && pieces.back().second.x == pts[i + 1].x && pieces.back().second.y == pts[i + 1].y;
    }
    return out;
}

// The kernel's arc (start and end points, direction) as a sheet arc.
void addCurve(std::vector<Prim>& out, const kernel::HlrCurve& c, const ViewMap& at, Pen pen, const ViewId& view,
              Box3& box)
{
    Prim p;
    p.pen = pen;
    p.view = view;
    if (at.broken()) {
        // A broken view: the pieces outside its breaks, each moved with the part it is in.
        if (c.kind == kernel::HlrCurve::Kind::Arc) {
            const double a0 = std::atan2(c.pts[0].y - c.centre.y, c.pts[0].x - c.centre.x);
            const double a1 = std::atan2(c.pts[1].y - c.centre.y, c.pts[1].x - c.centre.x);
            double sweep = c.ccw ? a1 - a0 : a0 - a1;
            while (sweep <= 1e-12) {
                sweep += 2 * kPi;
            }
            const double start = c.ccw ? a0 : a1;
            for (const auto& [s0, sw] : at.clipArc(c.centre, c.radius, start, sweep)) {
                const double mid = s0 + sw / 2;
                const Vec2 shift =
                    at.shift({c.centre.x + c.radius * std::cos(mid), c.centre.y + c.radius * std::sin(mid)});
                Prim q = p;
                q.kind = Prim::Kind::Arc;
                q.centre = {at.position.x + at.scale * (c.centre.x - at.anchor.x) + shift.x,
                            at.position.y + at.scale * (c.centre.y - at.anchor.y) + shift.y};
                q.radius = c.radius * at.scale;
                q.start = s0;
                q.sweep = sw;
                for (int i = 0; i <= 16; ++i) {
                    const double a = q.start + q.sweep * i / 16;
                    grow(box, {q.centre.x + q.radius * std::cos(a), q.centre.y + q.radius * std::sin(a)});
                }
                out.push_back(std::move(q));
            }
            return;
        }
        for (std::vector<Vec2>& piece : clippedPolyline(c.pts, at)) {
            Prim q = p;
            q.kind =
                c.kind == kernel::HlrCurve::Kind::Line && piece.size() == 2 ? Prim::Kind::Line : Prim::Kind::Polyline;
            for (const Vec2& v : piece) {
                grow(box, v);
            }
            q.pts = std::move(piece);
            out.push_back(std::move(q));
        }
        return;
    }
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

// ---------- ViewMap ----------
ViewMap::ViewMap(Vec2 position, Vec2 anchor, double scale, const std::vector<ViewBreak>& breaks, double gap)
    : position(position), anchor(anchor), scale(scale)
{
    const double g = std::isfinite(gap) && gap > 0 && scale > 0 ? gap / scale : 0;
    for (const BreakAxis axis : {BreakAxis::X, BreakAxis::Y}) {
        std::vector<std::pair<double, double>> spans;
        for (const ViewBreak& b : breaks) {
            if (b.axis == axis && std::isfinite(b.from) && std::isfinite(b.to) && b.to - b.from > 1e-9) {
                spans.emplace_back(b.from, b.to);
            }
        }
        std::sort(spans.begin(), spans.end());
        std::vector<Band>& out = axis == BreakAxis::X ? xs_ : ys_;
        for (const auto& [a, b] : spans) {
            if (!out.empty() && a <= out.back().b) {
                out.back().b = std::max(out.back().b, b); // overlapping (or touching): one
            } else {
                out.push_back({a, b, 0});
            }
        }
        for (Band& b : out) {
            b.g = std::min(g, b.b - b.a);
        }
    }
}

double ViewMap::squeeze(const std::vector<Band>& bands, double v)
{
    double removed = 0;
    for (const Band& b : bands) {
        if (v <= b.a) {
            break;
        }
        if (v < b.b) {
            return b.a - removed + (v - b.a) * (b.g / (b.b - b.a));
        }
        removed += (b.b - b.a) - b.g;
    }
    return v - removed;
}

double ViewMap::unsqueeze(const std::vector<Band>& bands, double u)
{
    double removed = 0;
    for (const Band& b : bands) {
        const double at = b.a - removed; // where the band starts, squeezed
        if (u <= at) {
            return u + removed;
        }
        if (u < at + b.g) {
            return b.a + (u - at) * ((b.b - b.a) / b.g);
        }
        removed += (b.b - b.a) - b.g;
    }
    return u + removed;
}

Vec2 ViewMap::map(Vec2 p) const
{
    if (!broken()) {
        return {position.x + scale * (p.x - anchor.x), position.y + scale * (p.y - anchor.y)};
    }
    return {position.x + scale * (squeeze(xs_, p.x) - squeeze(xs_, anchor.x)),
            position.y + scale * (squeeze(ys_, p.y) - squeeze(ys_, anchor.y))};
}

Vec2 ViewMap::unmap(Vec2 s) const
{
    if (!(scale > 0)) {
        return anchor;
    }
    if (!broken()) {
        return {anchor.x + (s.x - position.x) / scale, anchor.y + (s.y - position.y) / scale};
    }
    return {unsqueeze(xs_, (s.x - position.x) / scale + squeeze(xs_, anchor.x)),
            unsqueeze(ys_, (s.y - position.y) / scale + squeeze(ys_, anchor.y))};
}

Vec2 ViewMap::offsetToSheet(Vec2 offset) const
{
    if (!broken() || !(scale > 0)) {
        return {position.x + offset.x, position.y + offset.y};
    }
    return map({anchor.x + offset.x / scale, anchor.y + offset.y / scale});
}

Vec2 ViewMap::sheetToOffset(Vec2 s) const
{
    if (!broken()) {
        return {s.x - position.x, s.y - position.y};
    }
    const Vec2 v = unmap(s);
    return {(v.x - anchor.x) * scale, (v.y - anchor.y) * scale};
}

bool ViewMap::removed(Vec2 p) const
{
    for (const Band& b : xs_) {
        if (p.x > b.a && p.x < b.b) {
            return true;
        }
    }
    for (const Band& b : ys_) {
        if (p.y > b.a && p.y < b.b) {
            return true;
        }
    }
    return false;
}

Vec2 ViewMap::shift(Vec2 p) const
{
    if (!broken()) {
        return {};
    }
    return {scale * ((squeeze(xs_, p.x) - p.x) - (squeeze(xs_, anchor.x) - anchor.x)),
            scale * ((squeeze(ys_, p.y) - p.y) - (squeeze(ys_, anchor.y) - anchor.y))};
}

std::vector<std::pair<Vec2, Vec2>> ViewMap::clip(Vec2 a, Vec2 b) const
{
    if (!broken()) {
        return {{a, b}};
    }
    // Where the segment crosses a break's lines, then the pieces between that are not inside a break.
    std::vector<double> ts{0.0, 1.0};
    const auto cross = [&](const std::vector<Band>& bands, double p0, double p1) {
        if (std::abs(p1 - p0) < 1e-300) {
            return;
        }
        for (const Band& band : bands) {
            for (const double k : {band.a, band.b}) {
                const double t = (k - p0) / (p1 - p0);
                if (t > 0 && t < 1) {
                    ts.push_back(t);
                }
            }
        }
    };
    cross(xs_, a.x, b.x);
    cross(ys_, a.y, b.y);
    std::sort(ts.begin(), ts.end());
    const auto at = [&](double t) {
        return Vec2{a.x + t * (b.x - a.x), a.y + t * (b.y - a.y)};
    };
    std::vector<std::pair<Vec2, Vec2>> out;
    bool joined = false; // the last piece kept ends where this one starts
    for (std::size_t i = 0; i + 1 < ts.size(); ++i) {
        if (ts[i + 1] - ts[i] <= 1e-12) {
            continue;
        }
        if (removed(at((ts[i] + ts[i + 1]) / 2))) {
            joined = false;
            continue;
        }
        if (joined) {
            out.back().second = at(ts[i + 1]);
        } else {
            out.emplace_back(at(ts[i]), at(ts[i + 1]));
        }
        joined = true;
    }
    return out;
}

std::vector<std::pair<double, double>> ViewMap::clipArc(Vec2 c, double r, double start, double sweep) const
{
    if (!broken()) {
        return {{start, sweep}};
    }
    const double tau = 2 * kPi;
    std::vector<double> ts{0.0, sweep};
    // The angles, from `start`, where the circle crosses a break's lines.
    const auto add = [&](double angle) {
        double t = std::fmod(angle - start, tau);
        if (t < 0) {
            t += tau;
        }
        if (t > 0 && t < sweep) {
            ts.push_back(t);
        }
    };
    for (const Band& band : xs_) {
        for (const double k : {band.a, band.b}) {
            if (std::abs(k - c.x) < r) {
                const double a = std::acos((k - c.x) / r);
                add(a);
                add(-a);
            }
        }
    }
    for (const Band& band : ys_) {
        for (const double k : {band.a, band.b}) {
            if (std::abs(k - c.y) < r) {
                const double a = std::asin((k - c.y) / r);
                add(a);
                add(kPi - a);
            }
        }
    }
    std::sort(ts.begin(), ts.end());
    std::vector<std::pair<double, double>> out;
    bool joined = false;
    for (std::size_t i = 0; i + 1 < ts.size(); ++i) {
        if (ts[i + 1] - ts[i] <= 1e-12) {
            continue;
        }
        const double mid = start + (ts[i] + ts[i + 1]) / 2;
        if (removed({c.x + r * std::cos(mid), c.y + r * std::sin(mid)})) {
            joined = false;
            continue;
        }
        if (joined) {
            out.back().second += ts[i + 1] - ts[i];
        } else {
            out.emplace_back(start + ts[i], ts[i + 1] - ts[i]);
        }
        joined = true;
    }
    return out;
}

std::vector<ViewMap::Gap> ViewMap::gaps() const
{
    std::vector<Gap> out;
    for (const Band& b : xs_) {
        out.push_back({BreakAxis::X, position.x + scale * (squeeze(xs_, b.a) - squeeze(xs_, anchor.x)),
                       position.x + scale * (squeeze(xs_, b.b) - squeeze(xs_, anchor.x))});
    }
    for (const Band& b : ys_) {
        out.push_back({BreakAxis::Y, position.y + scale * (squeeze(ys_, b.a) - squeeze(ys_, anchor.y)),
                       position.y + scale * (squeeze(ys_, b.b) - squeeze(ys_, anchor.y))});
    }
    return out;
}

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

std::string noteText(const std::string& field, DimStandard standard, UnitSystem units)
{
    const bool inch = units == UnitSystem::Inch;
    const bool asme = standard == DimStandard::Asme;
    if (field == "unitsNote") {
        return inch ? "DIMENSIONS IN INCHES" : "DIMENSIONS IN MM";
    }
    if (field == "toleranceNote") {
        if (asme) {
            return inch ? "TOLERANCES: .XX ±.01, .XXX ±.005, ANGULAR ±0.5°"
                        : "TOLERANCES: X.X ±0.2, X.XX ±0.1, ANGULAR ±0.5°";
        }
        return inch ? "TOLERANCES: LINEAR ±0.005, ANGULAR ±0.5°" : "TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5°";
    }
    if (field == "edgeNote") {
        return "BREAK SHARP EDGES";
    }
    if (field == "finishNote") {
        return asme && inch ? "SURFACE FINISH Ra 125 µin" : "SURFACE FINISH Ra 3.2";
    }
    if (field == "standardNote") {
        return asme ? "DIMENSIONING AND TOLERANCING PER ASME Y14.5" : "TOLERANCING PER ISO 8015";
    }
    return {};
}

namespace {

// The code points of a UTF-8 string, each as its bytes.
std::vector<std::string> codePoints(const std::string& s)
{
    std::vector<std::string> out;
    for (std::size_t i = 0; i < s.size();) {
        const std::size_t from = i;
        dimgeom::codePoint(s, i);
        out.push_back(s.substr(from, i - from));
    }
    return out;
}

// Greedy word wrap at text height h.
std::vector<std::string> wrapWords(const std::string& text, double width, double h)
{
    std::vector<std::string> lines;
    const auto fits = [&](const std::string& s) {
        return textWidth(s, h) <= width + 1e-9;
    };
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = std::min(text.find('\n', start), text.size());
        const std::string para = text.substr(start, nl - start);
        std::string line;
        std::size_t i = 0;
        while (i < para.size()) {
            if (para[i] == ' ' || para[i] == '\r' || para[i] == '\t') {
                ++i;
                continue;
            }
            const std::size_t end = std::min(para.find_first_of(" \r\t", i), para.size());
            std::string word = para.substr(i, end - i);
            i = end;
            if (!line.empty() && fits(line + " " + word)) {
                line += " " + word;
                continue;
            }
            if (!line.empty()) {
                lines.push_back(std::move(line));
                line.clear();
            }
            if (fits(word)) {
                line = std::move(word);
                continue;
            }
            // Too long for a line: broken between characters (at least one on each line).
            for (const std::string& cp : codePoints(word)) {
                if (!line.empty() && !fits(line + cp)) {
                    lines.push_back(std::move(line));
                    line.clear();
                }
                line += cp;
            }
        }
        if (!line.empty()) {
            lines.push_back(std::move(line));
        }
        start = nl + 1;
    }
    return lines;
}

} // namespace

WrappedText wrapText(const std::string& text, double width, double height, double textHeight, double minTextHeight)
{
    WrappedText out;
    if (text.empty() || !(textHeight > 0)) {
        return out;
    }
    const double least = std::min(textHeight, minTextHeight > 0 ? minTextHeight : textHeight);
    const double w = std::max(width, 0.0);
    const auto blockOf = [](std::size_t n, double h) {
        return h * (1 + kWrapPitch * static_cast<double>(n - 1));
    };
    // From textHeight down in 0.1 mm steps to the least (deterministic: each step computed from the start).
    for (int k = 0;; ++k) {
        double h = textHeight - 0.1 * k;
        const bool last = h <= least + 1e-9;
        if (last) {
            h = least;
        }
        out.lines = wrapWords(text, w, h);
        out.textHeight = h;
        if (out.lines.empty() || blockOf(out.lines.size(), h) <= height + 1e-9) {
            return out;
        }
        if (last) {
            break;
        }
    }
    // Still too tall: a box lower than one line takes its own height; then the lines that fit, the last ending "…".
    if (out.textHeight > height) {
        if (!(height > 0)) {
            out.lines.clear();
            out.cut = true;
            return out;
        }
        out.textHeight = height;
        out.lines = wrapWords(text, w, height);
    }
    const double h = out.textHeight;
    const auto keep = static_cast<std::size_t>(std::floor((height - h) / (kWrapPitch * h) + 1e-9)) + 1;
    if (keep < out.lines.size()) {
        out.lines.resize(keep);
        out.cut = true;
        std::string& line = out.lines.back();
        static const std::string kEllipsis = "\xE2\x80\xA6";
        std::vector<std::string> cps = codePoints(line);
        while (!cps.empty()) {
            std::string s;
            for (const std::string& cp : cps) {
                s += cp;
            }
            if (textWidth(s + kEllipsis, h) <= w + 1e-9) {
                break;
            }
            cps.pop_back();
        }
        line.clear();
        for (const std::string& cp : cps) {
            line += cp;
        }
        while (!line.empty() && line.back() == ' ') {
            line.pop_back();
        }
        line += kEllipsis;
    }
    return out;
}

std::string fieldText(const Drawing& d, std::size_t sheetIndex, const std::string& field, const Fields& fromDocument)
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
    if (field == "revision") {
        return d.revisions.empty() ? std::string() : d.revisions.back().rev;
    }
    if (std::string note = noteText(field, d.style.standard, d.units); !note.empty()) {
        return note;
    }
    if (auto it = fromDocument.find(field); it != fromDocument.end()) {
        return it->second;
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
    if (view.kind == ViewKind::Auxiliary) {
        const Vec2 look = auxiliaryLook(view.edgeA, view.edgeB, view.flip);
        if (look.x != 0 || look.y != 0) {
            return AlignAxis::Along;
        }
    }
    return AlignAxis::Free;
}

std::optional<Vec2> alignDirection(const Sheet& sheet, const View& view)
{
    switch (alignment(sheet, view)) {
    case AlignAxis::X:
        return Vec2{1, 0};
    case AlignAxis::Y:
        return Vec2{0, 1};
    case AlignAxis::Along:
        return auxiliaryLook(view.edgeA, view.edgeB, view.flip);
    case AlignAxis::Free:
        break;
    }
    return std::nullopt;
}

std::map<ViewId, Vec2> viewAnchors(const SheetState& state)
{
    std::map<ViewId, Vec2> out;
    for (const auto& [id, g] : state.geometry) {
        if (g) {
            out[id] = g->anchor;
        }
    }
    return out;
}

Vec2 alignedPosition(const Sheet& sheet, const View& view, const std::map<ViewId, Vec2>* anchors)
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
    const View& parent = *findView(sheet, *view.parent);
    const Vec2 pp = alignedPosition(sheet, parent, anchors);
    --depth;
    if (axis == AlignAxis::X) {
        p.y = pp.y;
    } else if (axis == AlignAxis::Y) {
        p.x = pp.x;
    } else {
        // Along an auxiliary view's normal n, through the parent's sheet point of its anchor's sight line (sheet.h):
        // the component along the edge t fixed, the one along n kept.
        const auto anchorOf = [&](const ViewId& id) -> std::optional<Vec2> {
            if (anchors != nullptr) {
                if (auto it = anchors->find(id); it != anchors->end()) {
                    return it->second;
                }
            }
            return std::nullopt;
        };
        const Vec2 n = auxiliaryLook(view.edgeA, view.edgeB, view.flip);
        const Vec2 t{-n.y, n.x}; // along the edge, one way or the other
        // Whether the auxiliary view's x runs along t or against it (auxiliaryFrame reads the edge left to right).
        const double sigma = t.x < -1e-12 || (std::abs(t.x) <= 1e-12 && t.y > 0) ? -1.0 : 1.0;
        // Both anchors are the middle of the model's extent along t, near enough, so before either is known the line
        // goes through the parent's position (the view moves by the small difference once both have lines).
        const std::optional<Vec2> aa = anchorOf(view.id), ap = anchorOf(parent.id);
        const double sp = viewScale(sheet, parent).value();
        const double offset = aa && ap ? sp * (sigma * aa->x - (ap->x * t.x + ap->y * t.y)) : 0.0;
        const double k = pp.x * t.x + pp.y * t.y + offset;
        const double along = k - (p.x * t.x + p.y * t.y);
        p = {p.x + along * t.x, p.y + along * t.y};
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

namespace {

Box3 boxOf(double x0, double y0, double x1, double y1)
{
    return Box3{{std::min(x0, x1), std::min(y0, y1), 0}, {std::max(x0, x1), std::max(y0, y1), 0}};
}

// A zone's letter: A to Z without I and O, then AA, AB, ...
std::string zoneLetter(int index)
{
    static const char* letters = "ABCDEFGHJKLMNPQRSTUVWXYZ"; // 24
    std::string s;
    int n = index;
    do {
        s.insert(s.begin(), letters[n % 24]);
        n = n / 24 - 1;
    } while (n >= 0);
    return s;
}

void composeZones(const TitleTemplate& t, Vec2 size, std::vector<Prim>& out)
{
    const ZoneMarkers& z = *t.zones;
    const Margins& m = t.margins;
    const double x0 = m.left, x1 = size.x - m.right, y0 = m.bottom, y1 = size.y - m.top;
    if (!(x1 > x0) || !(y1 > y0) || !(z.size > 0)) {
        return;
    }
    const bool fromTopLeft = z.from == ZoneMarkers::From::TopLeft;
    // Columns along the top and bottom: numbers; rows along the sides: letters.
    const int cols = std::max(1, static_cast<int>(std::lround((x1 - x0) / z.size)));
    const int rows = std::max(1, static_cast<int>(std::lround((y1 - y0) / z.size)));
    const double cw = (x1 - x0) / cols, rh = (y1 - y0) / rows;
    for (int k = 0; k < cols; ++k) {
        const double xa = x0 + k * cw;
        if (k > 0) {
            out.push_back(line(Pen::Thin, {xa, y1}, {xa, y1 + m.top * 0.5}));
            out.push_back(line(Pen::Thin, {xa, y0}, {xa, y0 - m.bottom * 0.5}));
        }
        const std::string label = std::to_string(fromTopLeft ? k + 1 : cols - k);
        if (m.top >= z.textHeight) {
            out.push_back(text(label, {xa + cw / 2, y1 + m.top / 2}, z.textHeight, HAlign::Centre, VAlign::Middle));
        }
        if (m.bottom >= z.textHeight) {
            out.push_back(text(label, {xa + cw / 2, y0 - m.bottom / 2}, z.textHeight, HAlign::Centre, VAlign::Middle));
        }
    }
    for (int k = 0; k < rows; ++k) {
        const double ya = y1 - k * rh; // the top of the k-th row from the top
        if (k > 0) {
            out.push_back(line(Pen::Thin, {x0, ya}, {x0 - m.left * 0.5, ya}));
            out.push_back(line(Pen::Thin, {x1, ya}, {x1 + m.right * 0.5, ya}));
        }
        const std::string label = zoneLetter(fromTopLeft ? k : rows - 1 - k);
        if (m.left >= z.textHeight) {
            out.push_back(text(label, {x0 - m.left / 2, ya - rh / 2}, z.textHeight, HAlign::Centre, VAlign::Middle));
        }
        if (m.right >= z.textHeight) {
            out.push_back(text(label, {x1 + m.right / 2, ya - rh / 2}, z.textHeight, HAlign::Centre, VAlign::Middle));
        }
    }
}

void composeRevisions(const Drawing& d, const TitleTemplate& t, Vec2 size, double tx, double ty, SheetGraphics& g)
{
    const RevisionTable& r = *t.revisions;
    std::vector<Prim>& out = g.prims;
    if (r.columns.empty() || (d.revisions.empty() && !r.showEmpty)) {
        return;
    }
    const double w = r.width(), rh = r.rowHeight;
    const auto maxRows = static_cast<std::size_t>(std::max(r.maxRows, 1));
    const std::size_t first = d.revisions.size() > maxRows ? d.revisions.size() - maxRows : 0;
    const std::size_t shown = d.revisions.size() - first;
    const bool up = r.anchor == RevisionTable::Anchor::AboveTitle;
    // The table's right edge and the edge it grows from (the title block's top, or the border's top).
    const double x1 = up ? tx + t.width : size.x - t.margins.right;
    const double x0 = x1 - w;
    const double from = up ? ty + t.height : size.y - t.margins.top;
    const double dir = up ? 1 : -1;
    // Rows away from the anchor: the header, then the revisions (oldest first); the title last going up, first going
    // down.
    double at = from;
    auto row = [&](double& edge) {
        const double a = edge, b = edge + dir * rh;
        edge = b;
        return std::pair<double, double>{std::min(a, b), std::max(a, b)};
    };
    auto cellText = [&](const std::string& s, double cx0, double cx1, double ya, bool left) {
        if (s.empty()) {
            return;
        }
        const double y = (ya + ya + rh) / 2;
        out.push_back(left ? text(s, {cx0 + 1.5, y}, r.textHeight, HAlign::Left, VAlign::Middle)
                           : text(s, {(cx0 + cx1) / 2, y}, r.textHeight, HAlign::Centre, VAlign::Middle));
    };
    auto columns = [&](double ya, const std::function<std::string(RevisionColumn)>& value, bool header) {
        double cx = x0;
        for (const RevisionTableColumn& c : r.columns) {
            rect(out, Pen::Thin, cx, ya, cx + c.width, ya + rh);
            cellText(value(c.key), cx, cx + c.width, ya, !header && c.key == RevisionColumn::Description);
            cx += c.width;
        }
    };
    auto titleRow = [&] {
        if (r.title.empty()) {
            return;
        }
        const auto [ya, yb] = row(at);
        rect(out, Pen::Thin, x0, ya, x1, yb);
        cellText(r.title, x0, x1, ya, false);
    };
    if (!up) {
        titleRow();
    }
    {
        const auto [ya, yb] = row(at);
        columns(
            ya,
            [&](RevisionColumn k) {
                for (const RevisionTableColumn& c : r.columns) {
                    if (c.key == k) {
                        return c.title;
                    }
                }
                return std::string();
            },
            true);
    }
    for (std::size_t i = first; i < first + shown; ++i) {
        const Revision& rev = d.revisions[i];
        const auto [ya, yb] = row(at);
        columns(
            ya,
            [&](RevisionColumn k) {
                switch (k) {
                case RevisionColumn::Rev:
                    return rev.rev;
                case RevisionColumn::Description:
                    return rev.description;
                case RevisionColumn::Date:
                    return rev.date;
                case RevisionColumn::Approved:
                    return rev.approved;
                }
                return std::string();
            },
            false);
        PlacedTitleCell pc;
        pc.box = boxOf(x0, ya, x1, yb);
        pc.revision = static_cast<int>(i);
        g.titleCells.push_back(std::move(pc));
    }
    if (up) {
        titleRow();
    }
    rect(out, Pen::Border, x0, std::min(from, at), x1, std::max(from, at));
}

void composeNotes(const Drawing& d, std::size_t sheetIndex, const Fields& fromDocument, const TitleTemplate& t,
                  double tx, double ty, SheetGraphics& g)
{
    const NotesBlock& n = *t.notes;
    struct Line {
        std::string text, field;
    };
    const double pitch = n.textHeight * n.lineSpacing, pad = n.textHeight * 0.6;
    // Each entry's text, wrapped to the block's width (an entry too long for one line takes several).
    std::vector<Line> lines;
    std::vector<std::size_t> rows; // how many lines each entry of `lines` takes
    const auto add = [&](const std::string& s, const std::string& field) {
        const WrappedText w =
            wrapText(s, n.width - 2 * pad, std::numeric_limits<double>::infinity(), n.textHeight, n.textHeight);
        if (w.lines.size() <= 1) {
            lines.push_back({s, field});
            rows.push_back(1);
            return;
        }
        for (std::size_t k = 0; k < w.lines.size(); ++k) {
            lines.push_back({w.lines[k], k == 0 ? field : std::string()});
            rows.push_back(k == 0 ? w.lines.size() : 0);
        }
    };
    for (const NoteLine& l : n.lines) {
        if (l.field.empty()) {
            add(l.text, {});
            continue;
        }
        const std::string value = fieldText(d, sheetIndex, l.field, fromDocument);
        if (!value.empty()) {
            add(l.text + value, l.field);
        }
    }
    if (lines.empty()) {
        return;
    }
    const double x0 = tx + n.x, y0 = ty + n.y;
    const double height = 2 * pad + n.textHeight + static_cast<double>(lines.size() - 1) * pitch;
    const double top = y0 + height;
    for (std::size_t k = 0; k < lines.size(); ++k) {
        const double y = top - pad - static_cast<double>(k) * pitch;
        g.prims.push_back(text(lines[k].text, {x0 + pad, y}, n.textHeight, HAlign::Left, VAlign::Top));
        if (!lines[k].field.empty()) {
            // The entry's box: all of its lines.
            const double below = static_cast<double>(std::max<std::size_t>(rows[k], 1) - 1) * pitch;
            PlacedTitleCell pc;
            pc.box =
                boxOf(x0, y - pitch + (pitch - n.textHeight) / 2 - below, x0 + n.width, y + (pitch - n.textHeight) / 2);
            pc.field = lines[k].field;
            g.titleCells.push_back(std::move(pc));
        }
    }
    if (n.frame) {
        rect(g.prims, Pen::Thin, x0, y0, x0 + n.width, top);
    }
}

void composeTitleBlock(const Drawing& drawing, std::size_t sheetIndex, const Fields& fromDocument,
                       const TitleTemplate& title, SheetGraphics& g)
{
    std::vector<Prim>& out = g.prims;
    const Margins& m = title.margins;
    const Sheet& sheet = drawing.sheets[sheetIndex];
    rect(out, Pen::Border, m.left, m.bottom, g.size.x - m.right, g.size.y - m.top);
    if (title.zones) {
        composeZones(title, g.size, out);
    }
    const double tx = g.size.x - m.right - title.width, ty = m.bottom;
    for (const TitleCell& c : title.cells) {
        rect(out, c.lineWeight == LineWeight::Thick ? Pen::Border : Pen::Thin, tx + c.x, ty + c.y, tx + c.x + c.w,
             ty + c.y + c.h);
        if (!c.label.empty()) {
            out.push_back(text(c.label, {tx + c.x + 1, ty + c.y + c.h - 1}, c.labelHeight, HAlign::Left, VAlign::Top));
        }
        const double body = c.h - (c.label.empty() ? 0 : c.labelHeight + 1);
        if (c.projectionSymbol) {
            projectionSymbol(sheet.projection, {tx + c.x + c.w / 2, ty + c.y + body / 2},
                             std::min(body * 0.6, c.w * 0.3), out);
            continue;
        }
        if (!c.image.empty()) {
            // The picture scaled to fit 1 mm inside the cell below its label, its aspect kept, aligned as the cell's
            // text would be (and centred up and down).
            constexpr double inset = 1;
            const double bw = c.w - 2 * inset, bh = body - 2 * inset;
            if (bw > 0 && bh > 0 && c.image.width > 0 && c.image.height > 0) {
                const double k = std::min(bw / c.image.width, bh / c.image.height);
                const double iw = c.image.width * k, ih = c.image.height * k;
                const double x0 = c.align == TextAlign::Left     ? tx + c.x + inset
                                  : c.align == TextAlign::Centre ? tx + c.x + (c.w - iw) / 2
                                                                 : tx + c.x + c.w - inset - iw;
                const double y0 = ty + c.y + inset + (bh - ih) / 2;
                Prim p;
                p.kind = Prim::Kind::Image;
                p.pen = Pen::Thin;
                p.pts = {{x0, y0}, {x0 + iw, y0 + ih}};
                p.image = c.image;
                out.push_back(std::move(p));
            }
            continue;
        }
        const std::string s = !c.field.empty() ? fieldText(drawing, sheetIndex, c.field, fromDocument) : c.text;
        if (!s.empty()) {
            const double x = c.align == TextAlign::Left     ? tx + c.x + 2
                             : c.align == TextAlign::Centre ? tx + c.x + c.w / 2
                                                            : tx + c.x + c.w - 2;
            const HAlign h = c.align == TextAlign::Left     ? HAlign::Left
                             : c.align == TextAlign::Centre ? HAlign::Centre
                                                            : HAlign::Right;
            if (c.wrap) {
                // Its lines within the cell, 2 mm in from its sides and 0.5 mm from the top and bottom of its body,
                // centred up and down.
                const WrappedText w = wrapText(s, c.w - 4, body - 1, c.textHeight, c.minTextHeight);
                const double mid = ty + c.y + body / 2;
                const double top = mid + w.blockHeight() / 2;
                for (std::size_t k = 0; k < w.lines.size(); ++k) {
                    const double y = top - w.textHeight / 2 - static_cast<double>(k) * kWrapPitch * w.textHeight;
                    out.push_back(text(w.lines[k], {x, y}, w.textHeight, h, VAlign::Middle));
                }
            } else {
                out.push_back(text(s, {x, ty + c.y + body / 2}, c.textHeight, h, VAlign::Middle));
            }
        }
        if (!c.field.empty()) {
            PlacedTitleCell pc;
            pc.box = boxOf(tx + c.x, ty + c.y, tx + c.x + c.w, ty + c.y + c.h);
            pc.field = c.field;
            g.titleCells.push_back(std::move(pc));
        }
    }
    rect(out, Pen::Border, tx, ty, tx + title.width, ty + title.height);
    if (title.revisions) {
        composeRevisions(drawing, title, g.size, tx, ty, g);
    }
    if (title.notes) {
        composeNotes(drawing, sheetIndex, fromDocument, title, tx, ty, g);
    }
}

// A broken view's centre marks (those whose centre a break took out are left out) and centre lines (their pieces, the
// overshoot past their own ends only).
void composeBrokenCentres(const ViewGeometry& geo, const ViewMap& at, const ViewId& view, std::vector<Prim>& out)
{
    for (const kernel::HlrCentreMark& mk : geo.hlr.marks) {
        if (at.removed(mk.centre)) {
            continue;
        }
        const Vec2 c = at.map(mk.centre);
        const double r = mk.radius * at.scale + kCentreOvershoot;
        out.push_back(line(Pen::Centre, {c.x - r, c.y}, {c.x + r, c.y}, view));
        out.push_back(line(Pen::Centre, {c.x, c.y - r}, {c.x, c.y + r}, view));
    }
    for (const kernel::HlrCentreLine& ax : geo.hlr.axes) {
        for (const auto& [p, q] : at.clip(ax.a, ax.b)) {
            Vec2 a = at.map(p), b = at.map(q);
            const double len = std::hypot(b.x - a.x, b.y - a.y);
            if (len > 0) {
                const Vec2 d{(b.x - a.x) / len * kCentreOvershoot, (b.y - a.y) / len * kCentreOvershoot};
                if (p.x == ax.a.x && p.y == ax.a.y) {
                    a = {a.x - d.x, a.y - d.y};
                }
                if (q.x == ax.b.x && q.y == ax.b.y) {
                    b = {b.x + d.x, b.y + d.y};
                }
            }
            out.push_back(line(Pen::Centre, a, b, view));
        }
    }
}

// The two lines of each of a broken view's breaks, across its lines' box and a little past it: thin, with a zigzag in
// the middle (BreakStyle::Zigzag) or straight.
void breakLines(const ViewMap& at, BreakStyle style, const ViewId& view, Box3& box, std::vector<Prim>& out)
{
    if (box.min.x > box.max.x) {
        return;
    }
    const Box3 lines = box;
    constexpr double kPast = 3, kHalf = 2.5, kZig = 1.5; // mm on the sheet
    for (const ViewMap::Gap& gap : at.gaps()) {
        const bool upright = gap.axis == BreakAxis::X;
        const double lo = (upright ? lines.min.y : lines.min.x) - kPast;
        const double hi = (upright ? lines.max.y : lines.max.x) + kPast;
        const double mid = (lo + hi) / 2;
        for (const double k : {gap.from, gap.to}) {
            // Along the line: s; across it: k (+ the zigzag's offset).
            const auto pt = [&](double across, double along) {
                return upright ? Vec2{across, along} : Vec2{along, across};
            };
            Prim p;
            p.pen = Pen::Thin;
            p.view = view;
            if (style == BreakStyle::Zigzag && hi - lo > 4 * kHalf) {
                p.kind = Prim::Kind::Polyline;
                p.pts = {pt(k, lo),
                         pt(k, mid - kHalf),
                         pt(k + kZig, mid - kHalf / 3),
                         pt(k - kZig, mid + kHalf / 3),
                         pt(k, mid + kHalf),
                         pt(k, hi)};
            } else {
                p.kind = Prim::Kind::Line;
                p.pts = {pt(k, lo), pt(k, hi)};
            }
            for (const Vec2& q : p.pts) {
                grow(box, q);
            }
            out.push_back(std::move(p));
        }
    }
}

} // namespace

ViewMap viewMap(const Sheet& sheet, const View& view, Vec2 anchor, const std::map<ViewId, Vec2>* anchors)
{
    const Vec2 position = alignedPosition(sheet, view, anchors);
    const double scale = viewScale(sheet, view).value();
    if (view.breaks.empty() || !canBreak(view.kind)) {
        return ViewMap(position, anchor, scale);
    }
    return ViewMap(position, anchor, scale, view.breaks, view.breakGap);
}

SheetGraphics composeSheet(const Drawing& drawing, std::size_t sheetIndex, const SheetState& state,
                           const TitleTemplate* titlePtr)
{
    SheetGraphics g;
    g.style = drawing.style;
    if (sheetIndex >= drawing.sheets.size()) {
        return g;
    }
    const Sheet& sheet = drawing.sheets[sheetIndex];
    const TitleTemplate& title = titlePtr != nullptr ? *titlePtr : titleTemplateOf(drawing, sheetIndex);
    g.size = sheetSizeMm(sheet);
    std::vector<Prim>& out = g.prims;

    // Border, zones and title block.
    composeTitleBlock(drawing, sheetIndex, state.fromDocument, title, g);

    auto frames = viewFrames(sheet);
    // The placement of each view (an aligned view's position from its own and its parent's anchors).
    const std::map<ViewId, Vec2> anchors = viewAnchors(state);
    std::map<ViewId, ViewMap> placed;
    for (const View& v : sheet.views) {
        const auto it = state.geometry.find(v.id);
        placed[v.id] =
            viewMap(sheet, v, it != state.geometry.end() && it->second ? it->second->anchor : Vec2{}, &anchors);
    }

    for (const View& v : sheet.views) {
        const ViewMap& at = placed[v.id];
        PlacedView pv;
        pv.id = v.id;
        pv.name = v.name;
        pv.scale = at.scale;
        pv.position = at.position;
        pv.anchor = at.anchor;
        pv.map = at;
        pv.box = emptyBox();
        pv.stale = state.stale.count(v.id) != 0;
        if (auto e = state.errors.find(v.id); e != state.errors.end()) {
            pv.error = e->second;
        }
        if (auto e = state.brokenRefs.find(v.id); e != state.brokenRefs.end()) {
            pv.brokenRef = e->second;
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
            if (v.showCentreLines && at.broken()) {
                composeBrokenCentres(*geo, at, v.id, out);
            } else if (v.showCentreLines) {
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
                if (at.broken()) {
                    for (const auto& [p, q] : at.clip(a, b)) {
                        out.push_back(line(Pen::Hatch, at.map(p), at.map(q), v.id));
                    }
                    continue;
                }
                out.push_back(line(Pen::Hatch, at.map(a), at.map(b), v.id));
            }
            if (at.broken()) {
                breakLines(at, v.breakStyle, v.id, pv.box, out);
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

    // What a section, detail or auxiliary view marks on its parent: the cutting line with arrows and letters, the
    // detail circle, the arrow looking square to the auxiliary view's edge and its letter.
    for (const View& v : sheet.views) {
        if (!hasLetter(v.kind) || !v.parent) {
            continue;
        }
        const View* parent = findView(sheet, *v.parent);
        if (parent == nullptr || state.geometry.count(parent->id) == 0 || !state.geometry.at(parent->id)) {
            continue;
        }
        const ViewMap& pa = placed[parent->id];
        if (v.kind == ViewKind::Auxiliary) {
            // Beside the middle of the edge, on the side the view looks from, pointing the way it looks.
            const Vec2 n = auxiliaryLook(v.edgeA, v.edgeB, v.flip);
            if (n.x == 0 && n.y == 0) {
                continue;
            }
            const Vec2 mid = pa.map({(v.edgeA.x + v.edgeB.x) / 2, (v.edgeA.y + v.edgeB.y) / 2});
            const Vec2 tip{mid.x + n.x * 4, mid.y + n.y * 4};
            const Vec2 tail{mid.x + n.x * 14, mid.y + n.y * 14};
            out.push_back(line(Pen::Thin, tail, tip, parent->id));
            arrow(out, tip, {-n.x, -n.y}, parent->id);
            out.push_back(text(v.label, {tail.x + n.x * 3, tail.y + n.y * 3}, kLabelHeight, HAlign::Centre,
                               VAlign::Middle, parent->id));
            continue;
        }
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
