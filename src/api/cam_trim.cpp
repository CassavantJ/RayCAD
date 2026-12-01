// Toolpath trimming in the CAM workspace (ray_api/cam_trim.h, feature gap B16).
#include <ray_api/cam_trim.h>

#include "../cam/toolpath_edit.h"
#include "json.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>

namespace ray::api::cam_trim {
namespace {

std::string mm(double v)
{
    std::ostringstream s;
    s.setf(std::ios::fixed);
    s.precision(3);
    s << (std::abs(v) < 0.0005 ? 0.0 : v);
    std::string t = s.str();
    while (!t.empty() && t.back() == '0')
        t.pop_back();
    if (!t.empty() && t.back() == '.')
        t.pop_back();
    return t;
}

Vec3 sub(Vec3 a, Vec3 b)
{
    return Vec3{a.x - b.x, a.y - b.y, a.z - b.z};
}
double dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 cross(Vec3 a, Vec3 b)
{
    return Vec3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double norm(Vec3 a)
{
    return std::sqrt(dot(a, a));
}
Vec3 scaled(Vec3 a, double s)
{
    return Vec3{a.x * s, a.y * s, a.z * s};
}

} // namespace

std::vector<Pass> passesOf(const cam::Toolpath& path)
{
    std::vector<Pass> out;
    for (const cam::trim::PassSpan& p : cam::trim::passesOf(path))
        out.push_back(Pass{static_cast<std::uint32_t>(p.first), static_cast<std::uint32_t>(p.last)});
    return out;
}

std::optional<std::size_t> passOfMove(const std::vector<Pass>& passes, std::uint32_t move)
{
    const auto it = std::upper_bound(passes.begin(), passes.end(), move,
                                     [](std::uint32_t m, const Pass& p) { return m < p.first; });
    if (it == passes.begin() || move > (it - 1)->last)
        return std::nullopt;
    return static_cast<std::size_t>((it - 1) - passes.begin());
}

std::optional<std::size_t> matchPass(const cam::Toolpath& path, Vec3 at, double toolDiameter)
{
    // As the engine matches (toolpath_edit.h MATCHING), each move sampled at its ends and quarters: for the marks.
    const std::vector<cam::trim::PassSpan> passes = cam::trim::passesOf(path);
    const double tol = cam::trim::passTolerance(toolDiameter);
    std::optional<std::size_t> best;
    double bestD = tol;
    for (std::size_t k = 0; k < passes.size(); ++k) {
        bool cuts = false;
        for (std::size_t i = passes[k].first; i <= passes[k].last; ++i)
            cuts = cuts || path.moves[i].role == cam::MoveRole::Cut;
        for (std::size_t i = passes[k].first; i <= passes[k].last; ++i) {
            if (cuts && path.moves[i].role != cam::MoveRole::Cut)
                continue;
            const Vec3 s = cam::trim::startOfMove(path, i);
            const Vec3 sm{s.x / kNmPerMm, s.y / kNmPerMm, s.z / kNmPerMm};
            const cam::Move& m = path.moves[i];
            const Vec3 e{toMm(m.x), toMm(m.y), toMm(m.z)};
            const Vec3 mid = cam::trim::middleOfMove(path, i);
            for (const Vec3& q : {sm, mid, e, Vec3{(sm.x + mid.x) / 2, (sm.y + mid.y) / 2, (sm.z + mid.z) / 2},
                                  Vec3{(mid.x + e.x) / 2, (mid.y + e.y) / 2, (mid.z + e.z) / 2}}) {
                const double d = norm(sub(q, at));
                if (d <= bestD) {
                    bestD = d;
                    best = k;
                }
            }
        }
    }
    return best;
}

std::string passEditJson(const cam::Toolpath& path, std::size_t pass, std::uint32_t pickedMove, Vec3* at)
{
    const std::vector<cam::trim::PassSpan> passes = cam::trim::passesOf(path);
    if (pass >= passes.size())
        return {};
    const Vec3 p = cam::trim::pickPoint(path, passes[pass], pickedMove);
    if (at != nullptr)
        *at = p;
    // To the micrometre: the matching tolerance is 50 times that.
    const auto um = [](double v) {
        return json::Value::number(std::round(v * 1000.0) / 1000.0);
    };
    json::Value v = json::Value::object();
    v.set("kind", json::Value::string("pass"));
    v.set("x", um(p.x));
    v.set("y", um(p.y));
    v.set("z", um(p.z));
    v.set("pass", json::Value::integer(static_cast<std::int64_t>(pass)));
    v.set("moves", json::Value::integer(static_cast<std::int64_t>(passes[pass].last - passes[pass].first + 1)));
    return json::canonical(v);
}

std::string regionEditJson(const std::vector<Vec2>& polygon, std::optional<double> zMin, std::optional<double> zMax)
{
    const auto um = [](double v) {
        return json::Value::number(std::round(v * 1000.0) / 1000.0);
    };
    json::Value points = json::Value::array();
    for (const Vec2& p : polygon)
        points.push(json::Value::array({um(p.x), um(p.y)}));
    json::Value v = json::Value::object();
    v.set("kind", json::Value::string("region"));
    v.set("polygon", std::move(points));
    if (zMin)
        v.set("zMin", um(*zMin));
    if (zMax)
        v.set("zMax", um(*zMax));
    return json::canonical(v);
}

std::optional<EditInfo> editInfo(const std::string& text)
{
    auto e = cam::trim::editFromJson(text);
    if (!e)
        return std::nullopt;
    EditInfo out;
    auto parsed = json::parse(text);
    out.json = parsed ? json::canonical(*parsed) : text;
    if (const auto* p = std::get_if<cam::trim::RemovePass>(&*e)) {
        out.at = p->at;
        out.text = "Pass through X" + mm(p->at.x) + " Y" + mm(p->at.y) + " Z" + mm(p->at.z);
    } else {
        const auto& r = std::get<cam::trim::RemoveRegion>(*e);
        out.region = true;
        out.polygon = r.polygon;
        out.text = "Region of " + std::to_string(r.polygon.size()) + " points";
        if (r.zMin || r.zMax)
            out.text += ", Z " + (r.zMin ? mm(*r.zMin) : std::string("...")) + " to " +
                        (r.zMax ? mm(*r.zMax) : std::string("..."));
    }
    return out;
}

std::vector<EditInfo> storedEdits(const cam::Operation& op)
{
    std::vector<EditInfo> out;
    if (op.extraJson.find(cam::trim::kEditsKey) == std::string::npos)
        return out;
    auto v = json::parse(op.extraJson);
    if (!v || !v->isObject())
        return out;
    const json::Value* list = v->find(cam::trim::kEditsKey);
    if (list == nullptr || !list->isArray())
        return out;
    for (const json::Value& item : list->asArray()) {
        if (auto e = editInfo(json::canonical(item)))
            out.push_back(std::move(*e));
    }
    return out;
}

std::string trimArgsJson(const OperationId& op, const std::vector<std::string>& edits)
{
    json::Value list = json::Value::array();
    for (const std::string& e : edits) {
        if (auto v = json::parse(e))
            list.push(std::move(*v));
    }
    json::Value args = json::Value::object();
    args.set("id", json::Value::string(op.value.toString()));
    args.set("edits", std::move(list));
    return json::canonical(args);
}

bool isNote(std::string_view warning)
{
    return cam::trim::isNote(warning);
}

std::vector<std::string> withoutNotes(const std::vector<std::string>& warnings)
{
    std::vector<std::string> out;
    for (const std::string& w : warnings)
        if (!isNote(w))
            out.push_back(w);
    return out;
}

std::vector<std::string> notesOf(const std::vector<std::string>& warnings)
{
    std::vector<std::string> out;
    for (const std::string& w : warnings)
        if (isNote(w))
            out.push_back(w);
    return out;
}

std::optional<Xform> modelFromWcs(const cam::Toolpath& path, const sim::Backplot& backplot)
{
    // Each move's end in the WCS and where the backplot drew it (the last vertex of the move).
    struct Pair {
        Vec3 wcs, model;
    };
    std::vector<Pair> pairs;
    const std::size_t n = std::min(path.moves.size() + 1, backplot.moveFirstVertex.size());
    for (std::size_t m = 0; m + 1 < n; ++m) {
        const std::uint32_t end = backplot.moveFirstVertex[m + 1];
        if (end == 0 || end > backplot.lineVertices.size())
            continue;
        const sim::BackplotVertex& v = backplot.lineVertices[end - 1];
        const cam::Move& mv = path.moves[m];
        if (mv.kind != cam::MoveKind::Rapid && mv.kind != cam::MoveKind::Linear && mv.kind != cam::MoveKind::ArcCW &&
            mv.kind != cam::MoveKind::ArcCCW)
            continue; // a cycle's vertices end where the cycle returns, not at its hole bottom
        pairs.push_back(Pair{Vec3{toMm(mv.x), toMm(mv.y), toMm(mv.z)}, Vec3{v.x, v.y, v.z}});
    }
    if (pairs.empty())
        return std::nullopt;
    const Pair a = pairs.front();
    Pair b = a;
    double far = 0;
    for (const Pair& p : pairs) {
        const double d = norm(sub(p.wcs, a.wcs));
        if (d > far) {
            far = d;
            b = p;
        }
    }
    Xform x = Xform::identity();
    const auto translationOnly = [&] {
        x.m[3] = a.model.x - a.wcs.x;
        x.m[7] = a.model.y - a.wcs.y;
        x.m[11] = a.model.z - a.wcs.z;
        return x;
    };
    if (far < 1e-6)
        return translationOnly();
    const Vec3 ab = sub(b.wcs, a.wcs);
    Pair c = a;
    double off = 0;
    for (const Pair& p : pairs) {
        const double d = norm(cross(ab, sub(p.wcs, a.wcs))) / far;
        if (d > off) {
            off = d;
            c = p;
        }
    }
    if (off < 1e-3 * std::max(1.0, far))
        return translationOnly();
    // Orthonormal frames of the triangle in both, then R = F E^T.
    const auto frame = [](Vec3 p, Vec3 q, Vec3 r) {
        const Vec3 e1 = scaled(sub(q, p), 1.0 / norm(sub(q, p)));
        Vec3 e3 = cross(sub(q, p), sub(r, p));
        e3 = scaled(e3, 1.0 / norm(e3));
        const Vec3 e2 = cross(e3, e1);
        return std::array<Vec3, 3>{e1, e2, e3};
    };
    const auto e = frame(a.wcs, b.wcs, c.wcs);
    const auto f = frame(a.model, b.model, c.model);
    double r[3][3];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            const auto comp = [](Vec3 v, int k) {
                return k == 0 ? v.x : k == 1 ? v.y : v.z;
            };
            r[i][j] = comp(f[0], i) * comp(e[0], j) + comp(f[1], i) * comp(e[1], j) + comp(f[2], i) * comp(e[2], j);
        }
    }
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            x.m[i * 4 + j] = r[i][j];
    const Vec3 ra =
        apply(Xform{{r[0][0], r[0][1], r[0][2], 0, r[1][0], r[1][1], r[1][2], 0, r[2][0], r[2][1], r[2][2], 0}}, a.wcs);
    x.m[3] = a.model.x - ra.x;
    x.m[7] = a.model.y - ra.y;
    x.m[11] = a.model.z - ra.z;
    return x;
}

Vec3 apply(const Xform& x, Vec3 p)
{
    return Vec3{x.m[0] * p.x + x.m[1] * p.y + x.m[2] * p.z + x.m[3],
                x.m[4] * p.x + x.m[5] * p.y + x.m[6] * p.z + x.m[7],
                x.m[8] * p.x + x.m[9] * p.y + x.m[10] * p.z + x.m[11]};
}

Vec3 applyInverse(const Xform& x, Vec3 p)
{
    const Vec3 d{p.x - x.m[3], p.y - x.m[7], p.z - x.m[11]};
    return Vec3{x.m[0] * d.x + x.m[4] * d.y + x.m[8] * d.z, x.m[1] * d.x + x.m[5] * d.y + x.m[9] * d.z,
                x.m[2] * d.x + x.m[6] * d.y + x.m[10] * d.z};
}

} // namespace ray::api::cam_trim
