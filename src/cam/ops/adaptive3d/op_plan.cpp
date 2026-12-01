// The 3D adaptive roughing operation's plan (op.h): parameters, checks, the part mesh, the boundary, the levels, the
// area at each level against the part's shadow, planAdaptive per level, the passes, the statistics and the linking
// options. Every rule is stated in op.h; this file follows them in its order. Deterministic: integer nanometres,
// std::map and sorted vectors only.
#include "op.h"

#include "../adaptive2d/op.h" // kAdaptive* constants and percentileByLength, shared with adaptive2d
#include "../op_params.h"
#include "../plunge_entry.h"
#include "../rest.h"
#include "../surface3d/part_mesh.h"
#include "../surface3d/shadow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <set>
#include <utility>

// Returns the error of a Status or Result expression.
#define RAY_A3D_TRY(expr)                                                                                              \
    do {                                                                                                               \
        if (auto ray_a3d_status_ = (expr); !ray_a3d_status_) {                                                         \
            return tl::unexpected(std::move(ray_a3d_status_.error()));                                                 \
        }                                                                                                              \
    } while (false)
#define RAY_A3D_CAT2(a, b) a##b
#define RAY_A3D_CAT(a, b) RAY_A3D_CAT2(a, b)
// `lhs = *expr`, or returns the error of the Result expression.
#define RAY_A3D_ASSIGN(lhs, expr)                                                                                      \
    auto RAY_A3D_CAT(ray_a3d_result_, __LINE__) = (expr);                                                              \
    if (!RAY_A3D_CAT(ray_a3d_result_, __LINE__)) {                                                                     \
        return tl::unexpected(std::move(RAY_A3D_CAT(ray_a3d_result_, __LINE__).error()));                              \
    }                                                                                                                  \
    lhs = std::move(*RAY_A3D_CAT(ray_a3d_result_, __LINE__))

namespace ray::cam::ops {

namespace {

namespace ad = adaptive2d;
using geom2d::Path;
using geom2d::Pt;
using geom2d::Region;
using geom2d::Regions;

tl::unexpected<Error> failure(ErrorCode code, std::string message)
{
    return tl::unexpected(Error{code, std::move(message), {}});
}
tl::unexpected<Error> invalid(std::string message)
{
    return failure(ErrorCode::InvalidArgument, std::move(message));
}
tl::unexpected<Error> cannot(std::string message)
{
    return failure(ErrorCode::ToolpathFailed, std::move(message));
}

// ---------- Words (as adaptive2d's) ----------

std::string mmText(Nm nm)
{
    std::int64_t um = nm / 1000;
    std::int64_t rest = nm % 1000;
    if (rest < 0) {
        rest += 1000;
        --um;
    }
    if (rest > 500 || (rest == 500 && (um % 2) != 0)) {
        ++um;
    }
    const bool negative = um < 0;
    const std::uint64_t a = negative ? static_cast<std::uint64_t>(-(um + 1)) + 1 : static_cast<std::uint64_t>(um);
    std::string out = (negative ? "-" : "") + std::to_string(a / 1000);
    std::uint64_t frac = a % 1000;
    if (frac != 0) {
        std::string digits = std::to_string(frac);
        digits.insert(0, 3 - digits.size(), '0');
        while (!digits.empty() && digits.back() == '0') {
            digits.pop_back();
        }
        out += "." + digits;
    }
    return out;
}
std::string mmText(double mm)
{
    return std::isfinite(mm) && std::abs(mm) < 1e12 ? mmText(toNm(mm)) : std::string("?");
}
std::string at(Pt p)
{
    return "X" + mmText(p.x) + " Y" + mmText(p.y);
}

const char* toolWord(lib::ToolType t)
{
    switch (t) {
    case lib::ToolType::FlatEndMill:
        return "flat end mill";
    case lib::ToolType::BallEndMill:
        return "ball end mill";
    case lib::ToolType::BullEndMill:
        return "bull nose end mill";
    case lib::ToolType::ChamferMill:
        return "chamfer mill";
    case lib::ToolType::FaceMill:
        return "face mill";
    case lib::ToolType::SpotDrill:
        return "spot drill";
    case lib::ToolType::Drill:
        return "drill";
    case lib::ToolType::Tap:
        return "tap";
    case lib::ToolType::Reamer:
        return "reamer";
    case lib::ToolType::BoringBar:
        return "boring bar";
    case lib::ToolType::ThreadMill:
        return "thread mill";
    case lib::ToolType::EngraveCutter:
        return "engraving cutter";
    }
    return "tool";
}

std::int64_t roundHalfEven(double v)
{
    return static_cast<std::int64_t>(std::nearbyint(v));
}

Pt middleOf(const Regions& rs)
{
    geom2d::Bounds b;
    for (const Region& r : rs) {
        const geom2d::Bounds rb = geom2d::bounds(r);
        if (rb.empty) {
            continue;
        }
        if (b.empty) {
            b = rb;
        } else {
            b.min = Pt{std::min(b.min.x, rb.min.x), std::min(b.min.y, rb.min.y)};
            b.max = Pt{std::max(b.max.x, rb.max.x), std::max(b.max.y, rb.max.y)};
        }
    }
    return b.empty ? Pt{} : Pt{b.min.x + (b.max.x - b.min.x) / 2, b.min.y + (b.max.y - b.min.y) / 2};
}

// adaptive2d's machinistWords: the engine's "(x, y) mm" as "X.. Y..", "region" as "area", no "adaptive: " prefix.
std::string machinistWords(std::string m)
{
    const std::string prefix = "adaptive: ";
    if (m.rfind(prefix, 0) == 0) {
        m.erase(0, prefix.size());
    }
    for (std::size_t from = 0;;) {
        const std::size_t open = m.find('(', from);
        if (open == std::string::npos) {
            break;
        }
        const std::size_t comma = m.find(", ", open);
        const std::size_t close = m.find(") mm", open);
        if (comma == std::string::npos || close == std::string::npos || comma > close) {
            from = open + 1;
            continue;
        }
        const std::string x = m.substr(open + 1, comma - open - 1);
        const std::string y = m.substr(comma + 2, close - comma - 2);
        const bool numbers = !x.empty() && !y.empty() && x.find_first_not_of("-0123456789.") == std::string::npos &&
                             y.find_first_not_of("-0123456789.") == std::string::npos;
        if (!numbers) {
            from = open + 1;
            continue;
        }
        const std::string words = "X" + x + " Y" + y;
        m.replace(open, close + 4 - open, words);
        from = open + words.size();
    }
    for (std::size_t p = m.find("region"); p != std::string::npos; p = m.find("region", p + 4)) {
        m.replace(p, 6, "area");
    }
    return m;
}

std::string whereIn(const std::string& m)
{
    const std::size_t x = m.find(" X");
    if (x == std::string::npos) {
        return {};
    }
    const std::size_t y = m.find(" Y", x + 2);
    if (y == std::string::npos) {
        return {};
    }
    std::size_t end = y + 2;
    while (end < m.size() &&
           (std::isdigit(static_cast<unsigned char>(m[end])) != 0 || m[end] == '.' || m[end] == '-')) {
        ++end;
    }
    return m.substr(x + 1, end - x - 1);
}

// ---------- Parameters ----------

struct Params {
    double stepoverPercent = 10;
    double stepdown = 2;
    double reducedFeedPercent = 50;
    double radial = 0, axial = 0;
    std::string entry = "helix";
    double helixPercent = 75, helixMinPercent = 30;
    double rampAngle = 2;
    bool restPrevious = false;
};

const OpSchema* adaptive3dSchema()
{
    static const std::shared_ptr<const OpSchema> schema = [] {
        auto loaded = OpSchema::load(embeddedOpSchema("adaptive3d"));
        return loaded ? *loaded : std::shared_ptr<const OpSchema>();
    }();
    return schema.get();
}

Result<Params> readParams(std::string_view paramsJson)
{
    const OpSchema* schema = adaptive3dSchema();
    if (schema == nullptr) {
        return failure(ErrorCode::Internal, "The 3D adaptive operation's parameter schema does not load");
    }
    auto p = schema->read(paramsJson);
    if (!p) {
        return tl::unexpected(p.error());
    }
    Params out;
    out.stepoverPercent = p->number("stepover");
    out.stepdown = p->number("stepdown");
    out.reducedFeedPercent = p->number("reducedFeed");
    out.radial = p->number("stockToLeaveRadial");
    out.axial = p->number("stockToLeaveAxial");
    out.entry = p->text("entry");
    out.helixPercent = p->number("helixDiameter");
    out.helixMinPercent = p->number("helixMinDiameter");
    out.rampAngle = p->number("rampAngle");
    out.restPrevious = p->text("restMachining") == "previous";
    return out;
}

// ---------- Small geometry ----------

Region rectangle(Pt lo, Pt hi)
{
    Path p;
    p.start = lo;
    p.closed = true;
    for (const Pt& q : {Pt{hi.x, lo.y}, hi, Pt{lo.x, hi.y}, lo}) {
        p.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, q, {}, 0});
    }
    return geom2d::canonicalize(Region{geom2d::canonicalize(std::move(p)), {}});
}

double lengthOf(const std::vector<Pt>& pts)
{
    double s = 0;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        s += dmath::hypot(static_cast<double>(pts[i].x - pts[i - 1].x), static_cast<double>(pts[i].y - pts[i - 1].y));
    }
    return s;
}

// Whether a and b overlap in a part wider than 2 kFaceMeetNm (area_depths.h's rule).
constexpr Nm kFaceMeetNm = 5'000;
Result<bool> meets(const Regions& a, const Regions& b, JobContext& ctx)
{
    if (a.empty() || b.empty()) {
        return false;
    }
    auto both = geom2d::intersect(a, b, ctx);
    if (!both) {
        return tl::unexpected(both.error());
    }
    if (both->empty()) {
        return false;
    }
    auto wide = geom2d::offset(*both, -kFaceMeetNm, ctx);
    if (!wide) {
        return tl::unexpected(wide.error());
    }
    return !wide->empty();
}

// What a level's engine call was given, for reuse.
struct EngineKey {
    Regions regions, stock, cleared;
    bool finishing = true;
    bool operator==(const EngineKey& o) const
    {
        return regions == o.regions && stock == o.stock && cleared == o.cleared && finishing == o.finishing;
    }
};

struct Level {
    Nm z = 0;
    bool flat = false;
};

// ---------- The plan ----------

class Planner {
public:
    Planner(const GenerateInput& in, JobContext& ctx) : in_(in), ctx_(ctx) {}

    Result<Adaptive3dPlan> run(Adaptive3dStage stage)
    {
        auto params = readParams(in_.op.paramsJson);
        if (!params) {
            return tl::unexpected(params.error());
        }
        p_ = *params;
        RAY_A3D_TRY(checkTool());
        RAY_A3D_TRY(checkCutting());
        RAY_A3D_TRY(checkHeights());
        RAY_A3D_TRY(checkSelection());
        RAY_A3D_TRY(stockBox());
        if (stage == Adaptive3dStage::Checks) {
            return std::move(plan_);
        }
        RAY_A3D_TRY(mesh());
        RAY_A3D_TRY(faces());
        RAY_A3D_TRY(boundary());
        RAY_A3D_TRY(levels());
        RAY_A3D_TRY(checkReach());
        options();
        RAY_A3D_TRY(stockSlices());
        RAY_A3D_TRY(cutLevels());
        return std::move(plan_);
    }

private:
    const lib::Tool& tool() const { return in_.tool; }
    std::string toolText() const { return "the " + mmText(tool().diameter) + " mm " + toolWord(tool().type); }

    // ---------- Checks ----------

    Status checkTool()
    {
        const lib::Tool& t = tool();
        if (!(t.diameter > 0) || !std::isfinite(t.diameter) || t.diameter > 1000) {
            return invalid("The tool has no usable diameter");
        }
        if (t.type != lib::ToolType::FlatEndMill && t.type != lib::ToolType::BullEndMill &&
            t.type != lib::ToolType::BallEndMill) {
            return invalid(
                std::string("3D adaptive roughing needs a flat, bull nose or ball end mill; the tool is a ") +
                toolWord(t.type));
        }
        r_ = toNm(t.diameter) / 2;
        if (r_ < 50'000) {
            return invalid("The tool is too small for adaptive roughing (" + mmText(t.diameter) +
                           " mm; at least 0.1 mm)");
        }
        if (t.type == lib::ToolType::BullEndMill) {
            const Nm cr = std::isfinite(t.cornerRadius) ? toNm(std::max(0.0, t.cornerRadius)) : 0;
            if (cr >= r_) {
                return invalid("The bull nose end mill's corner radius (" + mmText(t.cornerRadius) +
                               " mm) is not smaller than its radius: use a ball end mill");
            }
            tip_ = cr;
        } else if (t.type == lib::ToolType::BallEndMill) {
            tip_ = r_;
        }
        stepdown_ = toNm(p_.stepdown);
        if (stepdown_ < 1000) {
            return invalid("The stepdown is under 0.001 mm: make it larger");
        }
        if (t.fluteLength > 0 && stepdown_ > toNm(t.fluteLength)) {
            return invalid("The stepdown (" + mmText(stepdown_) + " mm) is longer than the tool's flutes (" +
                           mmText(t.fluteLength) + " mm)");
        }
        radial_ = toNm(p_.radial);
        axial_ = toNm(p_.axial);
        helixD_ = geom2d::roundNm(static_cast<double>(2 * r_) * p_.helixPercent / 100.0);
        helixMinD_ = geom2d::roundNm(static_cast<double>(2 * r_) * p_.helixMinPercent / 100.0);
        if (helixMinD_ > helixD_) {
            return invalid("The smallest helix (" + mmText(p_.helixMinPercent) + " %) is larger than the helix (" +
                           mmText(p_.helixPercent) + " %): make it at most the helix diameter");
        }
        // Links lift over the ridges a round tool leaves between passes (op.h PASSES).
        const double fraction = p_.stepoverPercent / 100.0;
        const Nm spacing = std::min<Nm>(2 * r_, geom2d::roundNm(2.0 * fraction * static_cast<double>(2 * r_)));
        const Nm ridge = ridgeHeightNm(r_, tip_, spacing);
        lift_ = std::max<Nm>(kAdaptiveLinkLiftNm, ridge > 0 ? ridge + kRidgeClearNm : 0);
        entryClearance_ = std::max<Nm>(kAdaptiveEntryClearanceNm, ridge > 0 ? ridge + kRidgeClearNm : 0);
        return {};
    }

    Status checkCutting()
    {
        const CuttingData& c = in_.op.cutting;
        const double rpm = c.spindleRpm;
        if (!(rpm > 0) || !std::isfinite(rpm)) {
            return invalid("Set a spindle speed");
        }
        if (!c.clockwise) {
            return invalid("The spindle is set to turn counter-clockwise (M4): a right-hand " +
                           std::string(toolWord(tool().type)) + " does not cut that way; set it clockwise (M3)");
        }
        if (in_.machine.maxRpm > 0 && rpm > in_.machine.maxRpm) {
            return invalid("The spindle speed " + mmText(rpm) + " rpm is above the machine's maximum of " +
                           mmText(in_.machine.maxRpm) + " rpm");
        }
        if (in_.machine.minRpm > 0 && rpm < in_.machine.minRpm) {
            return invalid("The spindle speed " + mmText(rpm) + " rpm is below the machine's minimum of " +
                           mmText(in_.machine.minRpm) + " rpm");
        }
        constexpr double kMaxFeed = static_cast<double>(std::numeric_limits<std::int32_t>::max());
        const auto feedOf = [&](double mmMin, const char* what, std::int32_t& out) -> Status {
            const double f = mmMin * 1000.0;
            if (!std::isfinite(f) || f < 0 || f > kMaxFeed) {
                return invalid(std::string("The ") + what + " is not a usable number");
            }
            out = static_cast<std::int32_t>(roundHalfEven(f));
            return {};
        };
        RAY_A3D_TRY(feedOf(c.feedCut, "cutting feed", feedCut_));
        if (feedCut_ < 1) {
            return invalid("Set a cutting feed");
        }
        feedReduced_ = static_cast<std::int32_t>(
            std::max<std::int64_t>(1, roundHalfEven(static_cast<double>(feedCut_) * p_.reducedFeedPercent / 100.0)));
        RAY_A3D_TRY(feedOf(c.feedPlunge, "plunge feed", feeds_.plunge));
        RAY_A3D_TRY(feedOf(c.feedRamp, "ramp feed", feeds_.ramp));
        return {};
    }

    Status checkHeights()
    {
        const Heights& h = in_.op.heights;
        for (const auto& [v, word] : {std::pair{h.clearance, "clearance"}, std::pair{h.retract, "retract"},
                                      std::pair{h.feedPlane, "feed plane"}, std::pair{h.top, "top"}}) {
            if (!std::isfinite(v) || std::abs(v) > 1e6) {
                return invalid(std::string("The ") + word + " height is not a usable number");
            }
        }
        if (h.clearance < h.retract) {
            return invalid("The clearance height (" + mmText(h.clearance) + ") must not be below the retract height (" +
                           mmText(h.retract) + ")");
        }
        if (h.retract < h.feedPlane) {
            return invalid("The retract height (" + mmText(h.retract) + ") must not be below the feed plane (" +
                           mmText(h.feedPlane) + ")");
        }
        if (h.feedPlane < h.top) {
            return invalid("The feed plane (" + mmText(h.feedPlane) + ") must not be below the top height (" +
                           mmText(h.top) + ")");
        }
        if (h.retract < 0) {
            return invalid("The retract height (" + mmText(h.retract) +
                           " from the stock top) must not be below the top of the stock: rapids would run through it");
        }
        const double stockTop = in_.geom.stockBounds.max.z;
        if (!std::isfinite(stockTop) || std::abs(stockTop) > 1e6) {
            return failure(ErrorCode::Internal, "The setup has no usable stock");
        }
        stockTop_ = toNm(stockTop);
        top_ = stockTop_ + toNm(h.top);
        return {};
    }

    Status checkSelection()
    {
        const ResolvedGeometry& g = in_.geom;
        if (g.partShapes.empty()) {
            return invalid("The setup has no part bodies to rough");
        }
        if (g.selectedShapeIndex.size() != g.selected.size()) {
            return failure(ErrorCode::Internal, "The selection and its part indices differ in length");
        }
        for (std::size_t i = 0; i < g.selected.size(); ++i) {
            const int part = g.selectedShapeIndex[i];
            if (part < 0 || static_cast<std::size_t>(part) >= g.partShapes.size()) {
                return failure(ErrorCode::Internal, "A selection lies on no part body");
            }
            if (g.selected[i].kind != kernel::SubKind::Face) {
                return invalid("Selection " + std::to_string(i + 1) +
                               " is not a face: pick the faces to rough, or nothing for the whole part");
            }
        }
        return {};
    }

    Status stockBox()
    {
        const Box3& b = in_.geom.stockBounds;
        for (const double v : {b.min.x, b.min.y, b.max.x, b.max.y}) {
            if (!std::isfinite(v) || std::abs(v) > 1e6) {
                return failure(ErrorCode::Internal, "The setup has no usable stock");
            }
        }
        box_ = Regions{rectangle(Pt{toNm(b.min.x), toNm(b.min.y)}, Pt{toNm(b.max.x), toNm(b.max.y)})};
        return {};
    }

    // ---------- The part (op.h THE MESH) ----------

    Status mesh()
    {
        const ResolvedGeometry& g = in_.geom;
        std::vector<kernel::Shape> shapes = g.partShapes;
        shapes.insert(shapes.end(), g.fixtureShapes.begin(), g.fixtureShapes.end());
        Progress part = ctx_.progress.sub(0.05);
        JobContext sub{ctx_.cancel, part};
        RAY_A3D_ASSIGN(mesh_, surface3d::meshShapes(shapes, g.wcsFromModel, kMeshChordMm, sub));
        if (mesh_.empty()) {
            return cannot("The part bodies do not mesh to any triangles: nothing to rough against");
        }
        plan_.meshTriangles = mesh_.triangles.size();
        return {};
    }

    // Every face's kind (part_mesh.h classifyFaces: part and fixtures, for the shadow), the heights of the planes
    // square to Z (the bottom snaps to them) and the part's up-facing ones (op.h LEVELS).
    Status faces()
    {
        const ResolvedGeometry& g = in_.geom;
        std::vector<kernel::Shape> shapes = g.partShapes;
        shapes.insert(shapes.end(), g.fixtureShapes.begin(), g.fixtureShapes.end());
        RAY_A3D_ASSIGN(faceClasses_, surface3d::classifyFaces(shapes, g.wcsFromModel, ctx_));
        for (std::size_t s = 0; s < faceClasses_.size(); ++s) {
            for (const surface3d::FaceClass& c : faceClasses_[s]) {
                if (c.kind != surface3d::FaceKind::Level) {
                    continue;
                }
                planar_.insert(c.level);
                if (s < g.partShapes.size() && c.facesUp) {
                    flatFaces_[c.level].push_back(c.region);
                }
            }
        }
        return {};
    }

    Nm snapped(Nm z) const
    {
        const auto it = planar_.lower_bound(z - kSnapNm);
        if (it != planar_.end() && *it <= z + kSnapNm) {
            return *it;
        }
        return z;
    }

    // op.h THE BOUNDARY.
    Status boundary()
    {
        const ResolvedGeometry& g = in_.geom;
        ad::Input probe;
        probe.toolDiameter = 2 * r_;
        probe.stepover = p_.stepoverPercent / 100.0;
        probe.tolerance = ad::kDefaultTolerance;
        probe.finishingPass = true;
        allowance_ = ad::finishingAllowance(probe);
        centreReach_ = r_ + radial_ + kShadowMarginNm + kAdaptiveFitToleranceNm + allowance_ + kRoomMarginNm;
        double lowest = std::numeric_limits<double>::infinity();
        Regions s;
        if (g.selected.empty()) {
            s = box_;
            for (const surface3d::Triangle& t : mesh_.triangles) {
                if (t.shape < g.partShapes.size()) {
                    for (const std::uint32_t v : t.v) {
                        lowest = std::min(lowest, mesh_.vertices[v].z);
                    }
                }
            }
        } else {
            // The picked faces' triangles of the part mesh, and their shadow.
            surface3d::TriMesh picked;
            for (std::size_t i = 0; i < g.selected.size(); ++i) {
                RAY_A3D_TRY(ctx_.cancel.check());
                const auto shape = static_cast<std::uint32_t>(g.selectedShapeIndex[i]);
                const std::uint32_t face = g.selected[i].index;
                std::size_t found = 0;
                for (const surface3d::Triangle& t : mesh_.triangles) {
                    if (t.shape != shape || t.face != face) {
                        continue;
                    }
                    surface3d::Triangle copy;
                    for (std::size_t j = 0; j < 3; ++j) {
                        const Vec3& p = mesh_.vertices[t.v[j]];
                        lowest = std::min(lowest, p.z);
                        copy.v[j] = static_cast<std::uint32_t>(picked.vertices.size());
                        picked.vertices.push_back(p);
                    }
                    picked.triangles.push_back(copy);
                    ++found;
                }
                if (found == 0) {
                    return cannot("Selection " + std::to_string(i + 1) +
                                  " (a face) has no triangles in the part's mesh, so its outline is not known");
                }
            }
            surface3d::ShadowBuilder outline(picked, {}, 0, 0);
            RAY_A3D_ASSIGN(s, outline.lower(-geom2d::kMaxCoord, ctx_));
            if (s.empty()) {
                return cannot("The picked faces have no outline seen from above (they stand along the setup's Z): "
                              "pick faces the tool can reach from above, or none for the whole part");
            }
        }
        if (!std::isfinite(lowest) || std::abs(lowest) > 1e6) {
            return cannot("The part has no usable lowest point");
        }
        plan_.boundary = s;
        lowest_ = snapped(toNm(lowest));
        RAY_A3D_ASSIGN(body_, geom2d::offset(s, centreReach_ + r_ + allowance_, ctx_));
        return {};
    }

    // op.h LEVELS: the stepdown's levels and the flat faces' candidates, top down.
    Status levels()
    {
        bottom_ = lowest_ + axial_;
        if (top_ <= bottom_) {
            return invalid(
                "The top height (Z" + mmText(top_) + ") is not above the bottom (Z" + mmText(bottom_) +
                (in_.geom.selected.empty() ? ", the part's lowest point" : ", the picked faces' lowest point") +
                (axial_ > 0 ? std::string(" plus the axial stock to leave") : "") + "): raise the top height");
        }
        const Nm span = top_ - bottom_;
        const std::int64_t n = (span + stepdown_ - 1) / stepdown_;
        if (static_cast<std::size_t>(n) > kAdaptive3dMaxLevels) {
            return invalid("The stepdown would cut " + std::to_string(n) + " levels: make it larger");
        }
        std::map<Nm, bool, std::greater<>> all;
        for (std::int64_t i = 1; i <= n; ++i) {
            const Nm down = (span * i * 2 + n) / (2 * n); // round(span * i / n), half away from zero
            all[top_ - down] = false;
        }
        for (const auto& [h, regions] : flatFaces_) {
            const Nm z = h + axial_;
            if (z > bottom_ && z < top_ && all.find(z) == all.end()) {
                all[z] = true;
            }
        }
        for (const auto& [z, flat] : all) {
            levels_.push_back(Level{z, flat});
        }
        plan_.top = top_;
        plan_.bottom = bottom_;
        return {};
    }

    Status checkReach()
    {
        const Nm deep = stockTop_ - bottom_;
        const lib::Tool& t = tool();
        if (t.neckDiameter > t.diameter + 0.001 && t.fluteLength > 0 && deep > toNm(t.fluteLength)) {
            return invalid("The tool's " + mmText(t.neckDiameter) + " mm neck is wider than its cut and it goes " +
                           mmText(deep) + " mm below the stock top, but its flutes are only " + mmText(t.fluteLength) +
                           " mm long: the neck would rub the walls");
        }
        if (t.shankDiameter > t.diameter + 0.001) {
            double reach = t.shoulderLength > 0 ? t.shoulderLength : t.fluteLength;
            if (t.neckDiameter > 0) {
                reach = std::max(reach, t.neckLength);
            }
            if (reach > 0 && deep > toNm(reach)) {
                return invalid("The tool's " + mmText(t.shankDiameter) + " mm shank is wider than its cut and " +
                               "it goes " + mmText(deep) + " mm below the stock top, but it is only " + mmText(reach) +
                               " mm long below the shank: the shank would rub the walls");
            }
        }
        const double stickOut = in_.op.tool.stickOut;
        if (stickOut > 0 && toNm(stickOut) < deep + toNm(kAdaptiveHolderClearanceMm)) {
            return invalid("The tool goes " + mmText(deep) + " mm below the stock top, but it sticks out only " +
                           mmText(stickOut) + " mm: the holder needs " + mmText(kAdaptiveHolderClearanceMm) +
                           " mm above the stock");
        }
        return {};
    }

    void options()
    {
        link::Options& o = plan_.options;
        const Heights& h = in_.op.heights;
        o.clearance = stockTop_ + toNm(h.clearance);
        o.retract = stockTop_ + toNm(h.retract);
        o.feedPlane = stockTop_ + toNm(h.feedPlane);
        o.toolRadius = r_;
        o.centreCutting = mayPlunge(tool());
        o.feeds = feeds_;
        o.feeds.leadIn = o.feeds.leadOut = o.feeds.link = 0;
        o.maxStayDown = 4 * r_;
        o.stayDownLift = lift_;
        o.stayDownEntry = true;
        o.stepIn = false;
        o.rapidRetract = false;
        if (p_.entry == "ramp") {
            o.entryOrder = {EntryKind::Ramp, EntryKind::Helix};
        } else {
            o.entryOrder = {EntryKind::Helix, EntryKind::Ramp};
        }
        o.helixDiameter = helixD_;
        o.helixMinDiameter = std::min(helixMinD_, helixD_);
        o.rampAngleDeg = p_.rampAngle;
        o.minRampRun = 0;
        o.entryClearance = entryClearance_;
        o.spindleClockwise = true;
        o.keepOrder = true;
        o.tipHeight = 0; // the cylinder (op.h THE TOOL)
        plan_.stock = link::stockOf(in_.geom);
    }

    // adaptive2d op.h STOCK SLICES (rest.h sliceMaterial).
    Status stockSlices()
    {
        rest::SliceMaterial m;
        RAY_A3D_ASSIGN(m, rest::sliceMaterial(in_.geom, box_, ctx_));
        materialAt_ = std::move(m.above);
        for (link::Cleared& c : m.cleared) {
            plan_.stock.cleared.push_back(std::move(c));
        }
        return {};
    }

    const Regions* materialAt(Nm z) const
    {
        for (const auto& [level, m] : materialAt_) {
            if (level <= z) {
                return &m;
            }
        }
        return nullptr;
    }

    // ---------- The levels (op.h AT EACH LEVEL) ----------

    Status cutLevels()
    {
        surface3d::ShadowBuilder shadows(mesh_, surface3d::triangleKinds(mesh_, faceClasses_), kShadowMarginNm,
                                         kPlanarSlackNm);
        ad::EntryOptions entry;
        if (p_.entry == "ramp") {
            entry.order = {EntryKind::Ramp, EntryKind::Helix};
        } else {
            entry.order = {EntryKind::Helix, EntryKind::Ramp};
        }
        if (mayPlunge(tool())) {
            entry.order.push_back(EntryKind::Plunge);
        }
        const Nm grow = radial_ + kShadowMarginNm + kAdaptiveFitToleranceNm;
        std::vector<std::pair<EngineKey, ad::Output>> done;
        std::vector<Regions> doneCleared;
        Nm above = top_;
        const double perLevel = 0.85 / static_cast<double>(std::max<std::size_t>(1, levels_.size()));
        for (const Level& lv : levels_) {
            RAY_A3D_TRY(ctx_.cancel.check());
            const Nm z = lv.z;
            Adaptive3dLevel rep;
            rep.z = z;
            rep.flat = lv.flat;
            Regions shadow, grown, area;
            RAY_A3D_ASSIGN(shadow, shadows.lower(z - axial_, ctx_));
            RAY_A3D_ASSIGN(grown, geom2d::offset(shadow, grow, ctx_));
            RAY_A3D_ASSIGN(area, geom2d::subtract(body_, grown, ctx_));
            rep.shadow = shadow;
            if (lv.flat) {
                // A flat face's level only where the tool reaches the face (op.h LEVELS).
                Regions room, reach;
                RAY_A3D_ASSIGN(room, geom2d::offset(area, -r_, ctx_));
                RAY_A3D_ASSIGN(reach, geom2d::offset(room, r_, ctx_));
                bool matters = false;
                const auto it = flatFaces_.find(z - axial_);
                if (it != flatFaces_.end()) {
                    for (const Region& face : it->second) {
                        bool m = false;
                        RAY_A3D_ASSIGN(m, meets(reach, Regions{face}, ctx_));
                        if (m) {
                            matters = true;
                            break;
                        }
                    }
                }
                if (!matters) {
                    continue; // no level here; `above` stays
                }
            }
            // The material at this level (STOCK SLICES, REST MACHINING).
            ad::Input ein;
            ein.regions = area;
            std::optional<Regions> left;
            const Regions* m = materialAt(z);
            if (p_.restPrevious && m != nullptr) {
                left = *m;
            }
            Regions material = m != nullptr ? *m : box_;
            if (left) {
                Regions room, reach, worth, zone;
                RAY_A3D_ASSIGN(room, geom2d::offset(area, -r_, ctx_));
                RAY_A3D_ASSIGN(reach, geom2d::offset(room, r_, ctx_));
                RAY_A3D_ASSIGN(worth, rest::worthCutting(*left, reach, ctx_));
                if (worth.empty()) {
                    plan_.levels.push_back(std::move(rep));
                    above = z;
                    continue;
                }
                RAY_A3D_ASSIGN(zone, geom2d::offset(worth, 2 * r_ + rest::kThinNm + rest::kKeepMarginNm, ctx_));
                RAY_A3D_ASSIGN(ein.regions, geom2d::intersect(ein.regions, zone, ctx_));
            }
            if (m != nullptr) {
                RAY_A3D_ASSIGN(ein.stock, geom2d::unite(*m, grown, ctx_));
                RAY_A3D_ASSIGN(ein.cleared, geom2d::subtract(box_, ein.stock, ctx_));
            } else {
                RAY_A3D_ASSIGN(ein.stock, geom2d::unite(box_, grown, ctx_));
            }
            // Each piece kept when the tool's centre has room in it, else left (with a warning when it holds stock).
            Regions kept;
            for (const Region& piece : ein.regions) {
                RAY_A3D_TRY(ctx_.cancel.check());
                Regions room;
                RAY_A3D_ASSIGN(room, geom2d::offset(Regions{piece}, -(r_ + allowance_ + kRoomMarginNm), ctx_));
                if (!room.empty()) {
                    kept.push_back(piece);
                    continue;
                }
                Regions stockIn;
                RAY_A3D_ASSIGN(stockIn, geom2d::intersect(Regions{piece}, material, ctx_));
                if (geom2d::area(stockIn) >= kNarrowWarnMm2 * kNmPerMm * kNmPerMm) {
                    const Pt mid = middleOf(stockIn);
                    const auto wholeMm = [](Nm v) {
                        return static_cast<Nm>(std::nearbyint(static_cast<double>(v) / kNmPerMm)) * 1'000'000;
                    };
                    const Pt mm{wholeMm(mid.x), wholeMm(mid.y)};
                    noteWarning(-1,
                                "an area near " + at(mm) + " is narrower than " + toolText() +
                                    " can enter and is left uncut",
                                z);
                }
            }
            ein.regions = geom2d::canonicalize(std::move(kept));
            rep.regions = ein.regions;
            if (ein.regions.empty()) {
                plan_.levels.push_back(std::move(rep));
                above = z;
                continue;
            }
            ein.enterFromOutside = true;
            ein.toolDiameter = 2 * r_;
            ein.stepover = p_.stepoverPercent / 100.0;
            ein.tolerance = ad::kDefaultTolerance;
            ein.stockToLeave = 0;
            ein.finishingPass = !left;
            ein.helixDiameter = helixD_;
            ein.helixMinDiameter = std::min(helixMinD_, helixD_);
            ein.allowUnentered = true;
            EngineKey key{ein.regions, ein.stock, ein.cleared, ein.finishingPass};
            std::size_t oi = done.size();
            for (std::size_t i = 0; i < done.size(); ++i) {
                if (done[i].first == key) {
                    oi = i;
                    break;
                }
            }
            const bool reused = oi < done.size();
            if (!reused) {
                Progress part = ctx_.progress.sub(perLevel);
                JobContext sub{ctx_.cancel, part};
                auto planned = ad::planAdaptive(ein, entry, sub);
                if (!planned) {
                    return tl::unexpected(engineError(planned.error(), z));
                }
                ++plan_.engineCalls;
                Regions shrunk;
                RAY_A3D_ASSIGN(shrunk, geom2d::offset(planned->cleared, -kAdaptiveCutAreaMarginNm, ctx_));
                done.emplace_back(std::move(key), std::move(*planned));
                doneCleared.push_back(std::move(shrunk));
            }
            const ad::Output* out = &done[oi].second;
            rep.cut = true;
            rep.reused = reused;
            rep.output = oi;
            for (const ad::Region& r : out->regions) {
                rep.entries.push_back(r.entry.kind);
            }
            plan_.levels.push_back(std::move(rep));
            collectEngagement(*out);
            collectWarnings(*out, z);
            const Nm lift = std::min<Nm>(lift_, above - z);
            const std::size_t levelFirst = plan_.passes.size();
            for (std::size_t ri = 0; ri < out->regions.size(); ++ri) {
                RAY_A3D_TRY(regionPasses(out->regions[ri], ri, z, lift));
            }
            const bool leadsOk = std::none_of(out->warnings.begin(), out->warnings.end(), [](const ad::Warning& w) {
                return w.code == ad::Warning::Code::LeadFailed;
            });
            cutAreas(levelFirst, doneCleared[oi], leadsOk);
            above = z;
        }
        for (auto& [k, o] : done) {
            plan_.outputs.push_back(std::move(o));
        }
        plan_.p99EngagementDeg = percentileByLength(std::move(engagement_), 0.99);
        for (const auto& w : warningOrder_) {
            std::string zs;
            for (std::size_t i = 0; i < w.second.size(); ++i) {
                zs += (i == 0                     ? ""
                       : i + 1 == w.second.size() ? " and "
                                                  : ", ") +
                      std::string("Z") + mmText(w.second[i]);
            }
            plan_.warnings.push_back("At " + zs + ": " + w.first);
        }
        if (p_.restPrevious && plan_.passes.empty() && !materialAt_.empty()) {
            plan_.warnings.push_back(std::string("Rest machining: nothing is left for ") + toolText() +
                                     " to cut (what is left is out of its reach or thinner than " +
                                     mmText(2 * rest::kThinNm) + " mm); the toolpath is empty");
        }
        return {};
    }

    // ---------- Passes (adaptive2d op.h PASSES) ----------

    void appendFitted(const std::vector<Pt>& pts, const std::vector<std::uint8_t>* reduced, Nm z, MoveRole role,
                      std::vector<Move>& out) const
    {
        std::vector<Pt> p;
        std::vector<std::uint8_t> f;
        for (std::size_t i = 0; i < pts.size(); ++i) {
            if (!p.empty() && pts[i] == p.back()) {
                if (reduced != nullptr && i < reduced->size() && (*reduced)[i] != 0 && f.size() > 1) {
                    f.back() = 1;
                }
                continue;
            }
            p.push_back(pts[i]);
            f.push_back(reduced != nullptr && i < reduced->size() ? (*reduced)[i] : 0);
        }
        if (p.size() < 2) {
            return;
        }
        geom2d::FitOptions fit;
        fit.tolerance = kAdaptiveFitToleranceNm;
        std::size_t a = 0;
        while (a + 1 < p.size()) {
            const bool slow = f[a + 1] != 0;
            std::size_t b = a + 1;
            while (b + 1 < p.size() && (f[b + 1] != 0) == slow) {
                ++b;
            }
            const Path fitted = geom2d::fitArcs(std::span<const Pt>(p.data() + a, b - a + 1), false, fit);
            geom2d::appendMoves(fitted, z, role, slow ? feedReduced_ : feedCut_, out);
            a = b;
        }
    }

    static void feedTo(Pt xy, Nm z, MoveRole role, std::int32_t feed, std::vector<Move>& out)
    {
        Move m{};
        m.kind = MoveKind::Linear;
        m.role = role;
        m.feedMicronPerMin = feed;
        m.x = xy.x;
        m.y = xy.y;
        m.z = z;
        out.push_back(m);
    }

    void collectEngagement(const ad::Output& out)
    {
        for (const ad::Region& r : out.regions) {
            for (const ad::Path& p : r.paths) {
                if (p.motion != ad::Motion::Cut) {
                    continue;
                }
                for (std::size_t i = 1; i < p.points.size() && i < p.engagementDeg.size(); ++i) {
                    const double d = p.engagementDeg[i];
                    if (!(d >= 0)) {
                        continue;
                    }
                    const double len = dmath::hypot(static_cast<double>(p.points[i].x - p.points[i - 1].x),
                                                    static_cast<double>(p.points[i].y - p.points[i - 1].y)) /
                                       kNmPerMm;
                    if (!(len > 0)) {
                        continue;
                    }
                    engagement_.emplace_back(d, len);
                    plan_.maxEngagementDeg = std::max(plan_.maxEngagementDeg, d);
                    if (d < kAdaptiveAirDeg) {
                        plan_.airCutLengthMm += len;
                    }
                }
            }
        }
    }

    // A warning of kind `code` (-1: the operation's own) at level z, gathered by text over the levels.
    void noteWarning(int code, const std::string& text, Nm z)
    {
        const auto key = std::make_pair(code, text);
        auto it = warningIndex_.find(key);
        if (it == warningIndex_.end()) {
            warningIndex_.emplace(key, warningOrder_.size());
            warningOrder_.push_back({text, {z}});
        } else if (warningOrder_[it->second].second.back() != z) {
            warningOrder_[it->second].second.push_back(z);
        }
    }

    void collectWarnings(const ad::Output& out, Nm z)
    {
        for (const ad::Warning& w : out.warnings) {
            const std::string words = machinistWords(w.message);
            const std::string where = whereIn(words);
            const std::string near = where.empty() ? std::string() : " near " + where;
            std::string text;
            switch (w.code) {
            case ad::Warning::Code::LeadFailed:
                text = "a pass" + near +
                       " starts or ends in material without a lead from cleared area: the cut there may be heavier "
                       "than the set load";
                break;
            case ad::Warning::Code::FinishingLeadFailed:
                text = "the light pass along the walls" + near +
                       " was left out (no way in from cleared area): the walls there keep up to a tenth of the load "
                       "more stock";
                break;
            case ad::Warning::Code::FinishingSetup:
                text = "the area" + near +
                       " was not cleared close enough to the walls before the light pass along them: that pass may "
                       "cut more than the set load there";
                break;
            case ad::Warning::Code::UnclearedArea:
                text = "material is left uncut" + near + ": no pass could start cutting into it";
                break;
            case ad::Warning::Code::NotEntered:
                text = words + "; it is left uncut";
                break;
            case ad::Warning::Code::EntryFallback:
                text = words;
                break;
            }
            noteWarning(static_cast<int>(w.code), text, z);
        }
    }

    Error engineError(Error e, Nm z) const
    {
        if (e.code == ErrorCode::InvalidArgument || e.code == ErrorCode::ToolpathFailed) {
            e.message = "At Z" + mmText(z) + ": " + machinistWords(e.message);
            e.message += " (widths of the area less " + mmText(radial_ + kShadowMarginNm + kAdaptiveFitToleranceNm) +
                         " mm at each wall: the radial stock to leave and the margins for the part's mesh and the "
                         "arc fitting)";
        }
        return e;
    }

    void cutAreas(std::size_t first, const Regions& cleared, bool leadsOk)
    {
        for (std::size_t i = first; i < plan_.passes.size(); ++i) {
            link::Pass& pass = plan_.passes[i];
            if (i + 1 == plan_.passes.size()) {
                pass.cutArea = cleared;
            } else if (leadsOk && region_[i + 1] == region_[i]) {
                const link::Pt3& s = plan_.passes[i + 1].start;
                pass.cutArea = Regions{Region{Path::circle(Pt{s.x, s.y}, r_, true), {}}};
            } else {
                pass.cutArea = Regions{};
            }
        }
    }

    Status regionPasses(const ad::Region& r, std::size_t ri, Nm z, Nm lift)
    {
        if (r.entry.kind == ad::EntryMode::None || r.paths.empty()) {
            return {};
        }
        const std::size_t firstPass = plan_.passes.size();
        std::optional<link::Pass> cur;
        const auto open = [&](Pt atPt) {
            cur.emplace();
            cur->start = link::Pt3{atPt.x, atPt.y, z};
            cur->cluster = 0;
            cur->room = r.toolBounds;
        };
        const auto close = [&]() {
            if (cur && !cur->moves.empty()) {
                plan_.passes.push_back(std::move(*cur));
                region_.push_back(ri);
            }
            cur.reset();
        };
        for (const ad::Path& p : r.paths) {
            RAY_A3D_TRY(ctx_.cancel.check());
            if (p.points.empty()) {
                continue;
            }
            if (p.role == ad::Role::Ramp) {
                close();
                open(p.points.front());
                appendFitted(p.points, &p.reducedFeed, z, MoveRole::Cut, cur->moves);
                cur->entryOrder = {EntryKind::Ramp};
                close();
                continue;
            }
            if (p.motion == ad::Motion::LinkRetract) {
                close();
                continue;
            }
            if (!cur) {
                open(p.points.front());
            }
            if (p.motion == ad::Motion::Cut) {
                appendFitted(p.points, &p.reducedFeed, z, MoveRole::Cut, cur->moves);
                continue;
            }
            const Nm liftFrom = std::max<Nm>(kAdaptiveMinLiftedLinkNm, 2 * r_);
            if (lift > 0 && lengthOf(p.points) >= static_cast<double>(liftFrom)) {
                feedTo(p.points.front(), z + lift, MoveRole::Link, feedCut_, cur->moves);
                const std::size_t from = cur->moves.size();
                appendFitted(p.points, nullptr, z + lift, MoveRole::Link, cur->moves);
                for (std::size_t i = from; i < cur->moves.size(); ++i) {
                    cur->moves[i].feedMicronPerMin = feedCut_;
                }
                feedTo(p.points.back(), z, MoveRole::Link, feedCut_, cur->moves);
            } else {
                appendFitted(p.points, nullptr, z, MoveRole::Link, cur->moves);
            }
        }
        close();
        if (firstPass < plan_.passes.size()) {
            link::Pass& pass = plan_.passes[firstPass];
            if (r.entry.kind == ad::EntryMode::Helix) {
                pass.helixCentre = r.entry.centre;
            } else if (r.entry.kind == ad::EntryMode::Plunge) {
                pass.entryOrder = {EntryKind::Plunge};
            }
        }
        return {};
    }

    const GenerateInput& in_;
    JobContext& ctx_;
    Params p_;
    Adaptive3dPlan plan_;
    Nm r_ = 0, tip_ = 0, stepdown_ = 0, radial_ = 0, axial_ = 0, helixD_ = 0, helixMinD_ = 0;
    Nm lift_ = kAdaptiveLinkLiftNm, entryClearance_ = kAdaptiveEntryClearanceNm;
    Nm stockTop_ = 0, top_ = 0, bottom_ = 0, lowest_ = 0;
    Nm allowance_ = 0, centreReach_ = 0;
    std::int32_t feedCut_ = 0, feedReduced_ = 0;
    link::Feeds feeds_;
    Regions box_, body_;
    surface3d::TriMesh mesh_;
    std::vector<std::vector<surface3d::FaceClass>> faceClasses_;
    std::set<Nm> planar_;
    std::map<Nm, std::vector<Region>, std::greater<>> flatFaces_;
    std::vector<Level> levels_;
    std::map<Nm, Regions, std::greater<>> materialAt_;
    std::vector<std::pair<double, double>> engagement_;
    std::vector<std::size_t> region_;
    std::map<std::pair<int, std::string>, std::size_t> warningIndex_;
    std::vector<std::pair<std::string, std::vector<Nm>>> warningOrder_;
};

} // namespace

Nm ridgeHeightNm(Nm r, Nm cr, Nm spacing)
{
    if (r <= 0 || cr <= 0 || spacing <= 0) {
        return 0;
    }
    cr = std::min(cr, r);
    const double half = static_cast<double>(spacing) / 2.0;
    const double flat = static_cast<double>(r - cr);
    if (half <= flat) {
        return 0;
    }
    const double c = static_cast<double>(cr);
    const double d = std::min(half - flat, c);
    const double h = c - dmath::sqrt(std::max(0.0, c * c - d * d));
    return static_cast<Nm>(std::ceil(h));
}

Result<Adaptive3dPlan> planAdaptive3d(const GenerateInput& in, JobContext& ctx, Adaptive3dStage stage)
{
    try {
        return Planner(in, ctx).run(stage);
    } catch (const std::bad_alloc&) {
        return failure(ErrorCode::Internal, "Out of memory while planning the 3D adaptive roughing");
    }
}

} // namespace ray::cam::ops
