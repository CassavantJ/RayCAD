// Toolpath trimming in the CAM workspace (feature gap B16), without Qt: the passes of a toolpath as src/cam's toolpath
// edits see them (src/cam/toolpath_edit.h PASSES), the edits a pick or a dragged region makes, the operation's stored
// edits, the arguments of cam.operation.trim, and the setup frame of a shown toolpath read back from its backplot.
// Not one of the contract headers in include/ray/.
#pragma once

#include <ray/api.h>
#include <ray/sim.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ray::api::cam_trim {

// A pass: moves first to last, inclusive (cutting moves only, as toolpath_edit.h defines a pass).
struct Pass {
    std::uint32_t first = 0, last = 0;
};
std::vector<Pass> passesOf(const cam::Toolpath& path);
// The index into `passes` of the pass holding move `move`; nullopt when it is not a cutting move.
std::optional<std::size_t> passOfMove(const std::vector<Pass>& passes, std::uint32_t move);
// The pass of `path` that a pass edit at `at` (WCS mm) removes, matched as the engine matches it (within the tolerance
// for a tool of `toolDiameter` mm); nullopt when none is near enough.
std::optional<std::size_t> matchPass(const cam::Toolpath& path, Vec3 at, double toolDiameter);

// The stored JSON of the edit that removes pass `pass` of `path`, picked at move `pickedMove` (its point is that
// move's middle, or the nearest Cut move's: toolpath_edit.h pickPoint), and that point.
std::string passEditJson(const cam::Toolpath& path, std::size_t pass, std::uint32_t pickedMove, Vec3* at = nullptr);
// The stored JSON of a region edit: the polygon in WCS XY (mm), Z limits when given.
std::string regionEditJson(const std::vector<Vec2>& polygon, std::optional<double> zMin = std::nullopt,
                           std::optional<double> zMax = std::nullopt);

// One edit as the trim panel lists it.
struct EditInfo {
    std::string json;          // its stored JSON (canonical)
    bool region = false;       // a region (else a pass)
    Vec3 at{};                 // a pass edit's point, WCS mm
    std::vector<Vec2> polygon; // a region's polygon, WCS mm
    std::string text;          // "Pass through X12.5 Y3 Z-2", "Region of 4 points"
};
// The edit of its JSON; nullopt when it is not one cam.operation.trim takes.
std::optional<EditInfo> editInfo(const std::string& json);
// The operation's stored edits (Operation::extraJson "toolpathEdits"), in order; unreadable ones left out.
std::vector<EditInfo> storedEdits(const cam::Operation& op);
// cam.operation.trim's arguments setting `edits` (their JSON) on operation `op`; none clears them.
std::string trimArgsJson(const OperationId& op, const std::vector<std::string>& edits);

// Whether an entry of a toolpath's warnings is the note of what its edits did ("Trimmed: 1 pass removed: ..."), which
// the UI shows as a neutral note, not a warning (src/cam/toolpath_edit.h, THE NOTE).
bool isNote(std::string_view warning);
// `warnings` without the notes, and the notes alone, in order.
std::vector<std::string> withoutNotes(const std::vector<std::string>& warnings);
std::vector<std::string> notesOf(const std::vector<std::string>& warnings);

// The setup frame a backplot of `path` was drawn in (sim::buildBackplot's modelFromWcs), read back from three of its
// move ends far apart (the ends of every move are stored, in floats: good to about a micrometre on a part of a few
// hundred millimetres). A toolpath whose ends all lie on one line gives the translation alone (axes as the model's);
// nullopt without a move end.
std::optional<Xform> modelFromWcs(const cam::Toolpath& path, const sim::Backplot& backplot);
// p mapped by `x` (row-major 3 x 4), and by its inverse (rigid: the transpose of the rotation).
Vec3 apply(const Xform& x, Vec3 p);
Vec3 applyInverse(const Xform& x, Vec3 p);

} // namespace ray::api::cam_trim
