// A planar face's reference made the way the UI and the API make one (the model.reference action,
// src/api/builtin_actions.cpp: a resolver of the document's built body, makeRef, naming::toJson) goes into a feature's
// props unchanged: the command's argument schema takes it (checked with the API's own validator, as the API's registry
// checks every action's arguments before the document sees them), and the feature builds. In T-081b a reference handed
// straight from model.reference broke on the TopoRef schema of the feature props (doc/features/feature_props.cpp
// topoRefSchema: it had no "outline" member, which a planar face's reference records); the doc tests made their
// references with the document's own writer and never met the schema.
#include "parametric_test_util.h"

#include "api/json.h"   // src/api, compiled into this test (tests/unit/doc/CMakeLists.txt)
#include "api/schema.h" // the validator the API's registry runs on every action's arguments

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;

namespace {

// The top face of the block: planar, its centroid at z `at`.
std::optional<kernel::SubId> topFace(const kernel::Shape& shape, double at)
{
    return findFace(shape, [&](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, at, 1e-9);
    });
}

} // namespace

TEST_CASE("a planar face's reference as model.reference makes it goes into a push/pull unchanged: the command's "
          "schema takes it and the feature builds",
          "[doc][directedit][references]")
{
    DocEnv env;
    env.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, 40, 20))));
    env.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    REQUIRE(env.settle());
    const BuildResultPtr b0 = env.doc->build();
    REQUIRE(b0 != nullptr);
    REQUIRE(report(*b0, 3).status == FeatureStatus::Ok);

    // model.reference: the document's latest build, a resolver of the body, makeRef, naming::toJson.
    const BuiltBody& body = bodyOf(*b0, 'b');
    const auto top = topFace(body.shape, 10);
    REQUIRE(top);
    auto resolver = naming::makeResolver({naming::ResolverBody{bodyId('b'), body.map, body.shape}});
    REQUIRE(resolver != nullptr);
    const naming::TopoRef ref = resolver->makeRef(bodyId('b'), *top);
    REQUIRE_FALSE(ref.names.empty());
    const std::string refText = naming::toJson(ref);
    auto refValue = api::json::parse(refText);
    REQUIRE(refValue);
    REQUIRE(refValue->isObject());
    // A planar face's reference records its outline (naming.h TopoRef::outline): the member the schema lacked.
    const api::json::Value* outline = refValue->find("outline");
    REQUIRE(outline != nullptr);
    CHECK(outline->isObject());

    // The push/pull's arguments, the reference in them as model.reference gave it.
    const std::string args =
        R"({"id":")" + uuid('f', 4) + R"(","props":{"faces":[)" + refText + R"(],"distance":"1 mm"}})";
    const ICommandHandler* handler = builtinCommandRegistry()->find("feature.offset_face.add");
    REQUIRE(handler != nullptr);
    auto schema = api::json::parse(handler->argsSchemaJson());
    REQUIRE(schema);
    // Every member model.reference writes is a property of the TopoRef schema the face goes through.
    const api::json::Value* faceSchema = schema->find("properties");
    for (const char* key : {"props", "properties", "faces", "items", "properties"}) {
        REQUIRE(faceSchema != nullptr);
        faceSchema = faceSchema->find(key);
    }
    REQUIRE(faceSchema != nullptr);
    for (const auto& [key, value] : refValue->asObject()) {
        INFO("member \"" << key << "\" of the reference");
        CHECK(faceSchema->find(key) != nullptr);
    }
    // The API's registry: defaults filled in, then the arguments validated against the command's schema.
    auto instance = api::json::parse(args);
    REQUIRE(instance);
    api::schema::fillDefaults(*schema, *instance);
    const Status valid = api::schema::validate(*schema, *instance);
    INFO((valid ? std::string() : valid.error().message));
    REQUIRE(valid);

    // The document takes the command, stores the reference as given and builds the push/pull: the top at z 11.
    REQUIRE(env.run(cmd("feature.offset_face.add", args, "Push/Pull")) != nullptr);
    CHECK(env.doc->state()->features.back().propsJson.find("\"outline\":") != std::string::npos);
    REQUIRE(env.settle());
    const BuildResultPtr b = env.doc->build();
    REQUIRE(b != nullptr);
    INFO(report(*b, 4).message);
    REQUIRE(report(*b, 4).status == FeatureStatus::Ok);
    CHECK(volumeOf(*b, 'b') == Catch::Approx(40.0 * 20 * 11).epsilon(1e-12));
    CHECK(topFace(bodyOf(*b, 'b').shape, 11).has_value());
    // And the reference itself still resolves to the moved top face.
    const naming::Resolved r = resolveOn(*b, 'b', ref);
    CHECK(r.state == naming::ResolveState::Exact);
}
