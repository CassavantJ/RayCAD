// The R2000 ASCII DXF writer behind sketch::exportDxf (dxf.h, dxf_write.cpp), opened as a seam for 2D drawings
// (src/drawing), which write their sheets with it: layers with colours, line types and line weights, and the entities
// a drawing needs (LINE, ARC, CIRCLE, LWPOLYLINE, SOLID, TEXT) besides the sketch's (POINT, SPLINE), and dimensions:
// DIMENSION entities with their anonymous blocks and dimension styles (DIMSTYLE). Not one of the contract headers in
// include/ray. The layout of DIMENSION, DIMSTYLE, BLOCK_RECORD and the XDATA of style overrides follows the public DXF
// reference (R2000).
//
// A sketch export with only layer "0" (and CONSTRUCTION) and no line types of its own is written byte for byte as
// before this seam existed; so is any file without a dimension style or a dimension.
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

// A dimension style (a DIMSTYLE table record; the group codes of the public DXF reference in brackets). Lengths are in
// the writer's input units (mm): the writer scales them. Written only when added: a file without one has the Standard
// style alone, as before.
struct DxfDimStyle {
    std::string name;
    double textHeight = 2.5;       // DIMTXT (140)
    double arrowSize = 2.5;        // DIMASZ (41)
    double extension = 1.25;       // DIMEXE (44): past the dimension line
    double offset = 0.625;         // DIMEXO (42): from the origin
    double gap = 0.625;            // DIMGAP (147): around the text
    double baselineSpacing = 3.75; // DIMDLI (43)
    double tickSize = 0;           // DIMTSZ (142): oblique ticks instead of arrowheads when not 0
    double toleranceScale = 1;     // DIMTFAC (146): tolerance text height over DIMTXT
    int decimals = 4;              // DIMDEC (271), DIMTDEC (272)
    int angleDecimals = 0;         // DIMADEC (179)
    int zeros = 0;                 // DIMZIN (78), DIMTZIN (284): 4 no leading zero, 8 no trailing zeros
    int angleZeros = 0;            // DIMAZIN (79): 1 no leading zero, 2 no trailing zeros
    int textAbove = 0;             // DIMTAD (77): 0 in the line, 1 above it
    bool horizontalInside = true, horizontalOutside = true; // DIMTIH (73), DIMTOH (74)
    int linearUnits = 2;                                    // DIMLUNIT (277): 2 decimal
};

// A dimension style override of one DIMENSION (XDATA "ACAD" {DSTYLE}): the DIMSTYLE group code and its value; a
// length is scaled like the coordinates.
struct DxfDimOverride {
    enum class Kind : std::uint8_t { Integer, Real, Length } kind = Kind::Real;
    int code = 0;
    double value = 0;
};

// A DIMENSION entity (the public DXF reference's layout per type): its definition points (input units, scaled), its
// anonymous block (the entities written between beginDimension() and dimension()), the measurement (code 42: a length
// in input units, scaled; an angle in radians, not scaled), the text override (code 1, written when not empty, already
// in DXF text codes), the style (code 3) and overrides.
struct DxfDimension {
    enum class Type : std::uint8_t { Rotated = 0, Aligned = 1, Angular = 2, Diameter = 3, Radius = 4, Ordinate = 6 };
    Type type = Type::Rotated;
    bool ordinateX = false;
    Vec2 p10{}, p11{}, p13{}, p14{}, p15{}, p16{};
    double rotationDeg = 0; // Rotated: code 50
    double leader = 0;      // Diameter, Radius: code 40
    double measurement = 0;
    bool angular = false; // the measurement is an angle (radians)
    std::string text;
    std::string style = "Standard";
    std::vector<DxfDimOverride> overrides;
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
    // The whole ellipse, or the part from parameter t0 to t1 (eccentric angles, counter-clockwise).
    void ellipse(Vec2 centre, Vec2 majorEnd, double minor, std::string_view layer, double t0 = 0.0,
                 double t1 = 6.283185307179586476925286766559);
    void point(Vec2 p, std::string_view layer);
    void spline(std::vector<Vec2> poles, int degree, bool closed, std::string_view layer);
    void polyline(const std::vector<Vec2>& pts, bool closed, std::string_view layer);
    // A filled triangle or quadrilateral (SOLID; for three corners the third is repeated).
    void solid(const std::vector<Vec2>& corners, std::string_view layer);
    // hAlign 0 left, 1 centre, 2 right; vAlign 0 baseline, 1 bottom, 2 middle, 3 top. `height` and `at` are scaled.
    void text(Vec2 at, double height, double angleDeg, std::string_view text, int hAlign, int vAlign,
              std::string_view layer);
    // A raster picture (the public DXF reference's IMAGE entity) filling the rectangle from `lowerLeft` to `upperRight`
    // (scaled), `pixelsX` x `pixelsY` pixels, shown from the file `file` (as written in the IMAGEDEF: a name beside the
    // DXF is found in the drawing's folder). Each file has one IMAGEDEF object, kept in the named object dictionary's
    // ACAD_IMAGE_DICT under `name` (the first given for that file); each IMAGE has its IMAGEDEF_REACTOR; the file gets
    // the RASTERVARIABLES object (ACAD_IMAGE_VARS) and the CLASSES section the four classes they need (IMAGE,
    // IMAGEDEF, IMAGEDEF_REACTOR, RASTERVARIABLES). A file without images is written as before.
    void image(Vec2 lowerLeft, Vec2 upperRight, int pixelsX, int pixelsY, std::string_view file, std::string_view name,
               std::string_view layer);

    // Dimensions. addDimStyle before the dimensions that name it (the header's $DIMSTYLE is the first added).
    // beginDimension() opens the next anonymous block ("*D1", "*D2", ...; a BLOCK_RECORD and a BLOCK in the BLOCKS
    // section): entities written until dimension() go into it. dimension() closes it and writes the DIMENSION entity
    // that draws it (group 2 the block, 70 its type with 32, the block drawn by this dimension only, and 128, the text
    // where it is put; 64 for an ordinate measuring x), on `layer`. Calling dimension() without beginDimension() gives
    // it an empty block.
    void addDimStyle(DxfDimStyle);
    void beginDimension();
    void dimension(const DxfDimension&, std::string_view layer);

    // The whole file. `comment` is the first line's 999 comment.
    std::string document(UnitSystem units, std::string_view comment);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Writes `text` to `utf8Path` (binary, replacing the file). IoError naming the path when it cannot.
Status writeTextFile(const std::string& utf8Path, std::string_view text, std::string_view what);

} // namespace ray::sketch
