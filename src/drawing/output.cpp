// Writing a drawing sheet as DXF (output.h).
#include <ray_drawing/output.h>

#include <ray_sketch/dxf_writer.h>

#include <cmath>
#include <cstdio>
#include <map>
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

std::string dxfDimStyleName(const DimStyle& s)
{
    return s.standard == DimStandard::Asme ? "RAYCAD-ASME" : "RAYCAD-ISO";
}

namespace {

sketch::DxfDimStyle dimStyleOf(const DimStyle& s, UnitSystem units)
{
    sketch::DxfDimStyle d;
    d.name = dxfDimStyleName(s);
    d.textHeight = s.textHeight;
    d.arrowSize = s.arrowLength;
    d.extension = s.extensionOvershoot;
    d.offset = s.extensionGap;
    d.gap = s.placement == TextPlacement::Above ? 0.3 * s.textHeight : 1.0; // as annotate.cpp's dimLine
    d.baselineSpacing = s.baselineSpacing;
    d.tickSize = s.arrow == ArrowStyle::Oblique ? s.arrowLength / 2 : 0;
    d.toleranceScale = 0.7; // annotate.cpp's valueBlock: tolerances 0.7 of the text height
    d.decimals = s.decimals;
    d.angleDecimals = s.angleDecimals;
    const bool inchZeros = s.standard == DimStandard::Asme && units == UnitSystem::Inch; // annotations.cpp's rule
    d.zeros = inchZeros ? 4 : 8;
    d.angleZeros = 2;
    d.textAbove = s.placement == TextPlacement::Above ? 1 : 0;
    d.horizontalInside = d.horizontalOutside = s.unidirectional;
    d.linearUnits = 2;
    return d;
}

sketch::DxfDimension dimensionOf(const DimEntity& e, const std::string& style)
{
    using T = sketch::DxfDimension::Type;
    using O = sketch::DxfDimOverride;
    sketch::DxfDimension d;
    switch (e.type) {
    case DimEntity::Type::Rotated:
        d.type = T::Rotated;
        break;
    case DimEntity::Type::Aligned:
        d.type = T::Aligned;
        break;
    case DimEntity::Type::Angular:
        d.type = T::Angular;
        break;
    case DimEntity::Type::Diameter:
        d.type = T::Diameter;
        break;
    case DimEntity::Type::Radius:
        d.type = T::Radius;
        break;
    case DimEntity::Type::Ordinate:
        d.type = T::Ordinate;
        break;
    }
    d.ordinateX = e.ordinateX;
    d.p10 = e.p10;
    d.p11 = e.p11;
    d.p13 = e.p13;
    d.p14 = e.p14;
    d.p15 = e.p15;
    d.p16 = e.p16;
    d.rotationDeg = degrees(e.rotation);
    d.leader = e.leader;
    d.angular = e.type == DimEntity::Type::Angular;
    d.measurement = e.value;
    d.text = dxfText(e.text);
    d.style = style;
    if (!d.angular && std::abs(e.lengthFactor - 1) > 1e-12) {
        d.overrides.push_back({O::Kind::Real, 144, e.lengthFactor}); // DIMLFAC
    }
    if (e.decimals) {
        d.overrides.push_back({O::Kind::Integer, d.angular ? 179 : 271, static_cast<double>(*e.decimals)});
    }
    const Tolerance& t = e.tolerance;
    if (t.kind == Tolerance::Kind::Symmetric || t.kind == Tolerance::Kind::Deviation ||
        t.kind == Tolerance::Kind::Limits) {
        const bool symmetric = t.kind == Tolerance::Kind::Symmetric;
        d.overrides.push_back({O::Kind::Integer, t.kind == Tolerance::Kind::Limits ? 72 : 71, 1}); // DIMLIM, DIMTOL
        d.overrides.push_back({O::Kind::Length, 47, symmetric ? std::abs(t.upper) : t.upper});     // DIMTP
        d.overrides.push_back({O::Kind::Length, 48, symmetric ? std::abs(t.upper) : -t.lower});    // DIMTM
        if (const std::optional<int> td = t.decimals ? t.decimals : e.decimals) {
            d.overrides.push_back({O::Kind::Integer, 272, static_cast<double>(*td)}); // DIMTDEC
        }
    }
    return d;
}

// Which of `files` holds the picture (-1 none).
int imageIndex(const std::vector<DxfImageFile>& files, const RasterImage& image)
{
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (files[i].bytes == image.bytes || *files[i].bytes == *image.bytes) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

} // namespace

std::vector<DxfImageFile> sheetDxfImages(const SheetGraphics& g, const DxfOptions& options)
{
    std::vector<DxfImageFile> out;
    for (const Prim& p : g.prims) {
        if (p.kind != Prim::Kind::Image || p.image.empty() || imageIndex(out, p.image) >= 0) {
            continue;
        }
        DxfImageFile f;
        f.name = (options.imageStem.empty() ? std::string() : options.imageStem + "-") + "image" +
                 std::to_string(out.size() + 1) + "." + rasterImageExtension(p.image.format);
        f.bytes = p.image.bytes;
        out.push_back(std::move(f));
    }
    return out;
}

std::string sheetDxf(const SheetGraphics& g, UnitSystem units, const DxfOptions& options)
{
    const std::vector<DxfImageFile> images = sheetDxfImages(g, options);
    sketch::DxfWriter w(units == UnitSystem::Inch ? 1 / 25.4 : 1.0);
    w.addLineType({"HIDDEN", "Hidden __ __ __", dashPatternMm(Dash::Dashed)});
    w.addLineType({"CENTER", "Center ____ _ ____ _", dashPatternMm(Dash::Chain)});
    for (const Pen pen : kAllPens) {
        w.addLayer({penLayer(pen), aciColour(pen), lineTypeOf(penDash(pen)),
                    static_cast<int>(std::lround(penWidthMm(pen) * 100))});
    }
    // The dimensions as DIMENSION entities: each one's prims, in the order they come.
    std::map<std::pair<AnnotationId, std::int32_t>, std::vector<std::size_t>> groups;
    std::map<AnnotationId, const PlacedAnnotation*> placed;
    if (options.dimensions == DxfDimensionForm::Entities) {
        for (const PlacedAnnotation& a : g.annotations) {
            if (!a.dimensions.empty()) {
                placed.emplace(a.id, &a);
            }
        }
        for (std::size_t i = 0; i < g.prims.size(); ++i) {
            const Prim& p = g.prims[i];
            if (!p.annotation || p.dimension < 0) {
                continue;
            }
            const auto a = placed.find(*p.annotation);
            if (a != placed.end() && static_cast<std::size_t>(p.dimension) < a->second->dimensions.size()) {
                groups[{*p.annotation, p.dimension}].push_back(i);
            }
        }
        if (!placed.empty()) {
            w.addDimStyle(dimStyleOf(g.style, units));
        }
    }
    const std::string style = dxfDimStyleName(g.style);
    const auto write = [&](const Prim& p) {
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
        case Prim::Kind::Image: {
            const int file = p.image.empty() || p.pts.size() < 2 ? -1 : imageIndex(images, p.image);
            if (file >= 0) {
                const std::string& name = images[static_cast<std::size_t>(file)].name;
                // The dictionary's name for it: the file's name without its extension.
                w.image(p.pts[0], p.pts[1], p.image.width, p.image.height, name, name.substr(0, name.rfind('.')),
                        layer);
            }
            break;
        }
        }
    };
    for (std::size_t i = 0; i < g.prims.size(); ++i) {
        const Prim& p = g.prims[i];
        if (groups.empty() || !p.annotation || p.dimension < 0) {
            write(p);
            continue;
        }
        const auto group = groups.find({*p.annotation, p.dimension});
        if (group == groups.end()) {
            write(p);
            continue;
        }
        if (group->second.front() != i) {
            continue; // written with the dimension's first prim
        }
        w.beginDimension();
        for (const std::size_t k : group->second) {
            write(g.prims[k]);
        }
        const DimEntity& e = placed.at(*p.annotation)->dimensions[static_cast<std::size_t>(p.dimension)];
        w.dimension(dimensionOf(e, style), penLayer(Pen::Dimension));
    }
    return w.document(units, "RayCAD drawing sheet");
}

Status exportSheetDxf(const std::string& path, const SheetGraphics& g, UnitSystem units, const DxfOptions& options,
                      std::vector<std::string>* imagesWritten)
{
    DxfOptions o = options;
    // The folder and the file's name without ".dxf" (either slash: a Windows path or a UTF-8 one).
    const std::size_t slash = path.find_last_of("/\\");
    const std::string folder = slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
    if (o.imageStem.empty()) {
        std::string stem = slash == std::string::npos ? path : path.substr(slash + 1);
        if (stem.size() > 4) {
            std::string ext = stem.substr(stem.size() - 4);
            for (char& c : ext) {
                c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
            }
            if (ext == ".dxf") {
                stem.resize(stem.size() - 4);
            }
        }
        o.imageStem = stem;
    }
    for (const DxfImageFile& f : sheetDxfImages(g, o)) {
        if (Status st = sketch::writeTextFile(folder + f.name, *f.bytes, "image"); !st) {
            return st;
        }
        if (imagesWritten != nullptr) {
            imagesWritten->push_back(f.name);
        }
    }
    return sketch::writeTextFile(path, sheetDxf(g, units, o), "DXF");
}

} // namespace ray::drawing
