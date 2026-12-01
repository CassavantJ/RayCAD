// The drawing tools of the sketch mode (task T-092), without Qt: snapping with inferred constraints, and one state
// machine per tool that turns pointer positions (mm on the sketch plane) and typed values into what to commit.
//
// A tool never edits anything. click() returns an Action: entities with the constraints inferred for them (one
// sketch.entity.add, one undo step), or a sketch command with its arguments (trim, extend, offset, fillet). The
// sketch mode (sketch_mode.h) runs it through the action registry.
//
// The point tool places one free point per click (hole positions, construction references): on a curve it gets
// PointOnCurve, at a line's middle Midpoint, lined up with another point Horizontal / Vertical; on an existing
// point it places nothing (that point is there already). Typed "x" and "y" place it at those coordinates.
//
// Snaps, strongest first: an existing point (end point, centre: the new geometry uses that point, which is the
// coincidence; the sketch's origin: a new point with Coincident to it), the midpoint of a line (Midpoint), horizontal /
// vertical from the tool's anchor (the line gets Horizontal / Vertical), a curve (PointOnCurve; with an axis snap,
// where the axis line crosses the curve), and alignment with another point (Horizontal / Vertical between the two
// points). The line tool also snaps a segment leaving an arc or line end along its tangent (Tangent at the joint).
// Last, the grid (Snap to Grid): the nearest crossing of the lines drawn, coordinates only. Typed values (fields)
// override the pointer: a typed length or diameter also adds the dimension.
#pragma once

#include "sketch_geom.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ray::ui::sketchui {

enum class ToolKind {
    Select,
    Point,
    Line,
    Rectangle,
    Circle,
    Arc3,
    ArcCenter,
    ArcTangent,
    Slot,
    Spline,
    Trim,
    Extend,
    Offset,
    Fillet,
    Polygon,    // feature gap A3: centre, then a corner (inscribed) or the middle of a side (circumscribed)
    Chamfer,    // the corner of two lines (sketch.chamfer): typed "distance" and optionally "distance2"
    SlotCenter, // straight slot from its centre, one end centre, then the width
    SlotArc,    // arc slot: the centre arc's centre, start and end, then the width
    Text,       // where the text goes: the sketch mode's options panel makes the outline (sketch_text.h)
    Ellipse     // centre, the end of the major semi-axis, then a point giving the minor radius
};

// "line", "rectangle", ...; ToolKind::Select for an unknown name.
ToolKind toolFromName(const std::string& name);
std::string toolName(ToolKind kind);

struct Glyph {
    // Grid: a grid crossing (no constraint: shown so it is not taken for a point snap).
    enum class Kind { Coincident, Center, Midpoint, OnCurve, Horizontal, Vertical, Tangent, Dimension, Grid } kind;
    Vec2 at;
};
const char* glyphName(Glyph::Kind kind);

struct Snap {
    // Origin: the sketch's origin (SketchView::origin). Unlike another point it is not reused: the tool makes a
    // point there with a Coincident constraint to it, so the origin itself never becomes a curve's end.
    enum class Kind { Free, Point, Midpoint, OnCurve, Origin } kind = Kind::Free;
    Vec2 p{};
    SketchEntId ref;             // Point: the point; Midpoint, OnCurve: the curve; Origin: the origin
    bool center = false;         // Point: an arc or circle centre
    bool curveConstrains = true; // OnCurve: the curve takes a PointOnCurve (lines, arcs, circles)
    enum class Axis { None, Horizontal, Vertical } axis = Axis::None; // from the anchor
    std::optional<SketchEntId> alignH, alignV;                        // the point it lines up with (same y / same x)
    std::vector<std::pair<Vec2, Vec2>> guides;                        // dashed inference lines
    bool grid = false; // Free: moved to the nearest grid crossing (coordinates only, no constraint)
};

struct SnapOptions {
    std::optional<Vec2> anchor; // the tool's previous point: horizontal / vertical inference
    std::set<SketchEntId> exclude;
    bool enabled = true; // false: the pointer as it is (Alt held: the grid too)
    // Snap to Grid: the grid's minor step in mm (gridSpacing, the step drawn). The weakest snap: when nothing else
    // applies, the pointer goes to the nearest crossing.
    std::optional<double> grid;
};
Snap snapAt(const SketchView& view, Vec2 q, double tol, const SnapOptions& options);

// What a tool hands to the sketch mode.
struct Batch {
    std::vector<sketch::Entity> entities;
    std::vector<sketch::Constraint> constraints;
    bool empty() const { return entities.empty() && constraints.empty(); }
};
struct Action {
    enum class Kind { None, Add, Command } kind = Kind::None;
    Batch batch;
    std::string command;  // "sketch.trim", ...
    std::string argsJson; // its arguments without "id" (the sketch mode adds it): a JSON object
    std::string label;    // for the status line
};

// What a tool shows now, in mm on the sketch plane.
struct Draft {
    std::vector<std::vector<Vec2>> curves;     // the geometry it would make
    std::vector<std::pair<Vec2, Vec2>> guides; // dashed inference lines
    std::vector<Vec2> points;                  // the points it would make or use
    std::vector<Glyph> glyphs;                 // the constraints it would add
    std::vector<SketchEntId> highlight;        // existing entities it acts on (trim, extend, offset, fillet)
    std::optional<Vec2> labelAt;               // where the value chips go
};

// A value the user can type while drawing (Tab moves between them, Enter commits).
struct FieldSpec {
    std::string key;    // "length", "angle", "width", "height", "diameter", "radius", "distance", "distance2"
    std::string label;  // English, translated by the caller
    bool angle = false; // degrees on screen, radians here
    double value = 0;   // live value from the pointer (mm or rad)
};

class ToolEngine {
public:
    ToolKind kind() const { return kind_; }
    void setKind(ToolKind kind); // resets the tool's state
    bool construction() const { return construction_; }
    void setConstruction(bool on) { construction_ = on; }
    // Snap to Grid: the minor step in mm, or nullopt when off (SnapOptions::grid).
    void setGrid(std::optional<double> step) { grid_ = step; }
    // The polygon tool's side count (3 to 64) and whether its second point is a corner (inscribed) or a side's middle.
    void setPolygon(int sides, bool inscribed);
    int polygonSides() const { return polygonSides_; }
    bool polygonInscribed() const { return polygonInscribed_; }
    // A drawing operation is under way (a point placed, a chain going): Esc first ends it.
    bool busy() const;
    std::size_t placed() const { return placed_.size(); } // points placed in this operation
    // Esc: ends the chain / drops the points placed. False if there was nothing to end.
    bool cancel();
    // The model changed under the tool (undo, another edit): forgets references that are gone.
    void modelChanged(const SketchView& view);

    // The pointer moved to q (mm). `tol` is the snap distance in mm.
    void hover(const SketchView& view, Vec2 q, double tol, bool snapping);
    // A click at the last hover position.
    Action click(const SketchView& view);
    // Enter: commits with the typed values (or finishes a spline).
    Action enter(const SketchView& view);

    // ---- typed values ----
    std::vector<FieldSpec> fields() const;
    // Values typed so far (mm or rad); a typed value holds until the step commits or the tool resets.
    void setTyped(const std::string& key, std::optional<double> value);
    const std::map<std::string, double>& typed() const { return typed_; }
    // The fillet radius and offset distance carry over between clicks.
    double filletRadius() const { return filletRadius_; }
    // The chamfer distances carry over too; distance2 is nullopt for an equal-distance chamfer.
    double chamferDistance() const { return chamferDistance_; }
    // The distance a chamfer starts with in this document's unit (until one is typed): 0.5 mm or 0.03 in.
    void setChamferDefault(double mm)
    {
        if (!chamferTyped_)
            chamferDistance_ = mm;
    }
    std::optional<double> chamferDistance2() const { return chamferDistance2_; }

    // Text: where the text goes (the last click), and the outline shown there (relative to that point, mm).
    std::optional<Vec2> textAnchor() const;
    void setTextPreview(std::vector<std::vector<Vec2>> outline) { textPreview_ = std::move(outline); }

    const Draft& draft() const { return draft_; }
    const Snap& snap() const { return snap_; }
    // Offset: the chain picked, waiting for the distance.
    const std::vector<SketchEntId>& offsetChain() const { return offsetChain_; }

private:
    struct Placed {
        Snap snap;
        SketchEntId id; // committed already (an existing point) or to make
        bool committed = false;
    };
    SketchEntId pointFor(const Placed& p, Batch& b) const;
    SketchEntId addCurve(Batch& b, sketch::Entity e) const;
    void addConstraint(Batch& b, sketch::ConstraintType type, std::vector<SketchEntId> refs, double value = 0) const;
    void glyphsFor(const Snap& s, std::vector<Glyph>& out) const;
    Vec2 target() const; // the pointer with typed values applied
    void rebuildDraft(const SketchView& view);
    Action commitLine(const SketchView& view);
    Action commitStep(const SketchView& view);
    void resetTyped() { typed_.clear(); }

    ToolKind kind_ = ToolKind::Select;
    bool construction_ = false;
    std::optional<double> grid_;
    std::vector<Placed> placed_;            // points placed in this operation
    std::optional<SketchEntId> chainStart_; // line chain: its first point (closing it ends the chain)
    std::optional<SketchEntId> lastCurve_;  // the last curve of a chain (tangent arc continues from it)
    Vec2 cursor_{};
    Vec2 raw_{};
    double tol_ = 1;
    Snap snap_;
    std::optional<SketchEntId> tangentFrom_; // line: the curve the segment leaves tangentially
    double arcWinding_ = 0;                  // centre-start-end arc: the angle the pointer turned through
    double lastAngle_ = 0;
    SketchView::Hit hovered_; // trim, extend, fillet, offset
    std::vector<SketchEntId> offsetChain_;
    double offsetDistance_ = 0;
    double filletRadius_ = 2;
    double chamferDistance_ = 0.5;
    bool chamferTyped_ = false;
    std::optional<double> chamferDistance2_;
    std::vector<std::vector<Vec2>> textPreview_;
    int polygonSides_ = 6;
    bool polygonInscribed_ = true;
    std::map<std::string, double> typed_;
    Draft draft_;
};

// An arc slot round the centre arc from `start` (at s) to `end` (at e) about `center` (at c), `ccw` as an Arc's: the
// construction centre arc, the outer and inner arcs on its centre, and the two end caps centred on its ends, the
// joints shared points, Tangent at the four joints. No Equal between the caps: with tangency at both ends of the
// concentric arcs each cap's radius is half the outer radius minus the inner already, and PlaneGCS reports an Equal
// as redundant (over-constrained). Six degrees of freedom: centre, radius, two angles, width. The three given points
// are not added.
Batch arcSlotBatch(const SketchEntId& center, Vec2 c, const SketchEntId& start, Vec2 s, const SketchEntId& end, Vec2 e,
                   bool ccw, double halfWidth, bool construction);

// The chain of curves joined end to end through `seed` (lines and arcs; a circle alone).
std::vector<SketchEntId> connectedChain(const SketchView& view, const SketchEntId& seed);

// JSON helpers for the command arguments.
std::string jsonNumber(double v);
std::string jsonPoint(Vec2 p);

} // namespace ray::ui::sketchui
