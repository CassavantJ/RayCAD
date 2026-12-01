// STL import (feature gap B17): an STL file through prepareImport and document.import becomes a reference mesh body
// (Body::extraJson {"mesh":true}) in the unit the user chose; feature commands refuse to edit it, except Move Body;
// it rebuilds from its stored object and from the file, and saves and reopens unchanged.
#include "parametric_test_util.h"

#include "features/import_feature.h"
#include "features/import_props.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <array>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;
using Catch::Matchers::ContainsSubstring;
namespace fx = ray::doc::features;

namespace {

struct Model {
    DocStatePtr state = std::make_shared<const DocState>();
    RebuildEnv env;

    void run(const Command& c)
    {
        const ICommandHandler* handler = builtinCommandRegistry()->find(c.name);
        REQUIRE(handler != nullptr);
        auto next = handler->apply(state, c.argsJson);
        if (!next) {
            FAIL(c.name << " failed: " << next.error().message);
        }
        state = *next;
    }
    Error fails(const Command& c)
    {
        const ICommandHandler* handler = builtinCommandRegistry()->find(c.name);
        REQUIRE(handler != nullptr);
        auto next = handler->apply(state, c.argsJson);
        if (next) {
            FAIL(c.name << " should have failed");
        }
        return next.error();
    }
};

// A 10 x 10 x 10 cube as ASCII STL, counter-clockwise triangles seen from outside.
std::string cubeStl()
{
    using P = std::array<int, 3>;
    const std::vector<std::array<P, 3>> tris = {
        {P{0, 0, 0}, P{0, 1, 0}, P{1, 1, 0}}, {P{0, 0, 0}, P{1, 1, 0}, P{1, 0, 0}},
        {P{0, 0, 1}, P{1, 0, 1}, P{1, 1, 1}}, {P{0, 0, 1}, P{1, 1, 1}, P{0, 1, 1}},
        {P{0, 0, 0}, P{1, 0, 0}, P{1, 0, 1}}, {P{0, 0, 0}, P{1, 0, 1}, P{0, 0, 1}},
        {P{0, 1, 0}, P{0, 1, 1}, P{1, 1, 1}}, {P{0, 1, 0}, P{1, 1, 1}, P{1, 1, 0}},
        {P{0, 0, 0}, P{0, 0, 1}, P{0, 1, 1}}, {P{0, 0, 0}, P{0, 1, 1}, P{0, 1, 0}},
        {P{1, 0, 0}, P{1, 1, 0}, P{1, 1, 1}}, {P{1, 0, 0}, P{1, 1, 1}, P{1, 0, 1}},
    };
    std::string out = "solid Stock block\n";
    for (const auto& t : tris) {
        out += "facet normal 0 0 0\nouter loop\n";
        for (const P& p : t) {
            out += "vertex " + std::to_string(p[0] * 10) + " " + std::to_string(p[1] * 10) + " " +
                   std::to_string(p[2] * 10) + "\n";
        }
        out += "endloop\nendfacet\n";
    }
    return out + "endsolid\n";
}

void write(const std::string& utf8Path, const std::string& bytes)
{
    std::ofstream out(std::filesystem::path(std::u8string(utf8Path.begin(), utf8Path.end())),
                      std::ios::binary | std::ios::trunc);
    out << bytes;
}

std::string geometryHash(const BuildResult& build)
{
    Hasher h;
    for (const auto& [id, body] : build.bodies) {
        h.str(id.value.toString());
        h.str(body.shape.contentHash().hex());
        h.bytes(body.map.serialize());
    }
    return h.finish().hex();
}

constexpr double kInch3 = 25.4 * 25.4 * 25.4;

} // namespace

TEST_CASE("an STL file imports as a reference mesh that only Move Body may change", "[doc][import][stl]")
{
    TempDir dir;
    const std::string path = dir.file("block.stl");
    write(path, cubeStl());

    Model m;
    ImportRequest request;
    request.feature = featureId(1);
    request.path = path;
    request.stlUnits = UnitSystem::Inch;
    JobContext ctx;
    auto prepared = prepareImport(request, ctx);
    REQUIRE(prepared);
    for (const auto& [hash, bytes] : prepared->objects) {
        auto put = m.env.pool->put(bytes);
        REQUIRE(put);
        REQUIRE(*put == hash);
    }
    m.run(prepared->command);

    // One mesh body, named from the STL solid; the props say STL in inches.
    REQUIRE(m.state->bodies.size() == 1);
    const Body body = m.state->bodies.front();
    CHECK(body.name == "Stock block");
    CHECK(body.extraJson == R"({"mesh":true})");
    CHECK(fx::isMeshBody(body));
    auto props = fx::parseImportProps(m.state->features.front().propsJson, true, "test");
    REQUIRE(props);
    CHECK(props->format == ImportFormat::Stl);
    CHECK(props->stlUnits == UnitSystem::Inch);
    CHECK(props->sourceUnits == UnitSystem::Inch);
    CHECK_THAT(m.state->features.front().propsJson, ContainsSubstring(R"("stlUnits":"inch")"));

    // It builds as a closed solid, 10 inches a side.
    BuildResultPtr built = m.env.rebuild(m.state);
    CHECK(report(*built, 1).status == FeatureStatus::Ok);
    const BuiltBody& mesh = built->bodies.at(body.id);
    CHECK(mesh.shape.count(kernel::SubKind::Solid) == 1);
    auto mass = kernel::massProps(mesh.shape);
    REQUIRE(mass);
    CHECK(near(mass->volume, 1000.0 * kInch3, 1e-6 * 1000.0 * kInch3));

    // A fillet on one of its edges is refused: the mesh is not editable geometry.
    auto resolver = naming::makeResolver({naming::ResolverBody{body.id, mesh.map, mesh.shape}});
    const naming::TopoRef edge = resolver->makeRef(body.id, kernel::SubId{kernel::SubKind::Edge, 0});
    const Error refused = m.fails(addFeature("fillet", 2, R"({"edges":[)" + refJson(edge) + R"(],"radius":1})"));
    CHECK_THAT(refused.message, ContainsSubstring("'Stock block' is an STL mesh: a reference, not editable geometry"));
    // So through the generic feature.add and feature.edit too.
    const std::string filletProps = R"({"edges":[)" + refJson(edge) + R"(],"radius":1})";
    const Error generic =
        m.fails(cmd("feature.add",
                    R"({"id":")" + uuid('f', 2) + R"(","type":"fillet","name":"Fillet","props":)" + filletProps + "}",
                    "Add fillet"));
    CHECK_THAT(generic.message, ContainsSubstring("feature.add: 'Stock block' is an STL mesh"));
    m.run(cmd("feature.add",
              R"({"id":")" + uuid('f', 2) + R"(","type":"fillet","name":"Fillet","props":{"edges":[],"radius":1}})",
              "Add fillet"));
    const Error edited =
        m.fails(cmd("feature.edit", R"({"id":")" + uuid('f', 2) + R"(","props":)" + filletProps + "}", "Edit fillet"));
    CHECK_THAT(edited.message, ContainsSubstring("feature.edit: 'Stock block' is an STL mesh"));
    m.run(cmd("feature.remove", R"({"id":")" + uuid('f', 2) + R"("})", "Remove fillet"));

    // Move Body may move it into place.
    m.run(addFeature("transform_body", 3, R"({"body":")" + body.id.value.toString() + R"(","z":"5 mm"})"));
    built = m.env.rebuild(m.state);
    CHECK(report(*built, 3).status == FeatureStatus::Ok);
    const Box3 box = kernel::bounds(built->bodies.at(body.id).shape);
    CHECK(near(box.min.z, 5.0, 1e-5));
    CHECK(near(box.max.z, 5.0 + 254.0, 1e-5));
    const std::string geometry = geometryHash(*built);

    // Saved and reopened: the same state, still a mesh, the same geometry.
    const StateObjects objects = serializeState(*m.state);
    std::map<Hash256, std::string> stored;
    for (const auto& [hash, bytes] : objects.features) {
        stored[hash] = bytes;
    }
    auto reopened = deserializeState(objects.manifest, [&](const Hash256& h) -> Result<std::string> {
        const auto it = stored.find(h);
        if (it == stored.end()) {
            return tl::unexpected(Error{ErrorCode::NotFound, "missing", {}});
        }
        return it->second;
    });
    REQUIRE(reopened);
    CHECK(reopened->stateHash() == m.state->stateHash());
    REQUIRE(reopened->bodies.size() == 1);
    CHECK(fx::isMeshBody(reopened->bodies.front()));
    const auto reloaded = std::make_shared<const DocState>(std::move(*reopened));
    CHECK(geometryHash(*m.env.rebuild(reloaded)) == geometry);

    // Without the stored object the file is read again, in the unit kept in the props: the same geometry.
    RebuildEnv fresh;
    const BuildResultPtr again = fresh.rebuild(reloaded);
    CHECK_THAT(report(*again, 1).message, ContainsSubstring("stored geometry was missing"));
    CHECK_THAT(report(*again, 1).message, !ContainsSubstring("differs"));
    CHECK(geometryHash(*again) == geometry);
}

TEST_CASE("STL import props: the unit defaults to mm and STEP props are unchanged", "[doc][import][stl]")
{
    const std::string hash(64, 'a');
    auto stl = fx::parseImportProps(R"({"sourceFile":"a.stl","format":"stl","fileHash":")" + hash + "\"}", true, "t");
    REQUIRE(stl);
    CHECK(stl->stlUnits == UnitSystem::Metric);
    CHECK_THAT(fx::writeImportProps(*stl), ContainsSubstring(R"("stlUnits":"mm")"));

    auto step =
        fx::parseImportProps(R"({"sourceFile":"a.step","format":"step","fileHash":")" + hash + "\"}", true, "t");
    REQUIRE(step);
    CHECK_FALSE(step->stlUnits.has_value());
    CHECK_THAT(fx::writeImportProps(*step), !ContainsSubstring("stlUnits"));
    // A STEP import does not take an STL unit.
    CHECK_FALSE(fx::parseImportProps(
        R"({"sourceFile":"a.step","format":"step","stlUnits":"mm","fileHash":")" + hash + "\"}", true, "t"));
    CHECK(fx::formatFromPath("C:/parts/Bracket.STL") == ImportFormat::Stl);
}

TEST_CASE("an open STL mesh imports as a shell marked open, and cannot be a setup's stock", "[doc][import][stl][cam]")
{
    // The cube without its top: open.
    std::string stl = cubeStl();
    {
        // The two top triangles are the third and fourth facets (cubeStl's order): drop them.
        const auto nth = [&](const std::string& what, int n) {
            std::size_t at = std::string::npos;
            for (int k = 0; k <= n; ++k)
                at = stl.find(what, at == std::string::npos ? 0 : at + 1);
            return at;
        };
        const std::size_t from = nth("facet normal", 2);
        const std::size_t to = nth("endfacet\n", 3) + std::string("endfacet\n").size();
        stl.erase(from, to - from);
    }
    TempDir dir;
    const std::string path = dir.file("open.stl");
    write(path, stl);
    Model m;
    ImportRequest request;
    request.feature = featureId(1);
    request.path = path;
    JobContext ctx;
    auto prepared = prepareImport(request, ctx);
    REQUIRE(prepared);
    for (const auto& [hash, bytes] : prepared->objects)
        REQUIRE(m.env.pool->put(bytes));
    m.run(prepared->command);
    REQUIRE(m.state->bodies.size() == 1);
    const Body body = m.state->bodies.front();
    CHECK(body.extraJson == R"({"mesh":true,"open":true})");
    CHECK(fx::isMeshBody(body));
    CHECK(fx::isOpenMeshBody(body));
    CHECK_THAT(m.state->features.front().propsJson, ContainsSubstring(R"("open":true)"));
    BuildResultPtr built = m.env.rebuild(m.state);
    CHECK(built->bodies.at(body.id).shape.count(kernel::SubKind::Solid) == 0);
    // As the stock of a setup with no part body: refused, saying why.
    const Error refused = m.fails(Command{
        "cam.setup.add",
        R"({"id":"a1000000-0000-4000-8000-000000000001","name":"Plate","partBodies":[],"stock":{"type":"solid","body":")" +
            body.id.value.toString() + R"("},"machine":"91000000-0000-4000-8000-000000000001"})",
        ""});
    CHECK_THAT(refused.message, ContainsSubstring("an open mesh (not a closed solid)"));
    // The closed cube is no open mesh: its props have no "open".
    write(path, cubeStl());
    Model closed;
    request.feature = featureId(2);
    auto again = prepareImport(request, ctx);
    REQUIRE(again);
    closed.run(again->command);
    CHECK_FALSE(fx::isOpenMeshBody(closed.state->bodies.front()));
    CHECK_THAT(closed.state->features.front().propsJson, !ContainsSubstring("\"open\""));
}
