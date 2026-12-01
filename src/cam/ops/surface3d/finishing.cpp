// What the 3D finishing types share (finishing.h): checks, the surface D, the boundary, reach, linking.
#include "finishing.h"

#include "shadow.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace ray::cam::surface3d {

namespace {

tl::unexpected<Error> failure(ErrorCode code, std::string message)
{
    return tl::unexpected(Error{code, std::move(message), {}});
}
tl::unexpected<Error> invalid(std::string message)
{
    return failure(ErrorCode::InvalidArgument, std::move(message));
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

std::int32_t roundFeed(double mmMin)
{
    return static_cast<std::int32_t>(std::nearbyint(mmMin * 1000.0));
}

double mmOf(Nm v)
{
    return static_cast<double>(v) / kNmPerMm;
}

// The moves of a toolpath as it is written (LINKING).
struct Emitter {
    std::vector<Move> out;
    link::Pt3 cur;

    void add(MoveKind kind, link::Pt3 to, MoveRole role, std::int32_t feed)
    {
        if (to == cur) {
            return;
        }
        Move m{};
        m.kind = kind;
        m.role = role;
        m.feedMicronPerMin = kind == MoveKind::Rapid ? 0 : feed;
        m.x = to.x;
        m.y = to.y;
        m.z = to.z;
        out.push_back(m);
        cur = to;
    }
    void rapid(link::Pt3 to, MoveRole role) { add(MoveKind::Rapid, to, role, 0); }
    void feed(link::Pt3 to, MoveRole role, std::int32_t f) { add(MoveKind::Linear, to, role, f); }
    void append(const std::vector<Move>& moves)
    {
        for (const Move& m : moves) {
            out.push_back(m);
            cur = link::Pt3{m.x, m.y, m.z};
        }
    }
};

} // namespace

// ---------- Words ----------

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
    const std::uint64_t frac = a % 1000;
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

std::string atText(geom2d::Pt p)
{
    return "X" + mmText(p.x) + " Y" + mmText(p.y);
}

Nm ceilNm(double mm)
{
    const double v = std::ceil(mm * kNmPerMm);
    const double lim = 4.0 * static_cast<double>(geom2d::kMaxCoord);
    return static_cast<Nm>(std::clamp(v, -lim, lim));
}

// ---------- Checks ----------

Result<FinishSetup> checkFinishing(const GenerateInput& in, const FinishParams& p, std::string_view title)
{
    FinishSetup s;
    s.params = p;
    s.title = std::string(title);
    const lib::Tool& t = in.tool;
    if (!(t.diameter > 0) || !std::isfinite(t.diameter) || t.diameter > 1000) {
        return invalid("The tool has no usable diameter");
    }
    if (t.type != lib::ToolType::FlatEndMill && t.type != lib::ToolType::BullEndMill &&
        t.type != lib::ToolType::BallEndMill) {
        return invalid(s.title + " needs a flat, bull nose or ball end mill; the tool is a " + toolWord(t.type));
    }
    s.r = toNm(t.diameter) / 2;
    if (s.r < 50'000) {
        return invalid("The tool is too small for " + s.title + " (" + mmText(t.diameter) + " mm; at least 0.1 mm)");
    }
    s.R = mmOf(s.r);
    if (t.type == lib::ToolType::BallEndMill) {
        s.corner = s.R;
        s.flat = 0;
    } else if (t.type == lib::ToolType::BullEndMill) {
        const double cr = std::isfinite(t.cornerRadius) ? std::max(0.0, t.cornerRadius) : 0.0;
        if (!(cr < s.R)) {
            return invalid("The bull nose end mill's corner radius (" + mmText(t.cornerRadius) +
                           " mm) is not smaller than its radius: use a ball end mill");
        }
        s.corner = mmOf(toNm(cr));
        s.flat = s.R - s.corner;
    } else {
        s.flat = s.R;
        s.corner = 0;
    }
    s.toolText = "the " + mmText(t.diameter) + " mm " + toolWord(t.type);
    if (!std::isfinite(p.radial) || !std::isfinite(p.axial) || p.radial < 0 || p.axial < 0) {
        return invalid("The stock to leave is not a usable number");
    }
    if (!(p.tolerance > 0) || !std::isfinite(p.tolerance)) {
        return invalid("The tolerance is not a usable number");
    }
    s.chordMm = std::clamp(p.tolerance / 4, 0.0005, 0.01);
    s.raise = ceilNm(s.chordMm) + kFinishEpsNm;

    // Cutting data.
    const CuttingData& c = in.op.cutting;
    const double rpm = c.spindleRpm;
    if (!(rpm > 0) || !std::isfinite(rpm)) {
        return invalid("Set a spindle speed");
    }
    if (!c.clockwise) {
        return invalid("The spindle is set to turn counter-clockwise (M4): a right-hand " +
                       std::string(toolWord(t.type)) + " does not cut that way; set it clockwise (M3)");
    }
    if (in.machine.maxRpm > 0 && rpm > in.machine.maxRpm) {
        return invalid("The spindle speed " + mmText(rpm) + " rpm is above the machine's maximum of " +
                       mmText(in.machine.maxRpm) + " rpm");
    }
    if (in.machine.minRpm > 0 && rpm < in.machine.minRpm) {
        return invalid("The spindle speed " + mmText(rpm) + " rpm is below the machine's minimum of " +
                       mmText(in.machine.minRpm) + " rpm");
    }
    constexpr double kMaxFeed = static_cast<double>(std::numeric_limits<std::int32_t>::max()) / 1000.0;
    for (const auto& [v, word] : {std::pair{c.feedCut, "cutting feed"}, std::pair{c.feedPlunge, "plunge feed"}}) {
        if (!std::isfinite(v) || v < 0 || v > kMaxFeed) {
            return invalid(std::string("The ") + word + " is not a usable number");
        }
    }
    s.feedCut = roundFeed(c.feedCut);
    if (s.feedCut < 1) {
        return invalid("Set a cutting feed");
    }
    s.feedPlunge = roundFeed(c.feedPlunge);
    if (s.feedPlunge < 1) {
        s.feedPlunge = s.feedCut;
    }

    // Heights, from the stock top.
    const Heights& h = in.op.heights;
    for (const auto& [v, word] :
         {std::pair{h.clearance, "clearance"}, std::pair{h.retract, "retract"}, std::pair{h.feedPlane, "feed plane"}}) {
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
    if (h.retract < 0) {
        return invalid("The retract height (" + mmText(h.retract) +
                       " from the stock top) must not be below the top of the stock: rapids would run through it");
    }
    const Box3& b = in.geom.stockBounds;
    for (const double v : {b.min.x, b.min.y, b.max.x, b.max.y, b.max.z}) {
        if (!std::isfinite(v) || std::abs(v) > 1e6) {
            return failure(ErrorCode::Internal, "The setup has no usable stock");
        }
    }
    s.stockTop = toNm(b.max.z);
    s.clearance = s.stockTop + toNm(h.clearance);
    s.retract = s.stockTop + toNm(h.retract);
    s.feedPlane = s.stockTop + toNm(h.feedPlane);
    s.rapidFloor = std::max(s.feedPlane, s.stockTop);

    // Picks.
    const ResolvedGeometry& g = in.geom;
    if (g.partShapes.empty()) {
        return invalid("The setup has no part bodies to finish");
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
                           " is not a face: pick the faces to finish, or nothing for the whole part");
        }
    }
    return s;
}

// ---------- The surface ----------

Result<std::unique_ptr<FinishSurface>> FinishSurface::build(const GenerateInput& in, const FinishSetup& s,
                                                            JobContext& ctx)
{
    std::unique_ptr<FinishSurface> out(new FinishSurface());
    const ResolvedGeometry& g = in.geom;
    std::vector<kernel::Shape> shapes = g.partShapes;
    shapes.insert(shapes.end(), g.fixtureShapes.begin(), g.fixtureShapes.end());
    auto mesh = meshShapes(shapes, g.wcsFromModel, s.chordMm, ctx);
    if (!mesh) {
        return tl::unexpected(mesh.error());
    }
    out->mesh_ = std::move(*mesh);
    if (out->mesh_.empty()) {
        return failure(ErrorCode::ToolpathFailed, "The part bodies do not mesh to any triangles: nothing to finish");
    }
    auto bvh = Bvh::build(out->mesh_, ctx);
    if (!bvh) {
        return tl::unexpected(bvh.error());
    }
    out->bvh_ = std::move(*bvh);
    out->drop_ = std::make_unique<DropCutter>(out->mesh_, out->bvh_);
    if (!g.fixtureShapes.empty()) {
        // FIXTURES: the part's triangles alone.
        for (const Triangle& t : out->mesh_.triangles) {
            if (t.shape >= g.partShapes.size()) {
                continue;
            }
            Triangle c = t;
            for (std::size_t j = 0; j < 3; ++j) {
                c.v[j] = static_cast<std::uint32_t>(out->partMesh_.vertices.size());
                out->partMesh_.vertices.push_back(out->mesh_.vertices[t.v[j]]);
            }
            out->partMesh_.triangles.push_back(c);
        }
        auto partBvh = Bvh::build(out->partMesh_, ctx);
        if (!partBvh) {
            return tl::unexpected(partBvh.error());
        }
        out->partBvh_ = std::move(*partBvh);
        out->partDrop_ = std::make_unique<DropCutter>(out->partMesh_, out->partBvh_);
    }
    out->cutter_ = Cutter{s.flat + s.params.radial, s.corner};
    out->axial_ = s.params.axial;
    out->chordMm_ = s.chordMm;
    out->raiseMm_ = mmOf(s.raise);

    // The floor and the outline (finishing.h THE SURFACE, THE BOUNDARY).
    double lowest = std::numeric_limits<double>::infinity();
    TriMesh pick;
    const auto copy = [&](const Triangle& t) {
        Triangle c;
        for (std::size_t j = 0; j < 3; ++j) {
            c.v[j] = static_cast<std::uint32_t>(pick.vertices.size());
            pick.vertices.push_back(out->mesh_.vertices[t.v[j]]);
        }
        pick.triangles.push_back(c);
    };
    for (const Triangle& t : out->mesh_.triangles) {
        if (t.shape >= g.partShapes.size()) {
            continue;
        }
        const Vec3& a = out->mesh_.vertices[t.v[0]];
        const Vec3& b = out->mesh_.vertices[t.v[1]];
        const Vec3& c = out->mesh_.vertices[t.v[2]];
        lowest = std::min({lowest, a.z, b.z, c.z});
        if (g.selected.empty()) {
            const double nz = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
            if (nz > 0) {
                copy(t);
            }
        }
    }
    for (std::size_t i = 0; i < g.selected.size(); ++i) {
        if (auto st = ctx.cancel.check(); !st) {
            return tl::unexpected(st.error());
        }
        const auto shape = static_cast<std::uint32_t>(g.selectedShapeIndex[i]);
        const std::uint32_t face = g.selected[i].index;
        std::size_t found = 0;
        for (const Triangle& t : out->mesh_.triangles) {
            if (t.shape == shape && t.face == face) {
                copy(t);
                ++found;
            }
        }
        if (found == 0) {
            return failure(ErrorCode::ToolpathFailed,
                           "Selection " + std::to_string(i + 1) +
                               " (a face) has no triangles in the part's mesh, so its outline is not known");
        }
    }
    if (!std::isfinite(lowest) || std::abs(lowest) > 1e6) {
        return failure(ErrorCode::ToolpathFailed, "The part has no usable lowest point");
    }
    out->lowest_ = toNm(lowest);
    out->floorMm_ = lowest + s.params.axial;
    out->floor_ = ceilNm(out->floorMm_);
    ShadowBuilder shadow(pick, {}, 0, 0);
    auto outline = shadow.lower(-geom2d::kMaxCoord, ctx);
    if (!outline) {
        return tl::unexpected(outline.error());
    }
    out->outline_ = std::move(*outline);
    if (out->outline_.empty()) {
        return failure(ErrorCode::ToolpathFailed,
                       g.selected.empty() ? "The part has no outline seen from above"
                                          : "The picked faces have no outline seen from above (they stand along the "
                                            "setup's Z): pick faces the tool can reach from above, or none for the "
                                            "whole part");
    }

    // REACH.
    const lib::Tool& t = in.tool;
    const double lf = t.fluteLength > 0 ? t.fluteLength : 4 * t.diameter;
    out->zones_.push_back(Zone{lf, s.R + s.params.radial + kReachMarginMm, "flutes"});
    if (t.neckDiameter / 2 > s.R + 1e-9) {
        out->zones_.push_back(Zone{lf, t.neckDiameter / 2 + kReachMarginMm, "neck"});
    }
    if (t.shankDiameter / 2 > s.R + 1e-9) {
        double from = std::max(t.shoulderLength, t.neckLength);
        if (!(from > 0)) {
            from = lf;
        }
        out->zones_.push_back(Zone{from, t.shankDiameter / 2 + kReachMarginMm, "shank"});
    }
    if (in.holder != nullptr && in.op.tool.stickOut > 0) {
        double widest = 0;
        for (const lib::HolderSegment& seg : in.holder->segments) {
            widest = std::max({widest, seg.lowerDiameter, seg.upperDiameter});
        }
        if (widest > 0) {
            out->zones_.push_back(Zone{in.op.tool.stickOut, widest / 2 + kHolderMarginMm, "holder"});
        }
    }
    out->widest_ = s.R + s.params.radial;
    for (const Zone& z : out->zones_) {
        out->widest_ = std::max(out->widest_, z.radius);
    }
    return out;
}

Nm FinishSurface::tipAt(geom2d::Pt p, std::uint32_t* hint) const
{
    const double c = drop_->drop(cutter_, mmOf(p.x), mmOf(p.y), hint);
    const double z = c == kNoContact ? floorMm_ : std::max(floorMm_, c + axial_ + raiseMm_);
    return std::max(floor_, ceilNm(z));
}

double FinishSurface::contactSlopeDeg(std::uint32_t tri) const
{
    if (tri >= mesh_.triangles.size()) {
        return 0;
    }
    const Triangle& t = mesh_.triangles[tri];
    const Vec3& a = mesh_.vertices[t.v[0]];
    const Vec3& b = mesh_.vertices[t.v[1]];
    const Vec3& c = mesh_.vertices[t.v[2]];
    const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
    const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
    const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    return dmath::atan2(dmath::sqrt(nx * nx + ny * ny), std::abs(nz)) * (180.0 / 3.14159265358979323846);
}

Nm FinishSurface::tipAtGrown(geom2d::Pt p, Nm by) const
{
    const Cutter grown{cutter_.flat + mmOf(by), cutter_.corner};
    const double c = drop_->drop(grown, mmOf(p.x), mmOf(p.y));
    const double z = c == kNoContact ? floorMm_ : std::max(floorMm_, c + axial_ + raiseMm_);
    return std::max(floor_, ceilNm(z));
}

Nm FinishSurface::partTipAt(geom2d::Pt p, Nm by) const
{
    if (partDrop_ == nullptr) {
        return tipAtGrown(p, by);
    }
    const Cutter grown{cutter_.flat + mmOf(by), cutter_.corner};
    const double c = partDrop_->drop(grown, mmOf(p.x), mmOf(p.y));
    const double z = c == kNoContact ? floorMm_ : std::max(floorMm_, c + axial_ + raiseMm_);
    return std::max(floor_, ceilNm(z));
}

Nm FinishSurface::segmentHeight(geom2d::Pt a, geom2d::Pt b, Nm spacing, const Cutter* cutter) const
{
    const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
    const double len = std::sqrt(dx * dx + dy * dy);
    const auto n = static_cast<std::int64_t>(std::ceil(len / static_cast<double>(std::max<Nm>(spacing, 1))));
    const std::int64_t steps = std::max<std::int64_t>(n, 1);
    const double gap = len / static_cast<double>(steps);
    // Every point of the segment lies within gap / 2 (plus the rounding of the samples) of a sample.
    const double grow = gap / 2 + 2.0;
    Cutter c = cutter != nullptr ? *cutter : cutter_;
    c.flat += grow / kNmPerMm;
    Nm best = std::numeric_limits<Nm>::min();
    for (std::int64_t i = 0; i <= steps; ++i) {
        const double f = static_cast<double>(i) / static_cast<double>(steps);
        const geom2d::Pt q{a.x + geom2d::roundNm(dx * f), a.y + geom2d::roundNm(dy * f)};
        const double hit = drop_->drop(c, mmOf(q.x), mmOf(q.y));
        double z = 0;
        if (cutter != nullptr) {
            z = hit == kNoContact ? -1e9 : hit + chordMm_ + mmOf(kFinishEpsNm);
        } else {
            z = hit == kNoContact ? floorMm_ : std::max(floorMm_, hit + axial_ + raiseMm_);
        }
        best = std::max(best, ceilNm(z));
    }
    return best;
}

const FinishSurface::Zone* FinishSurface::blocked(geom2d::Pt p, Nm z) const
{
    for (const Zone& zone : zones_) {
        const double hit = drop_->drop(Cutter{zone.radius, 0}, mmOf(p.x), mmOf(p.y));
        if (hit != kNoContact && hit + chordMm_ > mmOf(z) + zone.start) {
            return &zone;
        }
    }
    return nullptr;
}

bool FinishSurface::reachClear(const geom2d::Bounds& b, Nm minZ) const
{
    if (b.empty) {
        return true;
    }
    double lowestStart = std::numeric_limits<double>::infinity();
    for (const Zone& z : zones_) {
        lowestStart = std::min(lowestStart, z.start);
    }
    const double grow = widest_;
    const double top =
        drop_->highestOver(mmOf(b.min.x) - grow, mmOf(b.min.y) - grow, mmOf(b.max.x) + grow, mmOf(b.max.y) + grow);
    return top == kNoContact || top + chordMm_ <= mmOf(minZ) + lowestStart;
}

bool FinishSurface::moveClear(geom2d::Pt a, geom2d::Pt b, Nm z, const Zone** zone, geom2d::Pt* at) const
{
    geom2d::Bounds box;
    box.empty = false;
    box.min = geom2d::Pt{std::min(a.x, b.x), std::min(a.y, b.y)};
    box.max = geom2d::Pt{std::max(a.x, b.x), std::max(a.y, b.y)};
    if (reachClear(box, z)) {
        return true;
    }
    const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
    const double len = std::sqrt(dx * dx + dy * dy);
    const auto n = std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(len / kReachSampleNm)));
    for (std::int64_t i = 0; i <= n; ++i) {
        const double f = static_cast<double>(i) / static_cast<double>(n);
        const geom2d::Pt q{a.x + geom2d::roundNm(dx * f), a.y + geom2d::roundNm(dy * f)};
        if (const Zone* hit = blocked(q, z); hit != nullptr) {
            if (zone != nullptr) {
                *zone = hit;
            }
            if (at != nullptr) {
                *at = q;
            }
            return false;
        }
    }
    return true;
}

// ---------- Linking ----------

Result<Toolpath> linkFinishing(const std::vector<FinishPass>& passes, const FinishSetup& s,
                               const FinishSurface& surface, std::vector<std::string> warnings, JobContext& ctx)
{
    Toolpath path;
    if (passes.empty()) {
        path.startZ = s.clearance;
        path.stats.minZ = path.stats.maxZ = toMm(path.startZ);
        path.warnings = std::move(warnings);
        return path;
    }
    Emitter em;
    const Nm r0 = s.rapidFloor;
    const auto maxStay = static_cast<double>(2 * s.r) * kMaxStayDownDiameters;
    const Cutter wide{surface.widest(), 0};
    std::size_t aboveClearance = 0;
    geom2d::Pt aboveAt{};
    Nm aboveZ = 0;
    const auto approach = [&](const link::Pt3& st) {
        const Nm zr = std::min(em.cur.z, std::max(r0, st.z + kApproachGapNm));
        em.rapid(link::Pt3{st.x, st.y, zr}, MoveRole::Approach);
        em.feed(st, MoveRole::Approach, s.feedPlunge);
    };
    for (std::size_t k = 0; k < passes.size(); ++k) {
        if (auto st = ctx.cancel.check(); !st) {
            return tl::unexpected(st.error());
        }
        const FinishPass& pass = passes[k];
        const link::Pt3& st = pass.start;
        if (k == 0) {
            // Never below the first pass's start (a fixture or the part reaching above the clearance height there):
            // the tool above it at its XY is free (finishing.h THE SURFACE).
            const Nm startZ = std::max(s.clearance, st.z);
            if (startZ > s.clearance && aboveClearance++ == 0) {
                aboveAt = geom2d::Pt{st.x, st.y};
                aboveZ = startZ;
            }
            path.startX = st.x;
            path.startY = st.y;
            path.startZ = startZ;
            em.cur = link::Pt3{st.x, st.y, startZ};
            Move m{};
            m.kind = MoveKind::Rapid;
            m.role = MoveRole::Approach;
            m.x = st.x;
            m.y = st.y;
            m.z = startZ;
            em.out.push_back(m);
            approach(st);
        } else {
            const link::Pt3 e = em.cur;
            const geom2d::Pt exy{e.x, e.y}, sxy{st.x, st.y};
            const double dx = static_cast<double>(st.x - e.x), dy = static_cast<double>(st.y - e.y);
            bool stayed = false;
            if (std::sqrt(dx * dx + dy * dy) <= maxStay) {
                const Nm h = std::max({e.z, st.z, surface.segmentHeight(exy, sxy, kLinkSampleNm)});
                if (h <= r0 && surface.moveClear(exy, sxy, h)) {
                    em.feed(link::Pt3{e.x, e.y, h}, MoveRole::Link, s.feedCut);
                    em.feed(link::Pt3{st.x, st.y, h}, MoveRole::Link, s.feedCut);
                    em.feed(st, MoveRole::Link, s.feedPlunge);
                    stayed = true;
                }
            }
            if (!stayed) {
                if (em.cur.z < r0) {
                    em.feed(link::Pt3{e.x, e.y, r0}, MoveRole::Retract, s.feedCut);
                }
                Nm travel = s.retract;
                const Nm need = surface.segmentHeight(exy, sxy, kRapidSampleNm, &wide);
                if (need > s.retract) {
                    travel = s.clearance;
                    if (need > s.clearance) {
                        // Never through material: above it, with a warning (LINKING).
                        travel = need;
                        if (aboveClearance++ == 0) {
                            aboveAt = exy;
                            aboveZ = need;
                        }
                        aboveZ = std::max(aboveZ, need);
                    }
                }
                travel = std::max(travel, em.cur.z);
                em.rapid(link::Pt3{e.x, e.y, travel}, MoveRole::Retract);
                em.rapid(link::Pt3{st.x, st.y, travel}, MoveRole::Link);
                approach(st);
            }
        }
        em.append(pass.moves);
    }
    if (em.cur.z < r0) {
        em.feed(link::Pt3{em.cur.x, em.cur.y, r0}, MoveRole::Retract, s.feedCut);
    }
    em.rapid(link::Pt3{em.cur.x, em.cur.y, std::max(em.cur.z, s.clearance)}, MoveRole::Retract);
    if (aboveClearance > 0) {
        warnings.push_back("The part or a fixture reaches above the clearance height on " +
                           std::to_string(aboveClearance) + " rapid" + (aboveClearance == 1 ? "" : "s") +
                           " (the first from " + atText(aboveAt) + "); those rapids go up to Z" + mmText(aboveZ) +
                           ", above it: raise the clearance height");
    }
    path.moves = std::move(em.out);
    const link::Lengths lengths = link::lengthsOf(path.moves, link::Pt3{path.startX, path.startY, path.startZ});
    path.stats.cutLengthMm = lengths.feed / kNmPerMm;
    path.stats.rapidLengthMm = lengths.rapid / kNmPerMm;
    Nm minZ = path.startZ, maxZ = path.startZ;
    for (const Move& m : path.moves) {
        minZ = std::min(minZ, m.z);
        maxZ = std::max(maxZ, m.z);
    }
    path.stats.minZ = toMm(minZ);
    path.stats.maxZ = toMm(maxZ);
    path.warnings = std::move(warnings);
    return path;
}

// ---------- Leads (finishing.h LEADS) ----------

LeadKind leadKindOf(std::string_view text)
{
    if (text == "line") {
        return LeadKind::Line;
    }
    if (text == "arc") {
        return LeadKind::Arc;
    }
    if (text == "vertical") {
        return LeadKind::Vertical;
    }
    return LeadKind::None;
}

namespace {

// The XY unit tangent of `m` (from `from`) at its start (atEnd false) or end; false when it has no XY direction there.
bool tangentOf(const link::Pt3& from, const Move& m, bool atEnd, double& tx, double& ty)
{
    double x = 0, y = 0;
    if (m.kind == MoveKind::ArcCW || m.kind == MoveKind::ArcCCW) {
        if (m.plane != ArcPlane::XY) {
            return false;
        }
        const double rx = static_cast<double>((atEnd ? m.x : from.x) - m.i);
        const double ry = static_cast<double>((atEnd ? m.y : from.y) - m.j);
        x = m.kind == MoveKind::ArcCCW ? -ry : ry;
        y = m.kind == MoveKind::ArcCCW ? rx : -rx;
    } else if (m.kind == MoveKind::Linear) {
        x = static_cast<double>(m.x - from.x);
        y = static_cast<double>(m.y - from.y);
    } else {
        return false;
    }
    const double l = std::sqrt(x * x + y * y);
    if (!(l >= 1000.0)) {
        return false; // under 1 um: no direction to be tangent to
    }
    tx = x / l;
    ty = y / l;
    return true;
}

// LEADS PROOF at one sample: the tool (grown by `grow`) free at z, not on a fixture, no zone reached.
bool leadFree(const FinishSurface& surface, geom2d::Pt q, Nm z, Nm grow)
{
    const Nm d = surface.tipAtGrown(q, grow);
    if (d > z) {
        return false;
    }
    if (surface.hasFixtures() && surface.partTipAt(q, grow) < d - 10) {
        return false; // a fixture, not the part, is what is there (10 nm: two walks' rounding)
    }
    return surface.blocked(q, z) == nullptr;
}

// LEADS PROOF of a path given by its point at arc length t (XY nanometres; 0: the end on the pass, the attach point) up
// to `len`, the tool at z: samples whose grown cutters cover it end to end. A sample at t grown by g covers the points
// within g of it (XY: within g of arc length), so samples at t = covered + g cover up to covered + 2 g. The first one
// is the attach point itself (the pass's own end, usually on the part: grown by kLeadSampleNm / 2, halved while that
// is not free); after it g is doubled again up to kLeadSampleNm / 2, and halved where a sample is not free, down to
// kLeadMinGrowNm (the path is then not proven). +2 nm on every grow covers the sample's rounding to the nanometre.
template <class At>
bool coveredFree(const FinishSurface& surface, const At& at, double len, Nm z)
{
    const double most = static_cast<double>(kLeadSampleNm) / 2;
    const auto grown = [](double g) {
        return static_cast<Nm>(std::ceil(g)) + 2;
    };
    double g = most;
    while (!leadFree(surface, at(0.0), z, grown(g))) {
        g /= 2;
        if (g < static_cast<double>(kLeadMinGrowNm)) {
            return false;
        }
    }
    double covered = g;
    while (covered < len) {
        double h = std::min(most, 2 * g);
        while (true) {
            const double t = std::min(len, covered + h);
            if (leadFree(surface, at(t), z, grown(h))) {
                covered = t + h;
                g = h;
                break;
            }
            h /= 2;
            if (h < static_cast<double>(kLeadMinGrowNm)) {
                return false;
            }
        }
    }
    return true;
}

// LEADS PROOF of a straight move from `attach` (the end nearer the pass) to `other`, at the lower end's height.
bool lineFree(const FinishSurface& surface, const link::Pt3& attach, const link::Pt3& other)
{
    const Nm z = std::min(attach.z, other.z);
    const double dx = static_cast<double>(other.x - attach.x), dy = static_cast<double>(other.y - attach.y);
    const double len = std::sqrt(dx * dx + dy * dy);
    const auto at = [&](double t) {
        const double f = len > 0 ? t / len : 0.0;
        return geom2d::Pt{attach.x + geom2d::roundNm(dx * f), attach.y + geom2d::roundNm(dy * f)};
    };
    return coveredFree(surface, at, len, z);
}

// LEADS PROOF of an XY arc at z about c of radius r from angle a0 (the attach point) sweeping `sweep` (signed,
// radians).
bool arcFree(const FinishSurface& surface, geom2d::Pt c, double r, double a0, double sweep, Nm z)
{
    const double len = std::abs(sweep) * r;
    const auto at = [&](double t) {
        const double a = a0 + (sweep < 0 ? -1.0 : 1.0) * t / r;
        return geom2d::Pt{c.x + geom2d::roundNm(r * dmath::cos(a)), c.y + geom2d::roundNm(r * dmath::sin(a))};
    };
    return coveredFree(surface, at, len, z);
}

Move leadMove(MoveKind kind, const link::Pt3& to, MoveRole role, std::int32_t feed)
{
    Move m{};
    m.kind = kind;
    m.role = role;
    m.plane = ArcPlane::XY;
    m.feedMicronPerMin = feed;
    m.x = to.x;
    m.y = to.y;
    m.z = to.z;
    return m;
}

// One lead at pass end `e` (the pass's start when `in`) with travel tangent (tx, ty) there: its moves in travel order
// and its far end (the new pass start for a lead-in), or false when no try is proven.
bool makeLead(const LeadParams& p, const FinishSetup& s, const FinishSurface& surface, const link::Pt3& e, double tx,
              double ty, bool in, std::vector<Move>& moves, link::Pt3& far)
{
    const double r = static_cast<double>(p.radius);
    const MoveRole role = in ? MoveRole::LeadIn : MoveRole::LeadOut;
    const double sgn = in ? -1.0 : 1.0; // the lead lies behind the start, ahead of the end
    moves.clear();
    if (p.kind == LeadKind::Line) {
        far = link::Pt3{e.x + geom2d::roundNm(sgn * r * tx), e.y + geom2d::roundNm(sgn * r * ty), e.z};
        if (!lineFree(surface, e, far)) {
            return false;
        }
        moves.push_back(leadMove(MoveKind::Linear, in ? e : far, role, s.feedCut));
        return true;
    }
    if (p.kind == LeadKind::Arc) {
        for (const bool left : {p.preferLeft, !p.preferLeft}) {
            const double nx = left ? -ty : ty, ny = left ? tx : -tx; // the side the centre is on
            const geom2d::Pt c{e.x + geom2d::roundNm(r * nx), e.y + geom2d::roundNm(r * ny)};
            far = link::Pt3{c.x + geom2d::roundNm(sgn * r * tx), c.y + geom2d::roundNm(sgn * r * ty), e.z};
            // From the pass end round the centre by a quarter turn (CCW when the centre is on the left), backwards for
            // a lead-in.
            const double ae = dmath::atan2(-ny, -nx);
            const double turn = (left ? 1.0 : -1.0) * 1.5707963267948966 * (in ? -1.0 : 1.0);
            if (!arcFree(surface, c, r, ae, turn, e.z)) {
                continue;
            }
            Move m = leadMove(left ? MoveKind::ArcCCW : MoveKind::ArcCW, in ? e : far, role, s.feedCut);
            m.i = c.x;
            m.j = c.y;
            m.k = e.z;
            moves.push_back(m);
            return true;
        }
        return false;
    }
    if (p.kind == LeadKind::Vertical) {
        // Points from the pass end (phi 0) to the far end (phi 90 degrees): behind (in) or ahead, and up.
        std::vector<link::Pt3> pts;
        for (int j = 0; j <= kLeadPieces; ++j) {
            const double phi = 1.5707963267948966 * static_cast<double>(j) / kLeadPieces;
            const double along = sgn * r * dmath::sin(phi), up = r * (1.0 - dmath::cos(phi));
            pts.push_back(link::Pt3{e.x + geom2d::roundNm(along * tx), e.y + geom2d::roundNm(along * ty),
                                    e.z + geom2d::roundNm(up)});
        }
        for (int j = 0; j < kLeadPieces; ++j) {
            if (!lineFree(surface, pts[static_cast<std::size_t>(j)], pts[static_cast<std::size_t>(j) + 1])) {
                return false;
            }
        }
        far = pts.back();
        if (in) {
            for (int j = kLeadPieces - 1; j >= 0; --j) {
                moves.push_back(leadMove(MoveKind::Linear, pts[static_cast<std::size_t>(j)], role, s.feedCut));
            }
        } else {
            for (int j = 1; j <= kLeadPieces; ++j) {
                moves.push_back(leadMove(MoveKind::Linear, pts[static_cast<std::size_t>(j)], role, s.feedCut));
            }
        }
        return true;
    }
    return false;
}

} // namespace

void addLeads(FinishPass& pass, const LeadParams& p, const FinishSetup& s, const FinishSurface& surface,
              LeadCount& count)
{
    if (p.kind == LeadKind::None || p.radius <= 0 || pass.moves.empty()) {
        return;
    }
    std::vector<Move> leadIn, leadOut;
    link::Pt3 newStart = pass.start;
    double tx = 0, ty = 0;
    if (tangentOf(pass.start, pass.moves.front(), false, tx, ty)) {
        ++count.wanted;
        link::Pt3 far;
        if (makeLead(p, s, surface, pass.start, tx, ty, true, leadIn, far)) {
            newStart = far;
            ++count.added;
        } else {
            leadIn.clear();
        }
    }
    const Move& last = pass.moves.back();
    const link::Pt3 before = pass.moves.size() >= 2
                                 ? link::Pt3{pass.moves[pass.moves.size() - 2].x, pass.moves[pass.moves.size() - 2].y,
                                             pass.moves[pass.moves.size() - 2].z}
                                 : pass.start;
    if (tangentOf(before, last, true, tx, ty)) {
        ++count.wanted;
        link::Pt3 far;
        if (makeLead(p, s, surface, link::Pt3{last.x, last.y, last.z}, tx, ty, false, leadOut, far)) {
            ++count.added;
        } else {
            leadOut.clear();
        }
    }
    if (leadIn.empty() && leadOut.empty()) {
        return;
    }
    std::vector<Move> moves = std::move(leadIn);
    moves.insert(moves.end(), pass.moves.begin(), pass.moves.end());
    moves.insert(moves.end(), leadOut.begin(), leadOut.end());
    pass.moves = std::move(moves);
    pass.start = newStart;
}

std::string leadWarning(const LeadParams& p, const LeadCount& count)
{
    if (p.kind == LeadKind::None || count.wanted == 0 || count.added > 0) {
        return {};
    }
    return "No lead-in or lead-out was proven clear of the part (" + std::to_string(count.wanted) +
           " pass ends): every pass starts and ends with the tool feeding straight down onto it and up from it; make "
           "the lead radius smaller";
}

} // namespace ray::cam::surface3d
