// The "adaptive3d" operation type (op.h): the IOperationType, and the toolpath of a plan (linking, stats).
#include "op.h"
#include "../op_params.h"
#include "../plunge_entry.h"

#include <algorithm>
#include <exception>
#include <new>
#include <optional>
#include <utility>

namespace ray::cam::ops {

namespace {

class Adaptive3dOperation final : public IOperationType {
public:
    std::string_view typeName() const override { return "adaptive3d"; }
    std::string_view paramsSchemaJson() const override { return embeddedOpSchema("adaptive3d"); }

    // The checks only (op.h VALIDATE): no mesh, no engine; validate has no job, so it cannot be cancelled.
    Status validate(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planAdaptive3d(in, ctx, Adaptive3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return {};
    }

    Result<std::vector<std::string>> check(const GenerateInput& in) const override
    {
        JobContext ctx;
        auto plan = planAdaptive3d(in, ctx, Adaptive3dStage::Checks);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        return std::move(plan->warnings);
    }

    Result<Toolpath> generate(const GenerateInput& in, JobContext& ctx) const override
    {
        Progress planning = ctx.progress.sub(0.9);
        JobContext planCtx{ctx.cancel, planning};
        auto plan = planAdaptive3d(in, planCtx, Adaptive3dStage::Full);
        if (!plan) {
            return tl::unexpected(plan.error());
        }
        Progress linking = ctx.progress.sub(0.1);
        JobContext linkCtx{ctx.cancel, linking};
        auto path = adaptive3dToolpath(*plan, linkCtx);
        if (!path) {
            return tl::unexpected(path.error());
        }
        path->operation = in.op.id;
        ctx.progress.set(1.0);
        return path;
    }
};

} // namespace

Result<Toolpath> adaptive3dToolpath(const Adaptive3dPlan& plan, JobContext& ctx)
{
    try {
        Toolpath path;
        if (plan.passes.empty()) {
            // Nothing to cut (rest machining, or nothing the tool can enter): no moves, at the clearance height.
            path.startZ = plan.options.clearance;
            path.stats.minZ = path.stats.maxZ = toMm(path.startZ);
            path.warnings = plan.warnings;
            if (plan.warnings.empty()) {
                path.warnings.push_back("Nothing to rough: the tool reaches no stock outside the part here");
            }
            return path;
        }
        auto linked = link::linkPasses(plan.passes, plan.options, plan.stock, ctx);
        if (!linked) {
            return tl::unexpected(linked.error());
        }
        std::optional<std::string> plunged = plungeWarning(*linked, "There the area is cut at full width along its "
                                                                    "walls, at the reduced feed, instead of at the "
                                                                    "set load.");
        path.startX = linked->start.x;
        path.startY = linked->start.y;
        path.startZ = linked->start.z;
        path.moves = std::move(linked->moves);
        const link::Lengths lengths = link::lengthsOf(path.moves, linked->start);
        path.stats.cutLengthMm = lengths.feed / kNmPerMm;
        path.stats.rapidLengthMm = lengths.rapid / kNmPerMm;
        Nm minZ = linked->start.z, maxZ = linked->start.z;
        for (const Move& m : path.moves) {
            minZ = std::min(minZ, m.z);
            maxZ = std::max(maxZ, m.z);
        }
        path.stats.minZ = toMm(minZ);
        path.stats.maxZ = toMm(maxZ);
        path.stats.maxEngagementDeg = plan.maxEngagementDeg;
        path.stats.p99EngagementDeg = plan.p99EngagementDeg;
        path.stats.airCutLengthMm = plan.airCutLengthMm;
        path.warnings = plan.warnings;
        path.warnings.insert(path.warnings.end(), linked->warnings.begin(), linked->warnings.end());
        if (plunged) {
            path.warnings.push_back(std::move(*plunged));
        }
        return path;
    } catch (const std::bad_alloc&) {
        return tl::unexpected(Error{ErrorCode::Internal, "Out of memory while linking the 3D adaptive roughing", {}});
    }
}

std::unique_ptr<IOperationType> makeAdaptive3dOperationType()
{
    return std::make_unique<Adaptive3dOperation>();
}

} // namespace ray::cam::ops
