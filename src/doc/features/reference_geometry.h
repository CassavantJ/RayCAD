// Reference geometry (feature gap B9), private to src/doc and its tests: points and axes as features take them, the
// datum axis and datum point feature types, and the modes of the datum plane beyond an offset.
//
// A point reference: {"vertex": <vertex reference>} | {"datum": "<datum_point id>"} | {"xyz": [<length> x 3]} |
//   {"center": <reference to a circle or arc edge>} | {"midpoint": <edge reference>}.
// An axis reference: {"principal": "x" | "y" | "z"} (through the origin) | {"edge": <straight, circle or arc edge>}
//   (a straight edge from its start to its end; a round edge: its axis through its centre) | {"face": <cylindrical or
//   conical face>} (its axis) | {"datum": "<datum_axis id>"}.
// Element references resolve where the feature stands, as every feature's do: Exact, Split and Merged answers are
// used (the first piece), Broken and unconfirmed Repaired ones fail with a message naming what was picked.
//
// The datum features are evaluated by one function each from their props and a DatumSource, which answers another
// datum by id: in a rebuild from the artifact that datum published (so the read is recorded), elsewhere (the sketch
// tool resolving a plane on the latest build: src/api/sketch_edit.cpp) by evaluating that datum's props in turn.
#pragma once

#include "feature_props.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace ray::doc::features {

inline constexpr std::string_view kDatumAxisType = "datum_axis";
inline constexpr std::string_view kDatumPointType = "datum_point";

std::unique_ptr<IFeatureType> makeDatumAxisFeatureType();
std::unique_ptr<IFeatureType> makeDatumPointFeatureType();
std::string_view datumAxisPropsSchema();
std::string_view datumPointPropsSchema();

struct AxisLine {
    Vec3 origin;
    Vec3 dir; // unit
};
struct AxisArtifact : detail::FeatureArtifact {
    AxisLine axis;
};
struct PointArtifact : detail::FeatureArtifact {
    Vec3 point;
};

struct PointRef {
    std::optional<naming::TopoRef> vertex, center, midpoint;
    std::optional<FeatureId> datum;
    std::optional<std::array<json::Value, 3>> xyz;
};
struct AxisRef {
    std::string principal;
    std::optional<naming::TopoRef> edge, face;
    std::optional<FeatureId> datum;
};

Result<PointRef> readPointRef(const PropsReader& r, const json::Value& v, const std::string& field);
Result<AxisRef> readAxisRef(const PropsReader& r, const json::Value& v, const std::string& field);
std::string pointRefSchema();
std::string axisRefSchema();
// The element references a point or axis reference holds (for IFeatureType::references).
void appendRefs(const PointRef& p, std::vector<naming::TopoRef>& out);
void appendRefs(const AxisRef& a, std::vector<naming::TopoRef>& out);
// The datum features a reference names, for validate(): each must be an earlier feature of the right type.
Status checkDatum(const DocState& state, const Feature& self, const std::optional<FeatureId>& id, std::string_view type,
                  std::string_view role);

// Another datum's geometry by id.
struct DatumSource {
    std::function<Result<kernel::Plane>(const FeatureId&)> plane;
    std::function<Result<AxisLine>(const FeatureId&)> axis;
    std::function<Result<Vec3>(const FeatureId&)> point;
};
// The source a rebuild gives: the artifacts of earlier datums (checked earlier, of the right type, not suppressed).
DatumSource rebuildDatums(RebuildContext& ctx, const Feature& self);

Result<kernel::Plane> planeOf(const PlaneRef& ref, RebuildContext& ctx, const DatumSource& datums,
                              const std::string& what);
Result<AxisLine> axisOf(const AxisRef& ref, RebuildContext& ctx, const DatumSource& datums, const std::string& what);
Result<Vec3> pointOf(const PointRef& ref, RebuildContext& ctx, const DatumSource& datums, const std::string& what);

// The datum plane's props (datum_plane_feature.h has the modes).
struct DatumPlaneProps {
    std::string mode = "offset"; // offset, angle, three_points, mid_plane, tangent
    std::optional<PlaneRef> base, base2;
    std::optional<AxisRef> axis;
    std::vector<PointRef> points;
    std::optional<naming::TopoRef> face;
    json::Value offset, angle;
    bool flip = false;
};
Result<DatumPlaneProps> parseDatumPlane(const Feature& f, bool strict);
std::string datumPlaneSchema();

// The geometry a datum feature defines, from its props (its rebuild publishes it).
Result<kernel::Plane> evaluateDatumPlane(const Feature& f, RebuildContext& ctx, const DatumSource& datums);
Result<AxisLine> evaluateDatumAxis(const Feature& f, RebuildContext& ctx, const DatumSource& datums);
Result<Vec3> evaluateDatumPoint(const Feature& f, RebuildContext& ctx, const DatumSource& datums);

} // namespace ray::doc::features
