// An outside NC program read for the backplot (feature gap 9): ray_api/nc_program.h.
#include <ray_api/nc_program.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ray::api::nc_program {

cam::Toolpath toolpathOf(const gcode::Program& program)
{
    cam::Toolpath tp;
    tp.moves.reserve(program.motions.size());
    if (!program.motions.empty()) {
        const Vec3& s = program.motions.front().from;
        tp.startX = toNm(s.x);
        tp.startY = toNm(s.y);
        tp.startZ = toNm(s.z);
    }
    constexpr double kMaxFeed = static_cast<double>(std::numeric_limits<std::int32_t>::max());
    for (const gcode::Motion& m : program.motions) {
        cam::Move mv{};
        switch (m.kind) {
        case gcode::MotionKind::Rapid:
            mv.kind = cam::MoveKind::Rapid;
            mv.role = cam::MoveRole::Link;
            break;
        case gcode::MotionKind::Linear: {
            mv.kind = cam::MoveKind::Linear;
            const bool down = m.to.z < m.from.z && m.to.x == m.from.x && m.to.y == m.from.y;
            mv.role = down ? cam::MoveRole::Plunge : cam::MoveRole::Cut;
            break;
        }
        case gcode::MotionKind::ArcCW:
            mv.kind = cam::MoveKind::ArcCW;
            mv.role = cam::MoveRole::Cut;
            break;
        case gcode::MotionKind::ArcCCW:
            mv.kind = cam::MoveKind::ArcCCW;
            mv.role = cam::MoveRole::Cut;
            break;
        case gcode::MotionKind::Dwell:
            mv.kind = cam::MoveKind::Dwell;
            mv.role = cam::MoveRole::Cut;
            mv.cycleDwellMs = static_cast<std::int32_t>(std::min(m.seconds * 1000.0, kMaxFeed));
            break;
        }
        switch (m.plane) {
        case gcode::Plane::XY:
            mv.plane = cam::ArcPlane::XY;
            break;
        case gcode::Plane::ZX:
            mv.plane = cam::ArcPlane::XZ;
            break;
        case gcode::Plane::YZ:
            mv.plane = cam::ArcPlane::YZ;
            break;
        }
        if (m.kind != gcode::MotionKind::Rapid && m.kind != gcode::MotionKind::Dwell)
            mv.feedMicronPerMin =
                static_cast<std::int32_t>(std::clamp(std::floor(m.feed * 1000.0 + 0.5), 0.0, kMaxFeed));
        mv.compensation = m.comp; // G41 / G42 in force (the backplot draws the programmed path)
        mv.x = toNm(m.to.x);
        mv.y = toNm(m.to.y);
        mv.z = toNm(m.to.z);
        if (m.kind == gcode::MotionKind::ArcCW || m.kind == gcode::MotionKind::ArcCCW) {
            mv.i = toNm(m.centre.x);
            mv.j = toNm(m.centre.y);
            mv.k = toNm(m.centre.z);
        }
        tp.moves.push_back(mv);
    }
    return tp;
}

Result<std::shared_ptr<const Reading>> read(const std::string& text, const gcode::ReadOptions& options, JobContext& ctx)
{
    ctx.progress.set(0.0, "Reading the program");
    auto program = gcode::read(text, options, ctx.cancel);
    if (!program)
        return tl::unexpected(program.error());
    if (auto st = ctx.cancel.check(); !st)
        return tl::unexpected(st.error());
    ctx.progress.set(0.5, "Drawing the backplot");
    auto out = std::make_shared<Reading>();
    out->program = std::move(*program);
    auto tp = std::make_shared<cam::Toolpath>(toolpathOf(out->program));
    out->backplot = std::make_shared<const sim::Backplot>(sim::buildBackplot(*tp, Xform::identity(), 0.01));
    out->toolpath = std::move(tp);
    if (auto st = ctx.cancel.check(); !st)
        return tl::unexpected(st.error());
    ctx.progress.set(1.0);
    return std::shared_ptr<const Reading>(std::move(out));
}

} // namespace ray::api::nc_program
