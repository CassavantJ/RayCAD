// THE DRAPE (drape.h): an XY polyline laid on the surface D with every chord proven.
#include "drape.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ray::cam::surface3d {

using geom2d::Pt;

Drape::Sample Drape::sampleAt(double u, const Pt* exact)
{
    Sample q;
    q.t = et0_ + u;
    q.xy = exact != nullptr ? *exact : Pt{ea_.x + geom2d::roundNm(edx_ * u), ea_.y + geom2d::roundNm(edy_ * u)};
    q.z = surf_.tipAt(q.xy, &hint_);
    ++drops_;
    if (surf_.hasFixtures()) {
        q.fixture = surf_.partTipAt(q.xy) < q.z - 10; // 10 nm: two walks' rounding (drop_cutter.h)
        ++drops_;
    }
    return q;
}

void Drape::refine(const Sample& a, const Sample& b, std::vector<Sample>& out)
{
    const double len = b.t - a.t;
    Sample m = sampleAt((a.t + b.t) / 2 - et0_);
    m.sample = false;
    const double l = static_cast<double>(a.z) + static_cast<double>(b.z - a.z) * ((m.t - a.t) / len);
    const bool unsafe = static_cast<double>(m.z - kFinishEpsNm) > l;
    const bool loose = l - static_cast<double>(m.z) > static_cast<double>(tolFit_);
    if ((unsafe || loose) && len > static_cast<double>(kDrapeMinStepNm)) {
        m.sample = true;
        refine(a, m, out);
        refine(m, b, out);
        return;
    }
    if (unsafe) {
        // STAIRCASE: proven by the grown tool at the mid-point.
        const Nm grow = static_cast<Nm>(std::ceil(len / 2)) + 2;
        const Nm h = std::max({surf_.tipAtGrown(m.xy, grow), a.z, b.z});
        ++drops_;
        ++staircases_;
        out.back().hard = true;
        if (h > a.z) {
            out.push_back(Sample{a.t, a.xy, h, true, true, m.fixture});
        }
        if (h > b.z) {
            out.push_back(Sample{b.t, b.xy, h, true, true, m.fixture});
        }
        Sample end = b;
        end.hard = true;
        out.push_back(end);
        return;
    }
    out.push_back(m);
    out.push_back(b);
}

std::vector<std::size_t> Drape::simplify(const std::vector<Sample>& all) const
{
    std::vector<std::size_t> keep{0};
    std::size_t i = 0;
    const double eps = static_cast<double>(kFinishEpsNm), tol = static_cast<double>(tolFit_);
    while (i + 1 < all.size()) {
        const Sample& a = all[i];
        double lo = -std::numeric_limits<double>::infinity(), hi = std::numeric_limits<double>::infinity();
        std::size_t best = i + 1;
        while (best < all.size() && !all[best].sample) {
            ++best; // the first sample after i (a check point is never last)
        }
        for (std::size_t k = i + 1; k < all.size(); ++k) {
            const Sample& q = all[k];
            const double dt = q.t - a.t;
            if (!(dt > 0)) {
                break; // a vertical move: only the next point
            }
            if (q.sample) {
                const double s = static_cast<double>(q.z - a.z) / dt;
                if (s >= lo && s <= hi) {
                    best = k;
                }
                if (q.hard) {
                    break;
                }
            }
            lo = std::max(lo, (static_cast<double>(q.z) - eps - static_cast<double>(a.z)) / dt);
            hi = std::min(hi, (static_cast<double>(q.z) + tol - static_cast<double>(a.z)) / dt);
            if (lo > hi) {
                break;
            }
        }
        if (best >= all.size()) {
            break;
        }
        keep.push_back(best);
        i = best;
    }
    return keep;
}

void Drape::lay(std::span<const Pt> in, std::vector<FinishPass>& out)
{
    std::vector<Pt> xy;
    for (const Pt& q : in) {
        if (xy.empty() || !(q == xy.back())) {
            xy.push_back(q);
        }
    }
    if (xy.size() < 2) {
        return;
    }
    std::vector<Sample> all;
    double t0 = 0;
    for (std::size_t e = 0; e + 1 < xy.size(); ++e) {
        const Pt a = xy[e], b = xy[e + 1];
        const double dx = static_cast<double>(b.x - a.x), dy = static_cast<double>(b.y - a.y);
        const double len = std::sqrt(dx * dx + dy * dy);
        ea_ = a;
        edx_ = dx / len;
        edy_ = dy / len;
        et0_ = t0;
        if (e == 0) {
            all.push_back(sampleAt(0));
        }
        const auto n =
            std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(len / static_cast<double>(step_))));
        for (std::int64_t i = 1; i <= n; ++i) {
            // The corner exactly at the end.
            const Sample next =
                i == n ? sampleAt(len, &b) : sampleAt(len * static_cast<double>(i) / static_cast<double>(n));
            const Sample prev = all.back();
            refine(prev, next, all);
        }
        all.back().hard = true; // a corner: never merged across
        t0 += len;
    }
    const std::vector<std::size_t> keep = simplify(all);
    std::vector<link::Pt3> pts;
    std::vector<char> fixture;
    for (std::size_t i = 0; i < keep.size(); ++i) {
        const Sample& q = all[keep[i]];
        pts.push_back(link::Pt3{q.xy.x, q.xy.y, q.z});
        if (i > 0) {
            bool held = false;
            for (std::size_t k = keep[i - 1]; k <= keep[i]; ++k) {
                held = held || all[k].fixture;
            }
            fixture.push_back(held ? 1 : 0);
        }
    }
    emit(pts, fixture, out);
}

void Drape::emit(const std::vector<link::Pt3>& pts, const std::vector<char>& fixture, std::vector<FinishPass>& out)
{
    if (pts.size() < 2) {
        return;
    }
    geom2d::Bounds b;
    b.empty = false;
    b.min = b.max = Pt{pts[0].x, pts[0].y};
    Nm minZ = pts[0].z;
    for (const link::Pt3& q : pts) {
        b.min = Pt{std::min(b.min.x, q.x), std::min(b.min.y, q.y)};
        b.max = Pt{std::max(b.max.x, q.x), std::max(b.max.y, q.y)};
        minZ = std::min(minZ, q.z);
    }
    const bool reachable = surf_.reachClear(b, minZ);
    const bool onFixture = std::any_of(fixture.begin(), fixture.end(), [](char c) { return c != 0; });
    if (reachable && !onFixture) {
        flush(pts, out);
        return;
    }
    std::vector<link::Pt3> run;
    for (std::size_t k = 1; k < pts.size(); ++k) {
        const link::Pt3& a = pts[k - 1];
        const link::Pt3& e = pts[k];
        if (fixture[k - 1] != 0) {
            if (fixtureMoves_++ == 0) {
                fixtureAt_ = Pt{a.x, a.y};
            }
            flush(run, out);
            run.clear();
            continue;
        }
        if (reachable) {
            if (run.empty()) {
                run.push_back(a);
            }
            run.push_back(e);
            continue;
        }
        const Nm low = std::min(a.z, e.z);
        const double dx = static_cast<double>(e.x - a.x), dy = static_cast<double>(e.y - a.y);
        const double len = std::sqrt(dx * dx + dy * dy);
        const auto n =
            std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(len / static_cast<double>(kReachSampleNm))));
        const auto at = [&](std::int64_t j) {
            if (j == 0) {
                return a;
            }
            if (j == n) {
                return e;
            }
            const double f = static_cast<double>(j) / static_cast<double>(n);
            return link::Pt3{a.x + geom2d::roundNm(dx * f), a.y + geom2d::roundNm(dy * f),
                             a.z + static_cast<Nm>(std::ceil(static_cast<double>(e.z - a.z) * f))};
        };
        std::vector<char> clear(static_cast<std::size_t>(n + 1), 1);
        for (std::int64_t j = 0; j <= n; ++j) {
            const link::Pt3 q = at(j);
            const FinishSurface::Zone* z = surf_.blocked(Pt{q.x, q.y}, low);
            if (z != nullptr) {
                clear[static_cast<std::size_t>(j)] = 0;
                Blocked& w = blocked_[z->what];
                if (w.count++ == 0) {
                    w.at = Pt{q.x, q.y};
                    w.z = low;
                }
            }
        }
        for (std::int64_t j = 1; j <= n; ++j) {
            const bool ok = clear[static_cast<std::size_t>(j - 1)] != 0 && clear[static_cast<std::size_t>(j)] != 0;
            if (!ok) {
                flush(run, out);
                run.clear();
                continue;
            }
            if (run.empty()) {
                run.push_back(at(j - 1));
            }
            if (j == n || clear[static_cast<std::size_t>(j + 1)] == 0) {
                run.push_back(at(j));
            }
        }
    }
    flush(run, out);
}

void Drape::flush(const std::vector<link::Pt3>& pts, std::vector<FinishPass>& out) const
{
    if (pts.size() < 2) {
        return;
    }
    FinishPass pass;
    pass.start = pts[0];
    for (std::size_t k = 1; k < pts.size(); ++k) {
        Move m{};
        m.kind = MoveKind::Linear;
        m.role = MoveRole::Cut;
        const bool down = pts[k].x == pts[k - 1].x && pts[k].y == pts[k - 1].y && pts[k].z < pts[k - 1].z;
        m.feedMicronPerMin = down ? setup_.feedPlunge : setup_.feedCut;
        m.x = pts[k].x;
        m.y = pts[k].y;
        m.z = pts[k].z;
        pass.moves.push_back(m);
    }
    out.push_back(std::move(pass));
}

std::size_t Drape::blockedPoints() const
{
    std::size_t n = 0;
    for (const auto& [what, w] : blocked_) {
        n += w.count;
    }
    return n;
}

void Drape::warnings(std::vector<std::string>& out, const std::string& what) const
{
    for (const auto& [zone, w] : blocked_) {
        out.push_back(std::to_string(w.count) + " point" + (w.count == 1 ? "" : "s") + " of " + what +
                      " left uncut where the part reaches the tool's " + zone + " (the first near " + atText(w.at) +
                      " Z" + mmText(w.z) + "): use a longer tool, or pick the faces it reaches");
    }
    if (fixtureMoves_ > 0) {
        out.push_back(std::to_string(fixtureMoves_) + " stretch" + (fixtureMoves_ == 1 ? "" : "es") + " of " + what +
                      " left out where a fixture, not the part, holds the tool up (the first near " +
                      atText(fixtureAt_) + "): the passes do not run over fixtures");
    }
}

} // namespace ray::cam::surface3d
