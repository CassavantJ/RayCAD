// The "datum_plane" feature type (task T-096), private to src/doc and its tests.
//
// Props: {"mode"?: "offset" (default) | "angle" | "three_points" | "mid_plane" | "tangent",
//         "base": {"principal": "xy" | "yz" | "xz"} | {"datum": "<datum_plane id>"} | {"face": <TopoRef>},
//         "offset"?: <length, default 0>, "flip"?: false, and by mode (feature gap B9, additive; point and axis
//         references: reference_geometry.h):
//  - angle: "axis": <axis reference>, "angle": <angle>. The base turned about the axis; the plane holds the axis.
//  - three_points: "points": [<point reference> x 3], no "base". x runs from the first point to the second.
//  - mid_plane: "base2": <plane>. Half way between two parallel planes, else bisecting them: (n1 - n2) . x = d1 - d2.
//  - tangent: "face": <cylindrical face>. Touching it, parallel to the base, where the base's normal points ("flip":
//    the other side).
// The plane is then moved along its normal by `offset`; `flip` reverses the normal and the x direction (the y
// direction stays). It writes no body; it publishes its plane (PlaneArtifact) for sketches and other datums. A
// document from before the modes has no "mode" and reads as before.
#pragma once

#include <ray/document.h>

#include <memory>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kDatumPlaneType = "datum_plane";

std::unique_ptr<IFeatureType> makeDatumPlaneFeatureType();
std::string_view datumPlanePropsSchema();

} // namespace ray::doc::features
