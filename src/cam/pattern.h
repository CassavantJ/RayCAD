// Gap row 2.10, a pattern of an operation (cam.h OpPattern): the copies of its toolpath the CAM engine adds after the
// type has generated the first (engine.cpp runGenerator). Private to src/cam.
//
// COPIES. In order: Linear row by row, X fastest (copy (i, j) moved by i pitchX, j pitchY); Circular copy k turned by
// k times the angle (counter-clockwise; 360 / count when the angle is 0) about the centre. The first copy is the
// toolpath as generated. Every move keeps its kind, role, feed and flags; points, arc centres and cycle positions are
// moved (rounded to the nanometre); heights are untouched.
// LINKS. After a copy: a rapid straight up to the safe height (the highest Z of the toolpath: its start, every end
// point, and every cycle's clearance and retract), a rapid across to above the next copy's start, and a rapid down to
// its start height. A link whose move has length 0 is left out.
// STATS. cut, rapid and air-cut lengths times the copies, plus the links' length as rapid; Z range and engagement as
// the first copy's. One warning is added: how many copies, and that the type did not check them against the part and
// the fixtures. REFUSED (InvalidArgument, naming the field): fewer than 1 copy along a direction; more than
// kMaxPatternCopies copies; a pitch of 0 along a direction with more than one copy; a pitch or centre beyond 100 m; an
// angle beyond 360 degrees; copies turned by an angle that is not a whole turn when the toolpath has arcs outside the
// XY plane (they cannot be turned about Z).
#pragma once

#include <ray/cam.h>

namespace ray::cam {

inline constexpr int kMaxPatternCopies = 1000;

// Whether `p` can be used (see REFUSED, the toolpath-independent part).
Status checkPattern(const OpPattern& p);
// `path` with the pattern's copies (see the header); a pattern of one copy gives the path back as it is. Linear and
// Circular only (InvalidArgument for Mirror: see below).
Result<Toolpath> applyPattern(const Toolpath& path, const OpPattern& p);

// MIRROR (OpPattern::Mode::Mirror). The engine generates the operation twice: on its geometry, then on
// mirroredGeometry(geometry): the part, fixture and sketch-curve shapes reflected by kernel::mirrored in the plane (in
// the model frame; their sub-shapes keep their order, so the picks, `selected`, name the reflected faces and edges),
// the stock box, the in-process stock slices (points reflected, arcs turning the other way) and the sketch holes
// reflected in the WCS. joinMirrored then puts the second after the first, linked as copies are (a rapid up to the
// higher of their highest points, across, down), stats summed, the second's warnings marked as the mirrored copy's,
// and one warning that the copy was checked against the reflected part, not the real one.
Result<ResolvedGeometry> mirroredGeometry(const ResolvedGeometry& geometry, const OpPattern& p);
Toolpath joinMirrored(const Toolpath& first, const Toolpath& second);

} // namespace ray::cam
