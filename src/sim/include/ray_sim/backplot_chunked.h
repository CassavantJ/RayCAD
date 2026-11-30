// The backplot built in chunks on the job system (task T-100). Not one of the contract headers in include/ray: a seam
// for src/api, which builds the backplots the CAM workspace and the simulation draw. backplot.cpp says how.
#pragma once

#include <ray/core.h>
#include <ray/sim.h>

#include <cstddef>

namespace ray::sim::detail {

// Moves per chunk of buildBackplotChunked; a toolpath of no more moves is built on the calling thread.
inline constexpr std::size_t kBackplotChunkMoves = 65536;

// buildBackplot(tp, modelFromWcs, chordTol, machine), the same bytes, built with jobs.parallelChunks: each chunk of
// kBackplotChunkMoves moves is counted, then written into its own range of the vertex array. The result does not
// depend on the number of workers. Errors: Cancelled (ctx.cancel), or what parallelChunks returns.
Result<Backplot> buildBackplotChunked(const cam::Toolpath& tp, const Xform& modelFromWcs, double chordTol,
                                      const lib::MachineDef* machine, IJobSystem& jobs, JobContext& ctx);

} // namespace ray::sim::detail
