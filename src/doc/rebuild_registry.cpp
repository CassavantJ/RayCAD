// The feature type registry and the built-in feature types (<ray/document.h>).
#include "features/datum_plane_feature.h"
#include "features/delete_face_feature.h"
#include "features/draft_feature.h"
#include "features/extrude_feature.h"
#include "features/fillet_feature.h"
#include "features/hole_feature.h"
#include "features/import_feature.h"
#include "features/mirror_feature.h"
#include "features/offset_face_feature.h"
#include "features/pattern_feature.h"
#include "features/reference_geometry.h"
#include "features/resize_hole_feature.h"
#include "features/revolve_feature.h"
#include "features/shell_feature.h"
#include "features/sketch_feature.h"
#include "features/split_body_feature.h"
#include "features/sweep_features.h"
#include "features/transform_body_feature.h"

#include <ray/document.h>

#include <exception>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace ray::doc {

void FeatureRegistry::add(std::unique_ptr<IFeatureType> type)
{
    try {
        if (!type) {
            log(LogLevel::Warn, "doc", "A null feature type was not registered");
            return;
        }
        std::string name(type->typeName());
        if (name.empty()) {
            log(LogLevel::Warn, "doc", "A feature type without a name was not registered");
            return;
        }
        if (types_.count(name) != 0) {
            log(LogLevel::Warn, "doc", "The feature type '" + name + "' is registered already; the first one is kept");
            return;
        }
        types_.emplace(std::move(name), std::move(type));
    } catch (...) {
        log(LogLevel::Error, "doc", "Out of memory while registering a feature type");
    }
}

const IFeatureType* FeatureRegistry::find(std::string_view typeName) const
{
    const auto it = types_.find(typeName);
    return it == types_.end() ? nullptr : it->second.get();
}

std::vector<std::string> FeatureRegistry::typeNames() const
{
    std::vector<std::string> out;
    try {
        for (const auto& entry : types_) {
            out.push_back(entry.first);
        }
    } catch (...) {
        out.clear();
    }
    return out;
}

Status registerBuiltinFeatureTypes(FeatureRegistry& registry)
{
    try {
        std::vector<std::unique_ptr<IFeatureType>> types;
        types.push_back(features::makeImportFeatureType());
        // The parametric types (task T-096).
        types.push_back(features::makeDatumPlaneFeatureType());
        types.push_back(features::makeSketchFeatureType());
        types.push_back(features::makeExtrudeFeatureType());
        types.push_back(features::makeRevolveFeatureType());
        types.push_back(features::makeFilletFeatureType());
        types.push_back(features::makeChamferFeatureType());
        types.push_back(features::makeHoleFeatureType());          // task T-097
        types.push_back(features::makeTransformBodyFeatureType()); // task T-077
        types.push_back(features::makeDeleteFaceFeatureType());    // task T-082
        types.push_back(features::makeOffsetFaceFeatureType());
        types.push_back(features::makeResizeHoleFeatureType());
        types.push_back(features::makeMirrorFeatureType()); // feature gap 7
        types.push_back(features::makeLinearPatternFeatureType());
        types.push_back(features::makeCircularPatternFeatureType());
        types.push_back(features::makeShellFeatureType());
        types.push_back(features::makeDraftFeatureType());
        types.push_back(features::makeSplitBodyFeatureType());
        types.push_back(features::makeDatumAxisFeatureType()); // feature gap B9
        types.push_back(features::makeDatumPointFeatureType());
        types.push_back(features::makeRibFeatureType()); // rib, sweep and loft
        types.push_back(features::makeSweepFeatureType());
        types.push_back(features::makeLoftFeatureType());
        for (const auto& type : types) {
            if (registry.find(type->typeName()) != nullptr) {
                return tl::unexpected(
                    Error{ErrorCode::InvalidArgument,
                          "The feature type '" + std::string(type->typeName()) + "' is already registered",
                          {}});
            }
        }
        for (auto& type : types) {
            registry.add(std::move(type));
        }
        return {};
    } catch (...) {
        return tl::unexpected(Error{ErrorCode::Internal, "Out of memory while registering the feature types", {}});
    }
}

std::shared_ptr<const FeatureRegistry> builtinFeatureRegistry()
{
    try {
        static const std::shared_ptr<const FeatureRegistry> registry = [] {
            auto made = std::make_shared<FeatureRegistry>();
            if (!registerBuiltinFeatureTypes(*made)) {
                made.reset();
            }
            return std::shared_ptr<const FeatureRegistry>(std::move(made));
        }();
        return registry;
    } catch (...) {
        return {};
    }
}

} // namespace ray::doc
