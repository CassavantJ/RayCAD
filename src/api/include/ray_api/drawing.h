// 2D drawings (feature-gaps.md 2.4) for the UI, scripts and tests, without Qt: a new drawing laid out from the
// document's part, the shapes its views show, a cache of view geometry that keeps views associative with the model,
// and the sheet ready to draw or write as DXF. PDF and print are in src/ui (QPainter over the same SheetGraphics).
//
// Associativity: a view's geometry is keyed by its ViewInput::key() (the body shapes' content hashes, the frame and
// the options). After a rebuild a view whose key changed is out of date: the sheet still shows its last geometry,
// marked stale, until the new geometry is made on a worker (ViewCache::missing lists what to make).
#pragma once

#include <ray/document.h>
#include <ray_drawing/annotations.h>
#include <ray_drawing/model.h>
#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>
#include <ray_drawing/views.h>

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace ray::api::drawing {

using ray::drawing::Drawing;
using ray::drawing::DrawingId;
using ray::drawing::SheetGraphics;
using ray::drawing::ViewGeometryPtr;
using ray::drawing::ViewId;
using ray::drawing::ViewInput;

// The shapes the drawing's views may show: every part body of the build (fixtures and stock models are left out), in
// the document's body order.
std::vector<std::pair<BodyId, kernel::Shape>> partShapes(const doc::DocState&, const doc::BuildResult&);

struct NewDrawingOptions {
    std::string name = "Drawing 1";
    UnitSystem units = UnitSystem::Metric;
    std::string date; // the "date" field, as the caller wants it written
    std::string drawnBy;
    std::optional<ray::drawing::SheetSize> size; // nullopt: A3 (metric) or ANSI B (inch)
    ray::drawing::ProjectionAngle projection = ray::drawing::ProjectionAngle::Third;
    bool iso = true; // an isometric view as well
    // Ids are made from this seed (a drawing made twice from the same seed is the same); a nil seed makes random ids.
    Uuid seed{};
    // The title block template; nullopt: ray_drawing/titleblock.h newDrawingTitleTemplate (the metric one with notes
    // and zones, or the ANSI style one for an inch drawing). defaultTitleTemplate() is not stored in the drawing
    // (Drawing::titleBlock stays empty), so a drawing given it looks as a drawing made before templates.
    std::optional<ray::drawing::TitleTemplate> titleBlock;
};
// A drawing of the document's part: one sheet with a front view, the views from the top and the right (projected,
// placed by the projection angle), and an isometric view, at the largest standard scale (1:1, 1:2, 1:5, 1:10, ...,
// or 2:1, 5:1, 10:1) whose views fit the sheet clear of the title block, its notes and a revision table in the top
// corner. Fields: the title and part number from the first part body's name, the date and drawn-by given (the
// material is not stored: documentFields fills it in until the drawing is given its own). The dimension style: ASME
// in inches (defaultDimStyle(Asme, Inch)), so its automatic notes follow ASME; ISO (the default, not stored) in
// millimetres. InvalidArgument when the build has no part body.
Result<Drawing> newDrawing(const doc::DocState&, const doc::BuildResult&, const NewDrawingOptions&);

// The title block fields the document fills in while the drawing has none of its own (SheetState::fromDocument):
// "material", the name of the document's material, when it has one.
ray::drawing::Fields documentFields(const doc::DocState&);

// The command that adds or replaces a drawing: {"drawing": ...} for drawing.add / drawing.set.
doc::Command addCommand(const Drawing&, const std::string& label);
doc::Command setCommand(const Drawing&, const std::string& label);

// ---------- The title block ----------
// The commands that edit it (drawing_commands.cpp), each a change applied to the drawing as it is when it runs: one
// field's text ("" makes it automatic again), the template of the drawing (nullopt: the default; the sheets' own are
// dropped unless `keepSheets`) or of one sheet (nullopt: the drawing's), and the revision rows.
doc::Command titleFieldCommand(const DrawingId&, const std::string& key, const std::string& text,
                               const std::string& label);
doc::Command titleTemplateCommand(const DrawingId&, const std::optional<ray::drawing::TitleTemplate>&,
                                  const std::optional<ray::drawing::SheetId>& sheet, const std::string& label,
                                  bool keepSheets = false);
doc::Command revisionAddCommand(const DrawingId&, const ray::drawing::Revision&, const std::string& label);
doc::Command revisionEditCommand(const DrawingId&, std::size_t index, const ray::drawing::Revision&,
                                 const std::string& label);
// One member of a row ("rev", "description", "date" or "approved"); the others stay as they are when it runs.
doc::Command revisionFieldCommand(const DrawingId&, std::size_t index, const std::string& field,
                                  const std::string& text, const std::string& label);
doc::Command revisionRemoveCommand(const DrawingId&, std::size_t index, const std::string& label);

// ---------- View geometry ----------
// Thread-safe. Keeps the geometry of recent keys and, per view, the newest geometry it was given (shown while that
// view is out of date).
class ViewCache {
public:
    explicit ViewCache(std::size_t capacity = 256);
    ViewGeometryPtr find(const Hash256& key) const;
    ViewGeometryPtr latest(const ViewId& view) const;
    void store(const ViewId& view, ViewGeometryPtr geometry);
    void clear();

    // What a sheet needs: for each view with an input, its geometry if made (fresh), else its latest (stale);
    // the views whose input key is not in the cache are listed in `missing` with their inputs.
    struct Lookup {
        ray::drawing::SheetState state;
        std::vector<std::pair<ViewId, ViewInput>> missing;
    };
    Lookup lookup(const ray::drawing::SheetInputs& inputs) const;

private:
    mutable std::mutex mutex_;
    std::size_t capacity_;
    mutable std::map<Hash256, std::pair<ViewGeometryPtr, std::uint64_t>> byKey_; // geometry, last use
    std::map<ViewId, ViewGeometryPtr> latest_;
    mutable std::uint64_t clock_ = 0;
};

// The inputs of a sheet's views from a document and its build.
ray::drawing::SheetInputs sheetInputs(const doc::DocState&, const doc::BuildResult&, const Drawing&,
                                      std::size_t sheetIndex);

// The whole sheet with every view made now (worker; seconds for a large part), through `cache` when given (the made
// geometry is stored in it), with its annotations resolved (resolveAnnotations). Views that fail have their error on
// the sheet; the call fails only on Cancelled or when the drawing or sheet does not exist (NotFound).
Result<SheetGraphics> makeSheet(const doc::DocState&, const doc::BuildResult&, const DrawingId&, std::size_t sheetIndex,
                                JobContext&, ViewCache* cache = nullptr);

// ---------- Auxiliary views ----------
// The auxiliary views of the sheet whose reference edge (View::edgeRef) cannot be found in the build, and why ("Its
// edge resolves Broken: ...; the view keeps the direction it had"); put in SheetState::brokenRefs. The views keep
// their last edge (and frame). Worker (it resolves references).
std::map<ViewId, std::string> brokenViewReferences(const doc::BuildResult&, const Drawing&, std::size_t sheetIndex);

// ---------- Dimensions and annotations ----------
// Associativity: an annotation's references are persistent names (naming::TopoRef) of model edges and vertices. Each
// is resolved against the current build with the same resolver features and CAM use; only an Exact answer (or a
// Repaired one the user confirmed in the reference review) is used. Split, Merged, an unconfirmed Repaired and Broken
// make the annotation Broken (drawn with "?" for its value in Pen::Broken, PlacedAnnotation::reason saying why), never
// a value measured from another edge. Values come from the model's exact geometry projected into the view's frame.
// In a section view (and a detail of one) the view's cut is made again for the current build (ray_drawing/views.h
// sectionCut, shared with the view's lines): a model edge or vertex is measured as the piece the section shows (Broken
// when the section cuts it away or into pieces); a cut element (GeomRef::section) is found again from the faces it was
// cut from, each resolved as above (Split, Merged, unconfirmed Repaired and Broken make the annotation Broken), and the
// plane, which must cross them as many times as when it was picked.
//
// The sheet's annotations resolved: for each annotation of the sheet (by id) its references in view coordinates, its
// values, a hole callout's hole and the text as written (ray_drawing/annotations.h). Put the result in
// SheetState::annotations before drawing::composeSheet. Worker (a resolve reads the kernel: about a millisecond per
// reference). NotFound for a sheet index out of range; Cancelled when `cancel` is.
Result<ray::drawing::ResolvedAnnotations> resolveAnnotations(const doc::DocState&, const doc::BuildResult&,
                                                             const Drawing&, std::size_t sheetIndex,
                                                             const CancelToken* cancel = nullptr);

// What a pick on the sheet can attach to: a vertex, an edge's midpoint, a circle's or arc's centre, or a whole edge,
// of the projected geometry of a view. In a section view (and a detail of one) also the cut's edges and the vertices
// at their ends (the plane's lines on the model's faces: ray_drawing/views.h CutElement), and the model's edges and
// vertices the section shows (as the section shows them: an edge the plane trimmed is the piece left).
struct PickCandidate {
    enum class Shape : std::uint8_t { Point, Line, Circle, Arc, Curve };
    ViewId view;
    BodyId body;
    kernel::SubId sub{kernel::SubKind::Edge, 0};                 // the vertex or the edge, in the current build's shape
    ray::drawing::RefPoint point = ray::drawing::RefPoint::Edge; // Edge (a whole edge, or a vertex), Mid, Centre
    Shape shape = Shape::Point; // what the reference is: a point (vertex, midpoint, centre) or a whole edge's kind
    Vec2 at{};                  // sheet mm: the point, or the point of the edge nearest the pick
    double distance = 0;        // sheet mm from the pick
    Vec2 a{}, b{};              // sheet mm: a whole line's ends
    Vec2 centre{};              // sheet mm: a circle's or arc's centre
    double radius = 0;          // sheet mm: a circle's or arc's radius as seen (end on)
    // A section's cut element: `sub` is then the edge or vertex of the view's cut body (not of the build's shape),
    // `cutFaces` the build's faces it was cut from (sorted), `cutOrdinal` and `cutSiblings` which of the siblings those
    // faces give it is (CutElement). Empty `cutFaces` for every other candidate.
    std::vector<kernel::SubId> cutFaces;
    std::uint32_t cutOrdinal = 0, cutSiblings = 1;
};
// The candidates within `toleranceMm` (sheet mm) of `sheetPoint`: points (vertices, midpoints, centres) first, nearest
// first, then whole edges, nearest first. `graphics` and `state` are the sheet as drawn (composeSheet's input and
// output); a view whose geometry is out of date offers nothing (its lines are not the current model's). `view`: only
// that view's geometry.
std::vector<PickCandidate> pickGeometry(const doc::DocState&, const doc::BuildResult&, const Drawing&,
                                        std::size_t sheetIndex, const SheetGraphics& graphics,
                                        const ray::drawing::SheetState& state, Vec2 sheetPoint, double toleranceMm,
                                        std::optional<ViewId> view = std::nullopt);
// The reference a candidate stands for (its persistent name made from the build's element map; a cut element: a
// ray_drawing SectionRef, the references of the faces it was cut from and its name from sectionCutName). NotFound when
// its body is not built; InvalidArgument when the element (a cut element: one of its faces) has no name (it could not
// be found again).
Result<ray::drawing::GeomRef> makeReference(const doc::BuildResult&, const PickCandidate&);
// A free point (a leader's end on nothing), and an annotation's text position, from a sheet point: sheet mm from the
// view's position (PlacedView::position). NotFound when the sheet has no such view.
Result<ray::drawing::GeomRef> freeReference(const SheetGraphics&, const ViewId&, Vec2 sheetPoint);
Result<Vec2> textPosition(const SheetGraphics&, const ViewId&, Vec2 sheetPoint);

// The natural dimension for one or two picked references with its text at `textAt` (sheet mm): a circle: diameter; an
// arc: radius; a line: its length (horizontal, vertical or aligned as the line lies); two lines that cross: the angle;
// two references otherwise: a distance, horizontal when the text is above or below them, vertical when beside them,
// aligned when off both. nullopt for anything else (one point, three picks).
struct DimensionSuggestion {
    ray::drawing::AnnotationKind kind = ray::drawing::AnnotationKind::Linear;
    ray::drawing::LinearDir dir = ray::drawing::LinearDir::Horizontal;
};
std::optional<DimensionSuggestion> suggestDimension(const std::vector<PickCandidate>& picks, Vec2 textAt);

// Where the text of a new annotation goes so that it is clear of the sheet: not over a view's box, another
// annotation's text box or the title block (its cells, notes and revision table), and on the paper. `a` is the
// annotation as it would be added, its textPos where the user clicked: that says the side. `graphics` and `state` are
// the sheet as drawn without it (composeSheet's output and input). Existing annotations are never moved.
//   - a horizontal, vertical, aligned, baseline or chain dimension: its line square to its measuring direction on the
//     side of the view's box the click is nearer (below its middle: below; left of it: left), 1.5 x
//     DimStyle::baselineSpacing out from the box, then a baselineSpacing further each step, its text centred between
//     its extension lines;
//   - an ordinate set: likewise, square to the axis it measures;
//   - the others (diameter, radius, angle, hole callout, note, finish, datum, frame): from the click outward, away
//     from what it points at (an angle: from its lines' crossing, so it stays in the same sector), a text height a
//     step.
// The first clear place wins. Another view in the way ends that side (a dimension never jumps over a view); then the
// other side is tried the same way; when nothing is clear, the place overlapping least. Returns the text position
// (sheet mm from the view's position, as Annotation::textPos); a.textPos unchanged when the annotation does not
// measure (nothing to place by). NotFound for a sheet or view not on `graphics`; Cancelled. Worker (it resolves `a`).
Result<Vec2> placeText(const doc::DocState&, const doc::BuildResult&, const Drawing&, std::size_t sheetIndex,
                       const SheetGraphics& graphics, const ray::drawing::SheetState& state,
                       const ray::drawing::Annotation& a, const CancelToken* cancel = nullptr);

// The commands that edit annotations, one undo step each (drawing_commands.cpp): add to a sheet, replace by id,
// delete some, move one's text (Annotation::textPos).
doc::Command annotationAddCommand(const DrawingId&, const ray::drawing::SheetId&, const ray::drawing::Annotation&,
                                  const std::string& label = "Add Dimension");
doc::Command annotationEditCommand(const DrawingId&, const ray::drawing::Annotation&,
                                   const std::string& label = "Edit Dimension");
doc::Command annotationRemoveCommand(const DrawingId&, const std::vector<ray::drawing::AnnotationId>&,
                                     const std::string& label = "Delete Dimensions");
doc::Command annotationMoveCommand(const DrawingId&, const ray::drawing::AnnotationId&, Vec2 textPos,
                                   const std::string& label = "Move Dimension Text");
// ---------- The last good value of a broken dimension ----------
// Annotation::lastGood: the text as written when an annotation last measured, kept with it while it is Broken (drawn
// as stale, ray_drawing/sheet.h, never as a value). It must survive save and reload, so it is part of the document
// (and its hash), and it must take no undo step of its own. So the app (src/api app.cpp, after every executed or
// committed command and every redo of the latest step) waits for the rebuild of the new state to finish, works out
// lastGoodAmendment on a worker, and folds the result into that same undo step (doc::Document::amendTop, journalled as
// an Amend record): one undo goes back to the state before the change, with its own last values. A newer change, an
// undo or a close cancels the work; opening a document adds nothing.
//
// The command that sets them (drawing.annotation.remember; an empty text clears one), for one or more drawings. Not an
// action of the app: only the amendment above runs it.
using RememberedValues = std::vector<std::pair<ray::drawing::AnnotationId, std::vector<std::string>>>;
doc::Command annotationRememberCommand(const std::vector<std::pair<DrawingId, RememberedValues>>&,
                                       const std::string& label = "Keep Last Dimension Values");
doc::Command annotationRememberCommand(const DrawingId&, const RememberedValues&,
                                       const std::string& label = "Keep Last Dimension Values");
// What a step from `before` (built as `beforeBuild`) to `after` (built as `afterBuild`) does to the last good values,
// over every sheet of every drawing of `after`: an annotation that resolves Ok in `after` and keeps a value has it
// cleared; one that is Broken in `after` but resolved Ok in `before` (the same id, in the drawing of the same id) keeps
// the text it had there, unless it keeps that already. Pending ones are left alone. The same amendment moves the edges
// of auxiliary views (View::edgeA, edgeB) to where their model edge (View::edgeRef) now is on their parents, found
// as an annotation's reference is (Exact, or a confirmed repair; it must still be straight); first, so annotations on
// those views are measured in their new frames. An edge that cannot be found stays as it was (brokenViewReferences
// says why). nullopt when nothing changes (no drawings, or every value and edge as it should be). Worker (it resolves
// the annotations: about a millisecond per reference); Cancelled when `cancel` is.
Result<std::optional<doc::Command>> lastGoodAmendment(const doc::DocState& before, const doc::BuildResult& beforeBuild,
                                                      const doc::DocState& after, const doc::BuildResult& afterBuild,
                                                      const CancelToken* cancel = nullptr);

} // namespace ray::api::drawing
