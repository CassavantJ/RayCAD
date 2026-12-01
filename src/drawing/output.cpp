// Writing a drawing sheet as DXF (output.h).
#include <ray_drawing/output.h>

#include <ray_sketch/dxf_writer.h>

#include <cmath>
#include <cstdio>
#include <numbers>

namespace ray::drawing {
namespace {

constexpr double kPi = std::numbers::pi;

int aciColour(Pen pen)
{
    switch (pen) {
    case Pen::Hidden:
        return 5;
    case Pen::Tangent:
    case Pen::Hatch:
        return 8;
    case Pen::Centre:
    case Pen::Cutting:
        return 1;
    case Pen::Thin:
        return 3;
    case Pen::Dimension:
        return 4;
    case Pen::Broken:
        return 6;
    default:
        return 7;
    }
}

const char* lineTypeOf(Dash dash)
{
    switch (dash) {
    case Dash::Dashed:
        return "HIDDEN";
    case Dash::Chain:
        return "CENTER";
    case Dash::Solid:
        return "Continuous";
    }
    return "Continuous";
}

double degrees(double radians)
{
    double d = radians * 180 / kPi;
    const double quarter = std::round(d / 90) * 90;
    if (std::abs(d - quarter) < 1e-10) {
        d = quarter;
    }
    while (d < 0) {
        d += 360;
    }
    while (d >= 360) {
        d -= 360;
    }
    return d;
}

} // namespace

std::vector<double> dashPatternMm(Dash dash)
{
    switch (dash) {
    case Dash::Dashed:
        return {3, -1.5};
    case Dash::Chain:
        return {12, -3, 2, -3};
    case Dash::Solid:
        return {};
    }
    return {};
}

std::string dxfText(const std::string& s)
{
    std::string out;
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        std::uint32_t cp = c;
        std::size_t len = 1;
        if (c >= 0xF0 && i + 3 < s.size()) {
            cp = ((c & 0x07u) << 18) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 12) |
                 ((static_cast<unsigned char>(s[i + 2]) & 0x3Fu) << 6) | (static_cast<unsigned char>(s[i + 3]) & 0x3Fu);
            len = 4;
        } else if (c >= 0xE0 && i + 2 < s.size()) {
            cp = ((c & 0x0Fu) << 12) | ((static_cast<unsigned char>(s[i + 1]) & 0x3Fu) << 6) |
                 (static_cast<unsigned char>(s[i + 2]) & 0x3Fu);
            len = 3;
        } else if (c >= 0xC0 && i + 1 < s.size()) {
            cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3Fu);
            len = 2;
        }
        i += len;
        if (cp == 0xD8 || cp == 0xF8 || cp == 0x2300) { // Ø, ø, the diameter sign
            out += "%%c";
        } else if (cp == 0xB0) {
            out += "%%d";
        } else if (cp == 0xB1) {
            out += "%%p";
        } else if (cp < 0x20) {
            out += ' ';
        } else if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "\\U+%04X", static_cast<unsigned>(cp));
            out += buf;
        }
    }
    return out;
}

std::string sheetDxf(const SheetGraphics& g, UnitSystem units)
{
    sketch::DxfWriter w(units == UnitSystem::Inch ? 1 / 25.4 : 1.0);
    w.addLineType({"HIDDEN", "Hidden __ __ __", dashPatternMm(Dash::Dashed)});
    w.addLineType({"CENTER", "Center ____ _ ____ _", dashPatternMm(Dash::Chain)});
    for (const Pen pen : kAllPens) {
        w.addLayer({penLayer(pen), aciColour(pen), lineTypeOf(penDash(pen)),
                    static_cast<int>(std::lround(penWidthMm(pen) * 100))});
    }
    for (const Prim& p : g.prims) {
        const char* layer = penLayer(p.pen);
        switch (p.kind) {
        case Prim::Kind::Line:
            if (p.pts.size() >= 2) {
                w.line(p.pts[0], p.pts[1], layer);
            }
            break;
        case Prim::Kind::Arc:
            if (p.sweep >= 2 * kPi - 1e-12) {
                w.circle(p.centre, p.radius, layer);
            } else {
                w.arc(p.centre, p.radius, degrees(p.start), degrees(p.start + p.sweep), layer);
            }
            break;
        case Prim::Kind::Polyline: {
            const bool closed =
                p.pts.size() > 2 && p.pts.front().x == p.pts.back().x && p.pts.front().y == p.pts.back().y;
            std::vector<Vec2> pts = p.pts;
            if (closed) {
                pts.pop_back();
            }
            w.polyline(pts, closed, layer);
            break;
        }
        case Prim::Kind::Fill:
            w.solid(p.pts, layer);
            break;
        case Prim::Kind::Text: {
            const int h = p.halign == HAlign::Left ? 0 : p.halign == HAlign::Centre ? 1 : 2;
            const int v = p.valign == VAlign::Bottom ? 1 : p.valign == VAlign::Middle ? 2 : 3;
            w.text(p.pts.empty() ? Vec2{} : p.pts[0], p.height, degrees(p.angle), dxfText(p.text), h, v, layer);
            break;
        }
        }
    }
    return w.document(units, "RayCAD drawing sheet");
}

Status exportSheetDxf(const std::string& path, const SheetGraphics& g, UnitSystem units)
{
    return sketch::writeTextFile(path, sheetDxf(g, units), "DXF");
}

} // namespace ray::drawing
