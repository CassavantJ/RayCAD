// Areas bounded by picked edges (edge_areas.h).
#include "edge_areas.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <span>

namespace ray::cam::ops {

namespace {

using geom2d::Path;
using geom2d::Pt;
using geom2d::Region;
using geom2d::Regions;
using geom2d::Where;

tl::unexpected<Error> invalid(std::string message)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(message), {}});
}

std::string mmText(Nm nm)
{
    // Up to three decimals, trailing zeros dropped ("12.5", "-3", "0.025").
    const bool negative = nm < 0;
    const std::int64_t um = (std::llabs(nm) + 500) / 1000;
    std::string s = std::to_string(um / 1000);
    const std::int64_t frac = um % 1000;
    if (frac != 0) {
        char buf[8];
        std::snprintf(buf, sizeof buf, ".%03lld", static_cast<long long>(frac));
        std::string f = buf;
        while (!f.empty() && f.back() == '0') {
            f.pop_back();
        }
        s += f;
    }
    return (negative && um != 0 ? "-" : "") + s;
}

std::string at(Pt p)
{
    return "X" + mmText(p.x) + " Y" + mmText(p.y);
}

Region rectangle(Pt lo, Pt hi)
{
    Path p;
    p.start = lo;
    p.closed = true;
    for (const Pt& q : {Pt{hi.x, lo.y}, hi, Pt{lo.x, hi.y}, lo}) {
        p.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, q, {}, 0});
    }
    return geom2d::canonicalize(Region{geom2d::canonicalize(std::move(p)), {}});
}

// The arc length at the middle of the path's longest span.
double middleOfLongestSpan(const Path& path)
{
    double s = 0, best = -1, bestMid = 0;
    Pt from = path.start;
    for (const geom2d::Span& sp : path.spans) {
        const double dx = static_cast<double>(sp.end.x - from.x), dy = static_cast<double>(sp.end.y - from.y);
        const double len = sp.kind == geom2d::SpanKind::Line
                               ? std::sqrt(dx * dx + dy * dy)
                               : static_cast<double>(sp.radius) * geom2d::sweepOf(from, sp);
        if (len > best) {
            best = len;
            bestMid = s + len / 2;
        }
        s += len;
        from = sp.end;
    }
    return bestMid;
}

// The strips across the OPEN runs of a closed loop (edge_areas.h): the runs where `above` has no material
// kEdgeAreaOpenProbeNm across the loop on the material's side (`left` of the loop's direction, or right), each run
// swept `width` to that side. The pieces and probes are an open pocket's (adaptive2d openFootprint, pocket2d's).
Result<Regions> openStrips(const Path& loop, const Regions& above, bool left, Nm width, JobContext& ctx)
{
    Regions out;
    const double len = geom2d::length(loop);
    if (!(len > 0) || width <= 0) {
        return out;
    }
    constexpr Nm kOpenPiece = 1'000'000; // the loop probed in pieces of at most 1 mm
    std::vector<double> sAt{0.0};
    Pt from = loop.start;
    for (const geom2d::Span& sp : loop.spans) {
        const double dx = static_cast<double>(sp.end.x - from.x), dy = static_cast<double>(sp.end.y - from.y);
        const double ls = sp.kind == geom2d::SpanKind::Line
                              ? std::sqrt(dx * dx + dy * dy)
                              : static_cast<double>(sp.radius) * geom2d::sweepOf(from, sp);
        const double s0 = sAt.back();
        const std::size_t m =
            std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(ls / static_cast<double>(kOpenPiece))));
        for (std::size_t i = 1; i <= m; ++i) {
            sAt.push_back(s0 + ls * static_cast<double>(i) / static_cast<double>(m));
        }
        from = sp.end;
    }
    const std::size_t n = sAt.size() - 1;
    std::vector<bool> isOpen(n, false);
    const double d = static_cast<double>(kEdgeAreaOpenProbeNm) * (left ? 1.0 : -1.0);
    for (std::size_t j = 0; j < n; ++j) {
        const double sm = std::min(len, (sAt[j] + sAt[j + 1]) / 2);
        const Pt p = geom2d::pointAt(loop, sm);
        const Vec2 t = geom2d::tangentAt(loop, sm);
        const Pt probe{p.x - geom2d::roundNm(t.y * d), p.y + geom2d::roundNm(t.x * d)};
        isOpen[j] = geom2d::locate(probe, above) == Where::Outside;
    }
    std::vector<Path> runs;
    if (std::all_of(isOpen.begin(), isOpen.end(), [](bool b) { return b; })) {
        runs.push_back(loop);
    } else {
        std::size_t first = 0;
        while (isOpen[first]) {
            ++first;
        }
        const auto boundary = [&](std::size_t q) {
            return q >= n ? len + sAt[q - n] : sAt[q];
        };
        for (std::size_t k = 1; k <= n; ++k) {
            if (!isOpen[(first + k) % n]) {
                continue;
            }
            std::size_t end = k;
            while (end + 1 <= n && isOpen[(first + end + 1) % n]) {
                ++end;
            }
            // The run, one piece longer at each end: where it meets the wall still standing, the piece that holds
            // the corner may have been probed on the wall's side. Over that wall the strip adds nothing (the area
            // at each depth is the footprint less the material).
            double s0 = boundary(first + k) - static_cast<double>(kOpenPiece);
            double s1 = boundary(first + end + 1) + static_cast<double>(kOpenPiece);
            if (s1 - s0 >= len) {
                runs.clear();
                runs.push_back(loop);
                break;
            }
            if (s0 < 0) {
                s0 += len;
                s1 += len;
            }
            const double wrap = s0 >= len ? len : 0;
            runs.push_back(geom2d::subPath(loop, s0 - wrap, s1 - wrap));
            k = end;
        }
    }
    const geom2d::Side side = left ? geom2d::Side::Left : geom2d::Side::Right;
    for (const Path& run : runs) {
        if (auto ok = ctx.cancel.check(); !ok) {
            return tl::unexpected(ok.error());
        }
        geom2d::Paths off;
        if (!run.closed) {
            auto o = geom2d::offsetOpen(run, width, side, ctx);
            if (!o) {
                return tl::unexpected(o.error());
            }
            off = std::move(*o);
        }
        Regions strip;
        if (off.size() == 1 && !off[0].spans.empty()) {
            const Path back = geom2d::reverse(off[0]);
            Path band;
            band.start = run.start;
            band.spans = run.spans;
            band.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, back.start, {}, 0});
            band.spans.insert(band.spans.end(), back.spans.begin(), back.spans.end());
            band.spans.push_back(geom2d::Span{geom2d::SpanKind::Line, run.start, {}, 0});
            band.closed = true;
            const Region r = geom2d::canonicalize(Region{geom2d::canonicalize(std::move(band)), {}});
            auto u = geom2d::unite(Regions{r}, Regions{}, ctx);
            if (!u) {
                return tl::unexpected(u.error());
            }
            strip = std::move(*u);
        } else {
            auto swept = geom2d::sweptArea(std::span<const Path>(&run, 1), width, ctx);
            if (!swept) {
                return tl::unexpected(swept.error());
            }
            strip = std::move(*swept);
        }
        auto u = geom2d::unite(out, strip, ctx);
        if (!u) {
            return tl::unexpected(u.error());
        }
        out = std::move(*u);
    }
    return out;
}

} // namespace

Result<std::vector<EdgeArea>> edgeAreas(const ResolvedGeometry& g, Nm bottomOffset, Nm runOut, JobContext& ctx)
{
    if (g.selected.empty()) {
        return invalid("Pick the edges that bound each area: a closed outline of the part, or of a hole or slot "
                       "through it");
    }
    if (g.selectedShapeIndex.size() != g.selected.size()) {
        return tl::unexpected(Error{ErrorCode::Internal, "The selection and its part indices differ in length", {}});
    }
    // The picked edges by part body, in selection order; the first selection of each edge.
    std::map<std::size_t, std::vector<kernel::SubId>> byPart;
    std::map<std::pair<std::size_t, std::uint32_t>, std::size_t> firstPick;
    for (std::size_t i = 0; i < g.selected.size(); ++i) {
        const kernel::SubId sub = g.selected[i];
        const int partIndex = g.selectedShapeIndex[i];
        if (partIndex < 0 || static_cast<std::size_t>(partIndex) >= g.partShapes.size()) {
            return tl::unexpected(Error{ErrorCode::Internal, "A selection lies on no part body", {}});
        }
        if (sub.kind != kernel::SubKind::Edge) {
            return invalid("Selection " + std::to_string(i + 1) +
                           " is not an edge: with the area bounded by picked edges, pick the edges of a closed "
                           "outline (or choose floor faces)");
        }
        const std::size_t part = static_cast<std::size_t>(partIndex);
        if (firstPick.emplace(std::make_pair(part, sub.index), i).second) {
            byPart[part].push_back(sub);
        }
    }
    const Nm stockTop = toNm(g.stockBounds.max.z);
    const Pt lo{toNm(g.stockBounds.min.x) - runOut, toNm(g.stockBounds.min.y) - runOut};
    const Pt hi{toNm(g.stockBounds.max.x) + runOut, toNm(g.stockBounds.max.y) + runOut};
    const Region stockOutline = rectangle(lo, hi);
    std::vector<EdgeArea> out;
    for (const auto& [part, edges] : byPart) {
        if (auto ok = ctx.cancel.check(); !ok) {
            return tl::unexpected(ok.error());
        }
        const kernel::Shape& shape = g.partShapes[part];
        geom2d::ChainOptions options;
        options.tangentExtend = false;
        auto chains = geom2d::chainEdges(shape, std::span<const kernel::SubId>(edges), g.wcsFromModel, options, ctx);
        if (!chains) {
            return tl::unexpected(chains.error());
        }
        for (const geom2d::Chain& chain : *chains) {
            const std::string here = "the edges at Z" + mmText(chain.zMin) + " from " + at(chain.path.start);
            if (!chain.path.closed) {
                return invalid("The picked " + here.substr(4) +
                               " do not close: pick every edge of the outline, so that it bounds an area");
            }
            std::size_t selection = g.selected.size();
            for (const kernel::SubId& e : chain.edges) {
                if (const auto it = firstPick.find({part, e.index}); it != firstPick.end()) {
                    selection = std::min(selection, it->second);
                }
            }
            // Gap B7: sketch curves have no material beside them: the area is the chain's inside (a pocket, a hole or
            // a slot drawn in the sketch).
            const bool sketch = part >= g.sketchShapesFrom;
            // The side of the material (contour2d.h SIDE): probes either side of the longest span's middle.
            const double s = middleOfLongestSpan(chain.path);
            const Pt p = geom2d::pointAt(chain.path, s);
            const Vec2 t = geom2d::tangentAt(chain.path, s);
            const double d = static_cast<double>(kEdgeAreaProbeNm);
            const Pt inside{p.x - geom2d::roundNm(t.y * d), p.y + geom2d::roundNm(t.x * d)}; // counter-clockwise: left
            const Pt outsideProbe{p.x + geom2d::roundNm(t.y * d), p.y - geom2d::roundNm(t.x * d)};
            int side = sketch ? -1 : 0; // 1: material inside the chain; -1: outside it
            for (const Nm z : {chain.zMin, chain.zMax - kEdgeAreaProbeBelowNm}) {
                if (side != 0) {
                    break;
                }
                auto slice = geom2d::sliceRegions(shape, g.wcsFromModel, z, ctx);
                if (!slice) {
                    return tl::unexpected(slice.error());
                }
                const bool in = geom2d::locate(inside, *slice) == Where::Inside;
                const bool outMaterial = geom2d::locate(outsideProbe, *slice) == Where::Inside;
                if (in != outMaterial) {
                    side = in ? 1 : -1;
                    break;
                }
            }
            if (side == 0) {
                return invalid("Cannot tell which side of " + here +
                               " the part is on (material on both sides or neither): pick the edges of an outline "
                               "with the part on one side");
            }
            EdgeArea a;
            a.part = part;
            a.selection = selection;
            a.chainZ = chain.zMin;
            a.floor = chain.zMin + bottomOffset;
            if (a.floor >= stockTop) {
                return invalid("The floor of the area bounded by " + here + " (Z" + mmText(a.floor) +
                               ") is not below the stock top (Z" + mmText(stockTop) +
                               "): make the bottom offset smaller");
            }
            a.loop = geom2d::canonicalize(Region{chain.path, {}});
            a.outside = side > 0;
            if (a.outside) {
                auto ring = geom2d::subtract(Regions{stockOutline}, Regions{a.loop}, ctx);
                if (!ring) {
                    return tl::unexpected(ring.error());
                }
                if (ring->size() != 1) {
                    return invalid("The outline " + here.substr(4) +
                                   " does not lie inside the stock: there is no single area round it");
                }
                a.footprint = std::move(*ring);
            } else {
                a.footprint = Regions{a.loop};
            }
            a.floorRegion = a.footprint.front();
            // THE OPEN RUNS: where nothing rises above the floor on the material's side, the area runs on across the
            // chain (as an open pocket's strip past its open edges).
            if (runOut > 0 && !sketch) {
                auto above = geom2d::sliceRegions(shape, g.wcsFromModel, a.floor, ctx);
                if (!above) {
                    return tl::unexpected(above.error());
                }
                auto strips = openStrips(a.loop.outer, *above, a.outside, runOut, ctx);
                if (!strips) {
                    return tl::unexpected(strips.error());
                }
                if (!strips->empty()) {
                    auto grown = geom2d::unite(a.footprint, *strips, ctx);
                    if (!grown) {
                        return tl::unexpected(grown.error());
                    }
                    a.footprint = std::move(*grown);
                }
            }
            a.where = std::string(a.outside ? "the area outside " : "the area inside ") + here;
            out.push_back(std::move(a));
        }
    }
    return out;
}

} // namespace ray::cam::ops
