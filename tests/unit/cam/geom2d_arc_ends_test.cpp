// geom2d's arc spans as the toolpath takes them (shared-code fix found by flatarea3d): inside a path of more than one
// span no arc ends where it starts (geom2d reads such an arc as a whole circle, and a control cuts it as one), and both
// ends of every arc lie within 1.25 nm of its circle (the toolpath IR and its invariant checker allow 2 nm).
//
// The cases are the ones flatarea3d met: the rings inside the room left round a tessellated silhouette grown by the
// tool radius (many arcs of one radius about vertices nanometres to micrometres apart, joined by lines and by each
// other nearly tangentially; their junctions came out up to 59 nm off the arcs' circles), and those rings started at
// each vertex (startAt) at the arc length a caller sums along the path, which left an arc from the start to the start
// at the end of the path when the vertex lay off the next arc's circle by a nanometre.
#include "geom2d_test_util.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace ray::cam::geom2d::test {
namespace {

struct ArcDefects {
    int zeroArcs = 0;      // arcs whose end equals their start in a path of more than one span
    double worstEnd = 0;   // nm, the largest distance of an arc end from its circle
    double worstSweep = 0; // radians, the largest sweep of an arc shorter (chord) than 1 um
};
void addDefects(const Path& p, ArcDefects& d)
{
    Pt cur = p.start;
    for (const Span& s : p.spans) {
        if (s.kind != SpanKind::Line) {
            if (s.end == cur && p.spans.size() > 1)
                ++d.zeroArcs;
            const double r = static_cast<double>(s.radius);
            d.worstEnd = std::max(d.worstEnd, std::abs(dist(p2(cur), p2(s.centre)) - r));
            d.worstEnd = std::max(d.worstEnd, std::abs(dist(p2(s.end), p2(s.centre)) - r));
            if (s.end != cur && dist(p2(cur), p2(s.end)) < 1000.0)
                d.worstSweep = std::max(d.worstSweep, sweepOf(cur, s));
        }
        cur = s.end;
    }
}
ArcDefects defectsOf(const Regions& rs)
{
    ArcDefects d;
    for (const Region& r : rs) {
        addDefects(r.outer, d);
        for (const Path& h : r.holes)
            addDefects(h, d);
    }
    return d;
}

// A convex polygon of n vertices round (cx, cy) at radius about r, each vertex moved by up to `jitter` nm in a
// deterministic pattern (a mesh's silhouette: short edges, vertices on no common circle).
Path silhouette(Pt c, double r, int n, double jitter, std::uint32_t seed)
{
    std::uint32_t s = seed;
    const auto next = [&] {
        s = s * 1664525u + 1013904223u;
        return static_cast<double>(s >> 8) / static_cast<double>(1u << 24); // [0, 1)
    };
    Path p;
    p.closed = true;
    for (int i = 0; i < n; ++i) {
        const double a = 2.0 * kPiD * static_cast<double>(i) / static_cast<double>(n);
        const double rr = r + (next() - 0.5) * 2.0 * jitter;
        const Pt q{c.x + static_cast<Coord>(std::llround(rr * std::cos(a))),
                   c.y + static_cast<Coord>(std::llround(rr * std::sin(a)))};
        if (i == 0)
            p.start = q;
        else
            p.spans.push_back(line(q));
        // Half the vertices come with a second one 20 to 300 nm on along the outline (triangles' shadows meeting).
        if (next() < 0.5) {
            const double along = 20.0 + next() * 280.0, across = (next() - 0.5) * 60.0;
            p.spans.push_back(
                line(Pt{q.x + static_cast<Coord>(std::llround(-along * std::sin(a) + across * std::cos(a))),
                        q.y + static_cast<Coord>(std::llround(along * std::cos(a) + across * std::sin(a)))}));
        }
    }
    p.spans.push_back(line(p.start));
    return p;
}

// flatarea3d's room and rings: a 100 x 100 mm area less two silhouettes grown by the tool radius, shrunk by k
// stepovers.
std::vector<Regions> rings(int n, double jitter, std::uint32_t seed, Coord grow, Coord step, int count)
{
    JobContext ctx;
    Regions shadow{region(silhouette({35 * kMm, 50 * kMm}, 18.0 * kMm, n, jitter, seed)),
                   region(silhouette({66 * kMm, 47 * kMm}, 9.5 * kMm, n / 2, jitter, seed + 7))};
    shadow = take(unite(shadow, {}, ctx));
    const Regions obstacle = take(offset(shadow, grow, ctx));
    const Regions room = take(subtract({region(rect(0, 0, 100 * kMm, 100 * kMm))}, obstacle, ctx));
    std::vector<Regions> out{room};
    for (int k = 1; k <= count; ++k)
        out.push_back(take(offset(room, -k * step, ctx)));
    return out;
}

std::vector<Path> closedPaths(const std::vector<Regions>& all)
{
    std::vector<Path> out;
    for (const Regions& rs : all)
        for (const Region& r : rs) {
            out.push_back(r.outer);
            for (const Path& h : r.holes)
                out.push_back(h);
        }
    return out;
}

} // namespace

TEST_CASE("offsets of nearly tangent curves: every arc end within 1.25 nm of its circle", "[geom2d][offset][arcends]")
{
    // Before the fix: up to 59 nm off (an arc about one silhouette vertex meeting a line or an arc about the next
    // vertex where their exact curves miss each other by tens of nanometres).
    for (const auto& [n, jitter, grow] :
         {std::tuple{720, 400.0, Coord{4'020'000}}, std::tuple{900, 60.0, Coord{4'320'000}},
          std::tuple{512, 2'000.0, Coord{6'320'000}}}) {
        CAPTURE(n, jitter, grow);
        const std::vector<Regions> all = rings(n, jitter, 11u, grow, 1'300'000, 4);
        for (std::size_t k = 0; k < all.size(); ++k) {
            CAPTURE(k);
            const ArcDefects d = defectsOf(all[k]);
            CHECK(d.zeroArcs == 0);
            CHECK(d.worstEnd <= 1.25);
            CHECK(d.worstSweep < 0.01);
        }
    }
}

TEST_CASE("startAt at every vertex: no arc from the start to the start, the length kept", "[geom2d][arcends]")
{
    // Before the fix: started at a vertex lying a nanometre off the next arc's circle, at the arc length a caller sums
    // along the path, the path ended with an arc from its start to its start: a whole circle.
    const std::vector<Path> paths = closedPaths(rings(720, 400.0, 11u, 4'020'000, 1'300'000, 2));
    REQUIRE(!paths.empty());
    int tried = 0;
    for (std::size_t pi = 0; pi < paths.size(); ++pi) {
        const Path& p = paths[pi];
        const double total = length(p);
        double s = 0; // the caller's sum: lines by std::sqrt, arcs as sweep times radius
        Pt cur = p.start;
        for (std::size_t k = 0; k + 1 < p.spans.size(); ++k) {
            const Span& sp = p.spans[k];
            const double dx = static_cast<double>(sp.end.x - cur.x), dy = static_cast<double>(sp.end.y - cur.y);
            s += sp.kind == SpanKind::Line ? std::sqrt(dx * dx + dy * dy)
                                           : sweepOf(cur, sp) * static_cast<double>(sp.radius);
            cur = sp.end;
            for (const double at : {s, s - 0.45, s - 0.2, s - 1e-6, s + 1e-6, s + 0.2, s + 0.45}) {
                if (at <= 0 || at >= total)
                    continue;
                ++tried;
                const Path q = startAt(p, at);
                CAPTURE(pi, k, at - s);
                ArcDefects d;
                addDefects(q, d);
                CHECK(d.zeroArcs == 0);
                CHECK(d.worstEnd <= 1.25);
                CHECK(d.worstSweep < 0.01);
                CHECK(q.closed);
                REQUIRE(!q.spans.empty());
                CHECK(q.spans.back().end == q.start);
                CHECK(std::abs(length(q) - total) <= 2.0);
            }
        }
    }
    CHECK(tried > 1000);
}

TEST_CASE("startAt and subPath beside a vertex that lies a nanometre off the next arc's circle", "[geom2d][arcends]")
{
    // A closed path as geom2d allows it: the arc's start is 1 nm outside its circle (the contract allows 1 nm).
    const Coord r = 5 * kMm;
    const Pt c{20 * kMm, 10 * kMm};
    const Pt v{c.x + r + 1, c.y}; // 1 nm off the circle
    const Path p = closedPath(
        {0, 0}, {line({v.x, 0}), line(v), arc({c.x, c.y + r}, c, r, true), line({0, c.y + r}), line({0, 0})});
    const double total = length(p);
    const double atV = static_cast<double>(v.x) + static_cast<double>(v.y);
    for (double dv = -0.45; dv <= 0.45; dv += 0.05) {
        CAPTURE(dv);
        const Path q = startAt(p, atV + dv);
        ArcDefects d;
        addDefects(q, d);
        CHECK(d.zeroArcs == 0);
        CHECK(d.worstSweep < 0.01);
        CHECK(q.start == v); // within half a nanometre of a vertex: started at the vertex
        CHECK(std::abs(length(q) - total) <= 2.0);
        const Path a = subPath(p, atV + dv, total);
        CHECK(a.start == v);
        const Path b = subPath(p, 0, atV + dv);
        REQUIRE(!b.spans.empty());
        CHECK(b.spans.back().end == v);
        ArcDefects db;
        addDefects(b, db);
        CHECK(db.zeroArcs == 0);
        CHECK(db.worstSweep < 0.01);
    }
}

TEST_CASE("appendMoves: no whole circle from an arc a post would round to one point", "[geom2d][arcends]")
{
    const Pt c{10 * kMm, 0};
    const Coord r = 4 * kMm;
    const auto kinds = [](const Path& p) {
        std::vector<Move> moves;
        appendMoves(p, 0, MoveRole::Cut, 1000, moves);
        std::string k;
        for (const Move& m : moves)
            k += m.kind == MoveKind::Linear ? 'L' : m.kind == MoveKind::ArcCCW ? '+' : '-';
        return k;
    };
    // An arc of 240 nm chord (the offsets make them where nearly tangent curves meet): written as a line.
    const Pt a{c.x + r, c.y};
    const Pt b{c.x + r - 7, c.y + 240};
    CHECK(kinds(openPath({0, 0}, {line(a), arc(b, c, r, true), line({0, 5 * kMm})})) == "LLL");
    // At 12 um it stays an arc; so does a whole circle, as two halves, and an arc of most of a turn with a short chord.
    const Pt d{c.x + static_cast<Coord>(std::llround(r * std::cos(0.003))),
               c.y + static_cast<Coord>(std::llround(r * std::sin(0.003)))};
    CHECK(kinds(openPath(a, {arc(d, c, r, true)})) == "+");
    CHECK(kinds(Path::circle(c, r, false)) == "--");
    CHECK(kinds(openPath(d, {arc(a, c, r, true)})) == "++");
    // A whole circle a caller builds inside a path of more spans (engrave's figure eights): written as one, in halves.
    CHECK(kinds(openPath({0, 0}, {line(a), arc(a, c, r, true), line({0, 5 * kMm})})) == "L++L");
}

} // namespace ray::cam::geom2d::test
