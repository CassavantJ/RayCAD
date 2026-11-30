// tessellateMany (T-100, ray_kernel/mesh_batch.h): the display meshes of many bodies made in one BRepMesh call are,
// field by field and bit for bit, the meshes tessellate() makes for each body alone. No OCCT header here (PLAN.md 0.4
// rule 1).
#include <catch2/catch_test_macros.hpp>

#include "kernel_test_util.h"

#include <ray_kernel/mesh_batch.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace ray;
using namespace ray::kernel;

namespace fs = std::filesystem;

namespace {

const std::string kData = RAY_KERNEL_TEST_DATA_DIR;
const std::string kCorpus = RAY_CORPUS_DIR;
constexpr double kPi = 3.14159265358979323846;

// Floats compared by their bits, so -0.0 and 0.0 or two NaNs are not taken as equal or unequal by accident.
bool sameBits(const std::vector<float>& a, const std::vector<float>& b)
{
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
}

void requireSameMesh(const Mesh& a, const Mesh& b)
{
    CHECK(sameBits(a.positions, b.positions));
    CHECK(sameBits(a.normals, b.normals));
    CHECK(a.indices == b.indices);
    CHECK(sameBits(a.edgePositions, b.edgePositions));
    REQUIRE(a.faces.size() == b.faces.size());
    for (std::size_t i = 0; i < a.faces.size(); ++i) {
        CHECK(a.faces[i].face == b.faces[i].face);
        CHECK(a.faces[i].firstIndex == b.faces[i].firstIndex);
        CHECK(a.faces[i].indexCount == b.faces[i].indexCount);
    }
    REQUIRE(a.edges.size() == b.edges.size());
    for (std::size_t i = 0; i < a.edges.size(); ++i) {
        CHECK(a.edges[i].edge == b.edges[i].edge);
        CHECK(a.edges[i].firstVertex == b.edges[i].firstVertex);
        CHECK(a.edges[i].vertexCount == b.edges[i].vertexCount);
    }
    CHECK(a.failedFaces == b.failedFaces);
}

std::vector<Shape> bodiesOf(const std::vector<std::string>& files)
{
    std::vector<Shape> shapes;
    for (const std::string& file : files) {
        JobContext ctx;
        Result<ImportResult> r = importStep(file, ImportOptions{}, ctx);
        INFO(file << ": " << (r ? std::string() : r.error().message));
        REQUIRE(r.has_value());
        for (ImportedBody& body : r->bodies)
            shapes.push_back(std::move(body.shape));
    }
    return shapes;
}

void compareAt(const std::vector<Shape>& shapes, const MeshOptions& options)
{
    JobContext ctx;
    Result<std::vector<Result<Mesh>>> batch = tessellateMany(shapes, options, ctx);
    INFO("tessellateMany: " << (batch ? std::string() : batch.error().message));
    REQUIRE(batch.has_value());
    REQUIRE(batch->size() == shapes.size());
    for (std::size_t i = 0; i < shapes.size(); ++i) {
        INFO("body " << i << " at " << options.chordTol << " mm");
        JobContext one;
        Result<Mesh> alone = tessellate(shapes[i], options, one);
        REQUIRE(alone.has_value() == (*batch)[i].has_value());
        if (alone)
            requireSameMesh(*alone, *(*batch)[i]);
    }
}

} // namespace

TEST_CASE("meshes made in one call for many bodies are the meshes made for each alone", "[mesh][mesh_batch]")
{
    std::vector<std::string> files = {kCorpus + "/nist-pmi/nist_ctc_01_asme1_rd_geometry.stp",
                                      kCorpus + "/nist-pmi/nist_ftc_06_asme1_rd_geometry.stp",
                                      kCorpus + "/nist-pmi/nist_ftc_10_asme1_rb_geometry.stp",
                                      kCorpus + "/raycad-synthetic/rib_plate_3.stp",
                                      kCorpus + "/raycad-synthetic/manifold_block_4.stp",
                                      kCorpus + "/raycad-synthetic/fillet_block_4.stp",
                                      kCorpus + "/occt/screw.step",
                                      kData + "/assembly_mm.step",
                                      kData + "/loose_faces.step"};
    // RAY_PERF_STEP (tools/perf_pass.py's 50 MB file), when it names one: S3's 24-body file, by hand.
    if (const char* big = std::getenv("RAY_PERF_STEP"); big != nullptr && fs::exists(big))
        files.push_back(big);
    const std::vector<Shape> shapes = bodiesOf(files);
    REQUIRE(shapes.size() >= 10);
    compareAt(shapes, MeshOptions{0.2, 20.0 * kPi / 180.0}); // the first view's tolerance (api::viewer::kCoarse*)
    compareAt(shapes, MeshOptions{0.05, 12.0 * kPi / 180.0});
}

TEST_CASE("tessellateMany refuses what tessellate refuses and honours a cancel", "[mesh][mesh_batch]")
{
    const std::vector<Shape> shapes = bodiesOf({kData + "/assembly_mm.step"});
    JobContext ctx;
    CHECK_FALSE(tessellateMany(shapes, MeshOptions{-1.0, 0.3}, ctx).has_value());
    std::vector<Shape> withNull = shapes;
    withNull.emplace_back();
    CHECK_FALSE(tessellateMany(withNull, MeshOptions{0.2, 0.3}, ctx).has_value());
    CancelSource source;
    source.cancel();
    JobContext cancelled{source.token(), {}};
    Result<std::vector<Result<Mesh>>> r = tessellateMany(shapes, MeshOptions{0.2, 0.3}, cancelled);
    REQUIRE_FALSE(r.has_value());
    CHECK(r.error().code == ErrorCode::Cancelled);
    Result<std::vector<Result<Mesh>>> none = tessellateMany({}, MeshOptions{0.2, 0.3}, ctx);
    REQUIRE(none.has_value());
    CHECK(none->empty());
}
