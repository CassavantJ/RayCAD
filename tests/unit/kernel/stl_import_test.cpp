// STL import (feature gap B17): kernel::importStl on small ASCII and binary files written here. No OCCT header.
#include <catch2/catch_test_macros.hpp>

#include "kernel_test_util.h"

#include <io_internal.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using namespace ray;
using namespace ray::kernel;
using ray::kernel::test::close;
using ray::kernel::test::take;

namespace fs = std::filesystem;

namespace {

using Tri = std::array<Vec3, 3>;

// The 12 triangles of the cube [0, s]^3, counter-clockwise seen from outside.
std::vector<Tri> cube(double s)
{
    const auto p = [s](int x, int y, int z) {
        return Vec3{x * s, y * s, z * s};
    };
    return {
        {p(0, 0, 0), p(0, 1, 0), p(1, 1, 0)}, {p(0, 0, 0), p(1, 1, 0), p(1, 0, 0)}, // z = 0
        {p(0, 0, 1), p(1, 0, 1), p(1, 1, 1)}, {p(0, 0, 1), p(1, 1, 1), p(0, 1, 1)}, // z = s
        {p(0, 0, 0), p(1, 0, 0), p(1, 0, 1)}, {p(0, 0, 0), p(1, 0, 1), p(0, 0, 1)}, // y = 0
        {p(0, 1, 0), p(0, 1, 1), p(1, 1, 1)}, {p(0, 1, 0), p(1, 1, 1), p(1, 1, 0)}, // y = s
        {p(0, 0, 0), p(0, 0, 1), p(0, 1, 1)}, {p(0, 0, 0), p(0, 1, 1), p(0, 1, 0)}, // x = 0
        {p(1, 0, 0), p(1, 1, 0), p(1, 1, 1)}, {p(1, 0, 0), p(1, 1, 1), p(1, 0, 1)}, // x = s
    };
}

Tri flipped(const Tri& t)
{
    return {t[0], t[2], t[1]};
}

class TempDir {
public:
    TempDir()
    {
        std::random_device seed;
        path_ = fs::temp_directory_path() / ("raycad stl test " + std::to_string(seed()) + std::to_string(seed()));
        fs::create_directories(path_);
    }
    ~TempDir()
    {
        kernel::detail::waitForIoThreads();
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    std::string file(const std::string& name) const
    {
        const std::u8string text = (path_ / name).u8string();
        return std::string(reinterpret_cast<const char*>(text.data()), text.size());
    }

private:
    fs::path path_;
};

void writeBytes(const std::string& path, const std::string& bytes)
{
    std::ofstream out(fs::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())),
                      std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

std::string ascii(const std::vector<Tri>& tris, const std::string& name)
{
    std::string out = "solid " + name + "\n";
    for (const Tri& t : tris) {
        out += "  facet normal 0 0 0\n    outer loop\n";
        for (const Vec3& v : t)
            out += "      vertex " + std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z) + "\n";
        out += "    endloop\n  endfacet\n";
    }
    out += "endsolid " + name + "\n";
    return out;
}

void putFloat(std::string& out, float f)
{
    std::uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof bits);
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<char>((bits >> (8 * i)) & 0xFF));
}

std::string binary(const std::vector<Tri>& tris, const std::string& header)
{
    std::string out = header;
    out.resize(80, ' ');
    const auto n = static_cast<std::uint32_t>(tris.size());
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<char>((n >> (8 * i)) & 0xFF));
    for (const Tri& t : tris) {
        for (int k = 0; k < 3; ++k)
            putFloat(out, 0.0f);
        for (const Vec3& v : t) {
            putFloat(out, static_cast<float>(v.x));
            putFloat(out, static_cast<float>(v.y));
            putFloat(out, static_cast<float>(v.z));
        }
        out.push_back('\0');
        out.push_back('\0');
    }
    return out;
}

ImportResult importOk(const std::string& path, double scale)
{
    JobContext ctx;
    return take(importStl(path, scale, ctx));
}

bool anyWarning(const ImportResult& r, const std::string& text)
{
    return std::any_of(r.warnings.begin(), r.warnings.end(),
                       [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

} // namespace

TEST_CASE("importStl reads an ASCII cube as a closed solid", "[io][stl]")
{
    TempDir dir;
    const std::string path = dir.file("cube.stl");
    writeBytes(path, ascii(cube(10.0), "Bracket"));
    const ImportResult r = importOk(path, 1.0);
    REQUIRE(r.bodies.size() == 1);
    const ImportedBody& body = r.bodies.front();
    CHECK(body.name == "Bracket");
    CHECK(r.sourceUnits == UnitSystem::Metric);
    CHECK(body.shape.count(SubKind::Solid) == 1);
    CHECK(body.shape.count(SubKind::Vertex) == 8);
    CHECK(body.shape.count(SubKind::Face) == 6); // coplanar triangles merged
    CHECK(close(take(massProps(body.shape)).volume, 1000.0, 1e-9));
    CHECK(r.warnings.empty());
    // Measure and snap use its corners.
    bool corner = false;
    for (std::uint32_t i = 0; i < body.shape.count(SubKind::Vertex); ++i) {
        const Vec3 p = take(vertexPoint(body.shape, SubId{SubKind::Vertex, i}));
        corner = corner || close(p, Vec3{10.0, 10.0, 10.0}, 1e-12);
    }
    CHECK(corner);
    // It meshes for display, simulation and stock like any other solid.
    JobContext meshCtx;
    const Mesh mesh = take(tessellate(body.shape, MeshOptions{0.1, 0.5}, meshCtx));
    CHECK(mesh.indices.size() == 12 * 3);
    CHECK(mesh.failedFaces.empty());
}

TEST_CASE("importStl keeps the triangles of a mesh too large to merge, as a valid closed solid", "[io][stl]")
{
    // A closed slab of 160 x 160 cells, two triangles each on top and bottom, and its sides: 103,680 triangles, above
    // the warning threshold (100,000) and far above the size up to which coplanar triangles are merged.
    const int n = 160;
    const double h = 1.0;
    std::vector<Tri> tris;
    const auto v = [&](int i, int j, double z) {
        return Vec3{i * h, j * h, z};
    };
    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            tris.push_back({v(i, j, 5), v(i + 1, j, 5), v(i + 1, j + 1, 5)}); // top, up
            tris.push_back({v(i, j, 5), v(i + 1, j + 1, 5), v(i, j + 1, 5)});
            tris.push_back({v(i, j, 0), v(i + 1, j + 1, 0), v(i + 1, j, 0)}); // bottom, down
            tris.push_back({v(i, j, 0), v(i, j + 1, 0), v(i + 1, j + 1, 0)});
        }
    }
    for (int k = 0; k < n; ++k) {
        // Sides: y = 0 (out -y), y = n (out +y), x = 0 (out -x), x = n (out +x).
        tris.push_back({v(k, 0, 0), v(k + 1, 0, 0), v(k + 1, 0, 5)});
        tris.push_back({v(k, 0, 0), v(k + 1, 0, 5), v(k, 0, 5)});
        tris.push_back({v(k, n, 0), v(k + 1, n, 5), v(k + 1, n, 0)});
        tris.push_back({v(k, n, 0), v(k, n, 5), v(k + 1, n, 5)});
        tris.push_back({v(0, k, 0), v(0, k + 1, 5), v(0, k + 1, 0)});
        tris.push_back({v(0, k, 0), v(0, k, 5), v(0, k + 1, 5)});
        tris.push_back({v(n, k, 0), v(n, k + 1, 0), v(n, k + 1, 5)});
        tris.push_back({v(n, k, 0), v(n, k + 1, 5), v(n, k, 5)});
    }
    TempDir dir;
    const std::string path = dir.file("slab.stl");
    writeBytes(path, binary(tris, "slab"));
    const ImportResult r = importOk(path, 1.0);
    REQUIRE(r.bodies.size() == 1);
    const Shape& shape = r.bodies.front().shape;
    CHECK(shape.count(SubKind::Solid) == 1);
    CHECK(shape.count(SubKind::Face) == tris.size()); // one face per triangle: no merging at this size
    const Box3 box = bounds(shape);
    CHECK(close(box.max.x - box.min.x, n * h, 1e-6));
    CHECK(anyWarning(r, "Large mesh"));
    CHECK_FALSE(anyWarning(r, "not valid"));

    // Moved rigidly (a quarter turn about Z, then along X, Y and Z): the large-body checks (no BRepCheck, no volumes;
    // every vertex checked against the move), the same topology, the box where the move puts it, every face Modified.
    const Xform turn{{0, -1, 0, 5, 1, 0, 0, 6, 0, 0, 1, 7}};
    const OpResult moved = take(transformed(shape, turn));
    CHECK(moved.warnings.empty());
    CHECK(moved.shape.count(SubKind::Face) == shape.count(SubKind::Face));
    CHECK(moved.shape.count(SubKind::Solid) == 1);
    const Box3 after = bounds(moved.shape);
    CHECK(close(after.min.x, 5 - n * h, 1e-6));
    CHECK(close(after.max.y, 6 + n * h, 1e-6));
    CHECK(close(after.min.z, 7, 1e-6));
    std::size_t faces = 0;
    for (const HistoryEntry& e : moved.history.entries)
        faces += e.source.kind == SubKind::Face && e.relation == HistoryEntry::Relation::Modified ? 1 : 0;
    CHECK(faces == tris.size());
}

TEST_CASE("importStl reads a binary cube in inches as millimetres", "[io][stl]")
{
    TempDir dir;
    const std::string path = dir.file("inch cube.stl");
    // A header that starts with "solid" (some writers do this): the size decides that the file is binary.
    writeBytes(path, binary(cube(10.0), "solid exported binary"));
    const ImportResult r = importOk(path, 25.4);
    REQUIRE(r.bodies.size() == 1);
    CHECK(r.bodies.front().name == "inch cube");
    CHECK(r.sourceUnits == UnitSystem::Inch);
    CHECK(r.bodies.front().shape.count(SubKind::Solid) == 1);
    CHECK(close(take(massProps(r.bodies.front().shape)).volume, 1000.0 * 25.4 * 25.4 * 25.4, 1e-9));
    const Box3 box = bounds(r.bodies.front().shape);
    CHECK(close(box.max.x - box.min.x, 254.0, 1e-6));
}

TEST_CASE("importStl turns wrongly oriented triangles round and orients the solid outward", "[io][stl]")
{
    TempDir dir;
    std::vector<Tri> tris = cube(10.0);
    tris[3] = flipped(tris[3]);
    const std::string mixed = dir.file("mixed.stl");
    writeBytes(mixed, ascii(tris, ""));
    const ImportResult r = importOk(mixed, 1.0);
    REQUIRE(r.bodies.size() == 1);
    CHECK(r.bodies.front().name == "mixed");
    CHECK(r.bodies.front().shape.count(SubKind::Solid) == 1);
    CHECK(close(take(massProps(r.bodies.front().shape)).volume, 1000.0, 1e-9));
    CHECK(anyWarning(r, "turned round"));

    std::vector<Tri> inward;
    for (const Tri& t : cube(10.0))
        inward.push_back(flipped(t));
    const std::string inside = dir.file("inside out.stl");
    writeBytes(inside, binary(inward, "x"));
    const ImportResult in = importOk(inside, 1.0);
    CHECK(in.bodies.front().shape.count(SubKind::Solid) == 1);
    CHECK(close(take(massProps(in.bodies.front().shape)).volume, 1000.0, 1e-9));
}

TEST_CASE("importStl keeps an open mesh as a shell and says it cannot be stock", "[io][stl]")
{
    TempDir dir;
    std::vector<Tri> tris = cube(10.0);
    tris.erase(tris.begin() + 2, tris.begin() + 4); // no top
    const std::string path = dir.file("open.stl");
    writeBytes(path, ascii(tris, "Tray"));
    const ImportResult r = importOk(path, 1.0);
    REQUIRE(r.bodies.size() == 1);
    CHECK(r.bodies.front().shape.count(SubKind::Solid) == 0);
    CHECK(r.bodies.front().shape.count(SubKind::Face) == 5);
    CHECK(anyWarning(r, "'Tray' is an open mesh"));
    CHECK(anyWarning(r, "cannot be used as stock"));
}

TEST_CASE("importStl refuses what is not a usable STL file", "[io][stl]")
{
    TempDir dir;
    JobContext ctx;
    const auto code = [&](const std::string& name, const std::string& bytes, double scale = 1.0) {
        const std::string path = dir.file(name);
        writeBytes(path, bytes);
        auto r = importStl(path, scale, ctx);
        REQUIRE_FALSE(r.has_value());
        INFO(r.error().message);
        return r.error().code;
    };
    CHECK(code("empty.stl", "") == ErrorCode::FormatError);
    const std::string whole = binary(cube(10.0), "x");
    CHECK(code("cut.stl", whole.substr(0, whole.size() - 60)) == ErrorCode::FormatError);
    CHECK(code("text.stl", "hello world, this is not a mesh") == ErrorCode::FormatError);
    const std::string text = ascii(cube(10.0), "a");
    CHECK(code("unended.stl", text.substr(0, text.size() - 20)) == ErrorCode::FormatError);
    CHECK(code("scale.stl", text, 0.0) == ErrorCode::InvalidArgument);
    // A header that declares more triangles than the limit is refused before anything is read.
    std::string huge = binary({}, "x");
    const std::uint32_t n = 2'000'001;
    for (int i = 0; i < 4; ++i)
        huge[80 + static_cast<std::size_t>(i)] = static_cast<char>((n >> (8 * i)) & 0xFF);
    CHECK(code("huge.stl", huge) == ErrorCode::InvalidArgument);
    JobContext missing;
    auto none = importStl(dir.file("missing.stl"), 1.0, missing);
    REQUIRE_FALSE(none.has_value());
    CHECK(none.error().code == ErrorCode::NotFound);
}
