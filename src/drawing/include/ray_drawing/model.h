// The drawing data model (2D drawings, feature-gaps.md 2.4): what a document stores about its drawings. Plain data,
// like cam.h's CAM state: src/doc stores it (DocState::drawings, commands/drawing_json.h has the JSON form) and runs
// the drawing.* commands on it; src/drawing makes the views and the sheet from it; src/api joins the two.
//
// Units: sheet coordinates are millimetres from the sheet's lower-left corner, y up. Model coordinates are millimetres.
// A view's frame (ViewFrame) maps model points onto the sheet: x along `right`, y along `up`, looking along `dir`.
//
// Dimensions and annotations (Annotation, DimStyle) are stored on the sheet; their geometry references are persistent
// names (naming::TopoRef) of model edges and vertices, resolved against the current build by src/api
// (ray_api/drawing.h resolveAnnotations), so a dimension follows the model and reports Broken rather than measure
// another edge (PLAN.md 3.3).
#pragma once

#include <ray/core.h>
#include <ray/naming.h>
#include <ray_drawing/titleblock.h>

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ray::drawing {

using DrawingId = Id<struct DrawingTag>;
using SheetId = Id<struct SheetTag>;
using ViewId = Id<struct ViewTag>;
using AnnotationId = Id<struct AnnotationTag>;

// ---------- Sheets ----------
// ISO 216 A sizes and ANSI/ASME Y14.1 sizes, landscape width x height in mm; Custom uses Sheet::width/height.
enum class SheetSize { A4, A3, A2, A1, A0, AnsiA, AnsiB, AnsiC, AnsiD, AnsiE, Custom };
enum class Orientation { Landscape, Portrait };
// Where projected views go: third angle (ASME, US default) puts the view from the right on the right; first angle
// (ISO E, Europe) puts it on the left.
enum class ProjectionAngle { Third, First };

// A view or sheet scale as a ratio: 1:2 is {1, 2}, 2:1 is {2, 1}. Both at least 1.
struct Scale {
    int num = 1;
    int den = 1;
    double value() const { return static_cast<double>(num) / static_cast<double>(den); }
    auto operator<=>(const Scale&) const = default;
};

// ---------- Views ----------
// Base: a model view in a named or given orientation. Projected: an orthographic view of a parent from one side,
// aligned with it. Section and Detail: made from a parent (section line / circle on the parent). Auxiliary: an
// orthographic view of a parent looking square to an edge of it (an inclined face seen edge on there), so that the
// face shows at its true size; it lines up with its parent along the edge's normal.
enum class ViewKind { Base, Projected, Section, Detail, Auxiliary };
// The orientation of a base view; Custom takes ViewFrame from View::dir/up (e.g. the 3D view's camera).
enum class Orient { Front, Back, Top, Bottom, Left, Right, Iso, Custom };
// The side of the parent a projected view looks from.
enum class Side { Right, Left, Top, Bottom };

struct ViewFrame {
    Vec3 dir{0, 1, 0}; // from the eye into the model
    Vec3 up{0, 0, 1};
    Vec3 right() const; // dir x up
};

// A break of a view (a broken view): the view's geometry between two lines square to one of its axes is taken out
// and the part beyond moved up to View::breakGap sheet mm from the rest. X: the lines are at x = from and x = to
// (upright on the sheet), the view shortened along x; Y: at y = from and y = to. View coordinates (model mm in the
// view's frame), from < to.
enum class BreakAxis : std::uint8_t { X, Y };
struct ViewBreak {
    BreakAxis axis = BreakAxis::X;
    double from = 0, to = 0;
    bool operator==(const ViewBreak&) const = default;
};
// How the break lines are drawn: thin lines with a zigzag in the middle (the long-break line of ISO 128 and ASME
// Y14.2), or plain thin lines.
enum class BreakStyle : std::uint8_t { Zigzag, Straight };

struct View {
    ViewId id;
    std::string name;  // "Front", "Section A-A"
    std::string label; // "A" for a section or detail view; empty otherwise
    ViewKind kind = ViewKind::Base;
    // Base: the orientation (Custom: dir and up).
    Orient orient = Orient::Front;
    Vec3 dir{0, 1, 0};
    Vec3 up{0, 0, 1};
    // Projected, Section, Detail: the parent view, on the same sheet.
    std::optional<ViewId> parent;
    Side side = Side::Right; // Projected: which side of the parent it shows
    // Where the view is: the sheet point the view's anchor lands on (the projection of the centre of the bodies'
    // box). A projected view keeps the parent's y (Left, Right) or x (Top, Bottom) whatever is stored; so does a
    // section view whose cut is vertical (its parent's y) or horizontal (its parent's x) on the parent; an auxiliary
    // view stays on the line through its parent square to its edge (sheet.h alignment).
    Vec2 position{};
    // The view's own scale; nullopt: the sheet's (a projected or section view: its parent's).
    std::optional<Scale> scale;
    std::vector<BodyId> bodies;  // which bodies; empty: every visible part body
    bool showHidden = false;     // hidden edges, dashed
    bool showTangent = true;     // tangent (smooth) edges, thin
    bool showCentreLines = true; // centre marks and centre lines of holes and cylinders
    // Section: the cutting line through two points of the parent view (parent view coordinates, model mm), and which
    // way it looks: along a->b turned a quarter turn counter-clockwise on the parent (the section arrows' direction);
    // `flip` the other way. The material on the arrows' tail side is removed.
    Vec2 cutA{}, cutB{};
    bool flip = false;
    // Detail: the circle on the parent view (parent view coordinates, model mm).
    Vec2 detailCentre{};
    double detailRadius = 10;
    // Auxiliary: the reference edge as last seen on the parent (parent view coordinates, model mm), from edgeA to
    // edgeB; the frame is made from it (model.cpp auxiliaryFrame). It looks from the side of the edge a quarter turn
    // counter-clockwise from edgeA->edgeB on the parent (`flip`: the other side), along the edge's normal there; its
    // up is the parent's view direction or its opposite, so the edge reads left to right. `edgeRef` names the model
    // edge (a straight one) it was picked from: after a model change the edge is found again and edgeA, edgeB follow
    // it (ray_api/drawing.h lastGoodAmendment); when it cannot be found the view keeps its last edge (and says so).
    // nullopt: two points picked on the parent, nothing to follow.
    Vec2 edgeA{}, edgeB{};
    std::optional<naming::TopoRef> edgeRef;
    // Breaks (a broken view; base, projected, section and auxiliary views, canBreak): along x or y, in any order (ones
    // that overlap act as one). The geometry between a break's lines is taken out and the part beyond moved up to
    // `breakGap` sheet mm from the rest, the part holding the view's anchor staying where it is. Every line, pick,
    // dimension, text position and grip of the view goes through the same mapping (sheet.h ViewMap).
    std::vector<ViewBreak> breaks;
    BreakStyle breakStyle = BreakStyle::Zigzag;
    double breakGap = 5; // sheet mm between a break's two lines
    // The label under the view (viewCaption): shown or not (nullopt: a section's, a detail's and an auxiliary view's
    // are, other views' are not), its text (empty: "SECTION A-A", "DETAIL B", "VIEW C" or the view's name in
    // capitals), and the scale note under
    // it when the view's scale is not the sheet's ("SCALE 2:1"; showScale false leaves it out).
    std::optional<bool> showLabel;
    std::string caption;
    bool showScale = true;
    std::string extraJson;
};

// ---------- Title block fields ----------
// The text of the title block, by field key ("company", "title", "partNumber", "material", "drawnBy", "checkedBy",
// "date", "revision", "toleranceNote", ...). Keys the template does not show are kept. A field the drawing has no
// text for is filled in automatically where it can be (sheet.h fieldText): "title" (the drawing's name), "scale",
// "sheet" ("1 of 2"), "size", "units", "projection", "material" (the document's), "revision" (the newest revision
// row's) and the notes ("unitsNote", "toleranceNote", "edgeNote", "finishNote", "standardNote": from the dimension
// standard and the units); it stays automatic until it is given text.
using Fields = std::map<std::string, std::string>;

// A row of the revision table (titleblock.h RevisionTable), oldest first.
struct Revision {
    std::string rev; // "A", "B", "01"
    std::string description, date, approved;
    std::string extraJson;
    bool operator==(const Revision&) const = default;
};

// ---------- Dimension style ----------
// One per drawing. Lengths are sheet mm. Values are written in the drawing's units (Drawing::units: mm or inches).
// Zeros follow the standard and the units: ISO, and ASME in mm, write "0.5" (a leading zero, trailing zeros removed);
// ASME in inches writes ".500" (no leading zero, trailing zeros kept to `decimals`).
enum class DimStandard : std::uint8_t { Iso, Asme };
enum class ArrowStyle : std::uint8_t {
    Filled,
    Open,
    Oblique,
    Dot
}; // closed filled, open (two strokes), a 45 degree
   // stroke, a filled dot
enum class TextPlacement : std::uint8_t {
    Above,
    InLine
}; // above the dimension line (ISO) or in a break
   // of it (ASME)
struct DimStyle {
    DimStandard standard = DimStandard::Iso;
    int decimals = 2;        // of lengths, 0 to 8
    int angleDecimals = 1;   // of angles in degrees, 0 to 8 (trailing zeros always removed)
    double textHeight = 3.5; // cap height
    double arrowLength = 3;  // and an arrow's width is a third of it (a closed arrow of about 18 degrees)
    ArrowStyle arrow = ArrowStyle::Filled;
    double extensionGap = 1;       // between the geometry and an extension line
    double extensionOvershoot = 2; // of an extension line past the dimension line
    TextPlacement placement = TextPlacement::Above;
    bool unidirectional = false; // text always horizontal (ASME); false: aligned with the dimension line (ISO)
    double baselineSpacing = 7;  // between the lines of a baseline set
    std::string extraJson;
    auto operator<=>(const DimStyle&) const = default;
};
// The style a standard starts from (ASME: text in line and horizontal, 1.5 mm gaps; inches: 3 decimals).
DimStyle defaultDimStyle(DimStandard, UnitSystem);

// ---------- Annotations ----------
enum class AnnotationKind : std::uint8_t {
    Linear,         // a distance (one line edge: its length; two references: between them); Arrangement: sets
    Diameter,       // of a circle or arc edge
    Radius,         // of a circle or arc edge
    Angular,        // between two line edges, in the sector the text is in
    Ordinate,       // refs[0] the origin, refs[1..] the points; `dir` Horizontal measures x, Vertical y
    HoleCallout,    // refs[0] an edge of a hole: its size from the hole feature that made it
    Note,           // `text` (lines split at '\n'), a leader to each reference (none: no leader)
    SurfaceFinish,  // the symbol, `roughness` and `process`; a leader to refs[0] when given
    Datum,          // the datum feature symbol `label` on refs[0]
    FeatureControl, // a feature control frame; a leader to refs[0] when given
    CentreMark,     // on refs[0], a circle or arc edge
    CentreLine,     // between refs[0] and refs[1]: two circles (through their centres) or two lines (between them)
};
enum class LinearDir : std::uint8_t { Horizontal, Vertical, Aligned };
// Linear only: one dimension (refs: one line edge or two references), a baseline set (every reference measured from
// refs[0], one line above the other baselineSpacing apart) or a chain (refs[i-1] to refs[i], in one line).
enum class Arrangement : std::uint8_t { Single, Baseline, Chain };
// Which point of a referenced edge: the whole edge, its start or end, its midpoint, its centre (circles and arcs).
// A vertex is always its point.
enum class RefPoint : std::uint8_t { Edge, Start, End, Mid, Centre };

// An edge or vertex a section view's cutting plane made (views.h CutElement): the model has no such element, so it is
// referred to by the model faces it was cut from (persistent references, resolved with the same resolver as any other)
// and which of the siblings those faces give it is. Found again in the cut of the current build (the view's plane as it
// is then): only where every face resolves Exact (or as a repair the user confirmed) to one face, and the plane crosses
// them as many times as when it was picked; else the annotation is Broken.
struct SectionRef {
    kernel::SubKind kind = kernel::SubKind::Edge;
    std::vector<naming::TopoRef> faces; // an edge: the one face; a vertex: the faces around it (two or more)
    std::uint32_t ordinal = 0;          // 0: alone; else which sibling, 1-based, in the view's order (CutElement)
    std::uint32_t siblings = 1;
    Hash256 name; // its persistent name when picked (views.h sectionCutName), what the reference review shows
};

// A reference: a model edge or vertex seen in the annotation's view (by persistent name), an edge or vertex of a
// section's cut (`section`), or a free point (sheet mm from the view's position, like Annotation::textPos), which only
// leaders may use. In a section view (and a detail of one) a model edge or vertex is the piece of it the section shows.
struct GeomRef {
    std::optional<naming::TopoRef> topo; // a model edge or vertex
    std::optional<SectionRef> section;   // a cut element (topo is then none)
    RefPoint point = RefPoint::Edge;
    Vec2 free{};
    bool isFree() const { return !topo && !section; }
    // The kind of element referred to: Edge or Vertex; nullopt for a free point.
    std::optional<kernel::SubKind> kind() const
    {
        return topo ? std::optional(topo->kind) : section ? std::optional(section->kind) : std::nullopt;
    }
};

struct Tolerance {
    enum class Kind : std::uint8_t {
        None,
        Symmetric, // +- upper
        Deviation, // + upper, lower (signed: -0.1 is "-0.1")
        Limits,    // value + upper over value + lower
        Fit,       // `fit`: "H7", "H7/g6"
    } kind = Kind::None;
    double upper = 0, lower = 0; // mm (lengths) or radians (angles)
    std::string fit;
    // Decimal places of a symmetric or deviation tolerance (0 to 8); nullopt: as the value's (Annotation::decimals,
    // else the style's).
    std::optional<int> decimals;
    auto operator<=>(const Tolerance&) const = default;
};

enum class FinishProcess : std::uint8_t { Any, RemovalRequired, RemovalProhibited };
// Geometric characteristics (ISO 1101 / ASME Y14.5), drawn as vector symbols.
enum class Gdt : std::uint8_t {
    Straightness,
    Flatness,
    Circularity,
    Cylindricity,
    LineProfile,
    SurfaceProfile,
    Perpendicularity,
    Parallelism,
    Angularity,
    Position,
    Concentricity,
    Symmetry,
    CircularRunout,
    TotalRunout,
};
enum class MaterialModifier : std::uint8_t { None, Mmc, Lmc }; // (M), (L)

struct Annotation {
    AnnotationId id;
    ViewId view; // the view it belongs to: its references are seen there, and it moves with it
    AnnotationKind kind = AnnotationKind::Linear;
    std::vector<GeomRef> refs;
    // Where the text is (a dimension: its dimension line passes through it), sheet mm from the view's position.
    Vec2 textPos{};
    // Linear only: where its dimension line is, apart from its text: the line's distance in sheet mm from the first
    // extension line's origin, square to the measuring direction (positive on the side to the left of it: above a
    // horizontal dimension, left of a vertical one). The text then sits on that line where textPos is along it (a
    // set: the first line; a baseline set's others follow it). nullopt: the line passes through textPos.
    std::optional<double> lineOffset;
    std::string text;           // Note: the text; others: replaces the measured value (empty: the value)
    std::string prefix, suffix; // around the value ("2X ", " TYP")
    // Decimal places of its values (0 to 8): lengths, or degrees of an angle; also a hole callout's sizes and a feature
    // control frame's tolerance. nullopt: the dimension style's (DimStyle::decimals, angleDecimals). Zeros follow the
    // style's rules as ever (ASME inches keep trailing zeros to this many places).
    std::optional<int> decimals;
    Tolerance tolerance;
    LinearDir dir = LinearDir::Horizontal; // Linear, Ordinate
    Arrangement arrangement = Arrangement::Single;
    // SurfaceFinish
    double roughness = 0; // Ra, micrometres; 0: none written
    FinishProcess process = FinishProcess::Any;
    // Datum: the letter; FeatureControl: datum references ("A", "B(M)") in `datums`, at most three
    std::string label;
    Gdt characteristic = Gdt::Position;
    double tolValue = 0; // FeatureControl, mm
    bool diameterZone = false;
    MaterialModifier modifier = MaterialModifier::None;
    std::vector<std::string> datums;
    // The text as written (one string per line or value, ResolvedAnnotation::text) the last time it measured, kept for
    // while it is Broken: drawn then as stale (in parentheses, struck through, after its "?"), never as a value. Set
    // (by drawing.annotation.remember, folded into the change that broke it: ray_api/drawing.h lastGoodAmendment) once
    // the rebuild after a change shows it broke, cleared the same way when it measures again, and by a re-attach;
    // empty: none kept.
    std::vector<std::string> lastGood;
    std::string extraJson;
};

struct Sheet {
    SheetId id;
    std::string name; // "Sheet 1"
    SheetSize size = SheetSize::A3;
    Orientation orientation = Orientation::Landscape;
    double width = 420, height = 297; // Custom only; other sizes take theirs from sheetSizeMm
    Scale scale;
    ProjectionAngle projection = ProjectionAngle::Third;
    std::vector<View> views;
    std::vector<Annotation> annotations; // each on a view of this sheet
    // The sheet's own title block template (a copy), when it does not use the drawing's.
    std::optional<TitleTemplate> titleBlock;
    std::string extraJson;
};

struct Drawing {
    DrawingId id;
    std::string name;                      // "Drawing 1"
    UnitSystem units = UnitSystem::Metric; // dimension and title block units
    DimStyle style;
    Fields fields;
    std::vector<Sheet> sheets;
    // The title block template (a copy, so the drawing looks the same on any PC; titleblock.h); nullopt:
    // defaultTitleTemplate().
    std::optional<TitleTemplate> titleBlock;
    std::vector<Revision> revisions; // the revision table's rows, oldest first
    std::string extraJson;
};

// What DocState::drawings points to. Drawings are listed in the order they were made.
struct DrawingSet {
    std::vector<Drawing> drawings;
    std::string extraJson;
    const Drawing* find(const DrawingId&) const;
};

// ---------- Helpers ----------
// The sheet's width and height in mm, orientation applied.
Vec2 sheetSizeMm(const Sheet&);
const char* sheetSizeName(SheetSize); // "A3", "ANSI B", "Custom"
// The frame of a base view of the given orientation (Z up; Front looks along +Y, Top down -Z), as the 3D view's
// standard views. Custom: the view's dir and up, made orthonormal (InvalidArgument when dir is zero or along up).
Result<ViewFrame> baseFrame(const View&);
// The frame of a view looking at a parent from `side` (third and first angle look the same; only where they go
// differs).
ViewFrame projectedFrame(const ViewFrame& parent, Side side);
// The frame of an auxiliary view of a parent: looking square to the edge a->b of the parent (parent view coordinates)
// from the side a quarter turn counter-clockwise from a->b (`flip`: the other side), within the parent's plane; up
// the parent's view direction or its opposite, whichever makes the edge read left to right (its right then runs along
// the edge, at its true length). InvalidArgument when a and b are the same point.
Result<ViewFrame> auxiliaryFrame(const ViewFrame& parent, Vec2 a, Vec2 b, bool flip);
// The unit direction on the parent (parent view coordinates) an auxiliary view with edge a->b looks from (the side it
// sees, square to the edge); {0, 0} when a and b are the same point.
Vec2 auxiliaryLook(Vec2 a, Vec2 b, bool flip);
// The side of the parent a projected view looking from `side` is placed on.
Side placementSide(Side side, ProjectionAngle);
// The frame of every view of the sheet (a section view: looking along its cut's normal), or the error of the first
// that has none (a cycle or a missing parent: InvalidArgument naming the view).
Result<std::map<ViewId, ViewFrame>> viewFrames(const Sheet&);
// The scale a view is drawn at: its own, else its parent's (projected and section views), else the sheet's.
Scale viewScale(const Sheet&, const View&);
const View* findView(const Sheet&, const ViewId&);
// The title block template a sheet is drawn with: its own, else the drawing's, else defaultTitleTemplate() (a static:
// the reference stays valid while the drawing does).
const TitleTemplate& titleTemplateOf(const Drawing&, std::size_t sheetIndex);
const Annotation* findAnnotation(const Sheet&, const AnnotationId&);
// "1:2", "2:1", "1:1".
std::string scaleText(Scale);
// Whether the view's label is drawn (View::showLabel, else on for section, detail and auxiliary views), and its text
// (View::caption, else "SECTION A-A", "DETAIL B", "VIEW C", or the view's name in capitals).
bool labelShown(const View&);
std::string viewCaption(const View&);
// Whether a view of this kind carries a letter (View::label): sections, details and auxiliary views.
bool hasLetter(ViewKind);
// Whether a view of this kind can be broken (View::breaks): base, projected, section and auxiliary views (not a detail:
// it is already a piece of its parent).
bool canBreak(ViewKind);
// The first letter no section, detail or auxiliary view of the drawing uses (any sheet), from A to Z without I, O and
// Q (they read as numbers); then AA, AB, ...
std::string nextViewLetter(const Drawing&);

} // namespace ray::drawing
