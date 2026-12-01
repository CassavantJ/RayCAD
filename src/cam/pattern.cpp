// A pattern of an operation's toolpath (gap row 2.10): pattern.h.
#include "pattern.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace ray::cam {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMaxMm = 1e5; // 100 m

tl::unexpected<Error> invalid(std::string message)
{
    return tl::unexpected(Error{ErrorCode::InvalidArgument, std::move(message), {}});
}

bool isCycle(MoveKind k)
{
    switch (k) {
    case MoveKind::CycleDrill:
    case MoveKind::CyclePeck:
    case MoveKind::CycleChipBreak:
    case MoveKind::CycleTap:
    case MoveKind::CycleBore:
    case MoveKind::CycleReam:
    case MoveKind::CycleFineBore:
    case MoveKind::CycleBackBore:
        return true;
    default:
        return false;
    }
}

bool isArc(MoveKind k)
{
    return k == MoveKind::ArcCW || k == MoveKind::ArcCCW;
}

// One copy's placement: a turn by (c, s) about (cx, cy), then a shift by (dx, dy), in nanometres.
struct Place {
    double c = 1, s = 0;
    double cx = 0, cy = 0;
    double dx = 0, dy = 0;
    bool turned = false;

    void apply(Nm& x, Nm& y) const
    {
        double px = static_cast<double>(x), py = static_cast<double>(y);
        if (turned) {
            const double rx = px - cx, ry = py - cy;
            px = cx + rx * c - ry * s;
            py = cy + rx * s + ry * c;
        }
        x = static_cast<Nm>(std::llround(px + dx));
        y = static_cast<Nm>(std::llround(py + dy));
    }
};

} // namespace

Status checkPattern(const OpPattern& p)
{
    if (p.mode == OpPattern::Mode::Linear) {
        if (p.countX < 1 || p.countY < 1)
            return invalid("pattern.countX: and countY must be at least 1");
        if (static_cast<long long>(p.countX) * p.countY > kMaxPatternCopies)
            return invalid("pattern.countY: makes more than " + std::to_string(kMaxPatternCopies) + " copies");
        if (!std::isfinite(p.pitchX) || !std::isfinite(p.pitchY) || std::abs(p.pitchX) > kMaxMm ||
            std::abs(p.pitchY) > kMaxMm)
            return invalid("pattern.pitchX: and pitchY must be within 100 m");
        if ((p.countX > 1 && p.pitchX == 0) || (p.countY > 1 && p.pitchY == 0))
            return invalid("pattern.pitchX: and pitchY must not be 0 along a direction with more than one copy");
        return {};
    }
    if (p.count < 1 || p.count > kMaxPatternCopies)
        return invalid("pattern.count: must be 1 to " + std::to_string(kMaxPatternCopies));
    if (!std::isfinite(p.angleDeg) || std::abs(p.angleDeg) > 360)
        return invalid("pattern.angle: must be within 360 degrees");
    if (!std::isfinite(p.centerX) || !std::isfinite(p.centerY) || std::abs(p.centerX) > kMaxMm ||
        std::abs(p.centerY) > kMaxMm)
        return invalid("pattern.centerX: and centerY must be within 100 m");
    return {};
}

Result<Toolpath> applyPattern(const Toolpath& path, const OpPattern& p)
{
    if (auto st = checkPattern(p); !st)
        return tl::unexpected(st.error());
    const int n = p.copies();
    if (n <= 1)
        return path;
    // The placements.
    std::vector<Place> places;
    places.reserve(static_cast<std::size_t>(n));
    if (p.mode == OpPattern::Mode::Linear) {
        for (int j = 0; j < p.countY; ++j)
            for (int i = 0; i < p.countX; ++i) {
                Place pl;
                pl.dx = static_cast<double>(toNm(p.pitchX * i));
                pl.dy = static_cast<double>(toNm(p.pitchY * j));
                places.push_back(pl);
            }
    } else {
        const double step = p.angleDeg == 0 ? 360.0 / p.count : p.angleDeg;
        bool offPlaneArcs = false;
        for (const Move& m : path.moves)
            offPlaneArcs = offPlaneArcs || (isArc(m.kind) && m.plane != ArcPlane::XY);
        for (int k = 0; k < p.count; ++k) {
            const double deg = std::fmod(step * k, 360.0);
            Place pl;
            if (deg != 0) {
                if (offPlaneArcs)
                    return invalid("pattern.angle: the toolpath has arcs outside the XY plane, which cannot be turned "
                                   "about Z; use a linear pattern");
                pl.turned = true;
                pl.c = dmath::cos(deg * kPi / 180.0);
                pl.s = dmath::sin(deg * kPi / 180.0);
                pl.cx = static_cast<double>(toNm(p.centerX));
                pl.cy = static_cast<double>(toNm(p.centerY));
            }
            places.push_back(pl);
        }
    }
    // The safe height: the highest Z the toolpath reaches.
    Nm safe = path.startZ;
    for (const Move& m : path.moves) {
        if (m.kind == MoveKind::Dwell || m.kind == MoveKind::CycleCancel)
            continue;
        safe = std::max(safe, m.z);
        if (isCycle(m.kind))
            safe = std::max({safe, m.cycleClearance, m.cycleRetract, m.cycleTop});
    }
    Toolpath out = path;
    out.moves.clear();
    out.moves.reserve(path.moves.size() * static_cast<std::size_t>(n) + 3 * static_cast<std::size_t>(n));
    Nm cx = path.startX, cy = path.startY, cz = path.startZ; // where the tool is
    double linkMm = 0;
    const auto rapid = [&](Nm x, Nm y, Nm z) {
        if (x == cx && y == cy && z == cz)
            return;
        Move m{};
        m.kind = MoveKind::Rapid;
        m.role = MoveRole::Link;
        m.plane = ArcPlane::XY;
        m.x = x;
        m.y = y;
        m.z = z;
        const double dx = toMm(x - cx), dy = toMm(y - cy), dz = toMm(z - cz);
        linkMm += dmath::sqrt(dx * dx + dy * dy + dz * dz);
        out.moves.push_back(m);
        cx = x;
        cy = y;
        cz = z;
    };
    for (std::size_t k = 0; k < places.size(); ++k) {
        const Place& pl = places[k];
        Nm sx = path.startX, sy = path.startY;
        pl.apply(sx, sy);
        if (k > 0) {
            rapid(cx, cy, std::max(cz, safe));
            rapid(sx, sy, cz);
            rapid(sx, sy, path.startZ);
        }
        for (Move m : path.moves) {
            if (m.kind != MoveKind::Dwell && m.kind != MoveKind::CycleCancel) {
                pl.apply(m.x, m.y);
                if (isArc(m.kind))
                    pl.apply(m.i, m.j);
                cx = m.x;
                cy = m.y;
                // A cycle ends at its return level (cam.h); every other move at its end.
                cz =
                    isCycle(m.kind) ? (m.cycleReturn == CycleReturn::Initial ? m.cycleClearance : m.cycleRetract) : m.z;
            }
            out.moves.push_back(m);
        }
    }
    out.stats.cutLengthMm = path.stats.cutLengthMm * n;
    out.stats.rapidLengthMm = path.stats.rapidLengthMm * n + linkMm;
    out.stats.airCutLengthMm = path.stats.airCutLengthMm * n;
    out.stats.maxZ = std::max(path.stats.maxZ, toMm(safe));
    out.warnings.push_back("Pattern: " + std::to_string(n) +
                           " copies of the toolpath; the operation checked the first only, so simulate the setup to "
                           "check the others against the part and the fixtures");
    return out;
}

} // namespace ray::cam
