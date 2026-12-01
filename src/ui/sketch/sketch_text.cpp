#include "sketch_text.h"

#include <QtGui/QFont>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPainterPath>

#include <cmath>

namespace ray::ui::sketchui {

namespace {

// The glyphs are laid out at this pixel size and scaled to mm: large enough that rounding inside the font engine does
// not show.
constexpr int kLayoutPixels = 1000;

QFont layoutFont(const QString& family)
{
    QFont font(family.isEmpty() ? defaultTextFamily() : family);
    font.setPixelSize(kLayoutPixels);
    font.setHintingPreference(QFont::PreferNoHinting); // the true outline, not one fitted to a pixel grid
    font.setStyleStrategy(QFont::PreferOutline);
    font.setKerning(true);
    return font;
}

} // namespace

QString defaultTextFamily()
{
    return QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
}

TextOutline textOutline(const QString& text, const QString& family, double capHeightMm)
{
    TextOutline out;
    if (text.trimmed().isEmpty() || !(capHeightMm > 0) || !std::isfinite(capHeightMm))
        return out;
    const QFont font = layoutFont(family);
    // The scale from the height of a capital H (cap height), the size text is usually given by on a drawing.
    QPainterPath h;
    h.addText(0, 0, font, QStringLiteral("H"));
    double capPx = -h.boundingRect().top();
    if (!(capPx > 0))
        capPx = QFontMetricsF(font).ascent() * 0.7;
    if (!(capPx > 0))
        return out;
    const double scale = capHeightMm / capPx;
    QPainterPath path;
    path.addText(0, 0, font, text);
    const double eps = kLayoutPixels * 1e-7;
    const auto same = [eps](Vec2 a, Vec2 b) {
        return std::abs(a.x - b.x) <= eps && std::abs(a.y - b.y) <= eps;
    };
    // Qt's y points down: flip it.
    const auto at = [&](int i) {
        const QPainterPath::Element e = path.elementAt(i);
        return Vec2{e.x, -e.y};
    };
    std::vector<TextOutline::Segment> contour;
    Vec2 first{}, cur{};
    const auto close = [&] {
        if (!contour.empty() && !same(cur, first)) {
            TextOutline::Segment s;
            s.p[0] = cur;
            s.p[1] = first;
            contour.push_back(s);
        }
        if (contour.size() >= 2) {
            // The last end is the first start exactly (they become one point).
            TextOutline::Segment& last = contour.back();
            (last.cubic ? last.p[3] : last.p[1]) = first;
            for (TextOutline::Segment& s : contour) {
                for (Vec2& p : s.p)
                    p = mul(p, scale);
            }
            out.contours.push_back(std::move(contour));
        }
        contour.clear();
    };
    const int n = path.elementCount();
    for (int i = 0; i < n; ++i) {
        const QPainterPath::Element e = path.elementAt(i);
        const Vec2 p = at(i);
        if (e.isMoveTo()) {
            close();
            first = cur = p;
        } else if (e.isLineTo()) {
            if (same(p, cur))
                continue;
            TextOutline::Segment s;
            s.p[0] = cur;
            s.p[1] = p;
            contour.push_back(s);
            cur = p;
        } else if (e.isCurveTo() && i + 2 < n) {
            TextOutline::Segment s;
            s.cubic = true;
            s.p[0] = cur;
            s.p[1] = p;
            s.p[2] = at(i + 1);
            s.p[3] = at(i + 2);
            i += 2;
            if (same(s.p[0], s.p[3]) && same(s.p[0], s.p[1]) && same(s.p[0], s.p[2]))
                continue; // a point
            if (same(s.p[0], s.p[3])) {
                // A closed loop in one piece would be a spline from a point to itself: two halves instead.
                const auto mid = [](Vec2 a, Vec2 b) {
                    return mul(add(a, b), 0.5);
                };
                const Vec2 a = mid(s.p[0], s.p[1]), b = mid(s.p[1], s.p[2]), c = mid(s.p[2], s.p[3]);
                const Vec2 ab = mid(a, b), bc = mid(b, c), m = mid(ab, bc);
                TextOutline::Segment l = s, r = s;
                l.p[1] = a;
                l.p[2] = ab;
                l.p[3] = m;
                r.p[0] = m;
                r.p[1] = bc;
                r.p[2] = c;
                contour.push_back(l);
                contour.push_back(r);
            } else {
                contour.push_back(s);
            }
            cur = s.p[3];
        }
    }
    close();
    return out;
}

std::vector<std::vector<Vec2>> outlinePolylines(const TextOutline& outline)
{
    std::vector<std::vector<Vec2>> out;
    for (const auto& contour : outline.contours) {
        std::vector<Vec2> poly;
        if (!contour.empty())
            poly.push_back(contour.front().start());
        for (const TextOutline::Segment& s : contour) {
            if (!s.cubic) {
                poly.push_back(s.p[1]);
                continue;
            }
            constexpr int steps = 8;
            for (int k = 1; k <= steps; ++k) {
                const double t = static_cast<double>(k) / steps, u = 1 - t;
                const double w0 = u * u * u, w1 = 3 * u * u * t, w2 = 3 * u * t * t, w3 = t * t * t;
                poly.push_back({w0 * s.p[0].x + w1 * s.p[1].x + w2 * s.p[2].x + w3 * s.p[3].x,
                                w0 * s.p[0].y + w1 * s.p[1].y + w2 * s.p[2].y + w3 * s.p[3].y});
            }
        }
        out.push_back(std::move(poly));
    }
    return out;
}

Batch textBatch(const TextOutline& outline, Vec2 at, bool construction)
{
    Batch b;
    const auto point = [&](Vec2 p, bool cons) {
        const SketchEntId id{Uuid::generate()};
        b.entities.push_back(sketch::Entity{id, sketch::Point{add(at, p)}, cons});
        return id;
    };
    for (const auto& contour : outline.contours) {
        const SketchEntId first = point(contour.front().start(), false);
        SketchEntId cur = first;
        for (std::size_t i = 0; i < contour.size(); ++i) {
            const TextOutline::Segment& s = contour[i];
            const SketchEntId end = i + 1 == contour.size() ? first : point(s.end(), false);
            sketch::Entity e;
            e.id = SketchEntId{Uuid::generate()};
            e.construction = construction;
            if (s.cubic) {
                // Clamped, degree 3, 4 control points: exactly this Bezier piece.
                e.geom = sketch::Spline{{cur, point(s.p[1], true), point(s.p[2], true), end}, 3, false};
            } else {
                e.geom = sketch::Line{cur, end};
            }
            b.entities.push_back(std::move(e));
            cur = end;
        }
    }
    return b;
}

} // namespace ray::ui::sketchui
