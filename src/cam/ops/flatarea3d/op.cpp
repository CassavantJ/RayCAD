// The "flatarea3d" operation type (op.h): parameters, the flat faces by level, the room under the shadow, the rings and
// their coverage, the proof of every ring against the drop-cutter, and the IOperationType.
#include "op.h"

#include "../op_params.h"
#include "../surface3d/part_mesh.h"
#include "../surface3d/shadow.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <new>
#include <set>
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
    double stepover = 50;
    bool climb = true;
    s3::FinishParams finish;
};

const OpSchema* schema()
{
    static const std::shared_ptr<const OpSchema> s = [] {
        auto loaded = OpSchema::load(embeddedOpSchema("flatarea3d"));
        return loaded ? *loaded : std::shared_ptr<const OpSchema>();
    }();
    return s.get();
}

Result<Params> readParams(std::string_view json)
{
    const OpSchema* sc = schema();
    if (sc == nullptr) {
        return failure(ErrorCode::Internal, "The 3D flat-area finishing operation's parameter schema does not load");
    }
    auto p = sc->read(json);
    if (!p) {
        return tl::unexpected(p.error());
    }
    Params out;
    out.stepover = p->number("stepover");
    out.climb = p->text("direction") != "conventional";
    out.finish.tolerance = p->number("tolerance");
    out.finish.radial = p->number("stockToLeaveRadial");
    out.finish.axial = p->number("stockToLeaveAxial");
    return out;
}

double len2(Pt a, Pt b)
{
    const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
    return dx * dx + dy * dy;
}

double mm2(double nm2)
{
    return nm2 / 1e12;
}

// RINGS, as moves (op.h): the spans of a closed ring made fit for the toolpath. An arc whose end is its start inside a
// path of more spans (geom2d: a whole circle) is removed: the offsets and booleans can leave one where an arc a few
// nanometres long rounds to a single point, and cut as a whole circle it would run round the obstacle's vertex. An arc
// whose chord is under geom2d::kMinArcChord becomes a line (its sagitta is far under a nanometre for any radius the
// offsets make). An arc whose ends are not the same distance from its centre (to 1 nm; the offsets' intersections of
// nearly tangent curves can leave an end tens of nanometres off) is centred again on the perpendicular bisector of its
// ends, on the same side, with their mean distance as radius; it becomes a line if that still does not fit.
Path forMoves(const Path& in)
{
    Path p = in;
    p.spans.clear();
    Pt at = in.start;
    const auto dist = [](Pt a, Pt b) {
        const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
        return std::sqrt(dx * dx + dy * dy);
    };
    for (const geom2d::Span& sp : in.spans) {
        if (sp.kind == geom2d::SpanKind::Line) {
            if (!(sp.end == at)) {
                p.spans.push_back(sp);
                at = sp.end;
            }
            continue;
        }
        if (sp.end == at) {
            if (in.spans.size() > 1) {
                continue; // a whole circle in a path of more spans
            }
            p.spans.push_back(sp);
            continue;
        }
        const double chord = dist(at, sp.end);
        geom2d::Span out = sp;
        if (chord < static_cast<double>(geom2d::kMinArcChord)) {
            out = geom2d::Span{geom2d::SpanKind::Line, sp.end, {}, 0};
        } else {
            const double ds = dist(at, sp.centre), de = dist(sp.end, sp.centre);
            if (std::abs(ds - de) > 1.0) {
                const double r = (ds + de) / 2;
                const double mx = (static_cast<double>(at.x) + static_cast<double>(sp.end.x)) / 2;
                const double my = (static_cast<double>(at.y) + static_cast<double>(sp.end.y)) / 2;
                const double nx = -static_cast<double>(sp.end.y - at.y) / chord;
                const double ny = static_cast<double>(sp.end.x - at.x) / chord;
                const double side =
                    (static_cast<double>(sp.centre.x) - mx) * nx + (static_cast<double>(sp.centre.y) - my) * ny;
                const double h = std::sqrt(std::max(0.0, r * r - chord * chord / 4)) * (side < 0 ? -1.0 : 1.0);
                const Pt c{geom2d::roundNm(mx + nx * h), geom2d::roundNm(my + ny * h)};
                const double rs = dist(at, c), re = dist(sp.end, c);
                if (std::abs(rs - re) <= 1.0) {
                    out.centre = c;
                    out.radius = geom2d::roundNm((rs + re) / 2);
                } else {
                    out = geom2d::Span{geom2d::SpanKind::Line, sp.end, {}, 0};
                }
            }
        }
        p.spans.push_back(out);
        at = sp.end;
    }
    return p;
}

// A ring to cut: its path, the piece of the room it lies in, and its offset from the room's edge (in stepovers).
struct Ring {
    Path path;
    std::size_t piece = 0;
    double k = 0;
};

// The samples of a path at most `spacing` apart along it (each span's ends included): arc length and point.
std::vector<std::pair<double, Pt>> samplesOf(const Path& path, Nm spacing)
{
    std::vector<std::pair<double, Pt>> out;
    Pt at = path.start;
    double s = 0;
    out.emplace_back(0.0, at);
    for (const geom2d::Span& sp : path.spans) {
        const double sweep = geom2d::sweepOf(at, sp);
        const double l =
            sp.kind == geom2d::SpanKind::Line ? std::sqrt(len2(at, sp.end)) : sweep * static_cast<double>(sp.radius);
        const auto n =
            std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(l / static_cast<double>(spacing))));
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
            out.emplace_back(s + l * f, q);
        }
        s += l;
        at = sp.end;
    }
    return out;
}

class Planner {
public:
    Planner(const GenerateInput& in, JobContext& ctx) : in_(in), ctx_(ctx) {}

    Result<Flatarea3dPlan> run(Flatarea3dStage stage)
    {
        auto params = readParams(in_.op.paramsJson);
        if (!params) {
            return tl::unexpected(params.error());
        }
        p_ = *params;
        auto setup = s3::checkFinishing(in_, p_.finish, "3D flat-area finishing");
        if (!setup) {
            return tl::unexpected(setup.error());
        }
        plan_.setup = std::move(*setup);
        const s3::FinishSetup& s = plan_.setup;
        if (in_.tool.type == lib::ToolType::BallEndMill) {
            return failure(ErrorCode::InvalidArgument,
                           "3D flat-area finishing needs a flat or bull nose end mill: a ball end mill has no flat to "
                           "finish a flat face with");
        }
        flat_ = toNm(s.flat);
        plan_.stepover = geom2d::roundNm(static_cast<double>(2 * s.r) * p_.stepover / 100.0);
        if (plan_.stepover > 2 * flat_) {
            return failure(ErrorCode::InvalidArgument,
                           "The stepover (" + s3::mmText(plan_.stepover) + " mm) is wider than the tool's flat (" +
                               s3::mmText(2 * flat_) + " mm): the flat faces would keep ridges between the rings");
        }
        if (plan_.stepover < 1000) {
            return failure(ErrorCode::InvalidArgument, "The stepover must be at least 0.001 mm");
        }
        // THE FACES (and every face's class, for the shadow).
        const ResolvedGeometry& g = in_.geom;
        std::vector<kernel::Shape> shapes = g.partShapes;
        shapes.insert(shapes.end(), g.fixtureShapes.begin(), g.fixtureShapes.end());
        auto classes = s3::classifyFaces(shapes, g.wcsFromModel, ctx_);
        if (!classes) {
            return tl::unexpected(classes.error());
        }
        classes_ = std::move(*classes);
        const auto isFlatUp = [&](std::size_t shape, std::size_t face) {
            return shape < classes_.size() && face < classes_[shape].size() &&
                   classes_[shape][face].kind == s3::FaceKind::Level && classes_[shape][face].facesUp;
        };
        if (g.selected.empty()) {
            for (std::size_t sh = 0; sh < g.partShapes.size(); ++sh) {
                for (std::size_t f = 0; f < classes_[sh].size(); ++f) {
                    if (isFlatUp(sh, f)) {
                        chosen_.emplace(static_cast<std::uint32_t>(sh), static_cast<std::uint32_t>(f));
                    }
                }
            }
        } else {
            for (std::size_t i = 0; i < g.selected.size(); ++i) {
                const auto sh = static_cast<std::size_t>(g.selectedShapeIndex[i]);
                const std::size_t f = g.selected[i].index;
                if (!isFlatUp(sh, f)) {
                    return failure(ErrorCode::InvalidArgument,
                                   "Selection " + std::to_string(i + 1) +
                                       " is not a flat face looking up the setup's Z: pick flat faces, or none to "
                                       "finish every one");
                }
                chosen_.emplace(static_cast<std::uint32_t>(sh), static_cast<std::uint32_t>(f));
            }
        }
        if (stage == Flatarea3dStage::Checks) {
            if (chosen_.empty()) {
                plan_.warnings.push_back("Nothing to finish: the part has no flat face looking up");
            }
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
        // The levels: the faces by height, top down.
        std::map<Nm, std::vector<std::pair<std::uint32_t, std::uint32_t>>, std::greater<>> levels;
        for (const auto& [sh, f] : chosen_) {
            levels[classes_[sh][f].level].emplace_back(sh, f);
        }
        const s3::TriMesh& mesh = surf_->dropCutter().mesh();
        s3::ShadowBuilder shadows(mesh, s3::triangleKinds(mesh, classes_), -kFlatClipNm, kFlatClipNm);
        Progress lp = ctx_.progress.sub(0.9);
        std::size_t done = 0;
        for (const auto& [level, faces] : levels) {
            if (auto st = ctx_.cancel.check(); !st) {
                return tl::unexpected(st.error());
            }
            lp.set(static_cast<double>(done++) / static_cast<double>(levels.size()));
            if (auto st = cutLevel(level, faces, shadows); !st) {
                return tl::unexpected(st.error());
            }
        }
        if (failed_ > 0) {
            plan_.warnings.push_back(std::to_string(failed_) + " point" + (failed_ == 1 ? "" : "s") +
                                     " of the rings left uncut where the tool is not proven clear of the part (the "
                                     "first near " +
                                     s3::atText(failedAt_) + " Z" + s3::mmText(failedZ_) + ")");
        }
        for (const auto& [what, w] : blocked_) {
            plan_.warnings.push_back(std::to_string(w.count) + " point" + (w.count == 1 ? "" : "s") +
                                     " of the rings left uncut where the part reaches the tool's " + what +
                                     " (the first near " + s3::atText(w.at) + " Z" + s3::mmText(w.z) +
                                     "): use a longer tool, or pick the faces it reaches");
        }
        if (chosen_.empty()) {
            plan_.warnings.push_back("Nothing to finish: the part has no flat face looking up");
        } else if (plan_.passes.empty()) {
            plan_.warnings.push_back("Nothing to finish: the tool reaches none of the flat faces");
        }
        return std::move(plan_);
    }

private:
    Status cutLevel(Nm level, const std::vector<std::pair<std::uint32_t, std::uint32_t>>& faces,
                    s3::ShadowBuilder& shadows)
    {
        const s3::FinishSetup& s = plan_.setup;
        Flatarea3dLevel rep;
        rep.face = level;
        rep.faces = faces.size();
        // THE HEIGHT.
        const s3::TriMesh& mesh = surf_->dropCutter().mesh();
        double top = -std::numeric_limits<double>::infinity();
        const std::set<std::pair<std::uint32_t, std::uint32_t>> which(faces.begin(), faces.end());
        for (const s3::Triangle& t : mesh.triangles) {
            if (which.count({t.shape, t.face}) != 0) {
                for (const std::uint32_t v : t.v) {
                    top = std::max(top, mesh.vertices[v].z);
                }
            }
        }
        if (!std::isfinite(top)) {
            return {}; // no triangles (cannot happen: meshShapes refuses a face without them)
        }
        const Nm z = std::max(surf_->floorZ(),
                              s3::ceilNm(top + s.params.axial + static_cast<double>(s.raise) / kNmPerMm) + kFlatClipNm);
        rep.z = z;
        // The faces' outline.
        Regions area;
        for (const auto& [sh, f] : faces) {
            auto u = geom2d::unite(area, Regions{classes_[sh][f].region}, ctx_);
            if (!u) {
                return tl::unexpected(u.error());
            }
            area = std::move(*u);
        }
        rep.faceArea = mm2(geom2d::area(area));
        // THE ROOM.
        auto shadow = shadows.lower(level, ctx_);
        if (!shadow) {
            return tl::unexpected(shadow.error());
        }
        const Nm grow = s.r + toNm(s.params.radial) + kFlatMarginNm;
        auto obstacle = geom2d::offset(*shadow, grow, ctx_);
        if (!obstacle) {
            return tl::unexpected(obstacle.error());
        }
        auto reach = geom2d::offset(area, flat_, ctx_);
        if (!reach) {
            return tl::unexpected(reach.error());
        }
        auto room = geom2d::subtract(*reach, *obstacle, ctx_);
        if (!room) {
            return tl::unexpected(room.error());
        }
        const Regions& a = *room;
        // UNREACHED: farther than R from all the tool reaches.
        {
            auto swept = geom2d::offset(a, grow + s.r, ctx_);
            if (!swept) {
                return tl::unexpected(swept.error());
            }
            auto left = geom2d::subtract(area, *swept, ctx_);
            if (!left) {
                return tl::unexpected(left.error());
            }
            auto shrunk = geom2d::offset(*left, -kFlatScallopNm, ctx_);
            if (!shrunk) {
                return tl::unexpected(shrunk.error());
            }
            Regions big;
            for (const geom2d::Region& piece : *shrunk) {
                if (mm2(geom2d::area(piece)) >= kFlatLeftMm2) {
                    big.push_back(piece);
                }
            }
            if (!big.empty()) {
                rep.unreachedArea = mm2(geom2d::area(*left));
                const geom2d::Bounds bb = geom2d::bounds(big[0]);
                plan_.warnings.push_back(s3::mmText(rep.unreachedArea) + " mm2 of the flat faces at Z" +
                                         s3::mmText(level) + " the tool cannot reach (the first near " +
                                         s3::atText(Pt{(bb.min.x + bb.max.x) / 2, (bb.min.y + bb.max.y) / 2}) +
                                         "): under an overhang, or narrower than the tool");
            }
        }
        if (a.empty()) {
            plan_.levels.push_back(rep);
            return {};
        }
        // RINGS.
        std::vector<Ring> rings;
        Regions swept; // what the rings' flats sweep: each ring region's band offset(R, f) - offset(R, -f)
        const auto sweep = [&](const geom2d::Region& piece) -> Status {
            auto out = geom2d::offset(Regions{piece}, flat_, ctx_);
            if (!out) {
                return tl::unexpected(out.error());
            }
            auto in = geom2d::offset(Regions{piece}, -flat_, ctx_);
            if (!in) {
                return tl::unexpected(in.error());
            }
            auto band = geom2d::subtract(*out, *in, ctx_);
            if (!band) {
                return tl::unexpected(band.error());
            }
            auto u = geom2d::unite(swept, *band, ctx_);
            if (!u) {
                return tl::unexpected(u.error());
            }
            swept = std::move(*u);
            return {};
        };
        const auto addPiece = [&](const geom2d::Region& piece, double k) -> Status {
            const std::size_t owner = pieceOf(a, piece);
            rings.push_back(Ring{piece.outer, owner, k});
            for (const Path& h : piece.holes) {
                rings.push_back(Ring{h, owner, k});
            }
            return sweep(piece);
        };
        std::size_t bands = 0;
        for (std::size_t k = 0;; ++k) {
            if (k >= kFlatMaxRings) {
                return failure(ErrorCode::InvalidArgument, "The stepover would make more than " +
                                                               std::to_string(kFlatMaxRings) +
                                                               " rings on a flat face: make it larger");
            }
            auto r =
                geom2d::offset(a, -geom2d::roundNm(static_cast<double>(k) * static_cast<double>(plan_.stepover)), ctx_);
            if (!r) {
                return tl::unexpected(r.error());
            }
            if (r->empty()) {
                break;
            }
            for (const geom2d::Region& piece : *r) {
                if (auto st = addPiece(piece, static_cast<double>(k)); !st) {
                    return st;
                }
            }
            bands = k + 1;
        }
        rep.rings = rings.size();
        // COVERAGE: T = the faces within A grown by f; what is left of it, shrunk by kFlatScallopNm, in pieces of at
        // least kFlatLeftMm2.
        auto canReach = geom2d::offset(a, flat_, ctx_);
        if (!canReach) {
            return tl::unexpected(canReach.error());
        }
        auto target = geom2d::intersect(area, *canReach, ctx_);
        if (!target) {
            return tl::unexpected(target.error());
        }
        const auto uncovered = [&]() -> Result<Regions> {
            auto left = geom2d::subtract(*target, swept, ctx_);
            if (!left) {
                return tl::unexpected(left.error());
            }
            auto shrunk = geom2d::offset(*left, -kFlatScallopNm, ctx_);
            if (!shrunk) {
                return tl::unexpected(shrunk.error());
            }
            Regions big;
            for (const geom2d::Region& piece : *shrunk) {
                if (mm2(geom2d::area(piece)) >= kFlatLeftMm2) {
                    big.push_back(piece);
                }
            }
            return big;
        };
        auto left = uncovered();
        if (!left) {
            return tl::unexpected(left.error());
        }
        if (!left->empty()) {
            auto near = geom2d::offset(*left, plan_.stepover, ctx_);
            if (!near) {
                return tl::unexpected(near.error());
            }
            for (std::size_t k = 0; k < bands; ++k) {
                auto half = geom2d::offset(
                    a, -geom2d::roundNm((static_cast<double>(k) + 0.5) * static_cast<double>(plan_.stepover)), ctx_);
                if (!half) {
                    return tl::unexpected(half.error());
                }
                for (const geom2d::Region& piece : *half) {
                    auto meet = geom2d::intersect(Regions{piece}, *near, ctx_);
                    if (!meet) {
                        return tl::unexpected(meet.error());
                    }
                    if (meet->empty()) {
                        continue;
                    }
                    if (auto st = addPiece(piece, static_cast<double>(k) + 0.5); !st) {
                        return st;
                    }
                    ++rep.halfRings;
                }
            }
            left = uncovered();
            if (!left) {
                return tl::unexpected(left.error());
            }
            if (!left->empty()) {
                rep.leftArea = mm2(geom2d::area(*left));
                const geom2d::Bounds bb = geom2d::bounds((*left)[0]);
                plan_.warnings.push_back(s3::mmText(rep.leftArea) + " mm2 of the flat faces at Z" + s3::mmText(level) +
                                         " left uncut between the rings (the first near " +
                                         s3::atText(Pt{(bb.min.x + bb.max.x) / 2, (bb.min.y + bb.max.y) / 2}) +
                                         "): make the stepover smaller");
            }
        }
        // ORDER, DIRECTION, PROOF.
        std::stable_sort(rings.begin(), rings.end(), [](const Ring& x, const Ring& y) {
            return x.piece != y.piece ? x.piece < y.piece : x.k > y.k;
        });
        std::vector<char> pieceDone(a.size(), 0);
        for (std::size_t step = 0; step < a.size(); ++step) {
            // The nearest piece next, by its innermost ring's start.
            std::size_t best = a.size();
            double bestD = std::numeric_limits<double>::infinity();
            for (const Ring& r : rings) {
                if (pieceDone[r.piece] != 0) {
                    continue;
                }
                const double d = hasPos_ ? len2(pos_, r.path.start) : 0;
                if (d < bestD) {
                    bestD = d;
                    best = r.piece;
                }
            }
            if (best == a.size()) {
                break;
            }
            pieceDone[best] = 1;
            for (const Ring& r : rings) {
                if (r.piece != best) {
                    continue;
                }
                if (auto st = ctx_.cancel.check(); !st) {
                    return st;
                }
                Path path = p_.climb ? r.path : geom2d::reverse(r.path);
                path = forMoves(startNearest(forMoves(path)));
                prove(path, z, rep);
            }
        }
        plan_.levels.push_back(rep);
        return {};
    }

    // The piece of the room (index into `room`) that a ring's region lies in.
    static std::size_t pieceOf(const Regions& room, const geom2d::Region& piece)
    {
        const std::optional<Pt> inside = geom2d::interiorPoint(piece);
        if (inside) {
            for (std::size_t i = 0; i < room.size(); ++i) {
                if (geom2d::locate(*inside, room[i]) != geom2d::Where::Outside) {
                    return i;
                }
            }
        }
        return 0;
    }

    // A closed path started at its vertex nearest the tool.
    Path startNearest(const Path& path) const
    {
        if (!hasPos_ || path.spans.empty()) {
            return path;
        }
        double bestD = len2(pos_, path.start), at = 0, s = 0;
        Pt cur = path.start;
        for (std::size_t k = 0; k + 1 < path.spans.size(); ++k) {
            const geom2d::Span& sp = path.spans[k];
            s += sp.kind == geom2d::SpanKind::Line ? std::sqrt(len2(cur, sp.end))
                                                   : geom2d::sweepOf(cur, sp) * static_cast<double>(sp.radius);
            cur = sp.end;
            const double d = len2(pos_, cur);
            if (d < bestD) {
                bestD = d;
                at = s;
            }
        }
        return at > 0 ? geom2d::startAt(path, at) : path;
    }

    // op.h PROOF: the stretches of `path` proven at z become passes.
    void prove(const Path& path, Nm z, Flatarea3dLevel& rep)
    {
        const std::vector<std::pair<double, Pt>> samples = samplesOf(path, kFlatProofNm);
        geom2d::Bounds bb;
        bb.empty = false;
        bb.min = bb.max = path.start;
        for (const auto& [sAt, q] : samples) {
            bb.min = Pt{std::min(bb.min.x, q.x), std::min(bb.min.y, q.y)};
            bb.max = Pt{std::max(bb.max.x, q.x), std::max(bb.max.y, q.y)};
        }
        const bool reachable = surf_->reachClear(bb, z);
        const Nm grow = kFlatProofNm / 2 + 2;
        std::vector<char> ok(samples.size(), 1);
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const Pt q = samples[i].second;
            ++plan_.drops;
            if (surf_->tipAtGrown(q, grow) > z) {
                ok[i] = 0;
                ++rep.failed;
                if (failed_++ == 0) {
                    failedAt_ = q;
                    failedZ_ = z;
                }
                continue;
            }
            if (!reachable) {
                if (const s3::FinishSurface::Zone* zone = surf_->blocked(q, z); zone != nullptr) {
                    ok[i] = 0;
                    Blocked& w = blocked_[zone->what];
                    if (w.count++ == 0) {
                        w.at = q;
                        w.z = z;
                    }
                }
            }
        }
        const double length = samples.back().first;
        if (std::all_of(ok.begin(), ok.end(), [](char c) { return c != 0; })) {
            emit(path, z);
            return;
        }
        // Stretches between proven samples; a closed path walked from a failing sample, so none wraps past its end.
        const std::size_t n = samples.size() - 1; // gaps (the last sample is the start again for a closed path)
        std::size_t first = 0;
        while (ok[first] != 0) {
            ++first;
        }
        std::size_t k = 0;
        while (k < n) {
            const std::size_t gi = (first + k) % n;
            if (ok[gi] == 0 || ok[gi + 1] == 0) {
                ++k;
                continue;
            }
            std::size_t last = k;
            while (last + 1 < n) {
                const std::size_t h = (first + last + 1) % n;
                if (ok[h] == 0 || ok[h + 1] == 0) {
                    break;
                }
                ++last;
            }
            double s0 = samples[(first + k) % n].first;
            double s1 = samples[(first + last) % n + 1].first;
            if (s1 <= s0) {
                s1 += length; // wrapped past the start of the closed path
            }
            emit(geom2d::subPath(path, s0, s1), z);
            k = last + 1;
        }
    }

    void emit(const Path& path, Nm z)
    {
        s3::FinishPass pass;
        pass.start = link::Pt3{path.start.x, path.start.y, z};
        geom2d::appendMoves(path, z, MoveRole::Cut, plan_.setup.feedCut, pass.moves);
        if (pass.moves.empty()) {
            return;
        }
        pos_ = Pt{pass.moves.back().x, pass.moves.back().y};
        hasPos_ = true;
        plan_.passes.push_back(std::move(pass));
    }

    struct Blocked {
        std::size_t count = 0;
        Pt at;
        Nm z = 0;
    };

    const GenerateInput& in_;
    JobContext& ctx_;
    Params p_;
    Flatarea3dPlan plan_;
    const s3::FinishSurface* surf_ = nullptr;
    Nm flat_ = 0;
    std::vector<std::vector<s3::FaceClass>> classes_;
    std::set<std::pair<std::uint32_t, std::uint32_t>> chosen_;
    std::map<std::string, Blocked> blocked_;
    std::size_t failed_ = 0;
    Pt failedAt_;
    Nm failedZ_ = 0;
    Pt pos_;
    bool hasPos_ = false;
};

class Flatarea3dOperation final : public IOperationType {
public:
    std::string_view typeName() const override { return "flatarea3d"; }
    std::string_view paramsSchemaJson() const override { return embeddedOpSchema("flatarea3d"); }

    Status validate(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planFlatarea3d(in, ctx, Flatarea3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return {};
    }

    Result<std::vector<std::string>> check(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planFlatarea3d(in, ctx, Flatarea3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return std::move(plan->warnings);
    }

    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        Progress planning = ctx.progress.sub(0.95);
        JobContext planCtx{ctx.cancel, planning};
        auto plan = planFlatarea3d(in, planCtx, Flatarea3dStage::Full);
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
            return failure(ErrorCode::Internal, "Out of memory while linking the 3D flat-area finishing");
        }
    }
};

} // namespace

Result<Flatarea3dPlan> planFlatarea3d(const GenerateInput& in, JobContext& ctx, Flatarea3dStage stage)
{
    try {
        return Planner(in, ctx).run(stage);
    } catch (const std::bad_alloc&) {
        return failure(ErrorCode::Internal, "Out of memory while planning the 3D flat-area finishing");
    }
}

std::unique_ptr<IOperationType> makeFlatarea3dOperationType()
{
    return std::make_unique<Flatarea3dOperation>();
}

} // namespace ray::cam::ops
