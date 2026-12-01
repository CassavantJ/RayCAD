// The drawing data model (2D drawings, feature-gaps.md 2.4): what a document stores about its drawings. Plain data,
// like cam.h's CAM state: src/doc stores it (DocState::drawings, commands/drawing_json.h has the JSON form) and runs
// the drawing.* commands on it; src/drawing makes the views and the sheet from it; src/api joins the two.
//
// Units: sheet coordinates are millimetres from the sheet's lower-left corner, y up. Model coordinates are millimetres.
// A view's frame (ViewFrame) maps model points onto the sheet: x along `right`, y along `up`, looking along `dir`.
#pragma once

#include <ray/core.h>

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
// aligned with it. Section and Detail: made from a parent (section line / circle on the parent).
enum class ViewKind { Base, Projected, Section, Detail };
// The orientation of a base view; Custom takes ViewFrame from View::dir/up (e.g. the 3D view's camera).
enum class Orient { Front, Back, Top, Bottom, Left, Right, Iso, Custom };
// The side of the parent a projected view looks from.
enum class Side { Right, Left, Top, Bottom };

struct ViewFrame {
    Vec3 dir{0, 1, 0}; // from the eye into the model
    Vec3 up{0, 0, 1};
    Vec3 right() const; // dir x up
};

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
    // box). A projected view keeps the parent's y (Left, Right) or x (Top, Bottom) whatever is stored.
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
    std::string extraJson;
};

// ---------- Title block fields ----------
// The text of the title block, by field key ("company", "partName", "material", "drawnBy", "date", "revision", ...).
// Keys the template does not show are kept. "scale", "sheet" and "title" are filled in by the sheet when absent.
using Fields = std::map<std::string, std::string>;

struct Sheet {
    SheetId id;
    std::string name; // "Sheet 1"
    SheetSize size = SheetSize::A3;
    Orientation orientation = Orientation::Landscape;
    double width = 420, height = 297; // Custom only; other sizes take theirs from sheetSizeMm
    Scale scale;
    ProjectionAngle projection = ProjectionAngle::Third;
    std::vector<View> views;
    std::string extraJson;
};

struct Drawing {
    DrawingId id;
    std::string name;                      // "Drawing 1"
    UnitSystem units = UnitSystem::Metric; // dimension and title block units
    Fields fields;
    std::vector<Sheet> sheets;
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
// The side of the parent a projected view looking from `side` is placed on.
Side placementSide(Side side, ProjectionAngle);
// The frame of every view of the sheet (a section view: looking along its cut's normal), or the error of the first
// that has none (a cycle or a missing parent: InvalidArgument naming the view).
Result<std::map<ViewId, ViewFrame>> viewFrames(const Sheet&);
// The scale a view is drawn at: its own, else its parent's (projected and section views), else the sheet's.
Scale viewScale(const Sheet&, const View&);
const View* findView(const Sheet&, const ViewId&);
// "1:2", "2:1", "1:1".
std::string scaleText(Scale);

} // namespace ray::drawing
