// Several parts per setup (gap 6, cam.h Setup::parts): a setup's program laid out over its parts, for posting, the
// simulation, the cycle time, the setup sheet and the view. Operations keep one toolpath each (made for the first
// part); here each is repeated for every part in the setup's order (cam::programOrder), moved to the part's place
// when it is translated (a pattern), or with `display`, to where the part is drawn (an offset's view position).
// A setup of one part is laid out as before: each toolpath once, the same object, part 1 of 1.
// Not one of the contract headers in include/ray/.
#pragma once

#include <ray/api.h>

#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ray::api::cam_parts {

struct Laid {
    std::size_t op = 0;                            // index into the toolpaths given
    std::size_t part = 0;                          // index into cam::partInstances(setup)
    std::shared_ptr<const cam::Toolpath> toolpath; // the given one, or a copy moved to the part's place
    int workOffset = 1;                            // the part's work offset
};
// `toolpaths` and `toolNumbers` parallel, in program order (a null toolpath stays null, unmoved). With `display`, parts
// of a setup with work offsets of their own are moved to their view positions too (never posted).
std::vector<Laid> layout(const cam::Setup& setup, std::span<const std::shared_ptr<const cam::Toolpath>> toolpaths,
                         std::span<const int> toolNumbers, bool display);
// How many parts the setup's program runs on (at least 1).
std::size_t partCount(const cam::Setup& setup);
// " - part n of m" for part index `part` of a setup with more than one part, else "".
std::string partSuffix(const cam::Setup& setup, std::size_t part);
// The cycle time of a laid-out program folded back onto its operations: `time` is cam::estimateCycleTime of the laid
// toolpaths in order; the result's operations parallel the `operations` count given (each the sum over its parts),
// its totals unchanged.
cam::CycleTime foldCycleTime(const cam::CycleTime& time, std::span<const Laid> laid, std::size_t operations);
// Whether two setups have the same parts (mode, order, copies, grid).
bool sameParts(const cam::PartInstances& a, const cam::PartInstances& b);

} // namespace ray::api::cam_parts
