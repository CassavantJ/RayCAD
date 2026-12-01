// Dimensions and annotations on a drawing sheet (feature-gaps.md 2.4): what a resolved annotation is (its references
// seen in its view, its measured values, a hole's size), how values and tolerances are written per the dimension style
// (ISO 129 / ASME Y14.5 conventions from general knowledge), and how values are measured from the references. The
// model is model.h (Annotation, DimStyle); src/api resolves references against the build (ray_api/drawing.h
// resolveAnnotations); sheet.h draws them (composeSheet, from SheetState::annotations).
//
// Measuring: every value comes from the references' exact model geometry (kernel::curveInfo, vertexPoint) projected
// into the view's frame (x = p . right, y = p . up), never from the drawn lines; a diameter or radius is the circle's
// own radius. A reference that does not resolve Exact (or as a repair the user confirmed) makes the annotation Broken:
// it is drawn with "?" for its value, in Pen::Broken, never with a number measured from something else (PLAN.md 3.3).
#pragma once

#include <ray_drawing/model.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ray::drawing {

enum class AnnotationStatus : std::uint8_t {
    Ok,
    Broken,  // a reference did not resolve, or the geometry cannot be measured so: `reason` says why
    Pending, // not resolved yet (no build, or the view has no lines yet): not drawn
};

// One reference as seen in its view: view coordinates (model mm in the view's frame), like the view's lines.
struct RefGeom {
    enum class Kind : std::uint8_t {
        None,   // not resolved
        Point,  // a vertex, or an edge's start, end, midpoint or centre: `p`
        Line,   // a whole line edge from `a` to `b`
        Circle, // a whole circle or arc edge: `centre`, `radius` (the model radius); `a`, `b` an arc's ends
        Curve,  // a whole edge of another kind: `pts` from its start to its end
        Free,   // a free point: `p` is sheet mm from the view's position
    } kind = Kind::None;
    Vec2 p{};
    Vec2 a{}, b{};
    Vec2 centre{};
    double radius = 0;
    bool endOn = true;     // Circle: its axis along the view direction, so it is seen as a circle
    bool whole = true;     // Circle: a whole circle (not an arc)
    Vec2 major{1, 0};      // Circle not end on: the direction of its diameter in the view (the ellipse's major axis)
    std::vector<Vec2> pts; // the edge as seen, as points (Line: a, b; Circle and Curve: sampled), for leaders
};

// A hole's size as its callout writes it, from the hole feature that made the referenced edge. Lengths in mm.
struct HoleSpec {
    enum class Kind : std::uint8_t { Simple, Tapped, Counterbore, Countersink, CounterboreTapped, CountersinkTapped };
    Kind kind = Kind::Simple;
    double diameter = 0; // drilled (a tapped hole: the tap drill)
    bool through = false;
    double depth = 0; // blind: of the full diameter
    double counterboreDiameter = 0, counterboreDepth = 0;
    double countersinkDiameter = 0, countersinkAngle = 0; // radians, included
    std::string thread;                                   // "M8x1.25", "1/4-20 UNC"
    std::string threadClass;                              // "6H", "2B"; empty for none
    std::optional<double> threadDepth;                    // none: the whole hole
    bool inchThread = false;                              // a thread given in threads per inch ("1/4-20 UNC-2B")
    int count = 1;                                        // holes the feature makes (all its positions in the model)
};

struct ResolvedAnnotation {
    AnnotationStatus status = AnnotationStatus::Pending;
    std::string reason;        // Broken: why, in words ("The edge is gone (Broken): ...")
    std::vector<RefGeom> refs; // parallel to Annotation::refs; None where a reference did not resolve
    // Linear: one value (a set: one per dimension, refs[0] to refs[i] or refs[i-1] to refs[i]); Diameter, Radius: one
    // (mm); Angular: one (radians, in the sector the text is in); Ordinate: one per reference, the origin's 0 first.
    std::vector<double> values;
    std::optional<HoleSpec> hole;  // HoleCallout
    std::vector<std::string> text; // the text as written (annotationText), one string per line or per value
};
using ResolvedAnnotations = std::map<AnnotationId, ResolvedAnnotation>;

// ---------- Writing values ----------
// A number with `decimals` places: trailing zeros removed unless `trailingZeros`, "0.5" or ".5" by `leadingZero`; never
// "-0".
std::string formatNumber(double value, int decimals, bool leadingZero, bool trailingZeros);
// A length (mm) in the drawing's units with the style's decimals and zero rules (model.h DimStyle).
std::string formatLength(double mm, const DimStyle&, UnitSystem);
// An angle (radians) in degrees with the style's angle decimals: "30°", "22.5°".
std::string formatAngle(double radians, const DimStyle&);
// The style an annotation's values are written with: the drawing's, with the annotation's own decimals
// (Annotation::decimals) for lengths and angles when it has them; `tolerance`: for its symmetric or deviation
// tolerance, whose own decimals (Tolerance::decimals) come first.
DimStyle valueStyle(const Annotation&, const DimStyle&, bool tolerance = false);

// A dimension's value as written: `text` is the prefix, the value (or the annotation's text, where "<>" stands for
// the value), a symmetric tolerance ("40 ±0.1") or fit ("Ø10 H7"), and the suffix. A deviation is stacked after it
// (`upper` over `lower`, smaller); limits replace the value by `upper` over `lower`. A prefix that is a word ("2X",
// "4x"; not a symbol such as "R", "M", "SR" or "Ø") and a suffix that starts with a letter or digit ("TYP", "REF") are
// set apart by a space when the user typed none (never two). An ordinate's zero is written "0" in every standard and
// unit (not ".000").
struct ValueText {
    std::string text;
    std::string upper, lower;
    bool limits = false;
    std::string plain() const; // one line: "10 +0.1/-0.2", "10.1/9.9", "40 ±0.1"
};
// `value` mm (or radians when `angle`); nullopt: the value is not known (Broken), written "?".
ValueText valueText(const Annotation&, std::optional<double> value, bool angle, const DimStyle&, UnitSystem);
// A dimension's text as a DXF DIMENSION's text override (group 1), where "<>" stands for the value as a reader writes
// it from the measurement and the style: the prefix, the value or the annotation's text, a fit class, the suffix. The
// diameter or radius symbol is the reader's when `symbolIsAutomatic` (a diameter or radius DIMENSION), else written.
// With `toleranceByStyle` a symmetric, deviation or limits tolerance is left to the reader (DIMTOL, DIMLIM overrides);
// else it is written in ("10 +0.1/-0.2", limits "10.1/9.9"). An ordinate's zero is written "0" when the style would
// write it otherwise. Empty when it is just "<>" (the reader's text as it is).
std::string dimensionTextOverride(const Annotation&, double value, bool angle, bool symbolIsAutomatic,
                                  bool toleranceByStyle, const DimStyle&, UnitSystem);
// The callout's lines: "4X Ø6.6 THRU", "⌴ Ø11 ↧6.4", "M8x1.25 - 6H ↧16" then its tap drill "Ø6.8 ↧19".
std::vector<std::string> holeCalloutLines(const HoleSpec&, const DimStyle&, UnitSystem);
const char* gdtName(Gdt); // "position", "flatness", ...
// The annotation's text as written, one string per line or per value (Broken: "?" for every value).
std::vector<std::string> annotationText(const Annotation&, const ResolvedAnnotation&, const DimStyle&, UnitSystem);

// ---------- Measuring ----------
// The values of an annotation from its resolved references (view coordinates), `textAt` its text position in view
// coordinates (an angle is measured in the sector the text is in). InvalidArgument with the reason when the references
// cannot be measured so (a line not square to the measuring direction, parallel lines for an angle, a circle needed).
Result<std::vector<double>> measureAnnotation(const Annotation&, const std::vector<RefGeom>&, Vec2 textAt);

// The width of one line of text `height` mm tall (cap height), as the sheet lays it out: an estimate from the widths of
// a sans-serif face, so boxes and inline symbols are placed without a font.
double textWidth(const std::string& utf8, double height);

} // namespace ray::drawing
