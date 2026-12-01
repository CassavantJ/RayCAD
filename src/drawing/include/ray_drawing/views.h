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

#include <memory>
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

struct ViewGeometry {
    kernel::HlrResult hlr;   // the lines, in view coordinates (mm, model size)
    Vec2 anchor{};           // the view point the view's position places: the centre of the bodies' box
    std::vector<Loop> hatch; // Section: the cut faces
    Hash256 key;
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
