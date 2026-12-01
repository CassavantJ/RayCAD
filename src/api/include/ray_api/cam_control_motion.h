// How a control runs a toolpath, as far as the simulation and the posted-program check (cam_verify_post.h) need it:
// cutter compensation G41/G42 done by the control, and the path of a rapid (G0). The simulator's own toolpaths
// (cam_sim.h buildSimProgram) and a program read back from the G-code both go through these functions, so the two sides
// of a comparison are moved the same way. Not one of the contract headers in include/ray/.
//
// CUTTER COMPENSATION (compensate): a run of moves with Move::compensation 1 (G41, the tool left of the path) or 2
// (G42, right) in the XY plane is offset by `radius`:
//   - a straight move shifts by the radius beside it; an arc keeps its centre and changes its radius (left of a
//     counter-clockwise arc is toward the centre); an arc that would vanish (radius <= 0) is kept as programmed, as a
//     control would stop with an alarm there;
//   - the move that switches it on (the first of a run) starts at its programmed start and ends at its end shifted
//     beside the next move's start (start-up "type A"); the move after a run (compensation off) starts at the last
//     shifted point and ends at its programmed end;
//   - a move along Z only keeps the shift it has; moves outside the XY plane end the run and are kept as programmed;
//   - inside corners: both moves stop where their shifted paths cross (lines and arcs alike);
//   - outside corners by the control's corner style (CornerStyle, cornerStyleOf):
//       Fanuc  (FANUC-like controls, Mazak in its ISO mode, Haas with Setting 58 = FANUC): the shifted paths extended
//       to
//              where they cross when the path turns by 90 degrees or less; a sharper turn goes on along each move by
//              the radius and joins the two ends with a straight move (three moves around the corner);
//       Arc    (RS274/NGC controls, generic ISO): an arc about the programmed corner, of the tool's radius.
//   Neither style is proven on a control here (no machine has run a RayCAD program yet): they follow the common
//   description of these controls, and the part's surface they give is the same (the tool touches the corner in both);
//   only the air the tool sweeps outside the corner differs.
// RAPIDS (rapidPath, expandRapids): a "dogleg" control moves each axis at its own rapid rate (AxisDef::rapidMmMin; an
//   axis whose rate is not known moves at the fastest known rate, all axes alike when none is known), so the path bends
//   where the first axes arrive; a "straight" control interpolates G0 as a line. MachineDef::rapidMode says which; when
//   it says nothing, dogleg is assumed (the more common setting of these controls; reported where it matters).
#pragma once

#include <ray/api.h>

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ray::api::cam_control {

enum class CornerStyle { Fanuc, Arc };
// The corner style of a post or machine dialect ("fanuc", "haas-ngc", "mazak-smooth": Fanuc; "generic-iso" and
// anything starting with "iso" or "rs274": Arc; anything else Fanuc).
CornerStyle cornerStyleOf(std::string_view dialect);

// `path` with cutter compensation by `radius` (mm) applied to its compensated runs (see the header). radius <= 0, or no
// move with compensation: the path as it is. Moves keep their kind, role, feed and flags; corner moves added are copies
// of the move before the corner with their own end.
// `source` (optional): for every move of the result, the index of the move of `path` it comes from (a corner's added
// moves: the move after the corner); left empty when the result is `path` itself.
cam::Toolpath compensate(const cam::Toolpath& path, double radiusMm, CornerStyle style,
                         std::vector<std::uint32_t>* source = nullptr);

enum class RapidMode { Straight, Dogleg };
// The machine's rapid mode (MachineDef::rapidMode "straight" or "dogleg"); `known` is false when it says nothing (then
// Dogleg).
RapidMode rapidModeOf(const lib::MachineDef& machine, bool* known = nullptr);
// The corners of the path a rapid from `from` to `to` (mm) takes on `machine` in `mode`, `from` and `to` included (2
// points for a straight one, up to 4 for a dogleg).
std::vector<std::array<double, 3>> rapidPath(const std::array<double, 3>& from, const std::array<double, 3>& to,
                                             const lib::MachineDef& machine, RapidMode mode);
// `path` with every Rapid move split at the corners of its dogleg (mode Dogleg); Straight: the path as it is.
// `source` as compensate's (a rapid's pieces: that rapid).
cam::Toolpath expandRapids(const cam::Toolpath& path, const lib::MachineDef& machine, RapidMode mode,
                           std::vector<std::uint32_t>* source = nullptr);

} // namespace ray::api::cam_control
