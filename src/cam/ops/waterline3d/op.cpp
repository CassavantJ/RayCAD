// The "waterline3d" operation type (op.h): parameters, the drop-cutter grid, the levels, the contours at each level
// (marching squares, exact crossings, push-out, slope, chords checked against the drop-cutter, arcs), the order, and
// the IOperationType.
#include "op.h"

#include "../op_params.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <utility>

namespace ray::cam::ops {

namespace {

namespace s3 = surface3d;
using geom2d::Path;
using geom2d::Pt;
using geom2d::Regions;

tl::unexpected<Error> failure(ErrorCode code, std::string message)
{
    return tl::unexpected(Error{code, std::move(message), {}});
}

struct Params {
    double stepdown = 0.5, minSlope = 30, sampleStep = 0.25, boundaryOffset = 0;
    bool scallop = false;         // op.h LEVELS, SCALLOP: the stepdown chosen per level for a scallop height
    double scallopHeight = 0.005; // mm
    bool climb = true;
    s3::FinishParams finish;
    s3::LeadParams leads; // finishing.h LEADS
};

const OpSchema* schema()
{
    static const std::shared_ptr<const OpSchema> s = [] {
        auto loaded = OpSchema::load(embeddedOpSchema("waterline3d"));
        return loaded ? *loaded : std::shared_ptr<const OpSchema>();
    }();
    return s.get();
}

Result<Params> readParams(std::string_view json)
{
    const OpSchema* sc = schema();
    if (sc == nullptr) {
        return failure(ErrorCode::Internal, "The 3D waterline finishing operation's parameter schema does not load");
    }
    auto p = sc->read(json);
    if (!p) {
        return tl::unexpected(p.error());
    }
    Params out;
    out.stepdown = p->number("stepdown");
    out.scallop = p->text("stepdownMode") == "scallop";
    out.scallopHeight = p->number("scallopHeight");
    out.minSlope = p->number("minSlope");
    out.climb = p->text("direction") != "conventional";
    out.sampleStep = p->number("sampleStep");
    out.boundaryOffset = p->number("boundaryOffset");
    out.finish.tolerance = p->number("tolerance");
    out.finish.radial = p->number("stockToLeaveRadial");
    out.finish.axial = p->number("stockToLeaveAxial");
    out.leads.kind = s3::leadKindOf(p->text("leads"));
    out.leads.radius = toNm(p->number("leadRadius"));
    return out;
}

double len2(Pt a, Pt b)
{
    const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
    return dx * dx + dy * dy;
}

Pt along(Pt p, double nx, double ny, double d)
{
    return Pt{p.x + geom2d::roundNm(nx * d), p.y + geom2d::roundNm(ny * d)};
}

struct Run {
    std::vector<Pt> pts;
    bool closed = false;
};

class Planner {
public:
    Planner(const GenerateInput& in, JobContext& ctx) : in_(in), ctx_(ctx) {}

    Result<Waterline3dPlan> run(Waterline3dStage stage)
    {
        auto params = readParams(in_.op.paramsJson);
        if (!params) {
            return tl::unexpected(params.error());
        }
        p_ = *params;
        auto setup = s3::checkFinishing(in_, p_.finish, "3D waterline finishing");
        if (!setup) {
            return tl::unexpected(setup.error());
        }
        plan_.setup = std::move(*setup);
        stepdown_ = toNm(p_.stepdown);
        gs_ = toNm(p_.sampleStep);
        if (stepdown_ < 1000 || gs_ < 1000) {
            return failure(ErrorCode::InvalidArgument, "The stepdown and the sample step must be at least 0.001 mm");
        }
        mu_ = std::max<Nm>(toNm(p_.finish.tolerance / 2), 1000);
        sigma_ = std::max<Nm>(std::min<Nm>(gs_ / 4, 50'000), 1000);
        tanMin_ = p_.minSlope >= 89.999 ? 1e12 : dmath::tan(p_.minSlope * 3.14159265358979323846 / 180.0);
        if (p_.scallop) {
            // op.h LEVELS, SCALLOP: the spacing of two contacts along a slope that leaves the scallop height with the
            // corner radius c (2 sqrt(h (2c - h)), at most 2c); a flat end mill's step is the scallop itself.
            const double c = plan_.setup.corner, h = p_.scallopHeight;
            scallopSpan_ = c <= 0 ? 0.0 : (h < c ? 2.0 * dmath::sqrt(h * (2.0 * c - h)) : 2.0 * c);
            const double floorDeg = std::max(p_.minSlope, kWaterlineScallopMinSlopeDeg);
            tanScallop_ = floorDeg >= 89.999 ? 1e12 : dmath::tan(floorDeg * 3.14159265358979323846 / 180.0);
        }
        if (stage == Waterline3dStage::Checks) {
            return std::move(plan_);
        }
        {
            Progress part = ctx_.progress.sub(0.05);
            JobContext sub{ctx_.cancel, part};
            auto surface = s3::FinishSurface::build(in_, plan_.setup, sub);
            if (!surface) {
                return tl::unexpected(surface.error());
            }
            plan_.surface = std::move(*surface);
        }
        surf_ = plan_.surface.get();
        const s3::FinishSetup& s = plan_.setup;
        // op.h THE BOUNDARY: picked faces, their outline grown by the tool's reach; none, the part's silhouette itself.
        const double reach = s.R + p_.finish.radial + s3::kReachMarginMm;
        const double grow = (in_.geom.selected.empty() ? 0.0 : reach) + p_.boundaryOffset;
        auto b = geom2d::offset(surf_->outline(), toNm(grow), ctx_);
        if (!b) {
            return tl::unexpected(b.error());
        }
        // THE GRID covers the outline grown by the tool's reach at least, so its edge stays free (CONTOURS).
        auto g = geom2d::offset(surf_->outline(), toNm(reach + std::max(0.0, p_.boundaryOffset)), ctx_);
        if (!g) {
            return tl::unexpected(g.error());
        }
        gridArea_ = std::move(*g);
        if (b->empty()) {
            return failure(ErrorCode::InvalidArgument,
                           "The boundary offset (" + s3::mmText(p_.boundaryOffset) +
                               " mm) leaves nothing of the outline to finish: make it larger");
        }
        plan_.boundary = std::move(*b);
        {
            Progress gridProgress = ctx_.progress.sub(0.25);
            if (auto st = grid(gridProgress); !st) {
                return tl::unexpected(st.error());
            }
        }
        if (auto st = levels(); !st) {
            return tl::unexpected(st.error());
        }
        Progress levelProgress = ctx_.progress.sub(0.65);
        if (p_.scallop) {
            if (auto st = scallopLevels(levelProgress); !st) {
                return tl::unexpected(st.error());
            }
        } else {
            for (std::size_t i = 0; i < levels_.size(); ++i) {
                if (auto st = ctx_.cancel.check(); !st) {
                    return tl::unexpected(st.error());
                }
                levelProgress.set(static_cast<double>(i) / static_cast<double>(levels_.size()));
                if (auto st = level(levels_[i]); !st) {
                    return tl::unexpected(st.error());
                }
            }
        }
        for (const auto& [what, w] : blocked_) {
            plan_.warnings.push_back(std::to_string(w.count) + " contour point" + (w.count == 1 ? "" : "s") +
                                     " left uncut where the part reaches the tool's " + what + " (the first near " +
                                     s3::atText(w.at) + " Z" + s3::mmText(w.z) +
                                     "): use a longer tool, or pick the faces it reaches");
        }
        if (fixturePoints_ > 0) {
            plan_.warnings.push_back(
                std::to_string(fixturePoints_) + " contour point" + (fixturePoints_ == 1 ? "" : "s") +
                " left out where a fixture, not the part, holds the tool (the first near " + s3::atText(fixtureAt_) +
                " Z" + s3::mmText(fixtureZ_) + "): the contours do not run along fixtures");
        }
        if (chordFails_ > 0) {
            plan_.warnings.push_back(std::to_string(chordFails_) + " short stretch" + (chordFails_ == 1 ? "" : "es") +
                                     " of contour left out where no free way was found between two points (the "
                                     "first near " +
                                     s3::atText(chordFailAt_) + " Z" + s3::mmText(chordFailZ_) +
                                     "): make the sample step smaller");
        }
        // finishing.h LEADS.
        {
            s3::LeadParams leads = p_.leads;
            leads.preferLeft = p_.climb;
            s3::LeadCount count;
            for (s3::FinishPass& pass : plan_.passes) {
                s3::addLeads(pass, leads, plan_.setup, *surf_, count);
            }
            if (std::string w = s3::leadWarning(leads, count); !w.empty()) {
                plan_.warnings.push_back(std::move(w));
            }
        }
        if (plan_.passes.empty()) {
            plan_.warnings.push_back("Nothing to finish: no part of the part within the boundary is steeper than " +
                                     s3::mmText(p_.minSlope) + " degrees");
        }
        return std::move(plan_);
    }

private:
    Nm tip(Pt p)
    {
        ++plan_.drops;
        return surf_->tipAt(p, &hint_);
    }
    bool freeAt(Pt p, Nm z) { return tip(p) <= z; }

    Pt node(std::int64_t i, std::int64_t j) const { return Pt{x0_ + i * gs_, y0_ + j * gs_}; }

    // op.h THE GRID, and which nodes lie inside B.
    Status grid(Progress& progress)
    {
        geom2d::Bounds bb;
        for (const geom2d::Region& r : gridArea_) {
            const geom2d::Bounds rb = geom2d::bounds(r);
            if (rb.empty) {
                continue;
            }
            if (bb.empty) {
                bb = rb;
            } else {
                bb.min = Pt{std::min(bb.min.x, rb.min.x), std::min(bb.min.y, rb.min.y)};
                bb.max = Pt{std::max(bb.max.x, rb.max.x), std::max(bb.max.y, rb.max.y)};
            }
        }
        x0_ = bb.min.x - 2 * gs_;
        y0_ = bb.min.y - 2 * gs_;
        nx_ = (bb.max.x - bb.min.x + 4 * gs_) / gs_ + 2;
        ny_ = (bb.max.y - bb.min.y + 4 * gs_) / gs_ + 2;
        const double nodes = static_cast<double>(nx_) * static_cast<double>(ny_);
        if (nodes > static_cast<double>(kWaterlineMaxNodes)) {
            return failure(ErrorCode::InvalidArgument, "The sample step (" + s3::mmText(p_.sampleStep) +
                                                           " mm) would need " +
                                                           std::to_string(static_cast<std::int64_t>(nodes)) +
                                                           " drop-cutter points over the boundary: make it larger");
        }
        plan_.gridNodes = static_cast<std::size_t>(nodes);
        d_.assign(plan_.gridNodes, 0);
        inB_.assign(plan_.gridNodes, 0);
        std::vector<std::vector<Pt>> polys;
        for (const geom2d::Region& r : plan_.boundary) {
            polys.push_back(geom2d::polygonize(r.outer, 100));
            for (const Path& h : r.holes) {
                polys.push_back(geom2d::polygonize(h, 100));
            }
        }
        for (std::int64_t j = 0; j < ny_; ++j) {
            if (auto st = ctx_.cancel.check(); !st) {
                return st;
            }
            progress.set(static_cast<double>(j) / static_cast<double>(ny_));
            const double y = static_cast<double>(y0_ + j * gs_);
            std::vector<double> xs;
            for (const auto& poly : polys) {
                for (std::size_t k = 0; k < poly.size(); ++k) {
                    const Pt& a = poly[k];
                    const Pt& c = poly[(k + 1) % poly.size()];
                    const double ay = static_cast<double>(a.y), cy = static_cast<double>(c.y);
                    if ((ay <= y && y < cy) || (cy <= y && y < ay)) {
                        xs.push_back(static_cast<double>(a.x) + (y - ay) * static_cast<double>(c.x - a.x) / (cy - ay));
                    }
                }
            }
            std::sort(xs.begin(), xs.end());
            std::size_t crossings = 0;
            for (std::int64_t i = 0; i < nx_; ++i) {
                const Pt q = node(i, j);
                const std::size_t k = static_cast<std::size_t>(j * nx_ + i);
                d_[k] = tip(q);
                const double x = static_cast<double>(q.x);
                while (crossings < xs.size() && xs[crossings] <= x) {
                    ++crossings;
                }
                inB_[k] = (crossings % 2) == 1 ? 1 : 0;
            }
        }
        return {};
    }

    // op.h LEVELS.
    Status levels()
    {
        Nm top = std::numeric_limits<Nm>::min();
        for (std::size_t k = 0; k < d_.size(); ++k) {
            if (inB_[k] != 0) {
                top = std::max(top, d_[k]);
            }
        }
        const Nm bottom = surf_->floorZ();
        plan_.top = top;
        plan_.bottom = bottom;
        if (top <= bottom) {
            return {};
        }
        for (std::int64_t i = 1;; ++i) {
            const Nm z = top - i * stepdown_;
            if (z <= bottom) {
                break;
            }
            levels_.push_back(z);
            if (levels_.size() > kWaterlineMaxLevels) {
                return failure(ErrorCode::InvalidArgument, "The stepdown would cut more than " +
                                                               std::to_string(kWaterlineMaxLevels) +
                                                               " levels: make it larger");
            }
        }
        levels_.push_back(bottom);
        return {};
    }

    // ---------- One level ----------

    struct Crossing {
        Pt p;
        bool inB = false;
        bool exact = true; // false: SHALLOW by the grid, placed by interpolation and never kept
    };

    // Bisection between a free point and a point that is not, down to kBisectNm: the free end.
    Pt bisect(Pt lo, Pt hi, Nm z)
    {
        while (std::max(std::abs(hi.x - lo.x), std::abs(hi.y - lo.y)) > kBisectNm) {
            const Pt mid{lo.x + (hi.x - lo.x) / 2, lo.y + (hi.y - lo.y) / 2};
            if (freeAt(mid, z)) {
                lo = mid;
            } else {
                hi = mid;
            }
        }
        return lo;
    }

    // The crossing on a grid edge (op.h CONTOURS): first a guess where the nodes' heights interpolate to z, bracketed
    // by two probes 2 kBisectNm either side of it, then bisection in what is left.
    int crossing(std::int64_t edge, std::size_t na, std::size_t nb, Pt pa, Pt pb, Nm z, bool shallow)
    {
        int& slot = edgePoint_[static_cast<std::size_t>(edge)];
        if (slot >= 0) {
            return slot;
        }
        const bool aFree = d_[na] <= z;
        const Pt fp = aFree ? pa : pb, op = aFree ? pb : pa;
        const double df = static_cast<double>(d_[aFree ? na : nb]), dob = static_cast<double>(d_[aFree ? nb : na]);
        const double frac = std::clamp((static_cast<double>(z) - df) / (dob - df), 0.0, 1.0);
        const auto at = [&](double t) {
            return Pt{fp.x + geom2d::roundNm(static_cast<double>(op.x - fp.x) * t),
                      fp.y + geom2d::roundNm(static_cast<double>(op.y - fp.y) * t)};
        };
        Crossing c;
        c.inB = inB_[aFree ? na : nb] != 0;
        if (shallow) {
            c.p = at(frac);
            c.exact = false;
        } else {
            const double span = std::sqrt(len2(fp, op));
            const double probe = span > 0 ? 2.0 * kBisectNm / span : 1.0;
            const double t0 = std::max(0.0, frac - probe), t1 = std::min(1.0, frac + probe);
            const Pt a = at(t0), b = at(t1);
            if (t0 > 0 && !freeAt(a, z)) {
                c.p = bisect(fp, a, z);
            } else if (t1 < 1 && freeAt(b, z)) {
                c.p = bisect(b, op, z);
            } else {
                c.p = bisect(t0 > 0 ? a : fp, t1 < 1 ? b : op, z);
            }
        }
        slot = static_cast<int>(cross_.size());
        cross_.push_back(c);
        touched_.push_back(static_cast<std::size_t>(edge));
        return slot;
    }

    Status contours(Nm z, std::vector<Run>& loops, std::vector<std::vector<bool>>& inB,
                    std::vector<std::vector<bool>>& exacts)
    {
        if (edgePoint_.size() != 2 * d_.size()) {
            edgePoint_.assign(2 * d_.size(), -1);
        }
        for (const std::size_t e : touched_) {
            edgePoint_[e] = -1;
        }
        touched_.clear();
        cross_.clear();
        std::vector<int> succ;
        for (std::int64_t j = 0; j + 1 < ny_; ++j) {
            for (std::int64_t i = 0; i + 1 < nx_; ++i) {
                const std::size_t n0 = static_cast<std::size_t>(j * nx_ + i);
                const std::array<std::size_t, 4> c{n0, n0 + 1, n0 + static_cast<std::size_t>(nx_) + 1,
                                                   n0 + static_cast<std::size_t>(nx_)};
                const std::array<bool, 4> f{d_[c[0]] <= z, d_[c[1]] <= z, d_[c[2]] <= z, d_[c[3]] <= z};
                if (f[0] == f[1] && f[1] == f[2] && f[2] == f[3]) {
                    continue;
                }
                const std::array<std::int64_t, 4> e{2 * (j * nx_ + i), 2 * (j * nx_ + i + 1) + 1,
                                                    2 * ((j + 1) * nx_ + i), 2 * (j * nx_ + i) + 1};
                const std::array<Pt, 4> pos{node(i, j), node(i + 1, j), node(i + 1, j + 1), node(i, j + 1)};
                std::array<int, 2> starts{-1, -1}, ends{-1, -1};
                int ns = 0, ne = 0;
                for (int k = 0; k < 4; ++k) {
                    const int k1 = (k + 1) % 4;
                    if (f[k] && !f[k1]) {
                        starts[ns++] = k;
                    } else if (!f[k] && f[k1]) {
                        ends[ne++] = k;
                    }
                }
                // SHALLOW by the grid: the cell's gradient under half the slope limit (op.h SLOPE).
                const double gx = static_cast<double>((d_[c[1]] - d_[c[0]]) + (d_[c[2]] - d_[c[3]])) / 2;
                const double gy = static_cast<double>((d_[c[3]] - d_[c[0]]) + (d_[c[2]] - d_[c[1]])) / 2;
                const bool shallow =
                    p_.minSlope > 0 && std::sqrt(gx * gx + gy * gy) < 0.5 * tanMin_ * static_cast<double>(gs_);
                std::array<std::pair<int, int>, 2> segs{};
                int nseg = 0;
                if (ns == 1) {
                    segs[nseg++] = {starts[0], ends[0]};
                } else {
                    const Pt centre{pos[0].x + gs_ / 2, pos[0].y + gs_ / 2};
                    const bool centreFree = freeAt(centre, z);
                    for (int q = 0; q < 2; ++q) {
                        const int sk = starts[q];
                        segs[nseg++] = {sk, centreFree ? (sk + 1) % 4 : (sk + 3) % 4};
                    }
                }
                for (int q = 0; q < nseg; ++q) {
                    const auto [sk, ek] = segs[q];
                    const int u = crossing(e[sk], c[sk], c[(sk + 1) % 4], pos[sk], pos[(sk + 1) % 4], z, shallow);
                    const int v = crossing(e[ek], c[ek], c[(ek + 1) % 4], pos[ek], pos[(ek + 1) % 4], z, shallow);
                    if (succ.size() < cross_.size()) {
                        succ.resize(cross_.size(), -1);
                    }
                    succ[static_cast<std::size_t>(u)] = v;
                }
            }
        }
        succ.resize(cross_.size(), -1);
        std::vector<char> hasPred(cross_.size(), 0), seen(cross_.size(), 0);
        for (const int v : succ) {
            if (v >= 0) {
                hasPred[static_cast<std::size_t>(v)] = 1;
            }
        }
        const auto follow = [&](std::size_t from, bool closed) {
            Run r;
            r.closed = closed;
            std::vector<bool> flags, exact;
            std::size_t u = from;
            while (true) {
                seen[u] = 1;
                r.pts.push_back(cross_[u].p);
                flags.push_back(cross_[u].inB && cross_[u].exact);
                exact.push_back(cross_[u].exact);
                const int v = succ[u];
                if (v < 0 || seen[static_cast<std::size_t>(v)] != 0) {
                    break;
                }
                u = static_cast<std::size_t>(v);
            }
            loops.push_back(std::move(r));
            inB.push_back(std::move(flags));
            exacts.push_back(std::move(exact));
        };
        for (std::size_t u = 0; u < cross_.size(); ++u) {
            if (hasPred[u] == 0 && seen[u] == 0) {
                follow(u, false);
            }
        }
        for (std::size_t u = 0; u < cross_.size(); ++u) {
            if (seen[u] == 0) {
                follow(u, true);
            }
        }
        return {};
    }

    struct Blocked {
        std::size_t count = 0;
        Pt at;
        Nm z = 0;
    };

    // A chord a -> b checked against the drop-cutter (op.h CHORDS): appends the points after a up to b, or false.
    bool chord(Pt a, Pt b, Nm z, int depth, std::vector<Pt>& out)
    {
        const double l = std::sqrt(len2(a, b));
        if (l > 0) {
            const auto n = static_cast<std::int64_t>(std::ceil(l / static_cast<double>(sigma_)));
            // The free side: on the left for climb, on the right for conventional (the run was reversed).
            const double side = p_.climb ? 1.0 : -1.0;
            const double nx = -static_cast<double>(b.y - a.y) / l * side,
                         ny = static_cast<double>(b.x - a.x) / l * side;
            for (std::int64_t i = 1; i < n; ++i) {
                const double f = static_cast<double>(i) / static_cast<double>(n);
                const Pt q{a.x + geom2d::roundNm(static_cast<double>(b.x - a.x) * f),
                           a.y + geom2d::roundNm(static_cast<double>(b.y - a.y) * f)};
                if (freeAt(q, z)) {
                    continue;
                }
                if (depth >= 10) {
                    return false;
                }
                // Push out along the left normal (the free side).
                std::optional<Pt> freeEnd;
                for (Nm w = 2 * sigma_; w <= 2 * gs_; w *= 2) {
                    const Pt r = along(q, nx, ny, static_cast<double>(w));
                    if (freeAt(r, z)) {
                        freeEnd = r;
                        break;
                    }
                }
                if (!freeEnd) {
                    return false;
                }
                Pt lo = *freeEnd, hi = q;
                while (std::max(std::abs(hi.x - lo.x), std::abs(hi.y - lo.y)) > kBisectNm) {
                    const Pt mid{lo.x + (hi.x - lo.x) / 2, lo.y + (hi.y - lo.y) / 2};
                    if (freeAt(mid, z)) {
                        lo = mid;
                    } else {
                        hi = mid;
                    }
                }
                const Pt further = along(lo, nx, ny, static_cast<double>(mu_));
                const Pt m = freeAt(further, z) ? further : lo;
                ++plan_.pushed;
                std::vector<Pt> tmp;
                if (!chord(a, m, z, depth + 1, tmp) || !chord(m, b, z, depth + 1, tmp)) {
                    return false;
                }
                out.insert(out.end(), tmp.begin(), tmp.end());
                return true;
            }
        }
        out.push_back(b);
        return true;
    }

    // The chords of a run, checked; the run split where a chord cannot be made free.
    void checkRun(const Run& r, Nm z, std::vector<Run>& out)
    {
        const std::size_t n = r.pts.size();
        const std::size_t chords = r.closed ? n : n - 1;
        std::vector<std::vector<Pt>> pieces(chords);
        std::vector<char> ok(chords, 0);
        bool any = false;
        for (std::size_t k = 0; k < chords; ++k) {
            ok[k] = chord(r.pts[k], r.pts[(k + 1) % n], z, 0, pieces[k]) ? 1 : 0;
            if (ok[k] == 0) {
                any = true;
                if (chordFails_++ == 0) {
                    chordFailAt_ = r.pts[k];
                    chordFailZ_ = z;
                }
            }
        }
        if (!any) {
            Run whole;
            whole.closed = r.closed;
            whole.pts.push_back(r.pts[0]);
            for (std::size_t k = 0; k < chords; ++k) {
                whole.pts.insert(whole.pts.end(), pieces[k].begin(), pieces[k].end());
            }
            if (r.closed) {
                whole.pts.pop_back(); // the closing chord ends at the first point
            }
            out.push_back(std::move(whole));
            return;
        }
        // Open runs between the failed chords (a closed loop starts after its first failed chord).
        std::size_t first = 0;
        if (r.closed) {
            while (ok[first] != 0) {
                ++first;
            }
            first = (first + 1) % chords;
        }
        Run cur;
        cur.pts.push_back(r.pts[first % n]);
        for (std::size_t c = 0; c < chords; ++c) {
            const std::size_t k = (first + c) % chords;
            if (ok[k] != 0) {
                cur.pts.insert(cur.pts.end(), pieces[k].begin(), pieces[k].end());
            } else {
                if (cur.pts.size() >= 2) {
                    out.push_back(std::move(cur));
                }
                cur = Run{};
                cur.pts.push_back(r.pts[(k + 1) % n]);
            }
        }
        if (cur.pts.size() >= 2) {
            out.push_back(std::move(cur));
        }
    }

    // The kept runs of one contour loop (op.h PUSH-OUT, SLOPE, KEPT, CHORDS).
    void loopRuns(Run loop, const std::vector<bool>& inB, Nm z, std::vector<Run>& runs)
    {
        // Everything here runs with the free area on the left (climb); level() reverses the runs for conventional.
        const std::size_t n = loop.pts.size();
        if (n < 3) {
            return;
        }
        const std::vector<bool>& flagB = inB;
        std::vector<std::pair<double, double>> normal(n);
        for (std::size_t k = 0; k < n; ++k) {
            const Pt& a = loop.closed || k > 0 ? loop.pts[(k + n - 1) % n] : loop.pts[k];
            const Pt& b = loop.closed || k + 1 < n ? loop.pts[(k + 1) % n] : loop.pts[k];
            const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
            const double l = std::sqrt(dx * dx + dy * dy);
            normal[k] = l > 0 ? std::pair{-dy / l, dx / l} : std::pair{0.0, 0.0};
        }
        for (std::size_t k = 0; k < n; ++k) {
            if (!flagB[k]) {
                continue; // never kept (outside B, or SHALLOW by the grid)
            }
            const Pt q = along(loop.pts[k], normal[k].first, normal[k].second, static_cast<double>(mu_));
            if (freeAt(q, z)) {
                loop.pts[k] = q;
            }
        }
        std::vector<char> keep(n, 1);
        std::vector<double> slope(n, 1e12); // op.h SLOPE, as a tangent (not measured: steep)
        if (p_.minSlope > 0 || p_.scallop) {
            const double h = static_cast<double>(gs_) / 2;
            for (std::size_t k = 0; k < n; ++k) {
                if (!flagB[k]) {
                    keep[k] = 0;
                    continue;
                }
                const auto [nx, ny] = normal[k];
                const double toPart = static_cast<double>(tip(along(loop.pts[k], nx, ny, -h)) - z) / h;
                const double away = static_cast<double>(z - tip(along(loop.pts[k], nx, ny, h))) / h;
                slope[k] = std::max(toPart, away);
                keep[k] = p_.minSlope <= 0 || slope[k] >= tanMin_ ? 1 : 0;
            }
            std::vector<char> filled = keep;
            for (std::size_t k = 0; k < n; ++k) {
                const bool hasPrev = loop.closed || k > 0, hasNext = loop.closed || k + 1 < n;
                if (keep[k] == 0 && flagB[k] && hasPrev && hasNext && keep[(k + n - 1) % n] != 0 &&
                    keep[(k + 1) % n] != 0) {
                    filled[k] = 1;
                }
            }
            keep = std::move(filled);
        }
        for (std::size_t k = 0; k < n; ++k) {
            if (!flagB[k]) {
                keep[k] = 0;
            }
        }
        // FIXTURES (op.h): kept only where the part holds the tool (its D, the cutter grown to cover the not-free
        // point the bisection found and the push-out, is above the level).
        if (surf_->hasFixtures()) {
            const Nm grow = 2 * mu_ + 2 * kBisectNm + 1'000;
            for (std::size_t k = 0; k < n; ++k) {
                if (keep[k] != 0 && surf_->partTipAt(loop.pts[k], grow) <= z) {
                    keep[k] = 0;
                    if (fixturePoints_++ == 0) {
                        fixtureAt_ = loop.pts[k];
                        fixtureZ_ = z;
                    }
                }
            }
        }
        // REACH.
        geom2d::Bounds bb;
        bb.empty = false;
        bb.min = bb.max = loop.pts[0];
        for (const Pt& q : loop.pts) {
            bb.min = Pt{std::min(bb.min.x, q.x), std::min(bb.min.y, q.y)};
            bb.max = Pt{std::max(bb.max.x, q.x), std::max(bb.max.y, q.y)};
        }
        if (!surf_->reachClear(bb, z)) {
            for (std::size_t k = 0; k < n; ++k) {
                if (keep[k] == 0) {
                    continue;
                }
                const s3::FinishSurface::Zone* zone = surf_->blocked(loop.pts[k], z);
                if (zone != nullptr) {
                    keep[k] = 0;
                    Blocked& w = blocked_[zone->what];
                    if (w.count++ == 0) {
                        w.at = loop.pts[k];
                        w.z = z;
                    }
                }
            }
        }
        // op.h LEVELS, SCALLOP: the largest step to the next level that each kept point allows.
        if (p_.scallop) {
            for (std::size_t k = 0; k < n; ++k) {
                if (keep[k] != 0) {
                    levelStep_ = std::min(levelStep_, scallopStep(slope[k]));
                }
            }
        }
        // Runs of kept points.
        std::vector<Run> found;
        if (std::all_of(keep.begin(), keep.end(), [](char c) { return c != 0; })) {
            found.push_back(loop);
        } else {
            // A closed loop is walked from a point that is not kept, so no run wraps past its end.
            std::size_t start = 0;
            if (loop.closed) {
                while (keep[start] != 0) {
                    ++start;
                }
            }
            Run cur;
            const auto flush = [&]() {
                if (cur.pts.size() >= 3) {
                    found.push_back(std::move(cur));
                }
                cur = Run{};
            };
            for (std::size_t c = 0; c < n; ++c) {
                const std::size_t k = (start + c) % n;
                if (keep[k] != 0) {
                    cur.pts.push_back(loop.pts[k]);
                } else {
                    flush();
                }
            }
            flush();
        }
        for (const Run& r : found) {
            runs.push_back(r);
        }
    }

    std::vector<Pt> pointsOf(const Run& r) const
    {
        std::vector<Pt> pts;
        for (const Pt& q : r.pts) {
            if (pts.empty() || !(q == pts.back())) {
                pts.push_back(q);
            }
        }
        if (r.closed && pts.size() > 1 && pts.front() == pts.back()) {
            pts.pop_back();
        }
        return pts;
    }

    Path polylineOf(const Run& r) const
    {
        const std::vector<Pt> pts = pointsOf(r);
        Path poly;
        poly.start = pts.front();
        poly.closed = r.closed;
        for (std::size_t k = 1; k < pts.size(); ++k) {
            poly.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, pts[k], {}, 0});
        }
        if (r.closed) {
            poly.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, pts.front(), {}, 0});
        }
        return poly;
    }

    // Every point of `path` at most sigma apart (each span's end included) is free at z.
    bool pathFree(const Path& path, Nm z)
    {
        Pt at = path.start;
        if (!freeAt(at, z)) {
            return false;
        }
        for (const geom2d::Span& sp : path.spans) {
            const double sweep = geom2d::sweepOf(at, sp);
            const double l = sp.kind == geom2d::SpanKind::Line ? std::sqrt(len2(at, sp.end))
                                                               : sweep * static_cast<double>(sp.radius);
            const auto n =
                std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(l / static_cast<double>(sigma_))));
            const double a0 = sp.kind == geom2d::SpanKind::Line ? 0
                                                                : dmath::atan2(static_cast<double>(at.y - sp.centre.y),
                                                                               static_cast<double>(at.x - sp.centre.x));
            const double dir = sp.kind == geom2d::SpanKind::ArcCCW ? 1.0 : -1.0;
            for (std::int64_t i = 1; i <= n; ++i) {
                const double f = static_cast<double>(i) / static_cast<double>(n);
                Pt q;
                if (i == n) {
                    q = sp.end;
                } else if (sp.kind == geom2d::SpanKind::Line) {
                    q = Pt{at.x + geom2d::roundNm(static_cast<double>(sp.end.x - at.x) * f),
                           at.y + geom2d::roundNm(static_cast<double>(sp.end.y - at.y) * f)};
                } else {
                    const double a = a0 + dir * sweep * f;
                    q = Pt{sp.centre.x + geom2d::roundNm(static_cast<double>(sp.radius) * dmath::cos(a)),
                           sp.centre.y + geom2d::roundNm(static_cast<double>(sp.radius) * dmath::sin(a))};
                }
                if (!freeAt(q, z)) {
                    return false;
                }
            }
            at = sp.end;
        }
        return true;
    }

    // op.h ARCS (and CHORDS): the run fitted with arcs and lines and sampled free; else its chords checked and pushed
    // out (the run split where that fails), as lines.
    std::vector<Path> pathsOf(const Run& r, Nm z)
    {
        const std::vector<Pt> pts = pointsOf(r);
        if (pts.size() >= 3) {
            geom2d::FitOptions fit;
            fit.tolerance = std::max<Nm>(mu_ / 2, 500);
            Path fitted = geom2d::fitArcs(pts, r.closed, fit);
            if (pathFree(fitted, z)) {
                const bool arcs = std::any_of(fitted.spans.begin(), fitted.spans.end(),
                                              [](const geom2d::Span& sp) { return sp.kind != geom2d::SpanKind::Line; });
                plan_.arcsFitted += arcs ? 1 : 0;
                return {std::move(fitted)};
            }
            ++plan_.arcsRefused;
        }
        std::vector<Run> pieces;
        checkRun(r, z, pieces);
        std::vector<Path> out;
        for (const Run& piece : pieces) {
            if (pointsOf(piece).size() >= 2) {
                out.push_back(polylineOf(piece));
            }
        }
        return out;
    }

    // op.h REACH of the emitted path (finishing.h REACH, a MOVE): tested along it at most kReachSampleNm apart; the
    // stretches between clear tested points kept (a closed path wholly clear stays whole), the rest left out.
    void reachStretches(Path path, Nm z, std::vector<Path>& out)
    {
        const std::vector<Pt> poly = geom2d::polygonize(path, 100);
        geom2d::Bounds bb;
        bb.empty = false;
        bb.min = bb.max = path.start;
        for (const Pt& q : poly) {
            bb.min = Pt{std::min(bb.min.x, q.x), std::min(bb.min.y, q.y)};
            bb.max = Pt{std::max(bb.max.x, q.x), std::max(bb.max.y, q.y)};
        }
        // The arcs bulge at most 100 nm beyond their chords' points: the box grown by a little more.
        bb.min = Pt{bb.min.x - 1000, bb.min.y - 1000};
        bb.max = Pt{bb.max.x + 1000, bb.max.y + 1000};
        if (surf_->reachClear(bb, z)) {
            out.push_back(std::move(path));
            return;
        }
        const double length = geom2d::length(path);
        if (!(length > 0)) {
            return;
        }
        const auto n = std::max<std::size_t>(
            2, static_cast<std::size_t>(std::ceil(length / static_cast<double>(s3::kReachSampleNm))));
        const double step = length / static_cast<double>(n);
        // Points 0..n (n: the end; for a closed path the same point as 0).
        std::vector<char> clear(n + 1, 1);
        for (std::size_t i = 0; i <= n; ++i) {
            if (path.closed && i == n) {
                clear[i] = clear[0];
                continue;
            }
            const Pt q = geom2d::pointAt(path, step * static_cast<double>(i));
            if (const s3::FinishSurface::Zone* zone = surf_->blocked(q, z); zone != nullptr) {
                clear[i] = 0;
                Blocked& w = blocked_[zone->what];
                if (w.count++ == 0) {
                    w.at = q;
                    w.z = z;
                }
            }
        }
        if (std::all_of(clear.begin(), clear.end(), [](char c) { return c != 0; })) {
            out.push_back(std::move(path));
            return;
        }
        // Gaps i (from point i to i + 1) kept when both ends are clear; runs of kept gaps. A closed path is walked from
        // a blocked point, so no run wraps past its end.
        std::size_t first = 0;
        if (path.closed) {
            while (clear[first] != 0) {
                ++first;
            }
        }
        std::size_t k = 0;
        while (k < n) {
            const std::size_t g = (first + k) % n;
            if (clear[g] == 0 || clear[g + 1] == 0) {
                ++k;
                continue;
            }
            std::size_t last = k;
            while (last + 1 < n) {
                const std::size_t h = (first + last + 1) % n;
                if (clear[h] == 0 || clear[h + 1] == 0) {
                    break;
                }
                ++last;
            }
            double s0 = step * static_cast<double>(first + k);
            double s1 = step * static_cast<double>(first + last + 1);
            if (path.closed) {
                if (first + k >= n) {
                    s0 -= length;
                    s1 -= length;
                }
                out.push_back(geom2d::subPath(path, s0, s1));
            } else {
                out.push_back(geom2d::subPath(path, s0, std::min(s1, length)));
            }
            k = last + 1;
        }
    }

    // One level's kept runs (op.h AT EACH LEVEL up to KEPT); in scallop mode also levelStep_, the largest step to the
    // next level its kept points allow.
    struct Analysed {
        Waterline3dLevel rep;
        std::vector<Run> runs;
        Nm step = 0; // scallop mode: levelStep_ rounded down; 0 without kept points
    };
    Result<Analysed> analyse(Nm z)
    {
        std::vector<Run> loops;
        std::vector<std::vector<bool>> inB, exact;
        if (auto st = contours(z, loops, inB, exact); !st) {
            return tl::unexpected(st.error());
        }
        Analysed a;
        a.rep.z = z;
        a.rep.loops = loops.size();
        levelStep_ = std::numeric_limits<double>::infinity();
        for (std::size_t i = 0; i < loops.size(); ++i) {
            if (auto st = ctx_.cancel.check(); !st) {
                return tl::unexpected(st.error());
            }
            loopRuns(std::move(loops[i]), inB[i], z, a.runs);
        }
        a.rep.runs = a.runs.size();
        if (std::isfinite(levelStep_)) {
            a.step = std::max<Nm>(kWaterlineMinScallopStepNm, static_cast<Nm>(std::floor(levelStep_)));
        }
        return a;
    }

    Status level(Nm z)
    {
        auto a = analyse(z);
        if (!a) {
            return tl::unexpected(a.error());
        }
        emitLevel(std::move(*a));
        return {};
    }

    // op.h LEVELS, SCALLOP: the step a kept point of slope tangent t allows (nm), the slope taken as at least
    // max(minSlope, kWaterlineScallopMinSlopeDeg).
    double scallopStep(double t) const
    {
        const double te = std::max(t, tanScallop_);
        if (te >= 1e11) {
            return scallopSpan_ <= 0 ? std::numeric_limits<double>::infinity() : scallopSpan_ * 1e6;
        }
        const double root = dmath::sqrt(1.0 + te * te);
        return scallopSpan_ <= 0 ? p_.scallopHeight * 1e6 * root : scallopSpan_ * 1e6 * te / root;
    }

    // op.h LEVELS, SCALLOP: from the top down, each next level one step below, the step the smaller of the stepdown
    // and what the kept points of this level and of the next allow (the next level tried again closer, at most
    // kWaterlineScallopTries times, while its own points want a smaller step).
    Status scallopLevels(Progress& progress)
    {
        const Nm top = plan_.top, bottom = plan_.bottom;
        if (top <= bottom) {
            return {};
        }
        Nm z = std::max(bottom, top - stepdown_);
        std::optional<Analysed> cur;
        {
            auto a = analyse(z);
            if (!a) {
                return tl::unexpected(a.error());
            }
            cur = std::move(*a);
        }
        std::size_t count = 1;
        while (true) {
            if (auto st = ctx_.cancel.check(); !st) {
                return st;
            }
            progress.set(static_cast<double>(top - z) / static_cast<double>(top - bottom));
            const Nm here = cur->step;
            Analysed done = std::move(*cur);
            emitLevel(std::move(done));
            if (z <= bottom) {
                break;
            }
            Nm step = here > 0 ? std::min(stepdown_, here) : stepdown_;
            std::optional<Analysed> next;
            for (int tries = 0;; ++tries) {
                const Nm zn = std::max(bottom, z - step);
                auto a = analyse(zn);
                if (!a) {
                    return tl::unexpected(a.error());
                }
                const Nm there = a->step;
                if (there <= 0 || there >= z - zn || tries + 1 >= kWaterlineScallopTries || zn == z - 1) {
                    next = std::move(*a);
                    z = zn;
                    break;
                }
                step = std::max<Nm>(1, std::min(step - 1, there));
            }
            cur = std::move(next);
            if (++count > kWaterlineMaxLevels) {
                return failure(ErrorCode::InvalidArgument, "The scallop height would need more than " +
                                                               std::to_string(kWaterlineMaxLevels) +
                                                               " levels: make it larger");
            }
        }
        return {};
    }

    void emitLevel(Analysed a)
    {
        const Nm z = a.rep.z;
        Waterline3dLevel& rep = a.rep;
        std::vector<Run>& runs = a.runs;
        if (!p_.climb) {
            for (Run& r : runs) {
                std::reverse(r.pts.begin(), r.pts.end());
            }
        }
        // ORDER: nearest next from where the tool is.
        std::vector<char> used(runs.size(), 0);
        for (std::size_t step = 0; step < runs.size(); ++step) {
            std::size_t best = runs.size(), bestAt = 0;
            double bestD = std::numeric_limits<double>::infinity();
            for (std::size_t i = 0; i < runs.size(); ++i) {
                if (used[i] != 0) {
                    continue;
                }
                const std::size_t m = runs[i].closed ? runs[i].pts.size() : 1;
                for (std::size_t k = 0; k < m; ++k) {
                    const double d = hasPos_ ? len2(pos_, runs[i].pts[k]) : 0;
                    if (d < bestD) {
                        bestD = d;
                        best = i;
                        bestAt = k;
                    }
                }
            }
            used[best] = 1;
            Run r = std::move(runs[best]);
            if (r.closed && bestAt > 0) {
                std::rotate(r.pts.begin(), r.pts.begin() + static_cast<std::ptrdiff_t>(bestAt), r.pts.end());
            }
            rep.points += r.pts.size();
            std::vector<Path> reached;
            for (Path& path : pathsOf(r, z)) {
                reachStretches(std::move(path), z, reached);
            }
            for (const Path& path : reached) {
                s3::FinishPass pass;
                pass.start = link::Pt3{path.start.x, path.start.y, z};
                geom2d::appendMoves(path, z, MoveRole::Cut, plan_.setup.feedCut, pass.moves);
                if (pass.moves.empty()) {
                    continue;
                }
                pos_ = Pt{pass.moves.back().x, pass.moves.back().y};
                hasPos_ = true;
                plan_.passes.push_back(std::move(pass));
            }
        }
        plan_.levels.push_back(rep);
    }

    const GenerateInput& in_;
    JobContext& ctx_;
    Params p_;
    Waterline3dPlan plan_;
    const s3::FinishSurface* surf_ = nullptr;
    Nm stepdown_ = 0, gs_ = 0, mu_ = 0, sigma_ = 0;
    double tanMin_ = 0;
    double scallopSpan_ = 0, tanScallop_ = 0; // op.h LEVELS, SCALLOP: mm; the slope floor as a tangent
    double levelStep_ = 0;                    // nm: the smallest step the current level's kept points allow
    Nm x0_ = 0, y0_ = 0;
    std::int64_t nx_ = 0, ny_ = 0;
    geom2d::Regions gridArea_; // THE GRID's extent
    std::vector<Nm> d_;
    std::vector<char> inB_;
    std::vector<Nm> levels_;
    std::vector<int> edgePoint_;
    std::vector<std::size_t> touched_;
    std::vector<Crossing> cross_;
    std::map<std::string, Blocked> blocked_;
    std::size_t fixturePoints_ = 0; // op.h FIXTURES
    Pt fixtureAt_;
    Nm fixtureZ_ = 0;
    std::size_t chordFails_ = 0;
    Pt chordFailAt_;
    Nm chordFailZ_ = 0;
    Pt pos_;
    bool hasPos_ = false;
    std::uint32_t hint_ = s3::kNoHint; // the last drop's triangle (drop_cutter.h HINT)
};

class Waterline3dOperation final : public IOperationType {
public:
    std::string_view typeName() const override { return "waterline3d"; }
    std::string_view paramsSchemaJson() const override { return embeddedOpSchema("waterline3d"); }

    Status validate(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planWaterline3d(in, ctx, Waterline3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return {};
    }

    Result<std::vector<std::string>> check(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planWaterline3d(in, ctx, Waterline3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return std::move(plan->warnings);
    }

    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        Progress planning = ctx.progress.sub(0.95);
        JobContext planCtx{ctx.cancel, planning};
        auto plan = planWaterline3d(in, planCtx, Waterline3dStage::Full);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        Progress linking = ctx.progress.sub(0.05);
        JobContext linkCtx{ctx.cancel, linking};
        try {
            auto path =
                s3::linkFinishing(plan->passes, plan->setup, *plan->surface, std::move(plan->warnings), linkCtx);
            if (!path) {
                return tl::unexpected(path.error());
            }
            path->operation = in.op.id;
            ctx.progress.set(1.0);
            return path;
        } catch (const std::bad_alloc&) {
            return failure(ErrorCode::Internal, "Out of memory while linking the 3D waterline finishing");
        }
    }
};

} // namespace

Result<Waterline3dPlan> planWaterline3d(const GenerateInput& in, JobContext& ctx, Waterline3dStage stage)
{
    try {
        return Planner(in, ctx).run(stage);
    } catch (const std::bad_alloc&) {
        return failure(ErrorCode::Internal, "Out of memory while planning the 3D waterline finishing");
    }
}

std::unique_ptr<IOperationType> makeWaterline3dOperationType()
{
    return std::make_unique<Waterline3dOperation>();
}

} // namespace ray::cam::ops
