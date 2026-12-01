// CAM state helpers shared by state.cpp and engine.cpp (task T-032). Private to src/cam.
#pragma once

#include <ray/cam.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Returns the error of a Status expression.
#define RAY_CAM_TRY(expr)                                                                                              \
    do {                                                                                                               \
        if (auto ray_cam_status_ = (expr); !ray_cam_status_) {                                                         \
            return tl::unexpected(std::move(ray_cam_status_.error()));                                                 \
        }                                                                                                              \
    } while (false)

namespace ray::cam::detail {

// The setup that lists `op`, and the operation's index in its list; null when no setup lists it.
const Setup* setupOf(const CamState& state, const OperationId& op, std::size_t* setupIndex = nullptr);
const Setup* findSetup(const CamState& state, const SetupId& id, std::size_t* setupIndex = nullptr);

// The built body `id` of the snapshot; null when it is not built.
const naming::ResolverBody* bodyOf(const CamSnapshot& snapshot, const BodyId& id);

// A reference resolved for CAM: the elements it stands for now, or ReferenceBroken saying why (in words the review
// panel can show; `what` names the reference, e.g. "geometry 2 of 'Drill 1'"). Usable for CAM means
// naming::Resolved::postableWithoutReview(): Exact, or a Repaired the user confirmed.
Result<naming::Resolved> resolveForCam(const naming::IResolver& resolver, const CamSnapshot& snapshot,
                                       const naming::TopoRef& ref, const std::string& what);

// The embedded items an operation's generator receives; NotFound naming the item when it is missing.
struct GenerateItems {
    const lib::Tool* tool = nullptr;
    const lib::Holder* holder = nullptr; // null when the operation has none
    const lib::MachineDef* machine = nullptr;
};
Result<GenerateItems> itemsOf(const CamState& state, const Setup& setup, const Operation& op);
// The same reduced to what the input hash covers (cam.h generatorTool, generatorHolder, generatorMachine): the copies
// the engine hands a generator in GenerateInput.
struct GeneratorItems {
    lib::Tool tool;
    std::optional<lib::Holder> holder; // empty when the operation has none
    lib::MachineDef machine;
};
Result<GeneratorItems> generatorItemsOf(const CamState& state, const Setup& setup, const Operation& op);

// T-075: the key of the stock setup `setup` (a FromSetupStock setup of the snapshot) starts from: the FromSetupStock
// part of operationInputHash (state.cpp putCarried), so it changes exactly when that stock may change, and two setups
// carrying from the same one share it. Errors as operationInputHash; InvalidArgument for a setup of another stock.
Result<Hash256> carriedStockKey(const CamSnapshot& snapshot, const naming::IResolver& resolver, const Setup& setup);

// Feature gap B16 (toolpath edits, toolpath_edit.h): the input hash operation `op` would have without its toolpath
// edits, which is its operationInputHash with "toolpathEdits" left out (the same hash for an operation without edits).
// The engine files the toolpath before the edits under it (engine.cpp, UNTRIMMED), so a change of the edits alone
// applies them to that toolpath instead of generating it again. Errors as operationInputHash.
Result<Hash256> untrimmedInputHash(const CamSnapshot& snapshot, const naming::IResolver& resolver,
                                   const OperationId& op);

// Rest machining within a setup (gap A2, docs/reports/feature-gaps.md; src/cam/stock.h REST STOCK says the rule):
// whether an operation's params ask for the material the operations before it leave ("restMachining": "previous",
// read generically: the engine knows no operation type), the operations before `op` in its setup that are not
// suppressed (in order), and the key of the material they leave: the rest part of operationInputHash (state.cpp
// putRest), nullopt when there is no such operation (the setup's own starting stock is then what is left).
bool restFromPrevious(std::string_view paramsJson);

// Gap B7: the operation's sketch curves (Operation::sketchGeometry) per reference, in order: its sketch's plane and
// one loop of the listed curves (open or closed; none when it names only points), and the places to drill it names
// (standalone points, diameter 0, and circle centres with their diameter; in the plane, mm). ReferenceBroken for a
// sketch that is not in CamSnapshot::sketches or an entity it no longer has.
struct SketchRefGeometry {
    kernel::Profile profile;
    std::vector<std::pair<Vec2, double>> holes;
};
Result<std::vector<SketchRefGeometry>> sketchProfiles(const CamSnapshot& snapshot, const Operation& op);
std::vector<OperationId> earlierOperations(const CamState& state, const Setup& setup, const OperationId& op);
Result<std::optional<Hash256>> restStockKey(const CamSnapshot& snapshot, const naming::IResolver& resolver,
                                            const OperationId& op);

// "'Rough pocket'" or the id when the name is empty: how messages name an operation or a setup.
std::string label(const Operation& op);
std::string label(const Setup& setup);

} // namespace ray::cam::detail
