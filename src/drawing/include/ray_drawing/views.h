// Making a drawing view's lines from the model (feature-gaps.md 2.4): the hidden-line projection of the view's
// bodies (ray_kernel/hlr.h) in the view's frame, in model millimetres. The sheet (sheet.h) scales and places it.
//
// Associativity: a view's geometry is a pure function of its ViewInput (the body shapes, by content hash, the frame
// and the options), so ViewInput::key() names it: the api caches geometry by key, and a view whose key changed after
// a rebuild is out of date until its geometry for the new key is made (on a worker; seconds for a large part).
#pragma once

#include <ray_drawing/model.h>

#include <ray/kernel.h>
#include <ray_kernel/hlr.h>

#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace ray::drawing {

// What a view is made from.
struct ViewInput {
    std::vector<kernel::Shape> shapes; // the bodies, in the document's body order
    std::vector<BodyId> bodies;        // parallel to shapes (not part of the key): HlrCurve::body indexes both
    ViewFrame frame;
    ViewKind kind = ViewKind::Base;
    bool hidden = false, tangent = true, centres = true;
    // Section, and a detail of a section: the cutting plane (a point and the normal pointing at the material
    // removed), in model mm; zero for other views.
    Vec3 planePoint{}, planeNormal{};
    // Detail: the circle in view coordinates (the parent's frame).
    Vec2 detailCentre{};
    double detailRadius = 0;
    Hash256 key() const; // of everything above (shapes by content hash)
};

// A closed loop of a section's cut face, in view coordinates; the outer loops and the holes of the faces cut, for
// hatching (even-odd).
using Loop = std::vector<Vec2>;

// ---------- A section's cut ----------
// The bodies a section shows, cut by its plane (kernel::boolean, Cut, with a box on the removed side), and where each
// element of a cut body came from, read from the boolean's history: the cut body's faces Modified from the input body's
// faces (input 0) or from the box's face on the plane (input 1: the CUT FACES, which the section hatches), its edges
// and vertices Modified from the input body's.
//
// A cut element is an edge or vertex of a cut face (it lies on the plane): where the plane crosses the model's faces.
// The model has no such element, so it is named from the model faces it was cut from (sectionCutName): an edge from the
// one model face the plane crossed there (the cut body's other face at the edge, Modified from it), a vertex from the
// model faces around it (two or more). One face may give several (a hole's wall crossed along its axis gives two lines,
// a U-shaped face two pieces of line): siblings, told apart by an ordinal, their order in the view (by x, then y, of an
// edge's midpoint (a circle's centre) or of the vertex; on a 1e-4 mm grid), as TopoName's ordinal tells siblings apart
// as a last resort. A dimension refers to one by those faces' persistent names, the ordinal and the sibling count
// (model.h SectionRef): it is found again in the cut of the current build only where its faces resolve to one face each
// and the plane crosses them the same number of times.
struct CutElement {
    kernel::SubId sub;                // the cut body's edge or vertex
    std::vector<kernel::SubId> faces; // the input body's faces it was cut from, sorted (an edge: one; a vertex: two+)
    std::uint32_t ordinal = 0;        // 0: alone; else 1-based among the siblings (same kind, same faces) in view order
    std::uint32_t siblings = 1;       // how many there are of them (1: alone)
};
struct CutBody {
    std::uint32_t input = 0; // index into ViewInput::shapes and ViewInput::bodies
    kernel::Shape shape;     // the body as the section shows it: cut, or the input body itself when the plane misses it
    bool whole = false;      // the plane missed it: `shape` is the input body, every element is itself
    // The input body's edges and vertices and their pieces in `shape` (an element cut away has none), and the other way
    // round: the input body's element a piece of `shape` is (or is part of), when exactly one.
    std::map<kernel::SubId, std::vector<kernel::SubId>> pieces;
    std::map<kernel::SubId, kernel::SubId> origins;
    std::vector<CutElement> cuts; // the edges and vertices on the cutting plane, by sub
    // The pieces of an input element (itself when whole), and the input element of one of `shape` (nullopt: none,
    // a cut element, or more than one).
    std::vector<kernel::SubId> piecesOf(kernel::SubId input) const;
    std::optional<kernel::SubId> originOf(kernel::SubId sub) const;
    const CutElement* cutOf(kernel::SubId sub) const;
};
struct SectionCut {
    Hash256 key;                 // cutKey of the input it was made for
    std::vector<CutBody> bodies; // in input order; a body wholly on the removed side is left out
    std::vector<Loop> hatch;     // the cut faces' loops, in view coordinates
    const CutBody* body(std::uint32_t input) const;
};
using SectionCutPtr = std::shared_ptr<const SectionCut>;

// Whether the input is cut by a plane (a section, and a detail of a section).
bool sectioned(const ViewInput&);
// The key of an input's cut: the shapes by content hash, the plane and the frame.
Hash256 cutKey(const ViewInput&);
// The input's cut (worker: a boolean per body). The last few cuts made are kept by key and shared (the view's lines and
// the annotations resolved on it use the same cut), so a second call for the same key costs nothing. InvalidArgument
// for an input that is not sectioned; KernelFailure; Cancelled.
Result<SectionCutPtr> sectionCut(const ViewInput&, JobContext&);

// The persistent name of a cut element of section view `view` (its TopoName): origin the view's id taken as the
// "feature" that made it, role "section.cut" (an edge) or "section.vertex", parents the names of the model faces it was
// cut from (sorted), the ordinal and sibling count of CutElement. Deterministic; the id hashes all of it.
naming::TopoName sectionCutName(const ViewId& view, kernel::SubKind kind, std::vector<Hash256> parents,
                                std::uint32_t ordinal, std::uint32_t siblings);

struct ViewGeometry {
    kernel::HlrResult hlr;   // the lines, in view coordinates (mm, model size)
    Vec2 anchor{};           // the view point the view's position places: the centre of the bodies' box
    std::vector<Loop> hatch; // Section: the cut faces
    Hash256 key;
    // A sectioned view's cut (sectioned()): HlrCurve::body indexes cut->bodies, and HlrCurve::edge is an edge of that
    // cut body's shape. Null for other views: HlrCurve::body indexes ViewInput::shapes.
    SectionCutPtr cut;
};
using ViewGeometryPtr = std::shared_ptr<const ViewGeometry>;

// The view point the view's position places (ViewGeometry::anchor) for these shapes, cheaply (no hidden lines): the
// centre of the bodies' box in the view's frame; a detail view's circle centre.
Result<Vec2> viewAnchor(const ViewInput&);

// The view's lines. Section: the bodies cut by the plane, looked at from the side of the normal's opposite. Detail:
// the lines inside the circle (the anchor is the circle's centre). Worker only; KernelFailure, Cancelled.
Result<ViewGeometryPtr> makeViewGeometry(const ViewInput&, JobContext&);

// The input of every view of a sheet, given the shapes of the drawing's bodies (`bodyShapes`, by body, every part body
// the views may show; a view listing no bodies shows all of them). Views whose frame cannot be made are left out with
// their error in `errors`.
struct SheetInputs {
    std::map<ViewId, ViewInput> inputs;
    std::map<ViewId, Error> errors;
};
SheetInputs sheetInputs(const Sheet&, const std::vector<std::pair<BodyId, kernel::Shape>>& bodyShapes);

} // namespace ray::drawing
