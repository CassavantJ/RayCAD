// The "datum_plane" feature type (datum_plane_feature.h). Its props and its plane are read and worked out by
// reference_geometry.cpp (parseDatumPlane, evaluateDatumPlane), which the sketch tool's plane lookup shares.
#include "datum_plane_feature.h"

#include "feature_props.h"
#include "reference_geometry.h"

#include <exception>
#include <new>
#include <utility>

namespace ray::doc::features {
namespace {

class DatumPlaneType final : public IFeatureType,
                             public ParametricType,
                             public detail::BodyDeclaration,
                             public detail::ParametersFromProps {
public:
    std::string_view typeName() const override { return kDatumPlaneType; }
    std::string_view propsSchemaJson() const override { return datumPlanePropsSchema(); }
    std::string_view title() const override { return "Datum Plane"; }

    std::vector<naming::TopoRef> references(const Feature& f) const override
    {
        auto props = parseDatumPlane(f, false);
        std::vector<naming::TopoRef> out;
        if (!props) {
            return out;
        }
        for (const auto* p : {&props->base, &props->base2}) {
            if (*p && (*p)->face) {
                out.push_back(*(*p)->face);
            }
        }
        if (props->axis) {
            appendRefs(*props->axis, out);
        }
        for (const PointRef& p : props->points) {
            appendRefs(p, out);
        }
        if (props->face) {
            out.push_back(*props->face);
        }
        return out;
    }

    std::vector<BodyId> bodiesWritten(const Feature&) const override { return {}; }
    bool writesOnlyDeclared() const override { return true; }

    Status validate(const DocState& state, std::size_t, const Feature& f) const override
    {
        auto props = parseDatumPlane(f, true);
        if (!props) {
            return tl::unexpected(props.error());
        }
        const DocumentParams params = documentParams(state);
        const std::string where = featureLabel(f);
        if (auto ok = checkNumeric(props->offset, params, Parameter::Kind::Length, where, "offset"); !ok) {
            return ok;
        }
        if (props->mode == "angle") {
            if (auto ok = checkNumeric(props->angle, params, Parameter::Kind::Angle, where, "angle"); !ok) {
                return ok;
            }
        }
        for (const auto* p : {&props->base, &props->base2}) {
            if (*p) {
                if (auto ok = checkDatum(state, f, (*p)->datum, kDatumPlaneType, "datum plane"); !ok) {
                    return ok;
                }
            }
        }
        if (props->axis) {
            if (auto ok = checkDatum(state, f, props->axis->datum, kDatumAxisType, "datum axis"); !ok) {
                return ok;
            }
        }
        for (const PointRef& p : props->points) {
            if (auto ok = checkDatum(state, f, p.datum, kDatumPointType, "datum point"); !ok) {
                return ok;
            }
        }
        return {};
    }

    Result<FeatureOutput> rebuild(const Feature& f, RebuildContext& ctx) const override
    {
        try {
            auto plane = evaluateDatumPlane(f, ctx, rebuildDatums(ctx, f));
            if (!plane) {
                return tl::unexpected(plane.error());
            }
            auto artifact = std::make_shared<PlaneArtifact>();
            artifact->plane = *plane;
            detail::publishArtifact(ctx, std::move(artifact));
            return FeatureOutput{};
        } catch (const std::bad_alloc&) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": out of memory");
        } catch (...) {
            return failed(ErrorCode::Internal, featureLabel(f) + ": unexpected failure");
        }
    }
};

} // namespace

std::unique_ptr<IFeatureType> makeDatumPlaneFeatureType()
{
    return std::make_unique<DatumPlaneType>();
}

std::string_view datumPlanePropsSchema()
{
    static const std::string text = datumPlaneSchema();
    return text;
}

} // namespace ray::doc::features
