// 2D drawings (feature-gaps.md 2.4) for the UI, scripts and tests, without Qt: a new drawing laid out from the
// document's part, the shapes its views show, a cache of view geometry that keeps views associative with the model,
// and the sheet ready to draw or write as DXF. PDF and print are in src/ui (QPainter over the same SheetGraphics).
//
// Associativity: a view's geometry is keyed by its ViewInput::key() (the body shapes' content hashes, the frame and
// the options). After a rebuild a view whose key changed is out of date: the sheet still shows its last geometry,
// marked stale, until the new geometry is made on a worker (ViewCache::missing lists what to make).
#pragma once

#include <ray/document.h>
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
};
// A drawing of the document's part: one sheet with a front view, the views from the top and the right (projected,
// placed by the projection angle), and an isometric view, at the largest standard scale (1:1, 1:2, 1:5, 1:10, ...,
// or 2:1, 5:1, 10:1) whose views fit the sheet above the title block. Fields: the title and part name from the
// first part body's name, the material from the document, the date and drawn-by given. InvalidArgument when the
// build has no part body.
Result<Drawing> newDrawing(const doc::DocState&, const doc::BuildResult&, const NewDrawingOptions&);

// The command that adds or replaces a drawing: {"drawing": ...} for drawing.add / drawing.set.
doc::Command addCommand(const Drawing&, const std::string& label);
doc::Command setCommand(const Drawing&, const std::string& label);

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
// geometry is stored in it). Views that fail have their error on the sheet; the call fails only on Cancelled or when
// the drawing or sheet does not exist (NotFound).
Result<SheetGraphics> makeSheet(const doc::DocState&, const doc::BuildResult&, const DrawingId&, std::size_t sheetIndex,
                                JobContext&, ViewCache* cache = nullptr);

} // namespace ray::api::drawing
