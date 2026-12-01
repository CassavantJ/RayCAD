// The "scallop3d" operation type (op.h): parameters, the grid, the distance along the surface from the boundary, its
// contours at a constant stepover, the drape, and the IOperationType.
#include "op.h"

#include "../op_params.h"
#include "../surface3d/cl_grid.h"
#include "../surface3d/drape.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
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
    bool byScallop = false;
    double stepover = 0.5, scallopHeight = 0.005, sampleStep = 0.1, gridStep = 0.25, boundaryOffset = 0;
    bool climb = true;
    s3::FinishParams finish;
    s3::LeadParams leads; // finishing.h LEADS
};

const OpSchema* schema()
{
    static const std::shared_ptr<const OpSchema> s = [] {
        auto loaded = OpSchema::load(embeddedOpSchema("scallop3d"));
        return loaded ? *loaded : std::shared_ptr<const OpSchema>();
    }();
    return s.get();
}

Result<Params> readParams(std::string_view json)
{
    const OpSchema* sc = schema();
    if (sc == nullptr) {
        return failure(ErrorCode::Internal, "The 3D scallop finishing operation's parameter schema does not load");
    }
    auto p = sc->read(json);
    if (!p) {
        return tl::unexpected(p.error());
    }
    Params out;
    out.byScallop = p->text("stepoverMode") == "scallop";
    out.stepover = p->number("stepover");
    out.scallopHeight = p->number("scallopHeight");
    out.climb = p->text("direction") != "conventional";
    out.sampleStep = p->number("sampleStep");
    out.gridStep = p->number("gridStep");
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

struct Run {
    std::vector<Pt> pts;
    bool closed = false;
};

class Planner {
public:
    Planner(const GenerateInput& in, JobContext& ctx) : in_(in), ctx_(ctx) {}

    Result<Scallop3dPlan> run(Scallop3dStage stage)
    {
        auto params = readParams(in_.op.paramsJson);
        if (!params) {
            return tl::unexpected(params.error());
        }
        p_ = *params;
        auto setup = s3::checkFinishing(in_, p_.finish, "3D scallop finishing");
        if (!setup) {
            return tl::unexpected(setup.error());
        }
        plan_.setup = std::move(*setup);
        const s3::FinishSetup& s = plan_.setup;
        // op.h THE STEPOVER.
        if (p_.byScallop) {
            const double c = s.corner;
            if (!(c > 0)) {
                return failure(ErrorCode::InvalidArgument,
                               "A flat end mill has no corner to leave a scallop height with: set the stepover "
                               "instead, or use a ball or bull nose end mill");
            }
            const double h = p_.scallopHeight;
            if (!(h < c)) {
                return failure(ErrorCode::InvalidArgument, "The scallop height (" + s3::mmText(h) +
                                                               " mm) must be smaller than the tool's corner radius (" +
                                                               s3::mmText(c) + " mm)");
            }
            plan_.stepover = toNm(2 * std::sqrt(h * (2 * c - h)));
        } else {
            plan_.stepover = toNm(p_.stepover);
        }
        step_ = toNm(p_.sampleStep);
        gs_ = toNm(p_.gridStep);
        if (plan_.stepover < 1000 || step_ < 1000 || gs_ < 1000) {
            return failure(ErrorCode::InvalidArgument,
                           "The stepover, the sample step and the grid step must be at least 0.001 mm");
        }
        tolFit_ = std::max<Nm>(toNm(p_.finish.tolerance / 2), 1);
        if (stage == Scallop3dStage::Checks) {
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
        {
            Progress gp = ctx_.progress.sub(0.25);
            auto grid = s3::buildClGrid(*surf_, b, b, gs_, kScallopMaxNodes, ctx_, gp, &plan_.drops);
            if (!grid) {
                return tl::unexpected(grid.error());
            }
            grid_ = std::move(*grid);
            plan_.gridNodes = grid_.size();
        }
        {
            Progress dp = ctx_.progress.sub(0.05);
            if (auto st = distance(); !st) {
                return tl::unexpected(st.error());
            }
            dp.set(1.0);
        }
        s3::Drape drape(*surf_, plan_.setup, step_, tolFit_);
        Progress lp = ctx_.progress.sub(0.6);
        const double s0 = static_cast<double>(plan_.stepover);
        const auto levelAt = [&](std::size_t k) {
            return static_cast<double>(kScallopInsetNm) + static_cast<double>(k) * s0;
        };
        std::vector<s3::GridPolyline> cur = contours(levelAt(0));
        for (std::size_t k = 0;; ++k) {
            const double level = levelAt(k);
            if (level > plan_.maxT) {
                break;
            }
            if (k >= kScallopMaxLevels) {
                return failure(ErrorCode::InvalidArgument, "The stepover would make more than " +
                                                               std::to_string(kScallopMaxLevels) +
                                                               " passes across the part: make it larger");
            }
            if (auto st = ctx_.cancel.check(); !st) {
                return tl::unexpected(st.error());
            }
            lp.set(level / std::max(plan_.maxT, 1.0));
            ++plan_.levels;
            std::vector<s3::GridPolyline> next;
            if (levelAt(k + 1) <= plan_.maxT) {
                next = contours(levelAt(k + 1));
            }
            layRuns(runsOf(cur, nullptr), drape);
            // op.h HALF PASSES: where the next level's contours are not within a stepover.
            if (level + s0 / 2 <= plan_.maxT) {
                const s3::BoundaryDistance nearNext(next, 4 * gs_);
                const Nm so = plan_.stepover;
                const auto farFromNext = [&](Pt q) {
                    return !std::isfinite(nearNext.at(q, so));
                };
                const std::vector<Run> half = runsOf(contours(level + s0 / 2), farFromNext);
                plan_.halfRuns += half.size();
                layRuns(half, drape);
            }
            cur = std::move(next);
        }
        drape.warnings(plan_.warnings, "the passes");
        plan_.drops += drape.drops();
        plan_.staircases = drape.staircases();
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
            plan_.warnings.push_back("Nothing to finish: no pass lies within the boundary");
        }
        return std::move(plan_);
    }

private:
    // op.h THE DISTANCE T.
    Status distance()
    {
        const std::size_t n = grid_.size();
        t_.assign(n, s3::kNoValue);
        if (n == 0) {
            return {};
        }
        const s3::BoundaryDistance edge(plan_.boundary, 4 * gs_);
        const Nm reach = 2 * gs_;
        std::vector<s3::Seed> seeds;
        std::vector<double> outside(n, s3::kNoValue);
        for (std::int64_t j = 0; j < grid_.ny; ++j) {
            for (std::int64_t i = 0; i < grid_.nx; ++i) {
                const std::size_t k = grid_.index(i, j);
                bool mixed = false;
                for (std::int64_t dj = -1; dj <= 1 && !mixed; ++dj) {
                    for (std::int64_t di = -1; di <= 1; ++di) {
                        const std::int64_t ii = i + di, jj = j + dj;
                        if (ii < 0 || jj < 0 || ii >= grid_.nx || jj >= grid_.ny) {
                            continue;
                        }
                        if (grid_.inB[grid_.index(ii, jj)] != grid_.inB[k]) {
                            mixed = true;
                            break;
                        }
                    }
                }
                if (!mixed) {
                    continue;
                }
                double d = edge.at(grid_.node(i, j), reach);
                if (!std::isfinite(d)) {
                    d = static_cast<double>(gs_) / 2;
                }
                if (grid_.inB[k] != 0) {
                    seeds.push_back(s3::Seed{k, d, 0});
                } else {
                    outside[k] = -d;
                }
            }
        }
        std::vector<std::int32_t> source;
        std::vector<double>& dist = dist_;
        if (auto st = s3::geodesicField(grid_, grid_.inB, seeds, dist, source, ctx_); !st) {
            return st;
        }
        plan_.maxT = 0;
        for (std::size_t k = 0; k < n; ++k) {
            if (grid_.inB[k] != 0) {
                if (std::isfinite(dist[k])) {
                    t_[k] = dist[k];
                    plan_.maxT = std::max(plan_.maxT, dist[k]);
                }
            } else {
                t_[k] = outside[k];
            }
        }
        return {};
    }

    // op.h AT EACH LEVEL: the contours, sharpened (cl_grid.h SHARPENED CONTOURS).
    std::vector<s3::GridPolyline> contours(double level)
    {
        std::vector<s3::GridPolyline> loops = s3::contourField(grid_, t_, level);
        s3::sharpenContours(grid_, dist_, grid_.inB, level, loops);
        extendCorners(loops);
        return loops;
    }

    // op.h CORNERS: each convex corner (a left turn: the larger T on the left) of more than kSharpTurnRad pushed out
    // along its bisector by L = s (1 - sin(theta / 2)) / (2 sin(theta / 2)), at most s (theta its inside angle), unless
    // that leaves B.
    void extendCorners(std::vector<s3::GridPolyline>& loops)
    {
        const double s = static_cast<double>(plan_.stepover);
        for (s3::GridPolyline& l : loops) {
            const std::size_t n = l.pts.size();
            if (n < 3) {
                continue;
            }
            std::vector<Pt> moved = l.pts;
            for (std::size_t k = 0; k < n; ++k) {
                if (!l.closed && (k == 0 || k + 1 == n)) {
                    continue;
                }
                const Pt p0 = l.pts[(k + n - 1) % n], p1 = l.pts[k], p2 = l.pts[(k + 1) % n];
                double ux = static_cast<double>(p1.x - p0.x), uy = static_cast<double>(p1.y - p0.y);
                double vx = static_cast<double>(p2.x - p1.x), vy = static_cast<double>(p2.y - p1.y);
                const double lu = std::sqrt(ux * ux + uy * uy), lv = std::sqrt(vx * vx + vy * vy);
                if (!(lu > 0) || !(lv > 0)) {
                    continue;
                }
                ux /= lu;
                uy /= lu;
                vx /= lv;
                vy /= lv;
                const double turn = dmath::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
                if (turn <= s3::kSharpTurnRad) {
                    continue; // a right turn, or a gentle one
                }
                const double half = dmath::sin((3.14159265358979323846 - turn) / 2);
                const double len = std::min(s, s * (1 - half) / (2 * std::max(half, 1e-6)));
                const double ox = ux - vx, oy = uy - vy, lo = std::sqrt(ox * ox + oy * oy);
                const Pt tip{p1.x + geom2d::roundNm(ox / lo * len), p1.y + geom2d::roundNm(oy / lo * len)};
                if (geom2d::locate(tip, plan_.boundary) != geom2d::Where::Outside) {
                    moved[k] = tip;
                    ++plan_.cornersExtended;
                }
            }
            l.pts = std::move(moved);
        }
    }

    // op.h AT EACH LEVEL: the runs of kept contour points (and `extra`, when given, must hold too).
    std::vector<Run> runsOf(const std::vector<s3::GridPolyline>& loops, const std::function<bool(Pt)>& extra) const
    {
        const double cliff = kCliffSlope * static_cast<double>(gs_);
        std::vector<Run> runs;
        for (const s3::GridPolyline& loop : loops) {
            const std::size_t n = loop.pts.size();
            std::vector<char> keep(n, 1);
            for (std::size_t k = 0; k < n; ++k) {
                const auto [na, nb] = grid_.edgeNodes(loop.edge[k]);
                if (std::abs(static_cast<double>(grid_.d[na] - grid_.d[nb])) > cliff ||
                    geom2d::locate(loop.pts[k], plan_.boundary) == geom2d::Where::Outside ||
                    (extra && !extra(loop.pts[k]))) {
                    keep[k] = 0;
                }
            }
            if (std::all_of(keep.begin(), keep.end(), [](char c) { return c != 0; })) {
                runs.push_back(Run{loop.pts, loop.closed});
                continue;
            }
            // A closed loop is walked from a point not kept, so no run wraps past its end.
            std::size_t start = 0;
            if (loop.closed) {
                while (keep[start] != 0) {
                    ++start;
                }
            }
            Run cur;
            const auto flush = [&]() {
                if (cur.pts.size() >= 2) {
                    runs.push_back(std::move(cur));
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
        if (p_.climb) {
            for (Run& r : runs) {
                std::reverse(r.pts.begin(), r.pts.end());
            }
        }
        return runs;
    }

    // op.h ORDER, XY and the drape.
    void layRuns(std::vector<Run> runs, s3::Drape& drape)
    {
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
            std::vector<Pt> xy =
                s3::simplifyPolyline(r.pts, r.closed, std::max<Nm>(toNm(p_.finish.tolerance / 4), 500));
            if (xy.size() < 2) {
                continue;
            }
            if (r.closed) {
                xy.push_back(xy.front());
            }
            ++plan_.runs;
            const std::size_t before = plan_.passes.size();
            drape.lay(xy, plan_.passes);
            if (plan_.passes.size() > before) {
                const Move& last = plan_.passes.back().moves.back();
                pos_ = Pt{last.x, last.y};
                hasPos_ = true;
            }
        }
    }

    const GenerateInput& in_;
    JobContext& ctx_;
    Params p_;
    Scallop3dPlan plan_;
    const s3::FinishSurface* surf_ = nullptr;
    Nm step_ = 0, gs_ = 0, tolFit_ = 0;
    s3::ClGrid grid_;
    std::vector<double> t_, dist_;
    Pt pos_;
    bool hasPos_ = false;
};

class Scallop3dOperation final : public IOperationType {
public:
    std::string_view typeName() const override { return "scallop3d"; }
    std::string_view paramsSchemaJson() const override { return embeddedOpSchema("scallop3d"); }

    Status validate(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planScallop3d(in, ctx, Scallop3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return {};
    }

    Result<std::vector<std::string>> check(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planScallop3d(in, ctx, Scallop3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return std::move(plan->warnings);
    }

    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        Progress planning = ctx.progress.sub(0.95);
        JobContext planCtx{ctx.cancel, planning};
        auto plan = planScallop3d(in, planCtx, Scallop3dStage::Full);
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
            return failure(ErrorCode::Internal, "Out of memory while linking the 3D scallop finishing");
        }
    }
};

} // namespace

Result<Scallop3dPlan> planScallop3d(const GenerateInput& in, JobContext& ctx, Scallop3dStage stage)
{
    try {
        return Planner(in, ctx).run(stage);
    } catch (const std::bad_alloc&) {
        return failure(ErrorCode::Internal, "Out of memory while planning the 3D scallop finishing");
    }
}

std::unique_ptr<IOperationType> makeScallop3dOperationType()
{
    return std::make_unique<Scallop3dOperation>();
}

} // namespace ray::cam::ops
