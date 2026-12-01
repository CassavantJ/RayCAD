// The "pencil3d" operation type (op.h): parameters, the grid with the contact faces, the corner points and their
// chains, the offset passes on the distance along the surface, the drape, and the IOperationType.
#include "op.h"

#include "../op_params.h"
#include "../scallop3d/op.h"
#include "../surface3d/cl_grid.h"
#include "../surface3d/drape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>
#include <new>
#include <set>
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

constexpr double kPi = 3.14159265358979323846;
constexpr std::uint64_t kNoLabel = std::numeric_limits<std::uint64_t>::max();

struct Params {
    double minAngle = 30, stepover = 0.5, sampleStep = 0.1, gridStep = 0.25, boundaryOffset = 0;
    std::int64_t passes = 0;
    s3::FinishParams finish;
    s3::LeadParams leads; // finishing.h LEADS
};

const OpSchema* schema()
{
    static const std::shared_ptr<const OpSchema> s = [] {
        auto loaded = OpSchema::load(embeddedOpSchema("pencil3d"));
        return loaded ? *loaded : std::shared_ptr<const OpSchema>();
    }();
    return s.get();
}

Result<Params> readParams(std::string_view json)
{
    const OpSchema* sc = schema();
    if (sc == nullptr) {
        return failure(ErrorCode::Internal, "The 3D pencil finishing operation's parameter schema does not load");
    }
    auto p = sc->read(json);
    if (!p) {
        return tl::unexpected(p.error());
    }
    Params out;
    out.minAngle = p->number("minAngle");
    out.passes = static_cast<std::int64_t>(p->number("passes"));
    out.stepover = p->number("stepover");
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

// A corner point (op.h CORNER POINTS).
struct Corner {
    Pt p;
    Nm z = 0; // D at p
    Pt low;   // the edge's lower node
    std::int64_t edge = 0;
    std::uint64_t la = kNoLabel, lb = kNoLabel;
    std::array<int, 2> link{-1, -1};
};

class Planner {
public:
    Planner(const GenerateInput& in, JobContext& ctx) : in_(in), ctx_(ctx) {}

    Result<Pencil3dPlan> run(Pencil3dStage stage)
    {
        auto params = readParams(in_.op.paramsJson);
        if (!params) {
            return tl::unexpected(params.error());
        }
        p_ = *params;
        auto setup = s3::checkFinishing(in_, p_.finish, "3D pencil finishing");
        if (!setup) {
            return tl::unexpected(setup.error());
        }
        plan_.setup = std::move(*setup);
        if (!(plan_.setup.corner > 0)) {
            return failure(ErrorCode::InvalidArgument,
                           "3D pencil finishing needs a ball or bull nose end mill: a flat end mill's corner is sharp, "
                           "so it never rests in a corner touching both sides");
        }
        step_ = toNm(p_.sampleStep);
        gs_ = toNm(p_.gridStep);
        stepover_ = toNm(p_.stepover);
        if (step_ < 1000 || gs_ < 1000 || (p_.passes > 0 && stepover_ < 1000)) {
            return failure(ErrorCode::InvalidArgument,
                           "The sample step, the grid step and the stepover must be at least 0.001 mm");
        }
        if (p_.passes < 0 || p_.passes > kPencilMaxPasses) {
            return failure(ErrorCode::InvalidArgument,
                           "The number of offset passes must be between 0 and " + std::to_string(kPencilMaxPasses));
        }
        tolFit_ = std::max<Nm>(toNm(p_.finish.tolerance / 2), 1);
        minAngleRad_ = p_.minAngle * kPi / 180.0;
        if (stage == Pencil3dStage::Checks) {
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
            Progress gp = ctx_.progress.sub(0.3);
            auto grid = s3::buildClGrid(*surf_, b, b, gs_, kPencilMaxNodes, ctx_, gp, &plan_.drops);
            if (!grid) {
                return tl::unexpected(grid.error());
            }
            grid_ = std::move(*grid);
            plan_.gridNodes = grid_.size();
        }
        {
            Progress cp = ctx_.progress.sub(0.3);
            if (auto st = corners(cp); !st) {
                return tl::unexpected(st.error());
            }
        }
        chains();
        s3::Drape drape(*surf_, plan_.setup, step_, tolFit_);
        {
            Progress op = ctx_.progress.sub(0.3);
            if (auto st = offsets(drape, op); !st) {
                return tl::unexpected(st.error());
            }
        }
        std::vector<Run> centre;
        for (std::size_t c = 0; c < plan_.chains.size(); ++c) {
            centre.push_back(Run{plan_.chains[c], closed_[c] != 0});
        }
        layRuns(std::move(centre), drape);
        drape.warnings(plan_.warnings, "the corners");
        plan_.drops += drape.drops();
        plan_.staircases = drape.staircases();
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
        if (plan_.chains.empty()) {
            plan_.warnings.push_back("Nothing to finish: no corner sharper than " + s3::mmText(p_.minAngle) +
                                     " degrees where the tool touches the part at two points lies within the boundary");
        }
        return std::move(plan_);
    }

private:
    std::uint64_t labelOf(Nm d, std::uint32_t tri) const
    {
        if (tri == s3::kNoHint || d <= surf_->floorZ()) {
            return kNoLabel;
        }
        const s3::Triangle& t = surf_->dropCutter().mesh().triangles[tri];
        if (t.shape >= in_.geom.partShapes.size()) {
            return kNoLabel; // a fixture's
        }
        return (static_cast<std::uint64_t>(t.shape) << 32) | t.face;
    }

    std::array<double, 3> normalOf(std::uint32_t tri) const
    {
        const s3::TriMesh& m = surf_->dropCutter().mesh();
        const s3::Triangle& t = m.triangles[tri];
        const Vec3& a = m.vertices[t.v[0]];
        const Vec3& b = m.vertices[t.v[1]];
        const Vec3& c = m.vertices[t.v[2]];
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const double l = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (!(l > 0)) {
            return {0, 0, 1};
        }
        if (nz < 0) {
            nx = -nx;
            ny = -ny;
            nz = -nz;
        }
        return {nx / l, ny / l, nz / l};
    }

    Nm tip(Pt q, std::uint32_t* hint = nullptr)
    {
        ++plan_.drops;
        return surf_->tipAt(q, hint);
    }

    // op.h CORNER POINTS on one grid edge (nodes na, nb): bisection from the lower of its two nodes.
    void edgeCorner(std::int64_t e, std::size_t na, std::size_t nb)
    {
        const std::uint64_t la = labelOf(grid_.d[na], grid_.tri[na]), lb = labelOf(grid_.d[nb], grid_.tri[nb]);
        if (la == kNoLabel || lb == kNoLabel || la == lb) {
            return;
        }
        ++plan_.crossings;
        // From the lower node (at a cliff of D the upper side's contact can alternate between the faces of an edge).
        const bool fromA = grid_.d[na] <= grid_.d[nb];
        const std::size_t n0 = fromA ? na : nb, n1 = fromA ? nb : na;
        const std::uint64_t base = fromA ? la : lb;
        const Pt a = grid_.nodeAt(n0), b = grid_.nodeAt(n1);
        const auto at = [&](double t) {
            return Pt{a.x + geom2d::roundNm(static_cast<double>(b.x - a.x) * t),
                      a.y + geom2d::roundNm(static_cast<double>(b.y - a.y) * t)};
        };
        double lo = 0, hi = 1;
        std::uint32_t triLo = grid_.tri[n0], triHi = grid_.tri[n1];
        std::uint64_t labelHi = fromA ? lb : la;
        Nm zLo = grid_.d[n0], zHi = grid_.d[n1];
        const double span = static_cast<double>(gs_);
        while ((hi - lo) * span > static_cast<double>(kPencilBisectNm)) {
            const double mid = (lo + hi) / 2;
            std::uint32_t h = triLo;
            const Nm z = tip(at(mid), &h);
            if (labelOf(z, h) == base) {
                lo = mid;
                triLo = h;
                zLo = z;
            } else {
                hi = mid;
                triHi = h;
                zHi = z;
                labelHi = labelOf(z, h);
            }
        }
        if (labelHi == kNoLabel) {
            return; // the floor, or a fixture, beyond the base face: not a corner of the part
        }
        // The corner point: the lower end of the last bracket (at a cliff of D, its foot).
        const bool atLo = zLo <= zHi;
        const Pt c = at(atLo ? lo : hi);
        const Nm zc = atLo ? zLo : zHi;
        const double len = std::sqrt(len2(a, b));
        const double h = static_cast<double>(gs_) / 2;
        const double ux = static_cast<double>(b.x - a.x) / len, uy = static_cast<double>(b.y - a.y) / len;
        const double dc = static_cast<double>(zc);
        // D's profile through c along (dx, dy): its excess over the chord and its turn.
        const auto profile = [&](double dx, double dy) {
            const Pt c0{c.x - geom2d::roundNm(dx * h), c.y - geom2d::roundNm(dy * h)};
            const Pt c1{c.x + geom2d::roundNm(dx * h), c.y + geom2d::roundNm(dy * h)};
            const double d0 = static_cast<double>(tip(c0)), d1 = static_cast<double>(tip(c1));
            return std::pair{(d0 + d1) / 2 - dc, dmath::atan2(d1 - dc, h) - dmath::atan2(dc - d0, h)};
        };
        const auto [excessU, turnU] = profile(ux, uy);
        const auto [excessV, turnV] = profile(-uy, ux);
        const bool alongU = excessU >= excessV;
        // VALLEY (along the edge or square to it, whichever bends up more: a corner running along the edge, through
        // one of its nodes, bends only across it).
        if (!(std::max(excessU, excessV) > static_cast<double>(kPencilValleyNm))) {
            return;
        }
        // ANGLE: the larger of the contact normals' angle and the turn of D's profile.
        const auto na3 = normalOf(triLo), nb3 = normalOf(triHi);
        const double cosNormals = std::clamp(na3[0] * nb3[0] + na3[1] * nb3[1] + na3[2] * nb3[2], -1.0, 1.0);
        const double turn = alongU ? turnU : turnV;
        if (std::max(dmath::acos(cosNormals), turn) < minAngleRad_) {
            return;
        }
        cornerAt_[static_cast<std::size_t>(e)] = static_cast<int>(found_.size());
        found_.push_back(Corner{c, zc, a, e, base, labelHi, {-1, -1}});
    }

    Status corners(Progress& progress)
    {
        cornerAt_.assign(2 * grid_.size(), -1);
        for (std::int64_t j = 0; j < grid_.ny; ++j) {
            if (auto st = ctx_.cancel.check(); !st) {
                return st;
            }
            progress.set(static_cast<double>(j) / static_cast<double>(grid_.ny));
            for (std::int64_t i = 0; i < grid_.nx; ++i) {
                const std::size_t k = grid_.index(i, j);
                if (grid_.inB[k] == 0) {
                    continue;
                }
                if (i + 1 < grid_.nx && grid_.inB[k + 1] != 0) {
                    edgeCorner(2 * static_cast<std::int64_t>(k), k, k + 1);
                }
                if (j + 1 < grid_.ny && grid_.inB[k + static_cast<std::size_t>(grid_.nx)] != 0) {
                    edgeCorner(2 * static_cast<std::int64_t>(k) + 1, k, k + static_cast<std::size_t>(grid_.nx));
                }
            }
        }
        plan_.corners = found_.size();
        return {};
    }

    void join(int u, int v)
    {
        Corner& a = found_[static_cast<std::size_t>(u)];
        Corner& b = found_[static_cast<std::size_t>(v)];
        if (a.link[0] == v || a.link[1] == v) {
            return;
        }
        const int sa = a.link[0] < 0 ? 0 : (a.link[1] < 0 ? 1 : -1);
        const int sb = b.link[0] < 0 ? 0 : (b.link[1] < 0 ? 1 : -1);
        if (sa < 0 || sb < 0) {
            return;
        }
        a.link[static_cast<std::size_t>(sa)] = v;
        b.link[static_cast<std::size_t>(sb)] = u;
    }

    static bool samePair(const Corner& a, const Corner& b)
    {
        return std::min(a.la, a.lb) == std::min(b.la, b.lb) && std::max(a.la, a.lb) == std::max(b.la, b.lb);
    }

    // op.h CHAINS.
    void chains()
    {
        for (std::int64_t j = 0; j + 1 < grid_.ny; ++j) {
            for (std::int64_t i = 0; i + 1 < grid_.nx; ++i) {
                const std::size_t n0 = grid_.index(i, j);
                const std::array<std::int64_t, 4> e{
                    2 * static_cast<std::int64_t>(n0), 2 * static_cast<std::int64_t>(n0 + 1) + 1,
                    2 * static_cast<std::int64_t>(n0 + static_cast<std::size_t>(grid_.nx)),
                    2 * static_cast<std::int64_t>(n0) + 1};
                std::vector<int> here;
                for (const std::int64_t edge : e) {
                    const int c = cornerAt_[static_cast<std::size_t>(edge)];
                    if (c >= 0) {
                        here.push_back(c);
                    }
                }
                if (here.size() < 2) {
                    continue;
                }
                if (here.size() == 2) {
                    join(here[0], here[1]);
                    continue;
                }
                std::vector<char> used(here.size(), 0);
                for (std::size_t x = 0; x < here.size(); ++x) {
                    for (std::size_t y = x + 1; y < here.size() && used[x] == 0; ++y) {
                        if (used[y] == 0 && samePair(found_[static_cast<std::size_t>(here[x])],
                                                     found_[static_cast<std::size_t>(here[y])])) {
                            join(here[x], here[y]);
                            used[x] = used[y] = 1;
                        }
                    }
                }
                std::vector<int> rest;
                for (std::size_t x = 0; x < here.size(); ++x) {
                    if (used[x] == 0) {
                        rest.push_back(here[x]);
                    }
                }
                // The nearest two of what is left (a fourth stays an end).
                if (rest.size() >= 2) {
                    std::size_t bx = 0, by = 1;
                    double best = std::numeric_limits<double>::infinity();
                    for (std::size_t x = 0; x < rest.size(); ++x) {
                        for (std::size_t y = x + 1; y < rest.size(); ++y) {
                            const double d = len2(found_[static_cast<std::size_t>(rest[x])].p,
                                                  found_[static_cast<std::size_t>(rest[y])].p);
                            if (d < best) {
                                best = d;
                                bx = x;
                                by = y;
                            }
                        }
                    }
                    join(rest[bx], rest[by]);
                }
            }
        }
        // Walk the chains: open ones from their ends, then the closed ones.
        std::vector<char> seen(found_.size(), 0);
        const auto degree = [&](std::size_t u) {
            return (found_[u].link[0] >= 0 ? 1 : 0) + (found_[u].link[1] >= 0 ? 1 : 0);
        };
        const auto walk = [&](std::size_t from, bool closed) {
            std::vector<int> ids;
            int prev = -1;
            int u = static_cast<int>(from);
            while (u >= 0 && seen[static_cast<std::size_t>(u)] == 0) {
                seen[static_cast<std::size_t>(u)] = 1;
                ids.push_back(u);
                const Corner& c = found_[static_cast<std::size_t>(u)];
                const int next = c.link[0] != prev ? c.link[0] : c.link[1];
                prev = u;
                u = next;
            }
            addChain(ids, closed);
        };
        for (std::size_t u = 0; u < found_.size(); ++u) {
            if (seen[u] == 0 && degree(u) == 1) {
                walk(u, false);
            }
        }
        for (std::size_t u = 0; u < found_.size(); ++u) {
            if (seen[u] == 0 && degree(u) == 2) {
                walk(u, true);
            }
        }
    }

    // op.h CHAINS: the chain's points, each moved tolerance / 2 square to the chain toward its edge's lower node.
    std::vector<Pt> lowered(const std::vector<int>& ids, bool closed) const
    {
        const std::size_t n = ids.size();
        const double m = static_cast<double>(std::max<Nm>(toNm(p_.finish.tolerance / 2), 1000));
        std::vector<Pt> out;
        for (std::size_t k = 0; k < n; ++k) {
            const Corner& c = found_[static_cast<std::size_t>(ids[k])];
            const Corner& prev = found_[static_cast<std::size_t>(ids[k > 0 ? k - 1 : (closed ? n - 1 : 0)])];
            const Corner& next = found_[static_cast<std::size_t>(ids[k + 1 < n ? k + 1 : (closed ? 0 : n - 1)])];
            const double tx = static_cast<double>(next.p.x - prev.p.x), ty = static_cast<double>(next.p.y - prev.p.y);
            const double tl = std::sqrt(tx * tx + ty * ty);
            if (!(tl > 0)) {
                out.push_back(c.p);
                continue;
            }
            double nx = -ty / tl, ny = tx / tl;
            if (nx * static_cast<double>(c.low.x - c.p.x) + ny * static_cast<double>(c.low.y - c.p.y) < 0) {
                nx = -nx;
                ny = -ny;
            }
            out.push_back(Pt{c.p.x + geom2d::roundNm(nx * m), c.p.y + geom2d::roundNm(ny * m)});
        }
        return out;
    }

    // A chain, split where its points leave B; kept when at least 2 grid steps long.
    void addChain(const std::vector<int>& ids, bool closed)
    {
        const std::size_t n = ids.size();
        std::vector<char> keep(n, 1);
        for (std::size_t k = 0; k < n; ++k) {
            if (geom2d::locate(found_[static_cast<std::size_t>(ids[k])].p, plan_.boundary) == geom2d::Where::Outside) {
                keep[k] = 0;
            }
        }
        const bool whole = std::all_of(keep.begin(), keep.end(), [](char c) { return c != 0; });
        std::size_t start = 0;
        if (closed && !whole) {
            while (keep[start] != 0) {
                ++start;
            }
        }
        std::vector<int> cur;
        const auto flush = [&](bool isClosed) {
            double length = 0;
            for (std::size_t k = 1; k < cur.size(); ++k) {
                length += std::sqrt(
                    len2(found_[static_cast<std::size_t>(cur[k - 1])].p, found_[static_cast<std::size_t>(cur[k])].p));
            }
            if (cur.size() >= 2 && length >= 2 * static_cast<double>(gs_)) {
                plan_.chains.push_back(lowered(cur, isClosed));
                closed_.push_back(isClosed ? 1 : 0);
                chainIds_.push_back(cur);
            }
            cur.clear();
        };
        if (whole) {
            cur = ids;
            flush(closed);
            return;
        }
        for (std::size_t c = 0; c < n; ++c) {
            const std::size_t k = (start + c) % n;
            if (keep[k] != 0) {
                cur.push_back(ids[k]);
            } else {
                flush(false);
            }
        }
        flush(false);
    }

    // op.h OFFSET PASSES.
    Status offsets(s3::Drape& drape, Progress& progress)
    {
        if (p_.passes <= 0 || plan_.chains.empty()) {
            return {};
        }
        std::vector<s3::Seed> seeds;
        std::set<std::int32_t> ends;
        for (std::size_t c = 0; c < chainIds_.size(); ++c) {
            const std::vector<int>& ids = chainIds_[c];
            for (std::size_t k = 0; k < ids.size(); ++k) {
                const Corner& cp = found_[static_cast<std::size_t>(ids[k])];
                if (closed_[c] == 0 && (k == 0 || k + 1 == ids.size())) {
                    ends.insert(ids[k]);
                }
                const auto [na, nb] = grid_.edgeNodes(cp.edge);
                for (const std::size_t node : {na, nb}) {
                    const Pt q = grid_.nodeAt(node);
                    const double dx = static_cast<double>(q.x - cp.p.x), dy = static_cast<double>(q.y - cp.p.y);
                    const double dz = static_cast<double>(grid_.d[node] - cp.z);
                    seeds.push_back(s3::Seed{node, std::sqrt(dx * dx + dy * dy + dz * dz), ids[k]});
                }
            }
        }
        std::vector<double> dist;
        std::vector<std::int32_t> source;
        if (auto st = s3::geodesicField(grid_, grid_.inB, seeds, dist, source, ctx_); !st) {
            return st;
        }
        std::vector<double> f(dist.size());
        for (std::size_t k = 0; k < dist.size(); ++k) {
            f[k] = grid_.inB[k] == 0 ? s3::kNoValue : (std::isfinite(dist[k]) ? dist[k] : 1e30);
        }
        const double cliff = kCliffSlope * static_cast<double>(gs_);
        for (std::int64_t k = p_.passes; k >= 1; --k) {
            if (auto st = ctx_.cancel.check(); !st) {
                return st;
            }
            progress.set(static_cast<double>(p_.passes - k) / static_cast<double>(p_.passes));
            const double level = static_cast<double>(k) * static_cast<double>(stepover_);
            std::vector<s3::GridPolyline> loops = s3::contourField(grid_, f, level);
            s3::sharpenContours(grid_, dist, grid_.inB, level, loops);
            std::vector<Run> runs;
            for (const s3::GridPolyline& loop : loops) {
                const std::size_t n = loop.pts.size();
                std::vector<char> keep(n, 1);
                for (std::size_t q = 0; q < n; ++q) {
                    const auto [na, nb] = grid_.edgeNodes(loop.edge[q]);
                    const std::size_t nearer = dist[na] <= dist[nb] ? na : nb;
                    if (grid_.inB[na] == 0 || grid_.inB[nb] == 0 ||
                        std::abs(static_cast<double>(grid_.d[na] - grid_.d[nb])) > cliff ||
                        ends.count(source[nearer]) != 0) {
                        keep[q] = 0;
                    }
                }
                if (std::all_of(keep.begin(), keep.end(), [](char c) { return c != 0; })) {
                    runs.push_back(Run{loop.pts, loop.closed});
                    continue;
                }
                std::size_t start = 0;
                if (loop.closed) {
                    while (keep[start] != 0) {
                        ++start;
                    }
                }
                Run cur;
                for (std::size_t c = 0; c < n; ++c) {
                    const std::size_t q = (start + c) % n;
                    if (keep[q] != 0) {
                        cur.pts.push_back(loop.pts[q]);
                    } else {
                        if (cur.pts.size() >= 2) {
                            runs.push_back(std::move(cur));
                        }
                        cur = Run{};
                    }
                }
                if (cur.pts.size() >= 2) {
                    runs.push_back(std::move(cur));
                }
            }
            plan_.offsetRuns += runs.size();
            layRuns(std::move(runs), drape);
        }
        return {};
    }

    // op.h ORDER, XY and the drape: nearest next; a closed run rotated, an open one reversed when its end is nearer.
    void layRuns(std::vector<Run> runs, s3::Drape& drape)
    {
        std::vector<char> used(runs.size(), 0);
        for (std::size_t step = 0; step < runs.size(); ++step) {
            std::size_t best = runs.size(), bestAt = 0;
            bool reverse = false;
            double bestD = std::numeric_limits<double>::infinity();
            for (std::size_t i = 0; i < runs.size(); ++i) {
                if (used[i] != 0) {
                    continue;
                }
                const Run& r = runs[i];
                if (r.closed) {
                    for (std::size_t k = 0; k < r.pts.size(); ++k) {
                        const double d = hasPos_ ? len2(pos_, r.pts[k]) : 0;
                        if (d < bestD) {
                            bestD = d;
                            best = i;
                            bestAt = k;
                            reverse = false;
                        }
                    }
                } else {
                    for (const bool rev : {false, true}) {
                        const Pt& q = rev ? r.pts.back() : r.pts.front();
                        const double d = hasPos_ ? len2(pos_, q) : 0;
                        if (d < bestD) {
                            bestD = d;
                            best = i;
                            bestAt = 0;
                            reverse = rev;
                        }
                    }
                }
            }
            used[best] = 1;
            Run r = std::move(runs[best]);
            if (r.closed && bestAt > 0) {
                std::rotate(r.pts.begin(), r.pts.begin() + static_cast<std::ptrdiff_t>(bestAt), r.pts.end());
            }
            if (reverse) {
                std::reverse(r.pts.begin(), r.pts.end());
            }
            std::vector<Pt> xy =
                s3::simplifyPolyline(r.pts, r.closed, std::max<Nm>(toNm(p_.finish.tolerance / 4), 500));
            if (xy.size() < 2) {
                continue;
            }
            if (r.closed) {
                xy.push_back(xy.front());
            }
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
    Pencil3dPlan plan_;
    const s3::FinishSurface* surf_ = nullptr;
    Nm step_ = 0, gs_ = 0, stepover_ = 0, tolFit_ = 0;
    double minAngleRad_ = 0;
    s3::ClGrid grid_;
    std::vector<int> cornerAt_; // per grid edge: index into found_, or -1
    std::vector<Corner> found_;
    std::vector<char> closed_;               // per chain
    std::vector<std::vector<int>> chainIds_; // per chain: its corners
    Pt pos_;
    bool hasPos_ = false;
};

class Pencil3dOperation final : public IOperationType {
public:
    std::string_view typeName() const override { return "pencil3d"; }
    std::string_view paramsSchemaJson() const override { return embeddedOpSchema("pencil3d"); }

    Status validate(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planPencil3d(in, ctx, Pencil3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return {};
    }

    Result<std::vector<std::string>> check(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planPencil3d(in, ctx, Pencil3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return std::move(plan->warnings);
    }

    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        Progress planning = ctx.progress.sub(0.95);
        JobContext planCtx{ctx.cancel, planning};
        auto plan = planPencil3d(in, planCtx, Pencil3dStage::Full);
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
            return failure(ErrorCode::Internal, "Out of memory while linking the 3D pencil finishing");
        }
    }
};

} // namespace

Result<Pencil3dPlan> planPencil3d(const GenerateInput& in, JobContext& ctx, Pencil3dStage stage)
{
    try {
        return Planner(in, ctx).run(stage);
    } catch (const std::bad_alloc&) {
        return failure(ErrorCode::Internal, "Out of memory while planning the 3D pencil finishing");
    }
}

std::unique_ptr<IOperationType> makePencil3dOperationType()
{
    return std::make_unique<Pencil3dOperation>();
}

} // namespace ray::cam::ops
