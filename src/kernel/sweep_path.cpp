// sweep() along a path, loft() between sections, and selectSolids() (rib, sweep and loft features).
//
// SWEEP. The profile face (sweep_profile.cpp) is swept along a wire built from the path curves with
// BRepOffsetAPI_MakePipe (corrected Frenet frame, the profile kept as it lies). Generated(edge) is each profile
// curve's side face; FirstShape / LastShape the caps. The path must be one connected chain (curves end to end within
// 1e-6 mm, in order; each may run either way) and must not be a single point. OCCT fails on a profile too large for
// a bend of the path (the swept walls would cross); the message says so.
//
// LOFT. BRepOffsetAPI_ThruSections through the outer loop of every section (a section with holes is refused: OCCT
// lofts single wires), solid, smooth or ruled. The side faces are named from the first section's curves
// (GeneratedFace of its edges), the caps are the first and last sections. Sections must not lie on one plane.
//
// SELECT SOLIDS. A shape of only some solids of `shape` (the same TShapes, nothing is rebuilt), with a history: every
// element of a kept solid Modified to itself in the new shape, the rest Deleted.
#include "boolean_internal.h"
#include "sweep_internal.h"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_Array1.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace ray::kernel {

namespace {

using detail::kernelFailure;

Error invalid(std::string message, std::string_view where)
{
    return detail::makeError(ErrorCode::InvalidArgument, std::move(message), where);
}

gp_Pnt pnt(const Vec3& v)
{
    return gp_Pnt(v.x, v.y, v.z);
}

bool finite3(const Vec3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

// The path as one wire, its curves joined end to end. May throw.
Result<TopoDS_Wire> pathWire(std::span<const PathCurve> path, std::string_view where)
{
    if (path.empty())
        return tl::unexpected(invalid("The path has no curves.", where));
    BRepBuilderAPI_MakeWire wire;
    for (std::size_t i = 0; i < path.size(); ++i) {
        const PathCurve& c = path[i];
        for (const Vec3& p : c.pts)
            if (!finite3(p))
                return tl::unexpected(invalid("Path curve " + std::to_string(i + 1) + " is not finite.", where));
        TopoDS_Edge edge;
        if (c.kind == PathCurve::Kind::Line) {
            if (c.pts.size() != 2 || pnt(c.pts[0]).Distance(pnt(c.pts[1])) < 1e-9)
                return tl::unexpected(
                    invalid("Path curve " + std::to_string(i + 1) + ": a line needs two different points.", where));
            edge = BRepBuilderAPI_MakeEdge(pnt(c.pts[0]), pnt(c.pts[1])).Edge();
        } else if (c.kind == PathCurve::Kind::Arc) {
            if (c.pts.size() != 3)
                return tl::unexpected(invalid(
                    "Path curve " + std::to_string(i + 1) + ": an arc needs start, end and a middle point.", where));
            GC_MakeArcOfCircle arc(pnt(c.pts[0]), pnt(c.pts[2]), pnt(c.pts[1]));
            if (!arc.IsDone())
                return tl::unexpected(
                    invalid("Path curve " + std::to_string(i + 1) + ": the arc's points lie on one line.", where));
            edge = BRepBuilderAPI_MakeEdge(arc.Value()).Edge();
        } else {
            if (c.pts.size() < 2)
                return tl::unexpected(
                    invalid("Path curve " + std::to_string(i + 1) + ": a spline needs two points or more.", where));
            const int n = static_cast<int>(c.pts.size());
            const int degree = std::min(3, n - 1);
            NCollection_Array1<gp_Pnt> poles(1, n);
            for (int k = 0; k < n; ++k)
                poles.SetValue(k + 1, pnt(c.pts[static_cast<std::size_t>(k)]));
            const int spans = n - degree;
            NCollection_Array1<double> knots(1, spans + 1);
            NCollection_Array1<int> mults(1, spans + 1);
            for (int k = 0; k <= spans; ++k) {
                knots.SetValue(k + 1, static_cast<double>(k));
                mults.SetValue(k + 1, (k == 0 || k == spans) ? degree + 1 : 1);
            }
            occ::handle<Geom_BSplineCurve> curve = new Geom_BSplineCurve(poles, knots, mults, degree);
            edge = BRepBuilderAPI_MakeEdge(curve).Edge();
        }
        wire.Add(edge);
        if (!wire.IsDone())
            return tl::unexpected(invalid("Path curve " + std::to_string(i + 1) +
                                              " does not join the curves before it: the path must be one chain, "
                                              "end to end, in order.",
                                          where));
    }
    return wire.Wire();
}

struct Pending {
    TopoDS_Shape face;
    std::uint64_t curveTag;
    std::uint64_t loopTag;
    SweepFaceOrigin::Role role;
};

Result<SweepResult> finishSweep(const TopoDS_Shape& built, const std::vector<Pending>& pending, const char* what,
                                JobContext& ctx, std::string_view where)
{
    if (auto ok = ctx.cancel.check(); !ok)
        return tl::unexpected(detail::cancelledError(where));
    const TopoDS_Shape solid = detail::normaliseSolids(built);
    if (solid.IsNull())
        return tl::unexpected(kernelFailure(std::string(what) + " produced no solid.", where));
    auto checked = detail::validateSolids(solid, what, where);
    if (!checked)
        return tl::unexpected(kernelFailure(std::string(what) +
                                                " gives an invalid solid: the swept walls cross themselves (a "
                                                "profile too large for a bend, or a path that turns back). Nothing "
                                                "was made.",
                                            where));
    SweepResult out;
    out.op.shape = detail::wrap(solid);
    detail::markValidated(out.op.shape, *checked);
    std::set<SubId> taken;
    for (const Pending& p : pending) {
        if (p.face.IsNull() || p.face.ShapeType() != TopAbs_FACE)
            continue;
        const auto id = detail::subIdOf(out.op.shape, p.face);
        if (!id || !taken.insert(*id).second)
            continue;
        out.origins.push_back({*id, p.curveTag, p.loopTag, p.role});
    }
    std::sort(out.origins.begin(), out.origins.end(),
              [](const SweepFaceOrigin& a, const SweepFaceOrigin& b) { return a.face < b.face; });
    std::vector<SubId> orphans;
    for (std::uint32_t i = 0; i < out.op.shape.count(SubKind::Face); ++i)
        if (taken.count(SubId{SubKind::Face, i}) == 0)
            orphans.push_back(SubId{SubKind::Face, i});
    if (!orphans.empty())
        out.op.warnings.push_back(detail::orphanWarning(orphans));
    ctx.progress.set(1.0, "Done");
    return out;
}

} // namespace

Result<SweepResult> sweep(const Profile& profile, std::span<const PathCurve> path, JobContext& ctx)
{
    constexpr std::string_view where = "kernel::sweep";
    if (auto ok = ctx.cancel.check(); !ok)
        return tl::unexpected(detail::cancelledError(where));
    return detail::guarded(where, [&]() -> Result<SweepResult> {
        auto built = detail::buildProfile(profile, where);
        if (!built)
            return tl::unexpected(built.error());
        auto wire = pathWire(path, where);
        if (!wire)
            return tl::unexpected(wire.error());
        BRepOffsetAPI_MakePipe pipe(*wire, built->face, GeomFill_IsCorrectedFrenet, false);
        pipe.Build();
        if (!pipe.IsDone() || pipe.Shape().IsNull())
            return tl::unexpected(kernelFailure("The profile could not be swept along the path: a bend of the path "
                                                "may be too tight for the profile. Nothing was made.",
                                                where));
        std::vector<Pending> pending;
        for (TopExp_Explorer it(built->face, TopAbs_EDGE); it.More(); it.Next()) {
            const detail::ProfileEdge* source = nullptr;
            for (const detail::ProfileEdge& e : built->edges)
                if (e.edge.IsSame(it.Current()))
                    source = &e;
            if (source == nullptr)
                continue;
            for (const TopoDS_Shape& made : pipe.Generated(it.Current()))
                pending.push_back({made, source->curveTag, source->loopTag, SweepFaceOrigin::Role::Side});
        }
        pending.push_back({pipe.FirstShape(), 0, built->outerTag, SweepFaceOrigin::Role::StartCap});
        pending.push_back({pipe.LastShape(), 0, built->outerTag, SweepFaceOrigin::Role::EndCap});
        ctx.progress.set(0.6, "Sweeping");
        return finishSweep(pipe.Shape(), pending, "The sweep", ctx, where);
    });
}

Result<SweepResult> loft(std::span<const Profile> sections, bool ruled, JobContext& ctx)
{
    constexpr std::string_view where = "kernel::loft";
    if (sections.size() < 2)
        return tl::unexpected(invalid("A loft needs two sections or more.", where));
    if (auto ok = ctx.cancel.check(); !ok)
        return tl::unexpected(detail::cancelledError(where));
    return detail::guarded(where, [&]() -> Result<SweepResult> {
        BRepOffsetAPI_ThruSections maker(true, ruled, 1e-6);
        maker.CheckCompatibility(true);
        std::vector<detail::BuiltProfile> built;
        for (std::size_t i = 0; i < sections.size(); ++i) {
            if (sections[i].loops.size() != 1)
                return tl::unexpected(invalid("Section " + std::to_string(i + 1) +
                                                  " has holes: a loft goes through single closed outlines.",
                                              where));
            auto b = detail::buildProfile(sections[i], where);
            if (!b)
                return tl::unexpected(b.error());
            built.push_back(std::move(*b));
            maker.AddWire(BRepTools::OuterWire(built.back().face));
        }
        // Two sections on one plane make no solid.
        const gp_Ax3& f0 = built.front().frame;
        bool apart = false;
        for (std::size_t i = 1; i < built.size(); ++i) {
            const gp_Ax3& fi = built[i].frame;
            apart = apart || std::abs(gp_Vec(f0.Location(), fi.Location()).Dot(gp_Vec(f0.Direction()))) > 1e-6 ||
                    std::abs(std::abs(f0.Direction().Dot(fi.Direction())) - 1) > 1e-9;
        }
        if (!apart)
            return tl::unexpected(invalid("The sections lie on one plane; a loft needs them apart.", where));
        maker.Build();
        if (!maker.IsDone() || maker.Shape().IsNull())
            return tl::unexpected(kernelFailure("The loft could not be built through these sections: they may be "
                                                "too different in shape or twisted against each other. Nothing was "
                                                "made.",
                                                where));
        std::vector<Pending> pending;
        const detail::BuiltProfile& first = built.front();
        for (TopExp_Explorer it(BRepTools::OuterWire(first.face), TopAbs_EDGE); it.More(); it.Next()) {
            const detail::ProfileEdge* source = nullptr;
            for (const detail::ProfileEdge& e : first.edges)
                if (e.edge.IsSame(it.Current()))
                    source = &e;
            if (source == nullptr)
                continue;
            const TopoDS_Shape face = maker.GeneratedFace(it.Current());
            pending.push_back({face, source->curveTag, source->loopTag, SweepFaceOrigin::Role::Side});
        }
        pending.push_back({maker.FirstShape(), 0, first.outerTag, SweepFaceOrigin::Role::StartCap});
        pending.push_back({maker.LastShape(), 0, built.back().outerTag, SweepFaceOrigin::Role::EndCap});
        ctx.progress.set(0.6, "Lofting");
        return finishSweep(maker.Shape(), pending, "The loft", ctx, where);
    });
}

Result<OpResult> selectSolids(const Shape& shape, std::span<const std::uint32_t> solids)
{
    constexpr std::string_view where = "kernel::selectSolids";
    if (auto ok = detail::requireShape(shape, where); !ok)
        return tl::unexpected(ok.error());
    if (solids.empty())
        return tl::unexpected(invalid("No solid is selected.", where));
    for (const std::uint32_t s : solids)
        if (s >= shape.count(SubKind::Solid))
            return tl::unexpected(invalid("Solid " + std::to_string(s) + " is not in the shape.", where));
    return detail::guarded(where, [&]() -> Result<OpResult> {
        std::vector<TopoDS_Shape> kept;
        std::set<std::uint32_t> wanted(solids.begin(), solids.end());
        for (const std::uint32_t s : wanted) {
            auto solid = detail::resolve(shape, SubId{SubKind::Solid, s}, where);
            if (!solid)
                return tl::unexpected(solid.error());
            kept.push_back(*solid);
        }
        TopoDS_Shape result;
        if (kept.size() == 1) {
            result = kept.front();
        } else {
            TopoDS_Compound compound;
            BRep_Builder builder;
            builder.MakeCompound(compound);
            for (const TopoDS_Shape& s : kept)
                builder.Add(compound, s);
            result = compound;
        }
        OpResult out;
        out.shape = detail::wrap(result);
        for (const SubKind kind : {SubKind::Vertex, SubKind::Edge, SubKind::Face, SubKind::Solid}) {
            for (std::uint32_t i = 0; i < shape.count(kind); ++i) {
                auto sub = detail::resolve(shape, SubId{kind, i}, where);
                const auto id = sub ? detail::subIdOf(out.shape, *sub) : std::nullopt;
                if (id)
                    out.history.entries.push_back({HistoryEntry::Relation::Modified, 0, SubId{kind, i}, {*id}});
                else
                    out.history.entries.push_back({HistoryEntry::Relation::Deleted, 0, SubId{kind, i}, {}});
            }
        }
        return out;
    });
}

} // namespace ray::kernel
