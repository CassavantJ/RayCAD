// 2D drawings for the UI, scripts and tests (ray_api/drawing.h).
#include <ray_api/drawing.h>

#include <ray/cam.h>

#include <algorithm>
#include <cmath>

namespace ray::api::drawing {
namespace {

using namespace ray::drawing;

constexpr double kGap = 25;       // mm on the sheet between views (room for dimensions)
constexpr double kTitleClear = 8; // mm above the title block

// Ids from a seed: BLAKE3(seed, n) made into a version 4 UUID; random for a nil seed.
class Ids {
public:
    explicit Ids(Uuid seed) : seed_(seed) {}
    Uuid next()
    {
        if (seed_ == Uuid{}) {
            return Uuid::generate();
        }
        Hasher h;
        h.bytes(std::as_bytes(std::span<const std::uint8_t>(seed_.bytes.data(), seed_.bytes.size())));
        const std::uint64_t n = counter_++;
        h.bytes(std::as_bytes(std::span<const std::uint64_t>(&n, 1)));
        const Hash256 d = h.finish();
        Uuid u;
        std::copy_n(d.bytes.begin(), 16, u.bytes.begin());
        u.bytes[6] = static_cast<std::uint8_t>((u.bytes[6] & 0x0F) | 0x40);
        u.bytes[8] = static_cast<std::uint8_t>((u.bytes[8] & 0x3F) | 0x80);
        return u;
    }

private:
    Uuid seed_;
    std::uint64_t counter_ = 0;
};

// Standard scales, largest first.
const Scale kScales[] = {{10, 1}, {5, 1},  {2, 1},  {1, 1},   {1, 2},  {1, 5},
                         {1, 10}, {1, 20}, {1, 50}, {1, 100}, {1, 200}};

std::string materialName(const doc::DocState& state)
{
    if (state.settings.material.value == Uuid{} || !state.cam) {
        return {};
    }
    const auto it = state.cam->materials.find(state.settings.material);
    return it != state.cam->materials.end() ? it->second.item.name : std::string();
}

Vec2 placeOn(Vec2 from, Side side, double distance)
{
    switch (side) {
    case Side::Right:
        return {from.x + distance, from.y};
    case Side::Left:
        return {from.x - distance, from.y};
    case Side::Top:
        return {from.x, from.y + distance};
    case Side::Bottom:
        return {from.x, from.y - distance};
    }
    return from;
}

} // namespace

std::vector<std::pair<BodyId, kernel::Shape>> partShapes(const doc::DocState& state, const doc::BuildResult& build)
{
    std::vector<std::pair<BodyId, kernel::Shape>> out;
    for (const doc::Body& b : state.bodies) {
        if (b.role != doc::Body::Role::Part) {
            continue;
        }
        const auto it = build.bodies.find(b.id);
        if (it != build.bodies.end() && !it->second.shape.isNull()) {
            out.emplace_back(b.id, it->second.shape);
        }
    }
    return out;
}

Result<Drawing> newDrawing(const doc::DocState& state, const doc::BuildResult& build, const NewDrawingOptions& options)
{
    const auto shapes = partShapes(state, build);
    if (shapes.empty()) {
        return tl::unexpected(Error{ErrorCode::InvalidArgument, "There is no part to make a drawing of", {}});
    }
    Box3 box{{1e300, 1e300, 1e300}, {-1e300, -1e300, -1e300}};
    for (const auto& [id, shape] : shapes) {
        const Box3 b = kernel::bounds(shape);
        box.min = {std::min(box.min.x, b.min.x), std::min(box.min.y, b.min.y), std::min(box.min.z, b.min.z)};
        box.max = {std::max(box.max.x, b.max.x), std::max(box.max.y, b.max.y), std::max(box.max.z, b.max.z)};
    }
    const double a = std::max(box.max.x - box.min.x, 1e-3); // X: width in front and top
    const double b = std::max(box.max.y - box.min.y, 1e-3); // Y: depth (top's height, right's width)
    const double c = std::max(box.max.z - box.min.z, 1e-3); // Z: height in front and right

    Ids ids(options.seed);
    Drawing d;
    d.id = DrawingId{ids.next()};
    d.name = options.name;
    d.units = options.units;
    for (const doc::Body& body : state.bodies) {
        if (body.role == doc::Body::Role::Part) {
            d.fields["title"] = body.name;
            d.fields["partNumber"] = body.name;
            break;
        }
    }
    if (const std::string m = materialName(state); !m.empty()) {
        d.fields["material"] = m;
    }
    if (!options.date.empty()) {
        d.fields["date"] = options.date;
    }
    if (!options.drawnBy.empty()) {
        d.fields["drawnBy"] = options.drawnBy;
    }

    Sheet sheet;
    sheet.id = SheetId{ids.next()};
    sheet.name = "Sheet 1";
    sheet.size = options.size ? *options.size : options.units == UnitSystem::Inch ? SheetSize::AnsiB : SheetSize::A3;
    sheet.projection = options.projection;
    const Vec2 size = sheetSizeMm(sheet);
    const TitleTemplate title = defaultTitleTemplate();
    // The area for views: inside the border, above the title block.
    const double x0 = title.margin + 10, x1 = size.x - title.margin - 10;
    const double y0 = title.margin + title.height + kTitleClear, y1 = size.y - title.margin - 10;
    const double availW = x1 - x0, availH = y1 - y0;
    // Front, the side view and the top view in an L, centred in the area; the isometric view in the corner the L
    // leaves free, at the sheet's scale or the largest standard scale below it that fits there.
    Scale scale = kScales[std::size(kScales) - 1];
    for (const Scale& s : kScales) {
        const double k = s.value();
        if (k * (a + b) + kGap <= availW && k * (c + b) + kGap <= availH) {
            scale = s;
            break;
        }
    }
    sheet.scale = scale;
    const double k = scale.value();

    // Third angle puts the top view above the front and the right side view to its right; first angle the top
    // below and the right side to the left.
    const Side topAt = placementSide(Side::Top, options.projection);
    const Side rightAt = placementSide(Side::Right, options.projection);
    const double blockW = k * (a + b) + kGap, blockH = k * (c + b) + kGap;
    const double left = x0 + (availW - blockW) / 2;
    const double bottom = y0 + (availH - blockH) / 2;
    Vec2 front{};
    front.x = rightAt == Side::Right ? left + k * a / 2 : left + k * b + kGap + k * a / 2;
    front.y = topAt == Side::Top ? bottom + k * c / 2 : bottom + k * b + kGap + k * c / 2;

    View fv;
    fv.id = ViewId{ids.next()};
    fv.name = "Front";
    fv.kind = ViewKind::Base;
    fv.orient = Orient::Front;
    fv.position = front;
    sheet.views.push_back(fv);

    View top;
    top.id = ViewId{ids.next()};
    top.name = "Top";
    top.kind = ViewKind::Projected;
    top.parent = fv.id;
    top.side = Side::Top;
    top.position = placeOn(front, topAt, k * (c + b) / 2 + kGap);
    sheet.views.push_back(top);

    View right;
    right.id = ViewId{ids.next()};
    right.name = "Right";
    right.kind = ViewKind::Projected;
    right.parent = fv.id;
    right.side = Side::Right;
    right.position = placeOn(front, rightAt, k * (a + b) / 2 + kGap);
    sheet.views.push_back(right);

    if (options.iso) {
        View iso;
        iso.id = ViewId{ids.next()};
        iso.name = "Isometric";
        iso.kind = ViewKind::Base;
        iso.orient = Orient::Iso;
        iso.showTangent = false;
        iso.showCentreLines = false;
        // The free corner: beside the top view, over (or under) the side view, out to the edge of the area.
        const double gx0 = rightAt == Side::Right ? right.position.x - k * b / 2 : x0;
        const double gx1 = rightAt == Side::Right ? x1 : right.position.x + k * b / 2;
        const double gy0 = topAt == Side::Top ? top.position.y - k * b / 2 : y0;
        const double gy1 = topAt == Side::Top ? y1 : top.position.y + k * b / 2;
        std::vector<kernel::Shape> all;
        for (const auto& [id, shape] : shapes) {
            all.push_back(shape);
        }
        auto frame = baseFrame(iso);
        auto extent = frame ? kernel::projectedBounds(all, {frame->dir, frame->up}) : Result<Box3>(Box3{});
        const double wI = extent ? extent->max.x - extent->min.x : a + b;
        const double hI = extent ? extent->max.y - extent->min.y : b + c;
        Scale isoScale = kScales[std::size(kScales) - 1];
        for (const Scale& s : kScales) {
            if (s.value() <= k && s.value() * wI <= gx1 - gx0 - 10 && s.value() * hI <= gy1 - gy0 - 10) {
                isoScale = s;
                break;
            }
        }
        if (isoScale != scale) {
            iso.scale = isoScale;
        }
        iso.position = {(gx0 + gx1) / 2, (gy0 + gy1) / 2};
        sheet.views.push_back(iso);
    }
    d.sheets.push_back(std::move(sheet));
    return d;
}

doc::Command addCommand(const Drawing& d, const std::string& label)
{
    return doc::Command{"drawing.add", R"({"drawing":)" + doc::drawingToJson(d) + "}", label};
}

doc::Command setCommand(const Drawing& d, const std::string& label)
{
    return doc::Command{"drawing.set", R"({"drawing":)" + doc::drawingToJson(d) + "}", label};
}

// ---------- ViewCache ----------
ViewCache::ViewCache(std::size_t capacity) : capacity_(std::max<std::size_t>(capacity, 8)) {}

ViewGeometryPtr ViewCache::find(const Hash256& key) const
{
    std::lock_guard lock(mutex_);
    auto it = byKey_.find(key);
    if (it == byKey_.end()) {
        return nullptr;
    }
    it->second.second = ++clock_;
    return it->second.first;
}

ViewGeometryPtr ViewCache::latest(const ViewId& view) const
{
    std::lock_guard lock(mutex_);
    auto it = latest_.find(view);
    return it == latest_.end() ? nullptr : it->second;
}

void ViewCache::store(const ViewId& view, ViewGeometryPtr geometry)
{
    if (!geometry) {
        return;
    }
    std::lock_guard lock(mutex_);
    latest_[view] = geometry;
    byKey_[geometry->key] = {geometry, ++clock_};
    while (byKey_.size() > capacity_) {
        auto oldest = byKey_.begin();
        for (auto it = byKey_.begin(); it != byKey_.end(); ++it) {
            if (it->second.second < oldest->second.second) {
                oldest = it;
            }
        }
        byKey_.erase(oldest);
    }
}

void ViewCache::clear()
{
    std::lock_guard lock(mutex_);
    byKey_.clear();
    latest_.clear();
}

ViewCache::Lookup ViewCache::lookup(const SheetInputs& inputs) const
{
    Lookup out;
    for (const auto& [id, e] : inputs.errors) {
        out.state.errors[id] = e.message;
    }
    for (const auto& [id, input] : inputs.inputs) {
        if (ViewGeometryPtr g = find(input.key())) {
            out.state.geometry[id] = g;
            continue;
        }
        if (ViewGeometryPtr old = latest(id)) {
            out.state.geometry[id] = old;
        }
        out.state.stale.insert(id);
        out.missing.emplace_back(id, input);
    }
    return out;
}

SheetInputs sheetInputs(const doc::DocState& state, const doc::BuildResult& build, const Drawing& d,
                        std::size_t sheetIndex)
{
    if (sheetIndex >= d.sheets.size()) {
        return {};
    }
    return ray::drawing::sheetInputs(d.sheets[sheetIndex], partShapes(state, build));
}

Result<SheetGraphics> makeSheet(const doc::DocState& state, const doc::BuildResult& build, const DrawingId& id,
                                std::size_t sheetIndex, JobContext& ctx, ViewCache* cache)
{
    const Drawing* d = state.drawings ? state.drawings->find(id) : nullptr;
    if (d == nullptr || sheetIndex >= d->sheets.size()) {
        return tl::unexpected(Error{ErrorCode::NotFound, "The drawing or sheet does not exist", {}});
    }
    ViewCache local;
    ViewCache& c = cache != nullptr ? *cache : local;
    const SheetInputs inputs = sheetInputs(state, build, *d, sheetIndex);
    ViewCache::Lookup look = c.lookup(inputs);
    for (const auto& [view, input] : look.missing) {
        if (auto st = ctx.cancel.check(); !st) {
            return tl::unexpected(st.error());
        }
        auto g = makeViewGeometry(input, ctx);
        if (!g) {
            if (g.error().code == ErrorCode::Cancelled) {
                return tl::unexpected(g.error());
            }
            look.state.errors[view] = g.error().message;
            look.state.geometry.erase(view);
        } else {
            c.store(view, *g);
            look.state.geometry[view] = *g;
        }
        look.state.stale.erase(view);
    }
    auto resolved = resolveAnnotations(state, build, *d, sheetIndex, &ctx.cancel);
    if (!resolved) {
        return tl::unexpected(resolved.error());
    }
    look.state.annotations = std::move(*resolved);
    return composeSheet(*d, sheetIndex, look.state);
}

} // namespace ray::api::drawing
