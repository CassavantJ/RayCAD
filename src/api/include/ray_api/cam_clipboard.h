// Duplicate, copy and paste of CAM operations and setups (gap 5), without Qt: what the CAM tree (src/ui/cam/setup_tree)
// keeps in its clipboard, and the arguments of the paste commands that put copies back (cam.operation.paste,
// cam.setup.paste in src/doc/commands/cam_commands.cpp). The clipboard is the application's, in memory: a copy keeps
// the operations as they were (a cut operation can be pasted after it is gone), with the library items they use, so a
// paste into another open document works too (its geometry references then need selecting again).
//
// Not one of the contract headers in include/ray/. A sibling of ray_api/cam_operation.h.
#pragma once

#include <ray/api.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ray::api::cam_clipboard {

struct Clip {
    enum class Kind { Empty, Operations, Setup } kind = Kind::Empty;
    // The stored JSON (canonical) of each operation copied, in program order, with its id as it was.
    std::vector<std::string> operations;
    std::vector<std::string> names; // their names, in the same order
    // Kind::Setup: the stored JSON of the setup copied, and its name.
    std::string setup;
    std::string setupName;
    // The library items they use (the embedded copies of the source document), by kind ("tools", "holders",
    // "machines", "materials") and id: the library's file format (cam::embeddedJson).
    std::map<std::string, std::map<std::string, std::string>> library;
    bool empty() const { return kind == Kind::Empty; }
};

// A copy of operations `ids` of `state` (in their program order, whatever the order given). InvalidArgument for an id
// the state does not have, or none at all.
Result<Clip> copyOperations(const doc::DocState& state, std::span<const OperationId> ids);
// A copy of setup `id` and all its operations.
Result<Clip> copySetup(const doc::DocState& state, const SetupId& id);

// The name a copy gets: `name` with " (2)" added, or the next number free in `taken` ("Pocket (2)" -> "Pocket (3)").
std::string copyName(std::string_view name, const std::set<std::string>& taken);

// A paste: the command, its arguments and the ids made for the copies (the setup's first for a setup paste).
struct Paste {
    std::string command;
    std::string argsJson;
    std::vector<std::string> newIds;
};
// cam.operation.paste of the clip's operations into setup `setup` of `target` at `index` (nullopt: the end), with new
// ids from `newId`; a name the document already has becomes copyName's (a cut operation pasted keeps its own). Library
// items the target lacks are embedded with them. InvalidArgument when the clip holds no operations or the setup is not
// in the target.
Result<Paste> pasteOperations(const doc::DocState& target, const Clip& clip, const SetupId& setup,
                              std::optional<std::size_t> index, const std::function<Uuid()>& newId);
// cam.setup.paste of the clip's setup and its operations at `index` of the target's setups (nullopt: the end).
Result<Paste> pasteSetup(const doc::DocState& target, const Clip& clip, std::optional<std::size_t> index,
                         const std::function<Uuid()>& newId);

} // namespace ray::api::cam_clipboard
