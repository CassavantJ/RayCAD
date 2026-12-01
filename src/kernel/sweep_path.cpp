// sweep() along a path, loft() between sections, and selectSolids() (rib, sweep and loft features).
//
// SWEEP. The profile face (sweep_profile.cpp) is swept along a wire built from the path curves with
// BRepOffsetAPI_MakePipe (corrected Frenet frame, the profile kept as it lies). Generated(edge) is each profile
// curve's side face; FirstShape / LastShape the caps. The path must be one connected chain (curves end to end within
// 1e-6 mm, in order; each may run either way) and must not be a single point. OCCT fails on a profile too large for
// a bend of the path (the swept walls would cross); the message says so.
//
// LOFT. BRepOffsetAPI_ThruSections through the outer loop of every section, solid, smooth or ruled. The side faces
// are named from the first section's curves (GeneratedFace of its edges), the caps are the first and last sections.
// Sections must not lie on one plane. HOLES (OCCT lofts single wires): every section must have as many holes; each
// hole of a section goes on with the hole of the next whose centre, taken from its outline's centre, is nearest (each
// taken once), and each chain of holes is lofted the same way and cut from the outline's loft (BRepAlgoAPI_Cut, its
// history carrying the face names; the hole walls named from the first section's hole curves).
//
// SWEEP WITH OPTIONS (twist, guide). BRepOffsetAPI_MakePipeShell, one per loop of the profile, each closed into a
// solid; the holes' solids are cut from the outline's (BRepAlgoAPI_Cut, its history carrying the face names). A twist
// turns the profile about the path through an auxiliary spine: a helix about the path (an exact line on a cylinder
// about it, its 3D curve made to 1e-7 mm), so it needs a straight path. A guide is an auxiliary spine with contact on
// border: the profile's outline is scaled, as it goes, to keep the guide on it (it must start on the outline); OCCT
// can do that for one outline, so a profile with holes takes no guide, and for some outlines only: a circle along a
// guide that moves away from the path makes the frustum exactly, while OCCT 8.0.1 fails on a rectangle with the guide
// at a corner or on a side (the message says the guide could not be followed). Side faces: Generated() of the profile
// edges; the caps are the faces on the start and end planes square to the path.
//
// SELECT SOLIDS. A shape of only some solids of `shape` (the same TShapes, nothing is rebuilt), with a history: every
// element of a kept solid Modified to itself in the new shape, the rest Deleted.
#include "boolean_internal.h"
#include "sweep_internal.h"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_Array1.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <memory>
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

Result<SweepResult> sweep(const Profile& profile, std::span<const PathCurve> path, const SweepOptions& options,
                          JobContext& ctx)
{
    if (options.twist == 0 && options.guide.empty())
        return sweep(profile, path, ctx);
    constexpr std::string_view where = "kernel::sweep";
    if (!std::isfinite(options.twist))
        return tl::unexpected(invalid("The twist must be a finite angle.", where));
    if (options.twist != 0 && !options.guide.empty())
        return tl::unexpected(invalid("A sweep takes a twist or a guide, not both.", where));
    if (auto ok = ctx.cancel.check(); !ok)
        return tl::unexpected(detail::cancelledError(where));
    return detail::guarded(where, [&]() -> Result<SweepResult> {
        auto built = detail::buildProfile(profile, where);
        if (!built)
            return tl::unexpected(built.error());
        auto spine = pathWire(path, where);
        if (!spine)
            return tl::unexpected(spine.error());
        // The path's ends and its direction at them.
        TopoDS_Vertex v0, v1;
        TopExp::Vertices(*spine, v0, v1);
        const gp_Pnt start = BRep_Tool::Pnt(v0), end = BRep_Tool::Pnt(v1);
        TopoDS_Wire aux;
        if (options.twist != 0) {
            // A straight path: every curve a line on the one through its ends.
            if (start.Distance(end) < 1e-9)
                return tl::unexpected(
                    invalid("A twisted sweep needs a straight path; this one closes on itself.", where));
            const gp_Dir axis(gp_Vec(start, end));
            for (const PathCurve& c : path) {
                bool straight = c.kind == PathCurve::Kind::Line;
                for (const Vec3& q : c.pts) {
                    const gp_Vec off(start, pnt(q));
                    straight = straight && off.Crossed(gp_Vec(axis)).Magnitude() <= 1e-6;
                }
                if (!straight)
                    return tl::unexpected(
                        invalid("A twisted sweep needs a straight path (its curves lines on one line).", where));
            }
            // The helix: on a cylinder about the path, u (the angle) runs 0 to the twist as v runs along the length.
            const double length = start.Distance(end);
            occ::handle<Geom_CylindricalSurface> cylinder =
                new Geom_CylindricalSurface(gp_Ax3(start, axis), std::max(1.0, length / 4));
            const gp_Vec2d run(options.twist, length);
            occ::handle<Geom2d_Line> line = new Geom2d_Line(gp_Pnt2d(0, 0), gp_Dir2d(run));
            TopoDS_Edge helix = BRepBuilderAPI_MakeEdge(line, cylinder, 0.0, run.Magnitude()).Edge();
            BRepLib::BuildCurves3d(helix, 1e-7);
            aux = BRepBuilderAPI_MakeWire(helix).Wire();
        } else {
            if (built->face.IsNull() || BRepTools::OuterWire(built->face).IsNull())
                return tl::unexpected(invalid("The profile has no outline.", where));
            int wires = 0;
            for (TopExp_Explorer w(built->face, TopAbs_WIRE); w.More(); w.Next())
                ++wires;
            if (wires != 1)
                return tl::unexpected(invalid("A sweep with a guide takes a profile without holes.", where));
            auto guide = pathWire(options.guide, where);
            if (!guide)
                return tl::unexpected(guide.error());
            TopoDS_Vertex g0, g1;
            TopExp::Vertices(*guide, g0, g1);
            BRepExtrema_DistShapeShape touch(g0, BRepTools::OuterWire(built->face));
            const bool onOutline = touch.IsDone() && touch.Value() <= 1e-6;
            BRepExtrema_DistShapeShape touchEnd(g1, BRepTools::OuterWire(built->face));
            if (!onOutline && !(touchEnd.IsDone() && touchEnd.Value() <= 1e-6))
                return tl::unexpected(invalid("The guide must start on the profile's outline.", where));
            aux = *guide;
        }
        // One pipe shell per loop, closed into a solid.
        const auto pipeOf = [&](const TopoDS_Wire& loop) -> std::unique_ptr<BRepOffsetAPI_MakePipeShell> {
            auto shell = std::make_unique<BRepOffsetAPI_MakePipeShell>(*spine);
            // 1e-6 mm: at OCCT's default (1e-4) a quarter turn over 40 mm was 0.5 % off in volume. The point of the
            // auxiliary spine for a point of the path is where the plane square to the path there cuts it (with the
            // length ratio instead, the turn was 2 % off).
            shell->SetTolerance(1e-6, 1e-6, 1e-4);
            if (options.twist != 0)
                shell->SetMode(aux, false, BRepFill_NoContact);
            else // the guide's point by the length ratio: by the plane square to the path OCCT fails on it
                shell->SetMode(aux, true, BRepFill_ContactOnBorder);
            shell->Add(loop, false, false);
            shell->Build();
            if (!shell->IsDone() || !shell->MakeSolid())
                return nullptr;
            return shell;
        };
        const TopoDS_Wire outer = BRepTools::OuterWire(built->face);
        std::unique_ptr<BRepOffsetAPI_MakePipeShell> outerPipe = pipeOf(outer);
        const char* failure = options.twist != 0 ? "The profile could not be swept with that twist. Nothing was made."
                                                 : "The profile could not be swept along that guide: the guide may "
                                                   "leave the profile's outline or cross the path, or the kernel "
                                                   "cannot follow a guide with this outline (it can with a circle, not "
                                                   "with a polygon). Nothing was made.";
        if (!outerPipe || outerPipe->Shape().IsNull())
            return tl::unexpected(kernelFailure(failure, where));
        std::vector<Pending> pending;
        const auto sides = [&](BRepOffsetAPI_MakePipeShell& shell, const TopoDS_Wire& loop) {
            for (TopExp_Explorer it(loop, TopAbs_EDGE); it.More(); it.Next()) {
                const detail::ProfileEdge* source = nullptr;
                for (const detail::ProfileEdge& e : built->edges)
                    if (e.edge.IsSame(it.Current()))
                        source = &e;
                if (source == nullptr)
                    continue;
                for (const TopoDS_Shape& made : shell.Generated(it.Current()))
                    pending.push_back({made, source->curveTag, source->loopTag, SweepFaceOrigin::Role::Side});
            }
        };
        sides(*outerPipe, outer);
        TopoDS_Shape result = outerPipe->Shape();
        for (TopExp_Explorer w(built->face, TopAbs_WIRE); w.More(); w.Next()) {
            const TopoDS_Wire loop = TopoDS::Wire(w.Current());
            if (loop.IsSame(outer))
                continue;
            std::unique_ptr<BRepOffsetAPI_MakePipeShell> hole = pipeOf(loop);
            if (!hole || hole->Shape().IsNull())
                return tl::unexpected(kernelFailure(failure, where));
            sides(*hole, loop);
            BRepAlgoAPI_Cut cut(result, hole->Shape());
            cut.SetRunParallel(false);
            cut.SetNonDestructive(true);
            cut.Build();
            if (!cut.IsDone() || cut.HasErrors() || cut.Shape().IsNull())
                return tl::unexpected(kernelFailure(failure, where));
            for (Pending& q : pending) {
                if (q.face.IsNull())
                    continue;
                if (cut.IsDeleted(q.face)) {
                    q.face.Nullify();
                    continue;
                }
                const NCollection_List<TopoDS_Shape>& modified = cut.Modified(q.face);
                if (!modified.IsEmpty())
                    q.face = modified.First();
            }
            result = cut.Shape();
        }
        // The caps: the faces no profile edge made; the one in the profile's plane is the start.
        const gp_Pln plane(built->frame);
        std::vector<TopoDS_Shape> caps;
        for (TopExp_Explorer f(result, TopAbs_FACE); f.More(); f.Next()) {
            bool taken = false;
            for (const Pending& q : pending)
                taken = taken || (!q.face.IsNull() && q.face.IsSame(f.Current()));
            if (!taken)
                caps.push_back(f.Current());
        }
        for (const TopoDS_Shape& cap : caps) {
            GProp_GProps props;
            BRepGProp::SurfaceProperties(cap, props);
            const bool first = plane.Distance(props.CentreOfMass()) <= 1e-6 * std::max(1.0, start.Distance(end));
            pending.push_back(
                {cap, 0, built->outerTag, first ? SweepFaceOrigin::Role::StartCap : SweepFaceOrigin::Role::EndCap});
        }
        ctx.progress.set(0.6, "Sweeping");
        return finishSweep(result, pending, "The sweep", ctx, where);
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
            if (sections[i].loops.size() != sections.front().loops.size())
                return tl::unexpected(invalid(
                    "Section " + std::to_string(i + 1) + " has " + std::to_string(sections[i].loops.size() - 1) +
                        " holes and section 1 " + std::to_string(sections.front().loops.size() - 1) +
                        ": a loft with holes needs as many in every section.",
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
        TopoDS_Shape result = maker.Shape();
        // HOLES: chains of holes, section by section, each lofted and cut from the outline's loft.
        const auto centre = [](const TopoDS_Shape& wire) {
            GProp_GProps props;
            BRepGProp::LinearProperties(wire, props);
            return props.CentreOfMass();
        };
        const auto holesOf = [](const TopoDS_Face& face) {
            std::vector<TopoDS_Wire> out;
            const TopoDS_Wire outer = BRepTools::OuterWire(face);
            for (TopExp_Explorer w(face, TopAbs_WIRE); w.More(); w.Next())
                if (!w.Current().IsSame(outer))
                    out.push_back(TopoDS::Wire(w.Current()));
            return out;
        };
        std::vector<std::vector<TopoDS_Wire>> chains;
        for (const TopoDS_Wire& h : holesOf(first.face))
            chains.push_back({h});
        for (std::size_t i = 1; i < built.size(); ++i) {
            std::vector<TopoDS_Wire> next = holesOf(built[i].face);
            const gp_Pnt before = centre(BRepTools::OuterWire(built[i - 1].face));
            const gp_Pnt here = centre(BRepTools::OuterWire(built[i].face));
            std::vector<bool> taken(next.size(), false);
            for (std::vector<TopoDS_Wire>& chain : chains) {
                const gp_Vec from(before, centre(chain.back()));
                std::size_t best = next.size();
                double bestD = 0;
                for (std::size_t k = 0; k < next.size(); ++k) {
                    if (taken[k])
                        continue;
                    const double d = from.Subtracted(gp_Vec(here, centre(next[k]))).Magnitude();
                    if (best == next.size() || d < bestD) {
                        best = k;
                        bestD = d;
                    }
                }
                if (best == next.size())
                    return tl::unexpected(invalid("The sections' holes do not pair up.", where));
                taken[best] = true;
                chain.push_back(next[best]);
            }
        }
        for (const std::vector<TopoDS_Wire>& chain : chains) {
            BRepOffsetAPI_ThruSections hole(true, ruled, 1e-6);
            hole.CheckCompatibility(true);
            for (const TopoDS_Wire& w : chain)
                hole.AddWire(w);
            hole.Build();
            if (!hole.IsDone() || hole.Shape().IsNull())
                return tl::unexpected(kernelFailure("A hole could not be lofted through these sections: its outlines "
                                                    "may be too different in shape. Nothing was made.",
                                                    where));
            for (TopExp_Explorer it(chain.front(), TopAbs_EDGE); it.More(); it.Next()) {
                const detail::ProfileEdge* source = nullptr;
                for (const detail::ProfileEdge& e : first.edges)
                    if (e.edge.IsSame(it.Current()))
                        source = &e;
                if (source == nullptr)
                    continue;
                pending.push_back(
                    {hole.GeneratedFace(it.Current()), source->curveTag, source->loopTag, SweepFaceOrigin::Role::Side});
            }
            BRepAlgoAPI_Cut cut(result, hole.Shape());
            cut.SetRunParallel(false);
            cut.SetNonDestructive(true);
            cut.Build();
            if (!cut.IsDone() || cut.HasErrors() || cut.Shape().IsNull())
                return tl::unexpected(kernelFailure("A hole's loft could not be cut from the loft: it may leave the "
                                                    "outline between sections. Nothing was made.",
                                                    where));
            for (Pending& q : pending) {
                if (q.face.IsNull())
                    continue;
                if (cut.IsDeleted(q.face)) {
                    q.face.Nullify();
                    continue;
                }
                const NCollection_List<TopoDS_Shape>& modified = cut.Modified(q.face);
                if (!modified.IsEmpty())
                    q.face = modified.First();
            }
            result = cut.Shape();
        }
        ctx.progress.set(0.6, "Lofting");
        return finishSweep(result, pending, "The loft", ctx, where);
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
