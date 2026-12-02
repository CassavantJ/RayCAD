// A drawing sheet as vector graphics (feature-gaps.md 2.4): the border, the title block, the views placed and scaled
// on it, their centre marks, section lines, hatching and labels, in sheet millimetres (origin at the lower-left
// corner, y up). Every output draws from this one list: the screen and PDF and print (src/ui, QPainter) and DXF
// (dxf.h), so they show the same thing.
//
// Dimensions and annotations (annotations.h) are drawn here too, from SheetState::annotations, as plain prims on
// Pen::Dimension (Pen::Broken when a reference broke): extension and dimension lines, arrowheads as Fill prims, text,
// and the symbols as lines (counterbore, countersink and depth signs inside text, the surface texture tick, the datum
// triangle, feature control frames and their characteristic symbols), so no output needs a font that has them. Each
// prim of an annotation carries its id (Prim::annotation) and its view (it moves with the view);
// SheetGraphics::annotations says where each one's text and attachment points are, for picking and dragging. A broken
// annotation is its text with "?" for each value in a box at its text position; the value it last measured, when it
// kept one (Annotation::lastGood), is under it in parentheses with a line through it, all in Pen::Broken, so every
// output marks it stale the same way.
//
// Line conventions follow ISO 128 from general knowledge: visible edges 0.5 mm wide, thin lines 0.25 mm (hidden edges
// dashed, centre lines long-dash-dot, tangent edges, hatching, dimensions), the border 0.7 mm.
#pragma once

#include <ray_drawing/annotations.h>
#include <ray_drawing/model.h>
#include <ray_drawing/views.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ray::drawing {

// What a line is: its width, its dash pattern and its DXF layer. Dimension: dimensions and annotations (thin, their
// text too); Broken: an annotation whose reference broke (thin, dashed; the screen may colour it as an error).
enum class Pen : std::uint8_t {
    Visible,
    Hidden,
    Tangent,
    Centre,
    Hatch,
    Cutting,
    Thin,
    Border,
    Text,
    Dimension,
    Broken
};
enum class Dash : std::uint8_t { Solid, Dashed, Chain };
double penWidthMm(Pen);
Dash penDash(Pen);
// "VISIBLE", "HIDDEN", "TANGENT", "CENTER", "HATCH", "CUTTING", "THIN", "BORDER", "TEXT", "DIMENSION", "BROKEN"
const char* penLayer(Pen);
inline constexpr Pen kAllPens[] = {Pen::Visible, Pen::Hidden, Pen::Tangent, Pen::Centre,    Pen::Hatch, Pen::Cutting,
                                   Pen::Thin,    Pen::Border, Pen::Text,    Pen::Dimension, Pen::Broken};

enum class HAlign : std::uint8_t { Left, Centre, Right };
enum class VAlign : std::uint8_t { Bottom, Middle, Top };

struct Prim {
    enum class Kind : std::uint8_t { Line, Arc, Polyline, Fill, Text, Image } kind = Kind::Line;
    Pen pen = Pen::Visible;
    // Line {a, b}; Polyline: the points; Fill: a closed polygon; Text: {anchor}; Image: {lower-left, upper-right}, the
    // rectangle the picture fills (its aspect ratio kept by whoever made the prim).
    std::vector<Vec2> pts;
    // Arc: a circle when sweep is 2 pi or more; angles in radians from +x, counter-clockwise positive.
    Vec2 centre{};
    double radius = 0, start = 0, sweep = 0;
    // Text: one line, `height` mm (cap height), `angle` radians.
    std::string text;
    double height = 3.5, angle = 0;
    HAlign halign = HAlign::Left;
    VAlign valign = VAlign::Bottom;
    std::optional<ViewId> view;             // the view it belongs to, if any
    std::optional<AnnotationId> annotation; // the annotation it draws, if any
    std::int32_t dimension = -1;            // which of its annotation's PlacedAnnotation::dimensions it draws; -1: none
    // Image: the picture (a title block's logo; titleblock.h). The screen and PDF draw it as an image, DXF as an
    // IMAGE entity referring to a file written beside the DXF (output.h).
    RasterImage image;
};

// A dimension as a DXF DIMENSION entity (output.h), one per value: a baseline or chain set and an ordinate list give
// one per value. Its definition points are sheet mm, as the public DXF reference places them for its type:
//   Rotated, Aligned  p13 and p14 the extension lines' origins, p10 on the dimension line where the second extension
//                     line meets it; Rotated measures along `rotation`, Aligned from p13 to p14;
//   Angular (2-line)  the first line p13 to p14, the second p15 to p10, p16 on the dimension arc (the sector measured);
//   Diameter          p15 and p10 the ends of the diameter measured (p15 where the leader or text side is);
//   Radius            p10 the centre, p15 the point on the curve;
//   Ordinate          p10 the origin, p13 the point measured, p14 the leader's end; it measures x (ordinateX) or y;
//   p11 the text's middle. A length is the distance between them times `lengthFactor` (DIMLFAC: 1 / the view's scale).
struct DimEntity {
    enum class Type : std::uint8_t { Rotated, Aligned, Angular, Diameter, Radius, Ordinate };
    Type type = Type::Rotated;
    bool ordinateX = true;
    Vec2 p10{}, p11{}, p13{}, p14{}, p15{}, p16{};
    double rotation = 0;         // Rotated: the direction measured, radians from +x
    double leader = 0;           // Diameter, Radius: the leader's length (sheet mm)
    double value = 0;            // what it measures, as the drawing does: model mm, or radians for Angular
    double lengthFactor = 1;     // model mm per sheet mm
    std::string text;            // the text override (annotations.h dimensionTextOverride): "" the value as measured
    std::optional<int> decimals; // its own decimal places (Annotation::decimals)
    Tolerance tolerance;         // Symmetric, Deviation and Limits are given to readers as style overrides
};

// ---------- How a view lands on the sheet ----------
// The one mapping from a view's coordinates (model mm in its frame) to the sheet, used by everything that places
// something of a view: its lines, centre lines and hatching, the marks it gets from its sections and details, picking
// and snapping on it, its annotations' geometry, text positions and grips, and its box.
//
// Unbroken, a point p lands at position + scale * (p - anchor). With breaks (View::breaks), along each axis the view
// coordinate first goes through a piecewise linear squeeze: the stretch between a break's lines shrinks to the gap
// (View::breakGap sheet mm, or the break's own width if that is less), everything beyond moves along with it, and the
// anchor's piece stays where it is. The squeeze is continuous and increasing, so every sheet point maps back to one
// view point (unmap): a pick in the gap is a point of the stretch taken out. What lies strictly between a break's
// lines is not drawn (removed, clip).
//
// Text positions and free points (Annotation::textPos, GeomRef::free) are sheet mm from the view's position as if it
// had no breaks: the view point anchor + offset / scale, which lands where that point does (offsetToSheet); without
// breaks exactly position + offset.
class ViewMap {
public:
    ViewMap() = default;
    ViewMap(Vec2 position, Vec2 anchor, double scale) : position(position), anchor(anchor), scale(scale) {}
    // With a view's breaks (those that do not make sense, from >= to or not finite, are left out; ones that overlap
    // along an axis act as one) and the gap (sheet mm).
    ViewMap(Vec2 position, Vec2 anchor, double scale, const std::vector<ViewBreak>& breaks, double gap);

    Vec2 position{};  // the sheet point the anchor lands on
    Vec2 anchor{};    // view coordinates
    double scale = 1; // sheet mm per model mm

    bool broken() const { return !xs_.empty() || !ys_.empty(); }
    Vec2 map(Vec2 view) const;
    Vec2 unmap(Vec2 sheet) const;
    Vec2 offsetToSheet(Vec2 offset) const;
    Vec2 sheetToOffset(Vec2 sheet) const;
    // Strictly between a break's lines: not drawn.
    bool removed(Vec2 view) const;
    // How far the piece holding `view` moved on the sheet (zero without breaks; meaningful for points not removed):
    // map(p) = position + scale * (p - anchor) + shift(p) for every p of that piece.
    Vec2 shift(Vec2 view) const;
    // The pieces of the segment a-b (view coordinates) that are drawn, in order from a.
    std::vector<std::pair<Vec2, Vec2>> clip(Vec2 a, Vec2 b) const;
    // The pieces of the arc of circle (centre, radius) from angle `start` counter-clockwise through `sweep` (radians,
    // view coordinates) that are drawn: {start, sweep} each, in order.
    std::vector<std::pair<double, double>> clipArc(Vec2 centre, double radius, double start, double sweep) const;
    // Where each break's gap is on the sheet: X, the sheet x of its two lines (from < to); Y, their sheet y.
    struct Gap {
        BreakAxis axis = BreakAxis::X;
        double from = 0, to = 0;
    };
    std::vector<Gap> gaps() const;

private:
    struct Band {
        double a = 0, b = 0, g = 0; // view coordinates of the lines; the gap in view units
    };
    static double squeeze(const std::vector<Band>& bands, double v);
    static double unsqueeze(const std::vector<Band>& bands, double u);
    std::vector<Band> xs_, ys_;
};

// The mapping a view of `sheet` is drawn with: its aligned position (alignedPosition with `anchors`), its scale, its
// anchor and its breaks.
ViewMap viewMap(const Sheet&, const View&, Vec2 anchor, const std::map<ViewId, Vec2>* anchors = nullptr);

// A placed view: where it is on the sheet, for picking, dragging and the out-of-date mark.
struct PlacedView {
    ViewId id;
    std::string name;
    Box3 box{};           // sheet mm (x, y); empty (min > max) before the view has geometry
    double scale = 1;     // sheet mm per model mm
    Vec2 position{};      // the sheet point the anchor lands on
    Vec2 anchor{};        // view coordinates
    ViewMap map;          // view coordinates -> sheet, its breaks taken out (the same position, anchor and scale)
    bool stale = false;   // shown from older geometry (the model changed; new lines are being made)
    bool missing = false; // no geometry yet
    std::string error;    // why it could not be made, empty if it could
    // An auxiliary view whose reference edge cannot be found in the model (SheetState::brokenRefs): why. The view
    // keeps the edge it last had; empty when its edge is found (or it has none to find).
    std::string brokenRef;
};

// A placed annotation, for picking and dragging: where its text is and the points it is attached to, in sheet mm.
struct PlacedAnnotation {
    AnnotationId id;
    ViewId view;
    AnnotationKind kind = AnnotationKind::Linear;
    AnnotationStatus status = AnnotationStatus::Pending;
    std::string reason;      // Broken: why
    Box3 box{};              // around its text and symbols (x, y); empty (min > max) when nothing is drawn
    Vec2 textAt{};           // the text position (Annotation::textPos placed): the grip that moves it
    std::vector<Vec2> grips; // the points it is attached to (extension line origins, arrow tips, leader ends)
    // A linear dimension's line (a set's first), for the grip that moves it apart from its text: from the first
    // extension line's foot `a` to the second's `b`, its unit `normal` (square to the measuring direction, the side a
    // positive Annotation::lineOffset is on) and its `offset` from the first extension line's origin along it (what
    // lineOffset is, or would be: the line through the text).
    struct DimLine {
        Vec2 a{}, b{};
        Vec2 normal{0, 1};
        double offset = 0;
    };
    std::optional<DimLine> line;
    // A measuring dimension that resolved (Linear, Diameter, Radius, Angular, Ordinate): what DXF writes as DIMENSION
    // entities, each drawn by the prims whose Prim::dimension is its index. Empty for the others and a broken one.
    std::vector<DimEntity> dimensions;
};

// A part of the title block on the sheet, for a double-click that edits it: a cell showing `field`, a line of the
// notes block showing `field`, or a row of the revision table (`revision`: its index in Drawing::revisions).
struct PlacedTitleCell {
    Box3 box{}; // sheet mm (x, y)
    std::string field;
    int revision = -1;
};

struct SheetGraphics {
    Vec2 size{};
    DimStyle style; // the drawing's dimension style (DXF writes it as a DIMSTYLE)
    std::vector<Prim> prims;
    std::vector<PlacedView> views;
    std::vector<PlacedAnnotation> annotations; // in the sheet's order
    std::vector<PlacedTitleCell> titleCells;   // the title block's cells, notes and revision rows
};

// ---------- Title block (the template: titleblock.h) ----------
// The text a field shows on a sheet: the drawing's text for it, else the automatic one (model.h Fields): "title" the
// drawing's name, "units" ("mm" or "in"), the sheet's "scale", "sheet" ("1 of 2"), "size" ("A3"), "projection"
// ("Third angle"), "revision" the newest revision row's, the notes (noteText), and any key of `fromDocument` (the
// document's "material": api drawing.h documentFields).
std::string fieldText(const Drawing&, std::size_t sheetIndex, const std::string& field,
                      const Fields& fromDocument = {});
// The automatic text of a notes field for a dimension standard and units ("" for a key that is not one):
//   unitsNote      "DIMENSIONS IN MM" | "DIMENSIONS IN INCHES"
//   toleranceNote  ISO: "TOLERANCES: LINEAR ±0.1, ANGULAR ±0.5°" (inches: ±0.005); ASME, by decimal places:
//                  "TOLERANCES: X.X ±0.2, X.XX ±0.1, ANGULAR ±0.5°" (inches: ".XX ±.01, .XXX ±.005, ANGULAR ±0.5°")
//   edgeNote       "BREAK SHARP EDGES"
//   finishNote     "SURFACE FINISH Ra 3.2" (ASME inches: "SURFACE FINISH Ra 125 µin")
//   standardNote   ISO: "TOLERANCING PER ISO 8015"; ASME: "DIMENSIONING AND TOLERANCING PER ASME Y14.5"
std::string noteText(const std::string& field, DimStandard, UnitSystem);

// Text wrapped to a width (title block cells with TitleCell::wrap, and the notes block's lines), measured with the
// sans-serif widths every output uses (annotations.h textWidth). Lines break between words (spaces; a line break in
// the text starts a new line); a word longer than a line breaks between characters. In a box `height` mm tall, the
// text shrinks from `textHeight` in steps of 0.1 mm down to `minTextHeight` until its lines fit (line pitch
// kWrapPitch x the text height); if they still do not, the lines that do are kept and the last one ends in "…", and a
// box lower than one line at minTextHeight takes its own height as the text height: the text never leaves the box.
// An infinite `height` only wraps (the notes block, which grows).
inline constexpr double kWrapPitch = 1.4;
struct WrappedText {
    std::vector<std::string> lines;
    double textHeight = 0; // the height used
    bool cut = false;      // lines were left out
    double blockHeight() const { return lines.empty() ? 0 : textHeight * (1 + kWrapPitch * double(lines.size() - 1)); }
};
WrappedText wrapText(const std::string& utf8, double width, double height, double textHeight, double minTextHeight);

// ---------- Composition ----------
struct SheetState {
    std::map<ViewId, ViewGeometryPtr> geometry; // the newest geometry of each view (maybe older than the model)
    std::set<ViewId> stale;                     // views whose geometry is older than the model
    std::map<ViewId, std::string> errors;       // views that could not be made
    ResolvedAnnotations annotations;            // the sheet's annotations resolved (api resolveAnnotations); one
                                                // absent is Pending and not drawn
    Fields fromDocument; // title block fields the document fills in (api drawing.h documentFields: "material")
    // Auxiliary views whose reference edge cannot be found in the model, and why (api drawing.h viewReferences).
    std::map<ViewId, std::string> brokenRefs;
};
// The sheet `sheetIndex` of `drawing` (an index out of range gives an empty sheet), with its title block template
// (titleTemplateOf) unless `title` is given. Deterministic. Drawn in this order: the border, the zone markers, the
// title block's cells and outline, the revision table, the notes block, then the views and annotations.
SheetGraphics composeSheet(const Drawing&, std::size_t sheetIndex, const SheetState&,
                           const TitleTemplate* title = nullptr);

// How a view lines up with its parent. X: it moves along x only, keeping its parent's y (a view from the left or
// the right; a section whose cut is vertical on its parent: the section looks sideways and shows the parent's
// heights). Y: along y only, keeping its parent's x (a view from the top or bottom; a section through a horizontal
// cut). Along: along the slanted direction alignDirection gives (an auxiliary view: square to its edge on the
// parent). Free: anywhere (base and detail views, a section through a slanted cut).
//
// The rule, for every aligned view: it stays on the line along its direction through the sheet point where its parent
// shows the model points the view's anchor (ViewGeometry::anchor) shows, its sight line through the anchor. For X and
// Y that line passes the parent's position (both anchors are the middle of the same model extent along the axis they
// share), so the view keeps the parent's y or x. For an auxiliary view the sight line runs square to the edge in the
// parent's plane, so on the parent it is a line square to the edge, crossing the edge's direction t where the model's
// coordinate along t is the auxiliary view's anchor x (its x runs along the edge): the view stays on that line, at
// parentPosition + parentScale * (anchor.x (signed as its x runs) - parentAnchor . t) along t, wherever it is along
// the normal. So it depends on both views' anchors: `anchors` gives them by view id (absent: the origin, which keeps
// the rule working before a view has lines). Dragging slides it along the line; moving its parent moves it with the
// parent across the line.
enum class AlignAxis : std::uint8_t { Free, X, Y, Along };
AlignAxis alignment(const Sheet&, const View&);
// The unit sheet direction an aligned view moves along: X {1, 0}, Y {0, 1}, Along its own (an auxiliary view: its
// edge's normal on the parent, towards the side it looks from); nullopt for a free view.
std::optional<Vec2> alignDirection(const Sheet&, const View&);
// Where a view's anchor goes once alignment is applied (above). `position` for a free view.
Vec2 alignedPosition(const Sheet&, const View&, const std::map<ViewId, Vec2>* anchors = nullptr);
// The anchors of the views that have geometry in `state` (ViewGeometry::anchor), for alignedPosition.
std::map<ViewId, Vec2> viewAnchors(const SheetState&);

// The symbol of the sheet's projection angle (ISO 5456-2: a truncated cone and its end view), `size` mm tall,
// centred at `at`.
void projectionSymbol(ProjectionAngle, Vec2 at, double size, std::vector<Prim>& out);

} // namespace ray::drawing
