// The R2000 ASCII DXF writer behind sketch::exportDxf (dxf.h, dxf_write.cpp), opened as a seam for 2D drawings
// (src/drawing), which write their sheets with it: layers with colours, line types and line weights, and the entities
// a drawing needs (LINE, ARC, CIRCLE, LWPOLYLINE, SOLID, TEXT) besides the sketch's (POINT, SPLINE). Not one of the
// contract headers in include/ray.
//
// A sketch export with only layer "0" (and CONSTRUCTION) and no line types of its own is written byte for byte as
// before this seam existed.
#pragma once

#include <ray/core.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ray::sketch {

// A dash pattern in drawing units: dashes positive, gaps negative, dots 0 (DXF LTYPE elements, code 49).
struct DxfLineType {
    std::string name;        // "HIDDEN"
    std::string description; // "Hidden __ __ __"
    std::vector<double> pattern;
};
struct DxfLayer {
    std::string name;
    int colour = 7;                      // ACI colour number
    std::string lineType = "Continuous"; // "Continuous" or the name of an added line type
    int lineWeight = -3;                 // 1/100 mm (25 = 0.25 mm); -3 default
};

class DxfWriter {
public:
    // `scale` multiplies every coordinate and length written (e.g. 1/25.4 for inch output of mm geometry).
    explicit DxfWriter(double scale = 1);
    ~DxfWriter();
    DxfWriter(const DxfWriter&) = delete;
    DxfWriter& operator=(const DxfWriter&) = delete;

    // Layer "0" is always there; add the others before the entities that use them. An unknown layer name in an
    // entity is written as given (a reader makes the layer).
    void addLineType(DxfLineType);
    void addLayer(DxfLayer);

    void line(Vec2 a, Vec2 b, std::string_view layer);
    // Counter-clockwise from startDeg to endDeg.
    void arc(Vec2 centre, double radius, double startDeg, double endDeg, std::string_view layer);
    void circle(Vec2 centre, double radius, std::string_view layer);
    // A whole ellipse: centre, the end of the major semi-axis, the minor semi-axis length.
    // A whole ellipse; with t0 and t1, the part from eccentric angle t0 to t1 counter-clockwise (an elliptical arc).
    void ellipse(Vec2 centre, Vec2 majorEnd, double minor, std::string_view layer, double t0 = 0,
                 double t1 = 2 * 3.14159265358979323846);
    void point(Vec2 p, std::string_view layer);
    void spline(std::vector<Vec2> poles, int degree, bool closed, std::string_view layer);
    void polyline(const std::vector<Vec2>& pts, bool closed, std::string_view layer);
    // A filled triangle or quadrilateral (SOLID; for three corners the third is repeated).
    void solid(const std::vector<Vec2>& corners, std::string_view layer);
    // hAlign 0 left, 1 centre, 2 right; vAlign 0 baseline, 1 bottom, 2 middle, 3 top. `height` and `at` are scaled.
    void text(Vec2 at, double height, double angleDeg, std::string_view text, int hAlign, int vAlign,
              std::string_view layer);

    // The whole file. `comment` is the first line's 999 comment.
    std::string document(UnitSystem units, std::string_view comment);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Writes `text` to `utf8Path` (binary, replacing the file). IoError naming the path when it cannot.
Status writeTextFile(const std::string& utf8Path, std::string_view text, std::string_view what);

} // namespace ray::sketch
