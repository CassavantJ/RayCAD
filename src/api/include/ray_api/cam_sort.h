// Sorting a setup's operations by tool (gap B6), without Qt: the order with the fewest tool changes that keeps every
// order machining depends on, and the advice the CAM tree and the setup sheet give while a setup changes tools more
// often than it needs to.
//
// What is kept, for every two operations a, b with a before b in the setup (they never swap):
//   - either works the whole part: face, the 3D operations (adaptive3d and the finishing types), or any other type
//     with no geometry picked (on the model or in a sketch) that is not a hole operation;
//   - both are hole operations (drill, threadmill, helicalbore): spot before drill before tap, ream or bore, and a
//     hole operation without picks works every hole;
//   - they share a geometry reference (the same face, edge or hole, or the same sketch curve or point);
//   - either takes rest material from the operations before it (restMachining "previous"): what comes before it is its
//     input;
//   - a is a roughing type (adaptive2d, pocket2d, slot) and b is not: roughing before finishing;
//   - b is a chamfer (chamfer2d): edges are chamfered after the walls under them are cut;
//   - they have the same tool number: their own order stays.
// Among the orders that keep all of that, the one chosen keeps the tool loaded while an operation with it is free to
// come next, and otherwise takes the earliest operation as the setup lists it: deterministic, and the setup's order
// when it already has the fewest changes this rule finds. Suppressed operations are sorted too but count no change.
// Not one of the contract headers in include/ray/.
#pragma once

#include <ray/api.h>

#include <optional>
#include <string>
#include <vector>

namespace ray::api::cam_sort {

struct Sorted {
    std::vector<OperationId> order; // the setup's operations, sorted
    int changesBefore = 0;          // tool changes of the setup's order (the first tool load counts)
    int changesAfter = 0;           // and of the sorted order
    bool changed() const { return changesAfter < changesBefore; }
};
// NotFound for a setup the state does not have.
Result<Sorted> sortByTool(const cam::CamState& cam, const SetupId& setup);

// The cam.batch arguments that put the setup's operations in `order` (one cam.operation.reorder each), one undo step.
std::string reorderBatchJson(const std::vector<OperationId>& order);

// The advice while sorting would save tool changes: "Sorting by tool would save 3 tool changes, about 0:00:30 (each
// 10 s: the machine's tool change time)"; nullopt when it would save none. The time per change is the machine's
// (MachineDef::toolChangeSec), else the cycle-time estimate's default (cam::kCycleTimeDefaultToolChangeSec), times the
// setup's parts (each part changes tools again when the whole program runs per part).
std::optional<std::string> toolChangeAdvice(const cam::CamState& cam, const SetupId& setup);

} // namespace ray::api::cam_sort
