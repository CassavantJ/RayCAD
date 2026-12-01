// kernel::profileEdges (gap B7): the curves of a planar profile as free edges, for CAM to machine sketch curves.
#include "shape_impl.h"

#include <ray/kernel.h>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <ElCLib.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Circle.hxx>
#include <NCollection_Array1.hxx>
#include <Precision.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>

#include <algorithm>
#include <cmath>
#include <string>

namespace ray::kernel {

namespace {

constexpr double kTwoPi = 6.283185307179586476925286766559;

bool finite2(const Vec2& p)
{
    return std::isfinite(p.x) && std::isfinite(p.y);
}

} // namespace

Result<Shape> profileEdges(const Profile& profile)
{
    constexpr std::string_view where = "kernel::profileEdges";
    const auto bad = [&](const std::string& what) {
        return tl::unexpected(detail::makeError(ErrorCode::InvalidArgument, what, where));
    };
    const Plane& plane = profile.plane;
    const gp_XYZ n(plane.normal.x, plane.normal.y, plane.normal.z);
    gp_XYZ x(plane.xDir.x, plane.xDir.y, plane.xDir.z);
    if (!(n.Modulus() > Precision::Confusion()))
        return bad("The profile plane's normal must not be a zero vector.");
    const gp_XYZ unitN = n / n.Modulus();
    x -= unitN * x.Dot(unitN);
    if (!(x.Modulus() > 1e-9))
        return bad("The profile plane's x direction must not be zero or parallel to its normal.");
    std::size_t count = 0;
    for (const ProfileLoop& loop : profile.loops) {
        for (const ProfileCurve& c : loop.curves) {
            for (const Vec2& p : c.pts) {
                if (!finite2(p))
                    return bad("A profile point is not finite.");
            }
            ++count;
        }
    }
    if (count == 0)
        return bad("The profile has no curves.");
    return detail::guarded(where, [&]() -> Result<Shape> {
        const gp_Dir normal(unitN);
        const gp_Dir xDir(x / x.Modulus());
        const gp_Dir yDir = normal.Crossed(xDir);
        const gp_Pnt origin(plane.origin.x, plane.origin.y, plane.origin.z);
        const auto at = [&](const Vec2& p) {
            return gp_Pnt(origin.XYZ() + xDir.XYZ() * p.x + yDir.XYZ() * p.y);
        };
        BRep_Builder builder;
        TopoDS_Compound compound;
        builder.MakeCompound(compound);
        std::size_t index = 0;
        for (const ProfileLoop& loop : profile.loops) {
            for (const ProfileCurve& c : loop.curves) {
                ++index;
                const std::string which = "Curve " + std::to_string(index) + ": ";
                TopoDS_Edge edge;
                if (c.kind == ProfileCurve::Kind::Line) {
                    if (c.pts.size() != 2 || at(c.pts[0]).Distance(at(c.pts[1])) <= Precision::Confusion())
                        return bad(which + "a line needs two distinct points.");
                    BRepBuilderAPI_MakeEdge make(at(c.pts[0]), at(c.pts[1]));
                    if (!make.IsDone())
                        return bad(which + "the line could not be built.");
                    edge = make.Edge();
                } else if (c.kind == ProfileCurve::Kind::Arc) {
                    if (c.pts.size() != 3)
                        return bad(which + "an arc needs start, end and centre.");
                    const gp_Pnt centre = at(c.pts[2]);
                    const double radius = centre.Distance(at(c.pts[0]));
                    if (!(radius > Precision::Confusion()))
                        return bad(which + "the arc has no radius.");
                    const gp_Circ circle(gp_Ax2(centre, c.ccw ? normal : normal.Reversed(), xDir), radius);
                    const double u0 = ElCLib::Parameter(circle, at(c.pts[0]));
                    double u1 = ElCLib::Parameter(circle, at(c.pts[1]));
                    if (u1 <= u0)
                        u1 += kTwoPi;
                    BRepBuilderAPI_MakeEdge make(circle, u0, u1);
                    if (!make.IsDone())
                        return bad(which + "the arc could not be built.");
                    edge = make.Edge();
                } else if (c.kind == ProfileCurve::Kind::Circle) {
                    if (c.pts.size() != 1 || !(c.radius > Precision::Confusion()))
                        return bad(which + "a circle needs a centre and a positive radius.");
                    BRepBuilderAPI_MakeEdge make(gp_Circ(gp_Ax2(at(c.pts[0]), normal, xDir), c.radius));
                    if (!make.IsDone())
                        return bad(which + "the circle could not be built.");
                    edge = make.Edge();
                } else {
                    const int poles = static_cast<int>(c.pts.size());
                    if (poles < 2)
                        return bad(which + "a B-spline needs at least 2 control points.");
                    const int degree = std::min(3, poles - 1);
                    NCollection_Array1<gp_Pnt> points(1, poles);
                    for (int i = 0; i < poles; ++i)
                        points.SetValue(i + 1, at(c.pts[static_cast<std::size_t>(i)]));
                    const int knotCount = poles - degree + 1;
                    NCollection_Array1<double> knots(1, knotCount);
                    NCollection_Array1<int> mults(1, knotCount);
                    for (int i = 1; i <= knotCount; ++i) {
                        knots.SetValue(i, static_cast<double>(i - 1) / static_cast<double>(knotCount - 1));
                        mults.SetValue(i, (i == 1 || i == knotCount) ? degree + 1 : 1);
                    }
                    occ::handle<Geom_BSplineCurve> curve = new Geom_BSplineCurve(points, knots, mults, degree);
                    BRepBuilderAPI_MakeEdge make(curve);
                    if (!make.IsDone())
                        return bad(which + "the B-spline could not be built.");
                    edge = make.Edge();
                }
                builder.Add(compound, edge);
            }
        }
        return detail::wrap(compound);
    });
}

} // namespace ray::kernel
