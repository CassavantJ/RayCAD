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
// SheetGraphics::annotations says where each one's text and attachment points are, for picking and dragging.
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
    enum class Kind : std::uint8_t { Line, Arc, Polyline, Fill, Text } kind = Kind::Line;
    Pen pen = Pen::Visible;
    std::vector<Vec2> pts; // Line {a, b}; Polyline: the points; Fill: a closed polygon; Text: {anchor}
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
};

// A placed view: where it is on the sheet, for picking, dragging and the out-of-date mark.
struct PlacedView {
    ViewId id;
    std::string name;
    Box3 box{};           // sheet mm (x, y); empty (min > max) before the view has geometry
    double scale = 1;     // sheet mm per model mm
    Vec2 position{};      // the sheet point the anchor lands on
    Vec2 anchor{};        // view coordinates
    bool stale = false;   // shown from older geometry (the model changed; new lines are being made)
    bool missing = false; // no geometry yet
    std::string error;    // why it could not be made, empty if it could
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
};

struct SheetGraphics {
    Vec2 size{};
    std::vector<Prim> prims;
    std::vector<PlacedView> views;
    std::vector<PlacedAnnotation> annotations; // in the sheet's order
};

// ---------- Title block template ----------
// A title block is data: cells (sheet mm from the block's lower-left corner) that show a label and one field.
// Fields: any key of Drawing::fields, plus the sheet's own "scale", "sheet" ("1 of 2"), "size" ("A3"), "units"
// ("mm" or "in"), "projection" ("Third angle"), and "title" (falls back to the drawing's name).
struct TitleCell {
    double x = 0, y = 0, w = 0, h = 0;
    std::string label;             // small text at the cell's top left, "" none
    std::string field;             // the field shown, "" none
    double textHeight = 3.5;       // of the field's text
    bool projectionSymbol = false; // the cell holds the projection symbol instead of text
};
struct TitleTemplate {
    std::string name;
    double width = 180, height = 40;
    double margin = 10; // the border's distance from the sheet's edge
    std::vector<TitleCell> cells;
};
// RayCAD's own default title block (drawn for RayCAD; not taken from any product or standard sheet).
TitleTemplate defaultTitleTemplate();

// The text a field shows on a sheet.
std::string fieldText(const Drawing&, std::size_t sheetIndex, const std::string& field);

// ---------- Composition ----------
struct SheetState {
    std::map<ViewId, ViewGeometryPtr> geometry; // the newest geometry of each view (maybe older than the model)
    std::set<ViewId> stale;                     // views whose geometry is older than the model
    std::map<ViewId, std::string> errors;       // views that could not be made
    ResolvedAnnotations annotations;            // the sheet's annotations resolved (api resolveAnnotations); one
                                                // absent is Pending and not drawn
};
// The sheet `sheetIndex` of `drawing` (an index out of range gives an empty sheet). Deterministic.
SheetGraphics composeSheet(const Drawing&, std::size_t sheetIndex, const SheetState&,
                           const TitleTemplate& title = defaultTitleTemplate());

// How a view lines up with its parent. X: it moves along x only, keeping its parent's y (a view from the left or
// the right; a section whose cut is vertical on its parent: the section looks sideways and shows the parent's
// heights). Y: along y only, keeping its parent's x (a view from the top or bottom; a section through a horizontal
// cut). Free: anywhere (base and detail views, a section through a slanted cut).
enum class AlignAxis : std::uint8_t { Free, X, Y };
AlignAxis alignment(const Sheet&, const View&);
// Where a view's anchor goes once alignment is applied (above). `position` for a free view.
Vec2 alignedPosition(const Sheet&, const View&);

// The symbol of the sheet's projection angle (ISO 5456-2: a truncated cone and its end view), `size` mm tall,
// centred at `at`.
void projectionSymbol(ProjectionAngle, Vec2 at, double size, std::vector<Prim>& out);

} // namespace ray::drawing
