// Hidden-line projection for 2D drawings (ray_kernel/hlr.h).
//
// HOW. One HLRBRep_Algo gets every shape (each hides the others), an orthographic HLRAlgo_Projector whose frame is
// (origin, -dir, dir x up): OCCT looks down -Z of that frame, so its X is the view's right and its Y the view's up.
// After Update() and Hide(), the edges are read the way OCCT's own HLRBRep_HLRToShape reads them (InternalCompound,
// DrawFace, DrawEdge in HLRBRep_HLRToShape.cxx): sharp edges and outlines ("typ 5") and tangent edges ("typ 3"),
// each in a visible and a hidden pass, face by face and then the edges of no face. Reading the data structure, not
// the compounds HLRToShape builds, gives each piece its source edge (HLRBRep_Data::EdgeMap; the outliner splits some
// edges, which are found again through their 3D curve) and its curve type, so lines and arcs stay exact.
// Centre marks and lines come from the cylindrical faces of each shape, grouped by axis and radius.
#include <ray_kernel/hlr.h>

#include "shape_impl.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <ElCLib.hxx>
#include <Extrema_ExtPC.hxx>
#include <Geom_Curve.hxx>
#include <HLRAlgo_EdgeIterator.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_Algo.hxx>
#include <HLRBRep_Data.hxx>
#include <HLRBRep_EdgeData.hxx>
#include <HLRBRep_FaceIterator.hxx>
#include <HLRBRep_ShapeBounds.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ2d.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Lin2d.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

namespace ray::kernel {
namespace {

constexpr std::string_view kWhere = "hidden-line projection";
constexpr double kPi = std::numbers::pi;

struct Frame {
    gp_Dir dir, up, right;
};

Result<Frame> frameOf(const HlrView& view)
{
    const gp_Vec d(view.dir.x, view.dir.y, view.dir.z);
    const gp_Vec u(view.up.x, view.up.y, view.up.z);
    if (d.Magnitude() < 1e-12 || u.Magnitude() < 1e-12 ||
        d.Crossed(u).Magnitude() < 1e-9 * d.Magnitude() * u.Magnitude()) {
        return tl::unexpected(detail::makeError(
            ErrorCode::InvalidArgument, "A view needs a direction and an up direction that are not parallel", kWhere));
    }
    const gp_Dir dd(d);
    const gp_Dir rr(dd.Crossed(gp_Dir(u)));
    const gp_Dir uu(rr.Crossed(dd));
    return Frame{dd, uu, rr};
}

Vec2 project(const Frame& f, const gp_Pnt& p)
{
    return {p.XYZ().Dot(f.right.XYZ()), p.XYZ().Dot(f.up.XYZ())};
}

Vec2 v2(const gp_Pnt2d& p)
{
    return {p.X(), p.Y()};
}

double dist2(Vec2 a, Vec2 b)
{
    return (a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y);
}

// Distance of p from the segment a-b.
double segDist(Vec2 p, Vec2 a, Vec2 b)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double len2 = dx * dx + dy * dy;
    double t = len2 > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return std::sqrt(dist2(p, {a.x + t * dx, a.y + t * dy}));
}

// Polyline of the projected curve between 3D parameters u0 and u1, within tol (recursive bisection).
void polyline(const HLRBRep_Curve& ec, double u0, Vec2 p0, double u1, Vec2 p1, double tol, int depth,
              std::vector<Vec2>& out)
{
    const double um = (u0 + u1) / 2;
    gp_Pnt2d pm2;
    ec.D0(um, pm2);
    const Vec2 pm = v2(pm2);
    if (depth < 14 && (depth < 3 || segDist(pm, p0, p1) > tol)) {
        polyline(ec, u0, p0, um, pm, tol, depth + 1, out);
        polyline(ec, um, pm, u1, p1, tol, depth + 1, out);
        return;
    }
    out.push_back(p1);
}

// The source edge of every edge of the data structure: by identity, else (an edge the outliner split) by 3D curve.
class SourceEdges {
public:
    SourceEdges(const std::vector<Shape>& shapes)
    {
        for (std::uint32_t b = 0; b < shapes.size(); ++b) {
            const auto& impl = *shapes[b].impl;
            const auto& edges = impl.subs[detail::kindSlot(SubKind::Edge)];
            for (int i = 1; i <= edges.Extent(); ++i) {
                double f = 0, l = 0;
                const occ::handle<Geom_Curve> c = BRep_Tool::Curve(TopoDS::Edge(edges.FindKey(i)), f, l);
                if (!c.IsNull()) {
                    byCurve_[c.get()].push_back({b, static_cast<std::uint32_t>(i - 1), std::min(f, l), std::max(f, l)});
                }
            }
            boxes_.emplace_back();
            for (int i = 1; i <= edges.Extent(); ++i) {
                Bnd_Box box;
                BRepBndLib::Add(edges.FindKey(i), box, false);
                box.Enlarge(1e-6);
                boxes_.back().push_back(box);
            }
        }
    }
    std::optional<std::pair<std::uint32_t, SubId>> find(const std::vector<Shape>& shapes, std::uint32_t body,
                                                        const TopoDS_Shape& edge) const
    {
        if (body < shapes.size()) {
            if (auto id = detail::subIdOf(shapes[body], edge)) {
                return std::pair{body, *id};
            }
        }
        if (edge.IsNull() || edge.ShapeType() != TopAbs_EDGE) {
            return std::nullopt;
        }
        double f = 0, l = 0;
        const occ::handle<Geom_Curve> c = BRep_Tool::Curve(TopoDS::Edge(edge), f, l);
        if (c.IsNull()) {
            return std::nullopt;
        }
        const double mid = (f + l) / 2;
        if (const auto it = byCurve_.find(c.get()); it != byCurve_.end()) {
            for (const Entry& e : it->second) {
                if (mid >= e.first - 1e-9 && mid <= e.last + 1e-9) {
                    return std::pair{e.body, SubId{SubKind::Edge, e.index}};
                }
            }
        }
        // A copy the outliner made with a curve of its own: the source edge its middle lies on (same curve type).
        BRepAdaptor_Curve dsCurve(TopoDS::Edge(edge));
        const gp_Pnt p = dsCurve.Value((dsCurve.FirstParameter() + dsCurve.LastParameter()) / 2);
        for (std::uint32_t b = 0; b < shapes.size(); ++b) {
            const auto& edges = shapes[b].impl->subs[detail::kindSlot(SubKind::Edge)];
            for (int i = 1; i <= edges.Extent(); ++i) {
                const Bnd_Box& box = boxes_[b][static_cast<std::size_t>(i - 1)];
                if (box.IsVoid() || box.IsOut(p)) {
                    continue;
                }
                BRepAdaptor_Curve src(TopoDS::Edge(edges.FindKey(i)));
                if (src.GetType() != dsCurve.GetType()) {
                    continue;
                }
                Extrema_ExtPC ext(p, src);
                if (!ext.IsDone()) {
                    continue;
                }
                for (int k = 1; k <= ext.NbExt(); ++k) {
                    if (ext.SquareDistance(k) < 1e-12) {
                        return std::pair{b, SubId{SubKind::Edge, static_cast<std::uint32_t>(i - 1)}};
                    }
                }
            }
        }
        return std::nullopt;
    }

private:
    struct Entry {
        std::uint32_t body, index;
        double first, last;
    };
    std::map<const Geom_Curve*, std::vector<Entry>> byCurve_;
    std::vector<std::vector<Bnd_Box>> boxes_; // per body, per edge
};

class Reader {
public:
    Reader(const occ::handle<HLRBRep_Algo>& algo, const std::vector<Shape>& shapes, const HlrOptions& options)
        : algo_(algo), ds_(algo->DataStructure()), shapes_(shapes), sources_(shapes), options_(options)
    {
    }

    // typ 5: sharp and outlines; typ 3: tangent edges (HLRBRep_HLRToShape's numbering).
    // lsoHidden: the hidden pieces in the same pass as the visible ones.
    void read(int typ, bool visible, bool alsoHidden = false)
    {
        alsoHidden_ = alsoHidden;
        if (ds_.IsNull()) {
            return;
        }
        ds_->Projector().Scaled(true);
        for (int s = 1; s <= algo_->NbShapes(); ++s) {
            int v1 = 0, v2 = 0, e1 = 0, e2 = 0, f1 = 0, f2 = 0;
            algo_->ShapeBounds(s).Bounds(v1, v2, e1, e2, f1, f2);
            body_ = static_cast<std::uint32_t>(s - 1);
            for (int ie = e1; ie <= e2; ++ie) {
                HLRBRep_EdgeData& ed = ds_->EDataArray().ChangeValue(ie);
                const bool skip = !(ed.Selected() && !ed.Vertical());
                ed.Used(skip);
                if (!skip) {
                    ed.HideCount(0);
                }
            }
            for (int iface = f1; iface <= f2; ++iface) {
                drawFace(typ, visible, iface);
            }
            for (int ie = e1; ie <= e2 && typ >= 3; ++ie) {
                HLRBRep_EdgeData& ed = ds_->EDataArray().ChangeValue(ie);
                if (!ed.Used()) {
                    drawEdge(typ, visible, false, false, ie);
                    ed.Used(true);
                }
            }
        }
        ds_->Projector().Scaled(false);
    }

    // The outlines (silhouettes) of curved faces: the internal edges the sharp-edge pass met, drawn directly. OCCT's
    // own way, a face walk keeping the internal edges (HLRToShape's `typ 2`), crashed OCCT 8.0.1 on its second walk on
    // a cylinder seen end on, so the faces are walked once.
    void drawOutlines(bool hidden)
    {
        if (ds_.IsNull()) {
            return;
        }
        ds_->Projector().Scaled(true);
        alsoHidden_ = hidden;
        for (const int ie : internal_) {
            const HLRBRep_EdgeData& ed = ds_->EDataArray().ChangeValue(ie);
            if (!ed.Selected() || ed.Vertical()) {
                continue; // seen end on: a point, which OCCT cannot evaluate as a curve
            }
            body_ = bodyOfEdge(ie);
            drawEdge(2, true, true, true, ie);
        }
        ds_->Projector().Scaled(false);
    }

    std::vector<HlrCurve> curves;

private:
    std::uint32_t bodyOfEdge(int ie) const
    {
        for (int s = 1; s <= algo_->NbShapes(); ++s) {
            int v1 = 0, v2 = 0, e1 = 0, e2 = 0, f1 = 0, f2 = 0;
            algo_->ShapeBounds(s).Bounds(v1, v2, e1, e2, f1, f2);
            if (ie >= e1 && ie <= e2) {
                return static_cast<std::uint32_t>(s - 1);
            }
        }
        return 0;
    }

    void drawFace(int typ, bool visible, int iface)
    {
        HLRBRep_FaceIterator it;
        for (it.InitEdge(ds_->FDataArray().ChangeValue(iface)); it.MoreEdge(); it.NextEdge()) {
            const int ie = it.Edge();
            HLRBRep_EdgeData& edf = ds_->EDataArray().ChangeValue(ie);
            if (typ == 5 && it.Internal()) {
                internal_.insert(ie); // an outline the outliner put inside the face (drawOutlines)
            }
            if (edf.Used()) {
                continue;
            }
            bool todraw = false;
            if (typ == 3) {
                todraw = edf.Rg1Line() && !edf.RgNLine() && !it.OutLine();
            } else if (typ == 2) {
                todraw = it.Internal(); // the outlines the outliner put inside a face (silhouettes)
            } else {
                todraw = !it.IsoLine() && !it.Internal() && (!edf.Rg1Line() || it.OutLine());
            }
            if (todraw) {
                drawEdge(typ, visible, true, it.OutLine() || typ == 2, ie);
                edf.Used(true);
            } else if ((typ > 4 || typ == 2) && edf.Rg1Line() && !it.OutLine()) {
                const int hc = edf.HideCount();
                if (hc > 0) {
                    edf.Used(true);
                } else {
                    edf.HideCount(hc + 1); // to try with another face
                }
            } else {
                edf.Used(true);
            }
        }
    }

    void drawEdge(int typ, bool visible, bool inFace, bool outline, int ie)
    {
        HLRBRep_EdgeData& ed = ds_->EDataArray().ChangeValue(ie);
        bool todraw = inFace;
        if (!inFace) {
            todraw = typ == 3 ? ed.Rg1Line() && !ed.RgNLine() : !ed.Rg1Line();
        }
        if (!todraw) {
            return;
        }
        std::optional<std::pair<std::uint32_t, SubId>> source;
        if (ie >= 1 && ie <= ds_->EdgeMap().Extent()) {
            source = sources_.find(shapes_, body_, ds_->EdgeMap().FindKey(ie));
        }
        const HlrClass cls = typ == 3 ? HlrClass::Smooth : (outline || !source ? HlrClass::Outline : HlrClass::Sharp);
        if (typ == 2) {
            source.reset();
        }
        HLRAlgo_EdgeIterator it;
        double sta = 0, end = 0;
        float tolsta = 0, tolend = 0;
        if (visible) {
            for (it.InitVisible(ed.Status()); it.MoreVisible(); it.NextVisible()) {
                it.Visible(sta, tolsta, end, tolend);
                add(ed.Geometry(), sta, end, cls, true, source);
            }
            if (alsoHidden_) {
                for (it.InitHidden(ed.Status()); it.MoreHidden(); it.NextHidden()) {
                    it.Hidden(sta, tolsta, end, tolend);
                    add(ed.Geometry(), sta, end, cls, false, source);
                }
            }
        } else {
            for (it.InitHidden(ed.Status()); it.MoreHidden(); it.NextHidden()) {
                it.Hidden(sta, tolsta, end, tolend);
                add(ed.Geometry(), sta, end, cls, false, source);
            }
        }
    }

    void add(const HLRBRep_Curve& ec, double sta, double end, HlrClass cls, bool visible,
             const std::optional<std::pair<std::uint32_t, SubId>>& source)
    {
        if (!(end > sta)) {
            return;
        }
        HlrCurve c;
        c.cls = cls;
        c.visible = visible;
        c.body = source ? source->first : body_;
        // A model edge keeps its identity where a face it bounds is seen edge on (OCCT's face walk then draws it as an
        // outline of that face), so it is picked and dimensioned like any other. The silhouettes of curved faces
        // (typ 2: no source) have none.
        if (source) {
            c.edge = source->second;
        }
        const GeomAbs_CurveType type = ec.GetType();
        if (type == GeomAbs_Line) {
            const gp_Lin2d line = ec.Line();
            const Vec2 a = v2(ElCLib::Value(ec.Parameter2d(sta), line));
            const Vec2 b = v2(ElCLib::Value(ec.Parameter2d(end), line));
            if (dist2(a, b) < 1e-18) {
                return;
            }
            c.kind = HlrCurve::Kind::Line;
            c.pts = {a, b};
        } else if (type == GeomAbs_Circle) {
            const gp_Circ2d circ = ec.Circle();
            const double p0 = ec.Parameter2d(sta);
            const double p1 = ec.Parameter2d(end);
            if (std::abs(p1 - p0) < 1e-12) {
                return;
            }
            c.kind = HlrCurve::Kind::Arc;
            c.centre = v2(circ.Location());
            c.radius = circ.Radius();
            const Vec2 a = v2(ElCLib::Value(p0, circ));
            const Vec2 b = v2(ElCLib::Value(p1, circ));
            c.ccw = (p1 > p0) == circ.IsDirect();
            c.pts = {a, std::abs(std::abs(p1 - p0) - 2 * kPi) < 1e-9 ? a : b};
        } else {
            gp_Pnt2d a2, b2;
            ec.D0(sta, a2);
            ec.D0(end, b2);
            c.kind = HlrCurve::Kind::Polyline;
            c.pts.push_back(v2(a2));
            polyline(ec, sta, v2(a2), end, v2(b2), options_.chordTol, 0, c.pts);
        }
        curves.push_back(std::move(c));
    }

    occ::handle<HLRBRep_Algo> algo_;
    occ::handle<HLRBRep_Data> ds_;
    const std::vector<Shape>& shapes_;
    SourceEdges sources_;
    HlrOptions options_;
    std::uint32_t body_ = 0;
    bool alsoHidden_ = false;
    std::set<int> internal_;
};

// Centre marks and lines of the cylinders of one shape.
void centres(const Shape& shape, std::uint32_t body, const Frame& f, HlrResult& out)
{
    struct Group {
        gp_Ax1 axis;
        double radius;
        double span = 0;                    // radians
        double vMin = 1e300, vMax = -1e300; // along the axis from its location
    };
    std::vector<Group> groups;
    const auto& faces = shape.impl->subs[detail::kindSlot(SubKind::Face)];
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        BRepAdaptor_Surface s(face, false);
        if (s.GetType() != GeomAbs_Cylinder) {
            continue;
        }
        const gp_Cylinder cyl = s.Cylinder();
        double u0 = 0, u1 = 0, v0 = 0, v1 = 0;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        const gp_Ax1 ax = cyl.Axis();
        Group* g = nullptr;
        for (Group& cand : groups) {
            if (std::abs(cand.radius - cyl.Radius()) < 1e-6 && cand.axis.Direction().IsParallel(ax.Direction(), 1e-9) &&
                gp_Lin(cand.axis).Distance(ax.Location()) < 1e-6) {
                g = &cand;
                break;
            }
        }
        if (g == nullptr) {
            groups.push_back(Group{ax, cyl.Radius()});
            g = &groups.back();
        }
        g->span += u1 - u0;
        // v measured along the group's axis.
        const double shift = gp_Vec(g->axis.Location(), ax.Location()).Dot(gp_Vec(g->axis.Direction()));
        const double sign = g->axis.Direction().Dot(ax.Direction()) > 0 ? 1 : -1;
        for (const double v : {v0, v1}) {
            const double w = shift + sign * v;
            g->vMin = std::min(g->vMin, w);
            g->vMax = std::max(g->vMax, w);
        }
    }
    for (const Group& g : groups) {
        if (g.span <= kPi + 1e-6) {
            continue; // a fillet or part of a round: no centre
        }
        const double along = std::abs(g.axis.Direction().Dot(f.dir));
        if (along > 1 - 1e-9) {
            out.marks.push_back({project(f, g.axis.Location()), g.radius, body});
        } else if (along < 1e-9) {
            const gp_Pnt a = g.axis.Location().Translated(gp_Vec(g.axis.Direction()) * g.vMin);
            const gp_Pnt b = g.axis.Location().Translated(gp_Vec(g.axis.Direction()) * g.vMax);
            out.axes.push_back({project(f, a), project(f, b), g.radius, body});
        }
    }
}

bool lessPt(Vec2 a, Vec2 b)
{
    return a.x != b.x ? a.x < b.x : a.y < b.y;
}

void tidyCentres(HlrResult& out)
{
    // One mark per centre (a counterbored hole: the largest circle).
    std::sort(out.marks.begin(), out.marks.end(), [](const HlrCentreMark& a, const HlrCentreMark& b) {
        if (a.body != b.body)
            return a.body < b.body;
        if (lessPt(a.centre, b.centre))
            return true;
        if (lessPt(b.centre, a.centre))
            return false;
        return a.radius > b.radius;
    });
    std::vector<HlrCentreMark> marks;
    for (const HlrCentreMark& m : out.marks) {
        bool dup = false;
        for (const HlrCentreMark& k : marks) {
            if (k.body == m.body && dist2(k.centre, m.centre) < 1e-10) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            marks.push_back(m);
        }
    }
    out.marks = std::move(marks);
    // One line per axis: lines on the same projected line that overlap are joined.
    std::vector<HlrCentreLine> axes;
    for (HlrCentreLine l : out.axes) {
        if (lessPt(l.b, l.a)) {
            std::swap(l.a, l.b);
        }
        bool joined = false;
        for (HlrCentreLine& k : axes) {
            if (k.body == l.body && segDist(l.a, k.a, k.b) < 1e-6 && segDist(l.b, k.a, k.b) < 1e-6) {
                k.radius = std::max(k.radius, l.radius);
                joined = true;
                break;
            }
            if (k.body == l.body && segDist(k.a, l.a, l.b) < 1e-6 && segDist(k.b, l.a, l.b) < 1e-6) {
                k = l;
                joined = true;
                break;
            }
        }
        if (!joined) {
            axes.push_back(l);
        }
    }
    std::sort(axes.begin(), axes.end(), [](const HlrCentreLine& a, const HlrCentreLine& b) {
        if (a.body != b.body)
            return a.body < b.body;
        return lessPt(a.a, b.a) || (!lessPt(b.a, a.a) && lessPt(a.b, b.b));
    });
    out.axes = std::move(axes);
}

// ---------- Hidden pieces under visible ones ----------
// A hidden edge that projects onto a visible one (the back edge of a block behind its front edge, a hole's far rim
// under its near rim) is not drawn: drafting shows the visible line only.
constexpr double kCoincide = 1e-6;

bool onSegment(Vec2 p, Vec2 a, Vec2 b)
{
    return segDist(p, a, b) < kCoincide;
}

bool onArc(Vec2 p, const HlrCurve& arc)
{
    const double r = std::sqrt(dist2(p, arc.centre));
    if (std::abs(r - arc.radius) > kCoincide) {
        return false;
    }
    if (dist2(arc.pts[0], arc.pts[1]) < 1e-18) {
        return true; // a whole circle
    }
    auto angle = [&](Vec2 q) {
        return std::atan2(q.y - arc.centre.y, q.x - arc.centre.x);
    };
    const double a0 = angle(arc.pts[0]), a1 = angle(arc.pts[1]), a = angle(p);
    auto ccwFrom = [](double from, double to) {
        double d = to - from;
        while (d < 0) {
            d += 2 * kPi;
        }
        while (d >= 2 * kPi) {
            d -= 2 * kPi;
        }
        return d;
    };
    const double sweep = arc.ccw ? ccwFrom(a0, a1) : ccwFrom(a1, a0);
    const double at = arc.ccw ? ccwFrom(a0, a) : ccwFrom(a1, a);
    const double tolAngle = kCoincide / std::max(arc.radius, 1e-9);
    return at <= sweep + tolAngle || at >= 2 * kPi - tolAngle;
}

// The visible segments (lines, and the pieces of visible polylines).
std::vector<std::pair<Vec2, Vec2>> visibleSegments(const std::vector<HlrCurve>& curves)
{
    std::vector<std::pair<Vec2, Vec2>> out;
    for (const HlrCurve& c : curves) {
        if (!c.visible || c.kind == HlrCurve::Kind::Arc) {
            continue;
        }
        for (std::size_t i = 0; i + 1 < c.pts.size(); ++i) {
            out.emplace_back(c.pts[i], c.pts[i + 1]);
        }
    }
    return out;
}

void dropCoveredHidden(std::vector<HlrCurve>& curves)
{
    const auto segments = visibleSegments(curves);
    std::vector<HlrCurve> arcs; // copies: the curves are moved below
    for (const HlrCurve& c : curves) {
        if (c.visible && c.kind == HlrCurve::Kind::Arc) {
            arcs.push_back(c);
        }
    }
    std::vector<HlrCurve> out;
    for (HlrCurve& c : curves) {
        if (c.visible) {
            out.push_back(std::move(c));
            continue;
        }
        if (c.kind == HlrCurve::Kind::Line) {
            // The parts of the line no collinear visible segment covers.
            const Vec2 a = c.pts[0], b = c.pts[1];
            const double len2 = dist2(a, b);
            std::vector<std::pair<double, double>> covered;
            for (const auto& [p, q] : segments) {
                if (len2 <= 0) {
                    continue;
                }
                // Collinear: both ends of the visible segment on the hidden line's carrier.
                const double cross1 = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
                const double cross2 = (b.x - a.x) * (q.y - a.y) - (b.y - a.y) * (q.x - a.x);
                const double len = std::sqrt(len2);
                if (std::abs(cross1) / len > kCoincide || std::abs(cross2) / len > kCoincide) {
                    continue;
                }
                double t0 = ((p.x - a.x) * (b.x - a.x) + (p.y - a.y) * (b.y - a.y)) / len2;
                double t1 = ((q.x - a.x) * (b.x - a.x) + (q.y - a.y) * (b.y - a.y)) / len2;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                const double tol = kCoincide / len;
                covered.emplace_back(t0 - tol, t1 + tol);
            }
            std::sort(covered.begin(), covered.end());
            double from = 0;
            for (const auto& [t0, t1] : covered) {
                if (t0 > from) {
                    HlrCurve piece = c;
                    piece.pts = {{a.x + from * (b.x - a.x), a.y + from * (b.y - a.y)},
                                 {a.x + std::min(t0, 1.0) * (b.x - a.x), a.y + std::min(t0, 1.0) * (b.y - a.y)}};
                    if (dist2(piece.pts[0], piece.pts[1]) > kCoincide * kCoincide) {
                        out.push_back(std::move(piece));
                    }
                }
                from = std::max(from, t1);
                if (from >= 1) {
                    break;
                }
            }
            if (from < 1) {
                HlrCurve piece = c;
                piece.pts = {{a.x + from * (b.x - a.x), a.y + from * (b.y - a.y)}, b};
                if (dist2(piece.pts[0], piece.pts[1]) > kCoincide * kCoincide) {
                    out.push_back(std::move(piece));
                }
            }
            continue;
        }
        // Arcs and polylines: dropped when every sample lies on a visible line or arc.
        std::vector<Vec2> samples = c.pts;
        if (c.kind == HlrCurve::Kind::Arc) {
            samples.clear();
            const double a0 = std::atan2(c.pts[0].y - c.centre.y, c.pts[0].x - c.centre.x);
            const double a1 = std::atan2(c.pts[1].y - c.centre.y, c.pts[1].x - c.centre.x);
            double sweep = c.ccw ? a1 - a0 : a0 - a1;
            while (sweep <= 1e-12) {
                sweep += 2 * kPi;
            }
            for (int i = 0; i <= 16; ++i) {
                const double ang = a0 + (c.ccw ? 1 : -1) * sweep * i / 16;
                samples.push_back({c.centre.x + c.radius * std::cos(ang), c.centre.y + c.radius * std::sin(ang)});
            }
        }
        const bool covered = std::all_of(samples.begin(), samples.end(), [&](Vec2 s) {
            for (const auto& [p, q] : segments) {
                if (onSegment(s, p, q)) {
                    return true;
                }
            }
            for (const HlrCurve& arc : arcs) {
                if (onArc(s, arc)) {
                    return true;
                }
            }
            return false;
        });
        if (!covered) {
            out.push_back(std::move(c));
        }
    }
    curves = std::move(out);
}

void addBounds(Box3& box, bool& any, Vec2 p)
{
    if (!any) {
        box.min = box.max = {p.x, p.y, 0};
        any = true;
        return;
    }
    box.min.x = std::min(box.min.x, p.x);
    box.min.y = std::min(box.min.y, p.y);
    box.max.x = std::max(box.max.x, p.x);
    box.max.y = std::max(box.max.y, p.y);
}

Box3 emptyBox()
{
    return Box3{{1, 1, 1}, {-1, -1, -1}};
}

} // namespace

Result<HlrResult> projectHidden(std::span<const Shape> input, const HlrView& view, const HlrOptions& options,
                                JobContext& ctx)
{
    auto frame = frameOf(view);
    if (!frame) {
        return tl::unexpected(frame.error());
    }
    std::vector<Shape> shapes;
    for (const Shape& s : input) {
        if (s.isNull()) {
            return tl::unexpected(
                detail::makeError(ErrorCode::KernelFailure, "A body to project has no shape", kWhere));
        }
        shapes.push_back(s);
    }
    if (ctx.cancel.cancelled()) {
        return tl::unexpected(Error{ErrorCode::Cancelled, "Cancelled", {std::string(kWhere)}});
    }
    auto result = detail::guarded(kWhere, [&]() -> Result<HlrResult> {
        HlrResult out;
        out.bounds = emptyBox();
        if (shapes.empty()) {
            return out;
        }
        occ::handle<HLRBRep_Algo> algo = new HLRBRep_Algo();
        for (const Shape& s : shapes) {
            algo->Add(detail::occt(s), 0);
        }
        const Frame& f = *frame;
        algo->Projector(HLRAlgo_Projector(gp_Ax2(gp::Origin(), f.dir.Reversed(), f.right)));
        algo->Update();
        ctx.progress.set(0.2, "Hidden lines");
        algo->Hide(); // also without hidden lines: which parts of an edge show is the same pass
        Reader reader(algo, shapes, options);
        reader.read(5, true);
        reader.drawOutlines(options.hidden);
        if (options.hidden) {
            reader.read(5, false);
        }
        if (options.smooth) {
            reader.read(3, true);
            if (options.hidden) {
                reader.read(3, false);
            }
        }
        out.curves = std::move(reader.curves);
        dropCoveredHidden(out.curves);
        if (options.centres) {
            for (std::uint32_t b = 0; b < shapes.size(); ++b) {
                centres(shapes[b], b, f, out);
            }
            tidyCentres(out);
        }
        return out;
    });
    if (!result) {
        return result;
    }
    if (ctx.cancel.cancelled()) {
        return tl::unexpected(Error{ErrorCode::Cancelled, "Cancelled", {std::string(kWhere)}});
    }
    HlrResult& out = *result;
    std::stable_sort(out.curves.begin(), out.curves.end(), [](const HlrCurve& a, const HlrCurve& b) {
        if (a.body != b.body)
            return a.body < b.body;
        if (a.cls != b.cls)
            return a.cls < b.cls;
        if (a.visible != b.visible)
            return a.visible > b.visible;
        return lessPt(a.pts.front(), b.pts.front());
    });
    bool any = false;
    out.bounds = emptyBox();
    for (const HlrCurve& c : out.curves) {
        for (const Vec2& p : c.pts) {
            addBounds(out.bounds, any, p);
        }
        if (c.kind == HlrCurve::Kind::Arc) {
            // The arc's extreme points where it passes them.
            const double a0 = std::atan2(c.pts[0].y - c.centre.y, c.pts[0].x - c.centre.x);
            const double a1 = std::atan2(c.pts[1].y - c.centre.y, c.pts[1].x - c.centre.x);
            double sweep = c.ccw ? a1 - a0 : a0 - a1;
            while (sweep <= 1e-12) {
                sweep += 2 * kPi;
            }
            for (int q = 0; q < 4; ++q) {
                const double ang = q * kPi / 2;
                double rel = c.ccw ? ang - a0 : a0 - ang;
                while (rel < 0) {
                    rel += 2 * kPi;
                }
                while (rel >= 2 * kPi) {
                    rel -= 2 * kPi;
                }
                if (rel <= sweep) {
                    addBounds(out.bounds, any,
                              {c.centre.x + c.radius * std::cos(ang), c.centre.y + c.radius * std::sin(ang)});
                }
            }
        }
    }
    return result;
}

Result<Box3> projectedBounds(std::span<const Shape> shapes, const HlrView& view)
{
    auto frame = frameOf(view);
    if (!frame) {
        return tl::unexpected(frame.error());
    }
    return detail::guarded(kWhere, [&]() -> Result<Box3> {
        Bnd_Box box;
        for (const Shape& s : shapes) {
            if (!s.isNull()) {
                BRepBndLib::AddOptimal(detail::occt(s), box, false, false);
            }
        }
        if (box.IsVoid()) {
            return emptyBox();
        }
        double x0, y0, z0, x1, y1, z1;
        box.Get(x0, y0, z0, x1, y1, z1);
        const Frame& f = *frame;
        Box3 out = emptyBox();
        bool any = false;
        for (int i = 0; i < 8; ++i) {
            const gp_Pnt p(i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0);
            const Vec2 q = project(f, p);
            const double z = -p.XYZ().Dot(f.dir.XYZ());
            if (!any) {
                out.min = out.max = {q.x, q.y, z};
                any = true;
            } else {
                out.min = {std::min(out.min.x, q.x), std::min(out.min.y, q.y), std::min(out.min.z, z)};
                out.max = {std::max(out.max.x, q.x), std::max(out.max.y, q.y), std::max(out.max.z, z)};
            }
        }
        return out;
    });
}

} // namespace ray::kernel
