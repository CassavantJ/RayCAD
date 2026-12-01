// The "parallel3d" operation type (op.h): parameters, the lines across the boundary, sampling along them with adaptive
// refinement against the drop-cutter, simplification, reach, and the IOperationType.
#include "op.h"

#include "../op_params.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <map>
#include <new>
#include <utility>

namespace ray::cam::ops {

namespace {

namespace s3 = surface3d;
using geom2d::Pt;
using geom2d::Regions;

tl::unexpected<Error> failure(ErrorCode code, std::string message)
{
    return tl::unexpected(Error{code, std::move(message), {}});
}

struct Params {
    double stepover = 0.5, angle = 0, sampleStep = 0.1, boundaryOffset = 0;
    double minSlope = 0, maxSlope = 90; // op.h SLOPE LIMITS, degrees
    bool crossPass = false, zigzag = true;
    s3::FinishParams finish;
    s3::LeadParams leads; // finishing.h LEADS
};

const OpSchema* schema()
{
    static const std::shared_ptr<const OpSchema> s = [] {
        auto loaded = OpSchema::load(embeddedOpSchema("parallel3d"));
        return loaded ? *loaded : std::shared_ptr<const OpSchema>();
    }();
    return s.get();
}

Result<Params> readParams(std::string_view json)
{
    const OpSchema* sc = schema();
    if (sc == nullptr) {
        return failure(ErrorCode::Internal, "The 3D parallel finishing operation's parameter schema does not load");
    }
    auto p = sc->read(json);
    if (!p) {
        return tl::unexpected(p.error());
    }
    Params out;
    out.stepover = p->number("stepover");
    out.angle = p->number("angle");
    out.crossPass = p->flag("crossPass");
    out.zigzag = p->text("direction") != "oneWay";
    out.sampleStep = p->number("sampleStep");
    out.boundaryOffset = p->number("boundaryOffset");
    out.minSlope = p->number("minSlope");
    out.maxSlope = p->number("maxSlope");
    out.finish.tolerance = p->number("tolerance");
    out.finish.radial = p->number("stockToLeaveRadial");
    out.finish.axial = p->number("stockToLeaveAxial");
    out.leads.kind = s3::leadKindOf(p->text("leads"));
    out.leads.radius = toNm(p->number("leadRadius"));
    return out;
}

// One evaluated point along a segment: a sample (may be kept) or a check point (op.h ALONG A SEGMENT).
struct Sample {
    double t = 0; // nm along the line
    Pt xy;
    Nm z = 0;
    bool sample = true;
    bool hard = false;    // kept, never merged across (a staircase)
    bool fixture = false; // op.h FIXTURES: only a fixture holds the tool up here
    double slope = 0;     // op.h SLOPE LIMITS: the contact's slope, degrees (a staircase's raised points: 90)
};

class Planner {
public:
    Planner(const GenerateInput& in, JobContext& ctx) : in_(in), ctx_(ctx) {}

    Result<Parallel3dPlan> run(Parallel3dStage stage)
    {
        auto params = readParams(in_.op.paramsJson);
        if (!params) {
            return tl::unexpected(params.error());
        }
        p_ = *params;
        auto setup = s3::checkFinishing(in_, p_.finish, "3D parallel finishing");
        if (!setup) {
            return tl::unexpected(setup.error());
        }
        plan_.setup = std::move(*setup);
        stepover_ = toNm(p_.stepover);
        step_ = toNm(p_.sampleStep);
        if (stepover_ < 1000 || step_ < 1000) {
            return failure(ErrorCode::InvalidArgument, "The stepover and the sample step must be at least 0.001 mm");
        }
        tolFit_ = std::max<Nm>(toNm(p_.finish.tolerance / 2), 1);
        if (p_.minSlope > p_.maxSlope) {
            return failure(ErrorCode::InvalidArgument, "The lowest slope (" + s3::mmText(p_.minSlope) +
                                                           " degrees) is above the steepest (" +
                                                           s3::mmText(p_.maxSlope) + " degrees): nothing to finish");
        }
        slopeLimited_ = p_.minSlope > 0 || p_.maxSlope < 90;
        if (stage == Parallel3dStage::Checks) {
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
        Regions b = surf_->outline();
        if (p_.boundaryOffset != 0) {
            auto grown = geom2d::offset(b, toNm(p_.boundaryOffset), ctx_);
            if (!grown) {
                return tl::unexpected(grown.error());
            }
            b = std::move(*grown);
        }
        if (b.empty()) {
            return failure(ErrorCode::InvalidArgument,
                           "The boundary offset (" + s3::mmText(p_.boundaryOffset) +
                               " mm) leaves nothing of the outline to finish: make it larger");
        }
        plan_.boundary = b;
        polygons(b);
        std::vector<double> angles{p_.angle};
        if (p_.crossPass) {
            angles.push_back(p_.angle + 90);
        }
        Progress lines = ctx_.progress.sub(0.9);
        for (std::size_t a = 0; a < angles.size(); ++a) {
            Progress one = lines.sub(1.0 / static_cast<double>(angles.size()));
            if (auto st = linesAt(angles[a], one); !st) {
                return tl::unexpected(st.error());
            }
        }
        for (const auto& [what, w] : blocked_) {
            plan_.warnings.push_back(std::to_string(w.count) + " point" + (w.count == 1 ? "" : "s") +
                                     " of the passes left uncut where the part reaches the tool's " + what +
                                     " (the first near " + s3::atText(w.at) + " Z" + s3::mmText(w.z) +
                                     "): use a longer tool, or pick the faces it reaches");
        }
        if (fixtureMoves_ > 0) {
            plan_.warnings.push_back(std::to_string(fixtureMoves_) + " stretch" + (fixtureMoves_ == 1 ? "" : "es") +
                                     " of the passes left out where a fixture, not the part, holds the tool up (the "
                                     "first near " +
                                     s3::atText(fixtureAt_) + "): the passes do not run over fixtures");
        }
        // finishing.h LEADS.
        {
            s3::LeadParams leads = p_.leads;
            leads.preferLeft = true;
            s3::LeadCount count;
            for (s3::FinishPass& pass : plan_.passes) {
                s3::addLeads(pass, leads, plan_.setup, *surf_, count);
            }
            if (std::string w = s3::leadWarning(leads, count); !w.empty()) {
                plan_.warnings.push_back(std::move(w));
            }
        }
        if (plan_.passes.empty()) {
            plan_.warnings.push_back(slopeLimited_ ? "Nothing to finish: no pass lies within the boundary where the "
                                                     "part's slope is within the slope limits"
                                                   : "Nothing to finish: no pass lies within the boundary");
        }
        return std::move(plan_);
    }

private:
    void polygons(const Regions& b)
    {
        for (const geom2d::Region& r : b) {
            polys_.push_back(geom2d::polygonize(r.outer, 100));
            for (const geom2d::Path& h : r.holes) {
                polys_.push_back(geom2d::polygonize(h, 100));
            }
        }
    }

    Pt pointAt(double t, double y) const
    {
        return Pt{geom2d::roundNm(t * c_ - y * s_), geom2d::roundNm(t * s_ + y * c_)};
    }

    Sample sampleAt(double t, double y)
    {
        Sample q;
        q.t = t;
        q.xy = pointAt(t, y);
        q.z = surf_->tipAt(q.xy, &hint_);
        ++plan_.drops;
        if (slopeLimited_) {
            q.slope = q.z > surf_->floorZ() ? surf_->contactSlopeDeg(hint_) : 0.0;
        }
        if (surf_->hasFixtures()) {
            q.fixture = surf_->partTipAt(q.xy) < q.z - 10; // 10 nm: two walks' rounding (drop_cutter.h)
            ++plan_.drops;
        }
        return q;
    }

    // op.h ALONG A SEGMENT, ADAPTIVE REFINEMENT: everything after a (the last point of `out`) up to and with b.
    void refine(const Sample& a, const Sample& b, double y, std::vector<Sample>& out)
    {
        const double len = b.t - a.t;
        Sample m = sampleAt(a.t + len / 2, y);
        m.sample = false;
        const double l = static_cast<double>(a.z) + static_cast<double>(b.z - a.z) * ((m.t - a.t) / len);
        const bool unsafe = static_cast<double>(m.z - s3::kFinishEpsNm) > l;
        const bool loose = l - static_cast<double>(m.z) > static_cast<double>(tolFit_);
        if ((unsafe || loose) && len > static_cast<double>(kMinStepNm)) {
            m.sample = true;
            refine(a, m, y, out);
            refine(m, b, y, out);
            return;
        }
        if (unsafe) {
            // STAIRCASE: proven by the grown tool at the mid-point.
            const Nm grow = static_cast<Nm>(std::ceil(len / 2)) + 2;
            const Nm h = std::max({surf_->tipAtGrown(m.xy, grow), a.z, b.z});
            ++plan_.drops;
            ++plan_.staircases;
            out.back().hard = true;
            if (h > a.z) {
                out.push_back(Sample{a.t, a.xy, h, true, true, m.fixture, 90.0});
            }
            if (h > b.z) {
                out.push_back(Sample{b.t, b.xy, h, true, true, m.fixture, 90.0});
            }
            Sample end = b;
            end.hard = true;
            out.push_back(end);
            return;
        }
        out.push_back(m);
        out.push_back(b);
    }

    // op.h SIMPLIFICATION: indices into `all` of the points kept.
    std::vector<std::size_t> simplify(const std::vector<Sample>& all) const
    {
        std::vector<std::size_t> keep{0};
        std::size_t i = 0;
        const double eps = static_cast<double>(s3::kFinishEpsNm), tol = static_cast<double>(tolFit_);
        while (i + 1 < all.size()) {
            const Sample& a = all[i];
            double lo = -std::numeric_limits<double>::infinity(), hi = std::numeric_limits<double>::infinity();
            std::size_t best = i + 1;
            while (best < all.size() && !all[best].sample) {
                ++best; // the first sample after i (a check point is never last)
            }
            for (std::size_t k = i + 1; k < all.size(); ++k) {
                const Sample& q = all[k];
                const double dt = q.t - a.t;
                if (!(dt > 0)) {
                    break; // a vertical move: only the next point
                }
                if (q.sample) {
                    const double s = static_cast<double>(q.z - a.z) / dt;
                    if (s >= lo && s <= hi) {
                        best = k;
                    }
                    if (q.hard) {
                        break;
                    }
                }
                lo = std::max(lo, (static_cast<double>(q.z) - eps - static_cast<double>(a.z)) / dt);
                hi = std::min(hi, (static_cast<double>(q.z) + tol - static_cast<double>(a.z)) / dt);
                if (lo > hi) {
                    break;
                }
            }
            if (best >= all.size()) {
                break;
            }
            keep.push_back(best);
            i = best;
        }
        return keep;
    }

    Status linesAt(double angleDeg, Progress& progress)
    {
        const double rad = angleDeg * 3.14159265358979323846 / 180.0;
        c_ = dmath::cos(rad);
        s_ = dmath::sin(rad);
        // The polygons turned by -angle.
        std::vector<std::vector<std::pair<double, double>>> turned;
        double ymin = std::numeric_limits<double>::infinity(), ymax = -ymin;
        for (const auto& poly : polys_) {
            auto& tp = turned.emplace_back();
            for (const Pt& q : poly) {
                const double x = static_cast<double>(q.x), y = static_cast<double>(q.y);
                const double u = x * c_ + y * s_, v = -x * s_ + y * c_;
                tp.emplace_back(u, v);
                ymin = std::min(ymin, v);
                ymax = std::max(ymax, v);
            }
        }
        if (!(ymax > ymin)) {
            return {};
        }
        const double width = ymax - ymin;
        const auto n =
            std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(width / static_cast<double>(stepover_))));
        const double inset = std::min(1000.0, width / 2);
        std::size_t cut = 0;
        for (std::int64_t k = 0; k <= n; ++k) {
            if (auto st = ctx_.cancel.check(); !st) {
                return st;
            }
            progress.set(static_cast<double>(k) / static_cast<double>(n + 1));
            const double y =
                std::clamp(ymin + width * static_cast<double>(k) / static_cast<double>(n), ymin + inset, ymax - inset);
            std::vector<double> xs;
            for (const auto& tp : turned) {
                for (std::size_t i = 0; i < tp.size(); ++i) {
                    const auto& p = tp[i];
                    const auto& q = tp[(i + 1) % tp.size()];
                    if ((p.second <= y && y < q.second) || (q.second <= y && y < p.second)) {
                        xs.push_back(p.first + (y - p.second) * (q.first - p.first) / (q.second - p.second));
                    }
                }
            }
            std::sort(xs.begin(), xs.end());
            std::vector<std::pair<double, double>> segs;
            for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
                if (xs[i + 1] - xs[i] >= 1000.0) {
                    segs.emplace_back(xs[i], xs[i + 1]);
                }
            }
            if (segs.empty()) {
                continue;
            }
            ++plan_.lines;
            const bool reversed = p_.zigzag && (cut % 2) == 1;
            ++cut;
            if (reversed) {
                std::reverse(segs.begin(), segs.end());
            }
            for (const auto& [x0, x1] : segs) {
                ++plan_.segments;
                segment(x0, x1, y, reversed);
            }
        }
        return {};
    }

    void segment(double x0, double x1, double y, bool reversed)
    {
        const double len = x1 - x0;
        const auto n =
            std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(len / static_cast<double>(step_))));
        std::vector<Sample> all;
        Sample prev = sampleAt(x0, y);
        all.push_back(prev);
        for (std::int64_t i = 1; i <= n; ++i) {
            const double t = i == n ? x1 : x0 + len * static_cast<double>(i) / static_cast<double>(n);
            const Sample next = sampleAt(t, y);
            refine(prev, next, y, all);
            prev = all.back();
        }
        // op.h SLOPE LIMITS: the runs of samples within the limits (the check points between two of them with them).
        std::vector<std::vector<Sample>> runs;
        if (!slopeLimited_) {
            runs.push_back(std::move(all));
        } else {
            const auto within = [&](const Sample& q) {
                return q.sample && q.slope >= p_.minSlope && q.slope <= p_.maxSlope;
            };
            std::size_t i = 0;
            while (i < all.size()) {
                while (i < all.size() && !within(all[i])) {
                    ++i;
                }
                if (i >= all.size()) {
                    break;
                }
                std::size_t last = i, k = i + 1;
                for (; k < all.size(); ++k) {
                    if (!all[k].sample) {
                        continue;
                    }
                    if (!within(all[k])) {
                        break;
                    }
                    last = k;
                }
                if (last > i) {
                    runs.emplace_back(all.begin() + static_cast<std::ptrdiff_t>(i),
                                      all.begin() + static_cast<std::ptrdiff_t>(last) + 1);
                }
                i = k;
            }
        }
        if (reversed) {
            std::reverse(runs.begin(), runs.end());
        }
        for (const std::vector<Sample>& run : runs) {
            const std::vector<std::size_t> keep = simplify(run);
            std::vector<link::Pt3> pts;
            std::vector<char> fixture; // per move (op.h FIXTURES): a point it spans, ends included, rides a fixture
            for (std::size_t i = 0; i < keep.size(); ++i) {
                const Sample& q = run[keep[i]];
                pts.push_back(link::Pt3{q.xy.x, q.xy.y, q.z});
                if (i > 0) {
                    bool held = false;
                    for (std::size_t k = keep[i - 1]; k <= keep[i]; ++k) {
                        held = held || run[k].fixture;
                    }
                    fixture.push_back(held ? 1 : 0);
                }
            }
            if (reversed) {
                std::reverse(pts.begin(), pts.end());
                std::reverse(fixture.begin(), fixture.end());
            }
            emit(pts, fixture);
        }
    }

    struct Blocked {
        std::size_t count = 0;
        Pt at;
        Nm z = 0;
    };

    // FIXTURES and REACH, then the passes. `fixture`: per move (pts.size() - 1).
    void emit(const std::vector<link::Pt3>& pts, const std::vector<char>& fixture)
    {
        if (pts.size() < 2) {
            return;
        }
        geom2d::Bounds b;
        b.empty = false;
        b.min = b.max = Pt{pts[0].x, pts[0].y};
        Nm minZ = pts[0].z;
        for (const link::Pt3& q : pts) {
            b.min = Pt{std::min(b.min.x, q.x), std::min(b.min.y, q.y)};
            b.max = Pt{std::max(b.max.x, q.x), std::max(b.max.y, q.y)};
            minZ = std::min(minZ, q.z);
        }
        const bool reachable = surf_->reachClear(b, minZ);
        const bool onFixture = std::any_of(fixture.begin(), fixture.end(), [](char c) { return c != 0; });
        if (reachable && !onFixture) {
            flushPass(pts);
            return;
        }
        // op.h FIXTURES: a move over a point that rides a fixture is left out. op.h REACH: each move tested along it
        // (finishing.h REACH, a MOVE), cut at its tested points; the stretches between two blocked-free tested points
        // kept, the rest left out.
        std::vector<link::Pt3> run;
        for (std::size_t k = 1; k < pts.size(); ++k) {
            const link::Pt3& a = pts[k - 1];
            const link::Pt3& e = pts[k];
            if (fixture[k - 1] != 0) {
                if (fixtureMoves_++ == 0) {
                    fixtureAt_ = Pt{a.x, a.y};
                }
                flushPass(run);
                run.clear();
                continue;
            }
            if (reachable) {
                if (run.empty()) {
                    run.push_back(a);
                }
                run.push_back(e);
                continue;
            }
            const Nm low = std::min(a.z, e.z);
            const double dx = static_cast<double>(e.x - a.x), dy = static_cast<double>(e.y - a.y);
            const double len = std::sqrt(dx * dx + dy * dy);
            const auto n = std::max<std::int64_t>(
                1, static_cast<std::int64_t>(std::ceil(len / static_cast<double>(s3::kReachSampleNm))));
            const auto at = [&](std::int64_t j) {
                if (j == 0) {
                    return a;
                }
                if (j == n) {
                    return e;
                }
                const double f = static_cast<double>(j) / static_cast<double>(n);
                // On the chord, rounded up in Z (never below it).
                return link::Pt3{a.x + geom2d::roundNm(dx * f), a.y + geom2d::roundNm(dy * f),
                                 a.z + static_cast<Nm>(std::ceil(static_cast<double>(e.z - a.z) * f))};
            };
            std::vector<char> clear(static_cast<std::size_t>(n + 1), 1);
            for (std::int64_t j = 0; j <= n; ++j) {
                const link::Pt3 q = at(j);
                const s3::FinishSurface::Zone* z = surf_->blocked(Pt{q.x, q.y}, low);
                if (z != nullptr) {
                    clear[static_cast<std::size_t>(j)] = 0;
                    Blocked& w = blocked_[z->what];
                    if (w.count++ == 0) {
                        w.at = Pt{q.x, q.y};
                        w.z = low;
                    }
                }
            }
            for (std::int64_t j = 1; j <= n; ++j) {
                const bool ok = clear[static_cast<std::size_t>(j - 1)] != 0 && clear[static_cast<std::size_t>(j)] != 0;
                if (!ok) {
                    flushPass(run);
                    run.clear();
                    continue;
                }
                if (run.empty()) {
                    run.push_back(at(j - 1));
                }
                // Collinear pieces: only where the move ends or the next piece is left out.
                if (j == n || clear[static_cast<std::size_t>(j + 1)] == 0) {
                    run.push_back(at(j));
                }
            }
        }
        flushPass(run);
    }

    // One pass along `pts` (at least two points).
    void flushPass(const std::vector<link::Pt3>& pts)
    {
        if (pts.size() < 2) {
            return;
        }
        s3::FinishPass pass;
        pass.start = pts[0];
        for (std::size_t k = 1; k < pts.size(); ++k) {
            Move m{};
            m.kind = MoveKind::Linear;
            m.role = MoveRole::Cut;
            const bool down = pts[k].x == pts[k - 1].x && pts[k].y == pts[k - 1].y && pts[k].z < pts[k - 1].z;
            m.feedMicronPerMin = down ? plan_.setup.feedPlunge : plan_.setup.feedCut;
            m.x = pts[k].x;
            m.y = pts[k].y;
            m.z = pts[k].z;
            pass.moves.push_back(m);
        }
        plan_.passes.push_back(std::move(pass));
    }

    const GenerateInput& in_;
    JobContext& ctx_;
    Params p_;
    Parallel3dPlan plan_;
    const s3::FinishSurface* surf_ = nullptr;
    Nm stepover_ = 0, step_ = 0, tolFit_ = 0;
    bool slopeLimited_ = false; // op.h SLOPE LIMITS: either limit set
    double c_ = 1, s_ = 0;
    std::vector<std::vector<Pt>> polys_;
    std::map<std::string, Blocked> blocked_;
    std::size_t fixtureMoves_ = 0; // op.h FIXTURES
    Pt fixtureAt_;
    std::uint32_t hint_ = s3::kNoHint; // the last drop's triangle (drop_cutter.h HINT)
};

class Parallel3dOperation final : public IOperationType {
public:
    std::string_view typeName() const override { return "parallel3d"; }
    std::string_view paramsSchemaJson() const override { return embeddedOpSchema("parallel3d"); }

    Status validate(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planParallel3d(in, ctx, Parallel3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return {};
    }

    Result<std::vector<std::string>> check(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planParallel3d(in, ctx, Parallel3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return std::move(plan->warnings);
    }

    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        Progress planning = ctx.progress.sub(0.95);
        JobContext planCtx{ctx.cancel, planning};
        auto plan = planParallel3d(in, planCtx, Parallel3dStage::Full);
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
            return failure(ErrorCode::Internal, "Out of memory while linking the 3D parallel finishing");
        }
    }
};

} // namespace

Result<Parallel3dPlan> planParallel3d(const GenerateInput& in, JobContext& ctx, Parallel3dStage stage)
{
    try {
        return Planner(in, ctx).run(stage);
    } catch (const std::bad_alloc&) {
        return failure(ErrorCode::Internal, "Out of memory while planning the 3D parallel finishing");
    }
}

std::unique_ptr<IOperationType> makeParallel3dOperationType()
{
    return std::make_unique<Parallel3dOperation>();
}

} // namespace ray::cam::ops
