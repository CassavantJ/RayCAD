// Rest machining within a setup (rest.h, gap A2): the parameters, the material left, what is worth cutting, and the
// stretches of a ring kept. Deterministic: integer nanometres (geom2d), std::map and sorted vectors only.
#include "rest.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <utility>

namespace ray::cam::ops::rest {

namespace {

tl::unexpected<Error> invalid(std::string message)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(message), {}});
}

} // namespace

Result<Params> readParams(const OpParams& p)
{
    Params out;
    const std::string& mode = p.text("restMachining");
    out.mode = mode == "previous" ? Mode::Previous : mode == "tool" ? Mode::Tool : Mode::Off;
    if (out.mode != Mode::Tool) {
        return out;
    }
    const double d = p.number("restToolDiameter");
    const double cr = p.number("restToolCornerRadius");
    if (!(d > 0) || !std::isfinite(d)) {
        return invalid("Rest machining after a larger tool needs that tool's diameter: set 'Earlier tool diameter'");
    }
    if (!(cr >= 0) || !std::isfinite(cr) || cr > d / 2 + 1e-9) {
        return invalid("The earlier tool's corner radius is more than half its diameter: set 'Earlier tool corner "
                       "radius' to at most half of 'Earlier tool diameter'");
    }
    out.toolRadius = toNm(d) / 2;
    out.toolCornerRadius = std::min(toNm(cr), out.toolRadius);
    return out;
}

const geom2d::Regions* SliceMaterial::at(Nm z) const
{
    // `above` is ordered highest first: the first entry at or below z.
    for (const auto& [level, m] : above) {
        if (level <= z) {
            return &m;
        }
    }
    return nullptr;
}

Result<SliceMaterial> sliceMaterial(const ResolvedGeometry& geom, const geom2d::Regions& box, JobContext& ctx)
{
    SliceMaterial out;
    const auto& slices = geom.stockSlices;
    if (!slices || slices->empty()) {
        return out;
    }
    // By Z, highest first; the union of every slice at that Z and above.
    std::map<Nm, std::vector<kernel::ProfileLoop>, std::greater<>> byZ;
    for (const auto& [z, loops] : *slices) {
        if (!std::isfinite(z) || std::abs(z) > 1e6) {
            return invalid("The in-process stock has a slice at a height that is not a usable number");
        }
        auto& into = byZ[toNm(z)];
        into.insert(into.end(), loops.begin(), loops.end());
    }
    geom2d::Regions above;
    for (const auto& [z, loops] : byZ) {
        if (auto st = ctx.cancel.check(); !st) {
            return tl::unexpected(st.error());
        }
        auto here = geom2d::regionsFromLoops(loops, ctx);
        if (!here) {
            return tl::unexpected(here.error());
        }
        if (above.empty()) {
            above = std::move(*here);
        } else if (!here->empty()) {
            auto united = geom2d::unite(above, *here, ctx);
            if (!united) {
                return tl::unexpected(united.error());
            }
            above = std::move(*united);
        }
        out.above.emplace(z, above);
        auto free = geom2d::subtract(box, above, ctx);
        if (!free) {
            return tl::unexpected(free.error());
        }
        if (!free->empty()) {
            out.cleared.push_back(link::Cleared{z, std::move(*free)});
        }
    }
    return out;
}

Result<geom2d::Regions> toolCleared(const geom2d::Regions& area, const Params& p, Nm keep, JobContext& ctx)
{
    auto centres = geom2d::offset(area, -(p.toolRadius + keep), ctx);
    if (!centres) {
        return tl::unexpected(centres.error());
    }
    if (centres->empty()) {
        return geom2d::Regions{};
    }
    // The flat's reach at the tip, less the margin (a negative grow is a shrink: never more than was cleared).
    return geom2d::offset(*centres, p.toolRadius - p.toolCornerRadius - kToolMarginNm, ctx);
}

Result<geom2d::Regions> worthCutting(const geom2d::Regions& material, const geom2d::Regions& reach, JobContext& ctx)
{
    auto inside = geom2d::intersect(material, reach, ctx);
    if (!inside) {
        return tl::unexpected(inside.error());
    }
    if (inside->empty()) {
        return geom2d::Regions{};
    }
    return geom2d::offset(*inside, -kThinNm, ctx);
}

std::vector<geom2d::Path> keptStretches(const geom2d::Path& loop, const geom2d::Regions& zone)
{
    const double length = geom2d::length(loop);
    if (!(length > 0) || zone.empty()) {
        return {};
    }
    const std::size_t n =
        std::max<std::size_t>(8, static_cast<std::size_t>(std::ceil(length / static_cast<double>(kSampleNm))));
    const double step = length / static_cast<double>(n);
    std::vector<bool> in(n);
    bool any = false, all = true;
    for (std::size_t i = 0; i < n; ++i) {
        in[i] = geom2d::locate(geom2d::pointAt(loop, step * static_cast<double>(i)), zone) != geom2d::Where::Outside;
        any = any || in[i];
        all = all && in[i];
    }
    if (all) {
        return {loop};
    }
    if (!any) {
        return {};
    }
    // The arc lengths of the span ends (0 and the length included), for moving a stretch's ends onto them.
    std::vector<double> ends{0.0};
    {
        geom2d::Pt from = loop.start;
        double s = 0;
        for (const geom2d::Span& sp : loop.spans) {
            const double dx = static_cast<double>(sp.end.x - from.x), dy = static_cast<double>(sp.end.y - from.y);
            s += sp.kind == geom2d::SpanKind::Line ? std::sqrt(dx * dx + dy * dy)
                                                   : static_cast<double>(sp.radius) * geom2d::sweepOf(from, sp);
            ends.push_back(std::min(s, length));
            from = sp.end;
        }
        ends.back() = length;
    }
    const double snap = static_cast<double>(kSnapNm);
    // The span end nearest below (lower: the smallest within reach) or above (the largest), on any turn of the loop.
    const auto snapped = [&](double s, bool lower) {
        const double turn = std::floor(s / length) * length;
        double best = s;
        bool found = false;
        for (const double base : {turn - length, turn, turn + length}) {
            for (const double e : ends) {
                const double v = base + e;
                if (std::abs(v - s) <= snap && (!found || (lower ? v < best : v > best))) {
                    best = v;
                    found = true;
                }
            }
        }
        return best;
    };
    // Runs of points inside, starting after a point outside so a run that wraps round the start stays whole.
    std::size_t first = 0;
    while (in[first]) {
        ++first;
    }
    std::vector<geom2d::Path> out;
    for (std::size_t k = 1; k <= n; ++k) {
        if (!in[(first + k) % n]) {
            continue;
        }
        std::size_t last = k;
        while (last + 1 <= n && in[(first + last + 1) % n]) {
            ++last;
        }
        double s0 = step * static_cast<double>(first + k - 1);
        double s1 = step * static_cast<double>(first + last + 1);
        s0 = snapped(s0, true);
        s1 = snapped(s1, false);
        s1 = std::min(s1, s0 + length);
        const double turn = std::floor(s0 / length) * length;
        s0 -= turn;
        s1 -= turn;
        if (s1 > s0) {
            out.push_back(geom2d::subPath(loop, s0, s1));
        }
        k = last;
    }
    return out;
}

} // namespace ray::cam::ops::rest
