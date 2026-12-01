// STL import (feature gap B17): an ASCII or binary STL file as one faceted reference body.
//
// Pipeline, all on the import's I/O thread (io_internal.h explains why and how cancel works); the stop request is
// polled while reading and between and inside the stages:
//   1. Read. Binary when the size is 84 + 50 * (the triangle count in the header), else ASCII when the file starts
//      with "solid", else binary (a size that disagrees with the count is refused as incomplete). The parser is our
//      own, not OCCT's RWStl: it reads UTF-8 paths through detail::openFile, polls the stop request, refuses
//      too-large meshes from the header before reading them, and keeps the ASCII solid name. Coordinates are scaled
//      by scaleToMm (STL has no units). Vertices with equal coordinates are merged (exactly: STL writers repeat the
//      same numbers for a shared corner).
//   2. Orient. Triangles sharing an edge with only one other triangle are turned round where they disagree with
//      their neighbour (breadth-first from the first triangle of each connected piece), so a closed mesh whose
//      writer mixed up some triangles still becomes a solid.
//   3. Build. One planar face per triangle, sharing vertices and edges with its neighbours (no sewing needed). Each
//      connected piece is a shell; a closed, consistently oriented shell becomes a solid with its faces pointing out
//      (BRepLib::OrientClosedSolid), anything else stays a shell with a warning (it cannot be stock). Several pieces
//      are one compound body: one body per file.
//   4. Merge coplanar triangles (ShapeUpgrade_UnifySameDomain) for meshes of up to kUnifyLimit triangles, kept only
//      when the result is valid and has the same volume.
//   5. Check (detail::checkedValid), as the other imports do: an invalid body is kept, with a warning. Above
//      kWarnTriangles only the structural pre-check runs (detail::structuralFault): BRepCheck_Analyzer takes about
//      50 s on 100,000 triangles in a Debug build, and the faces, edges and orientation are made here from exact
//      shared vertices, which is what BRepCheck would look at.
#include "io_occt.h"
#include "shape_impl.h"

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepLib_MakeEdge.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom_Plane.hxx>
#include <Precision.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ray::kernel {

namespace {

using detail::IoTask;

constexpr std::string_view kWhere = "kernel::importStl";
constexpr std::string_view kStageRead = "Reading file";
constexpr std::string_view kStageBuild = "Building faces";
constexpr std::string_view kStageMerge = "Merging flat areas";
constexpr std::string_view kStageCheck = "Checking the body";
constexpr std::string_view kStageDone = "Done";

constexpr double kReadEnd = 0.35;
constexpr double kBuildEnd = 0.80;
constexpr double kMergeEnd = 0.88;

// Above this the import warns; above kRefuseTriangles it refuses (kernel.h, importStl).
constexpr std::uint64_t kWarnTriangles = 100'000;
constexpr std::uint64_t kRefuseTriangles = 2'000'000;
// Coplanar triangles are merged up to this many triangles (ShapeUpgrade_UnifySameDomain gets slow beyond).
constexpr std::size_t kUnifyLimit = 20'000;
constexpr std::size_t kPollEvery = 4096;

constexpr std::array<float, 4> kMeshColor{0.70f, 0.72f, 0.75f, 1.0f};

Error failure(ErrorCode code, std::string message)
{
    return detail::makeError(code, std::move(message), kWhere);
}

std::string withThousands(std::uint64_t n)
{
    std::string digits = std::to_string(n);
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3)
        digits.insert(static_cast<std::size_t>(at), ",");
    return digits;
}

std::string tooLarge(std::uint64_t triangles)
{
    return "The mesh has " + withThousands(triangles) + " triangles; RayCAD imports STL meshes of up to " +
           withThousands(kRefuseTriangles) + " triangles. Reduce it in a mesh tool first.";
}

// ---------- The mesh as read ----------

struct Mesh {
    std::vector<gp_Pnt> points;                     // merged vertices, in first-use order, in mm
    std::vector<std::array<std::uint32_t, 3>> tris; // indices into points
    std::string solidName;                          // ASCII "solid <name>", trimmed
    std::uint64_t degenerate = 0;                   // triangles skipped: repeated corners or no area
};

struct PointKey {
    double x, y, z;
    bool operator==(const PointKey&) const = default;
};
struct PointKeyHash {
    std::size_t operator()(const PointKey& k) const noexcept
    {
        std::uint64_t h = 1469598103934665603ull;
        for (const double d : {k.x, k.y, k.z}) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, &d, sizeof bits);
            h = (h ^ bits) * 1099511628211ull;
            h ^= h >> 29;
        }
        return static_cast<std::size_t>(h);
    }
};

class MeshBuilder {
public:
    MeshBuilder(Mesh& mesh, double scale) : mesh_(mesh), scale_(scale) {}

    // False for a coordinate that is not a finite number.
    bool add(const std::array<double, 9>& c)
    {
        std::array<std::uint32_t, 3> idx{};
        for (int k = 0; k < 3; ++k) {
            const double x = c[3 * k] + 0.0, y = c[3 * k + 1] + 0.0, z = c[3 * k + 2] + 0.0; // -0 becomes +0
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
                return false;
            const auto [it, added] =
                index_.try_emplace(PointKey{x, y, z}, static_cast<std::uint32_t>(mesh_.points.size()));
            if (added)
                mesh_.points.emplace_back(x * scale_, y * scale_, z * scale_);
            idx[static_cast<std::size_t>(k)] = it->second;
        }
        if (idx[0] == idx[1] || idx[1] == idx[2] || idx[0] == idx[2]) {
            ++mesh_.degenerate;
            return true;
        }
        const gp_XYZ a = mesh_.points[idx[0]].XYZ(), b = mesh_.points[idx[1]].XYZ(), c2 = mesh_.points[idx[2]].XYZ();
        const gp_XYZ n = (b - a).Crossed(c2 - a);
        const double longest = std::max({(b - a).SquareModulus(), (c2 - b).SquareModulus(), (a - c2).SquareModulus()});
        if (!(n.Modulus() > 1e-12 * longest) || n.Modulus() < 1e-18) {
            ++mesh_.degenerate;
            return true;
        }
        mesh_.tris.push_back(idx);
        return true;
    }

private:
    Mesh& mesh_;
    double scale_;
    std::unordered_map<PointKey, std::uint32_t, PointKeyHash> index_;
};

// ---------- Reading ----------

class FileCloser {
public:
    explicit FileCloser(std::FILE* f) : f_(f) {}
    ~FileCloser()
    {
        if (f_ != nullptr)
            std::fclose(f_);
    }
    FileCloser(const FileCloser&) = delete;
    FileCloser& operator=(const FileCloser&) = delete;

private:
    std::FILE* f_;
};

std::uint32_t le32(const unsigned char* p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

float leFloat(const unsigned char* p)
{
    const std::uint32_t bits = le32(p);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

Status readBinary(std::FILE* file, std::uint64_t size, std::uint32_t count, IoTask& task, MeshBuilder& builder)
{
    if (std::fseek(file, 84, SEEK_SET) != 0)
        return tl::unexpected(failure(ErrorCode::IoError, "Reading the file failed."));
    constexpr std::size_t kRecord = 50;
    constexpr std::size_t kBatch = 8192;
    std::vector<unsigned char> buffer(kRecord * kBatch);
    std::uint64_t done = 0;
    while (done < count) {
        if (task.stopRequested())
            return tl::unexpected(failure(ErrorCode::Cancelled, "Cancelled."));
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(kBatch, count - done));
        const std::size_t got = std::fread(buffer.data(), kRecord, want, file);
        if (got != want)
            return tl::unexpected(
                failure(std::ferror(file) != 0 ? ErrorCode::IoError : ErrorCode::FormatError,
                        std::ferror(file) != 0 ? "Reading the file failed." : "The binary STL file is incomplete."));
        for (std::size_t i = 0; i < got; ++i) {
            const unsigned char* r = buffer.data() + i * kRecord + 12; // past the normal
            std::array<double, 9> c{};
            for (std::size_t k = 0; k < 9; ++k)
                c[k] = static_cast<double>(leFloat(r + 4 * k));
            if (!builder.add(c))
                return tl::unexpected(
                    failure(ErrorCode::FormatError, "The STL file is damaged: a coordinate is not a number."));
        }
        done += got;
        task.report(kReadEnd * static_cast<double>(84 + done * kRecord) / static_cast<double>(size), kStageRead);
    }
    return std::monostate{};
}

// Whitespace-separated words of an ASCII STL file, read in chunks.
class Words {
public:
    Words(std::FILE* file, std::uint64_t size, IoTask& task) : file_(file), size_(size), task_(task), buffer_(1 << 20)
    {
    }
    // The next word; empty at the end of the file. `stopped` / `failed` are set on a stop request / read error.
    std::string_view next()
    {
        word_.clear();
        for (;;) {
            if (pos_ == end_ && !fill())
                return word_;
            const char c = buffer_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v') {
                if (!word_.empty())
                    return word_; // the separator stays, so restOfLine() still sees the end of this line
                ++pos_;
                continue;
            }
            if (word_.size() > 256) {
                binary_ = true;
                return word_;
            }
            word_.push_back(c);
            ++pos_;
        }
    }
    // The rest of the current line (after a "solid" or "endsolid").
    std::string restOfLine()
    {
        std::string line;
        for (;;) {
            if (pos_ == end_ && !fill())
                return line;
            const char c = buffer_[pos_++];
            if (c == '\n')
                return line;
            if (line.size() < 512)
                line.push_back(c);
        }
    }
    bool stopped() const { return stopped_; }
    bool failed() const { return failed_; }
    bool tooLong() const { return binary_; }

private:
    bool fill()
    {
        if (task_.stopRequested()) {
            stopped_ = true;
            return false;
        }
        const std::size_t got = std::fread(buffer_.data(), 1, buffer_.size(), file_);
        if (got == 0) {
            failed_ = std::ferror(file_) != 0;
            return false;
        }
        consumed_ += got;
        pos_ = 0;
        end_ = got;
        task_.report(kReadEnd * static_cast<double>(consumed_) / static_cast<double>(std::max<std::uint64_t>(size_, 1)),
                     kStageRead);
        return true;
    }

    std::FILE* file_;
    std::uint64_t size_;
    IoTask& task_;
    std::vector<char> buffer_;
    std::size_t pos_ = 0, end_ = 0;
    std::uint64_t consumed_ = 0;
    std::string word_;
    bool stopped_ = false, failed_ = false, binary_ = false;
};

bool sameWord(std::string_view word, std::string_view keyword)
{
    if (word.size() != keyword.size())
        return false;
    for (std::size_t i = 0; i < word.size(); ++i)
        if (static_cast<char>(std::tolower(static_cast<unsigned char>(word[i]))) != keyword[i])
            return false;
    return true;
}

bool parseNumber(std::string_view word, double& out)
{
    if (!word.empty() && word.front() == '+')
        word.remove_prefix(1);
    const auto [end, ec] = std::from_chars(word.data(), word.data() + word.size(), out);
    return ec == std::errc() && end == word.data() + word.size() && std::isfinite(out);
}

std::string trimmedText(std::string text)
{
    const auto notSpace = [](unsigned char c) {
        return std::isspace(c) == 0;
    };
    text.erase(text.begin(), std::find_if(text.begin(), text.end(), notSpace));
    text.erase(std::find_if(text.rbegin(), text.rend(), notSpace).base(), text.end());
    return text;
}

Status readAscii(std::FILE* file, std::uint64_t size, IoTask& task, MeshBuilder& builder, Mesh& mesh)
{
    Words words(file, size, task);
    const auto damaged = [](const std::string& why) {
        return tl::unexpected(failure(ErrorCode::FormatError, "The ASCII STL file is damaged: " + why));
    };
    std::vector<double> polygon; // the current facet's vertices, 3 numbers each
    bool inSolid = false, sawEnd = false, named = false;
    std::uint64_t triangles = 0;
    for (;;) {
        const std::string_view word = words.next();
        if (words.stopped())
            return tl::unexpected(failure(ErrorCode::Cancelled, "Cancelled."));
        if (words.failed())
            return tl::unexpected(failure(ErrorCode::IoError, "Reading the file failed."));
        if (word.empty())
            break;
        if (words.tooLong())
            return damaged("it holds text that is not STL.");
        if (sameWord(word, "solid")) {
            std::string name = trimmedText(words.restOfLine());
            if (!named) {
                mesh.solidName = std::move(name);
                named = true;
            }
            inSolid = true;
            sawEnd = false;
        } else if (sameWord(word, "endsolid")) {
            (void)words.restOfLine();
            if (!polygon.empty())
                return damaged("a facet is not closed.");
            inSolid = false;
            sawEnd = true;
        } else if (!inSolid) {
            return damaged("'" + std::string(word.substr(0, 40)) + "' where 'solid' was expected.");
        } else if (sameWord(word, "vertex")) {
            for (int k = 0; k < 3; ++k) {
                double v = 0.0;
                const std::string_view number = words.next();
                if (!parseNumber(number, v))
                    return damaged("a vertex does not have three numbers.");
                polygon.push_back(v);
            }
        } else if (sameWord(word, "normal")) {
            for (int k = 0; k < 3; ++k) {
                double v = 0.0;
                if (!parseNumber(words.next(), v))
                    return damaged("a facet normal does not have three numbers.");
            }
        } else if (sameWord(word, "endloop") || sameWord(word, "endfacet")) {
            if (polygon.empty())
                continue; // "endfacet" after "endloop"
            if (polygon.size() < 9)
                return damaged("a facet has fewer than three vertices.");
            // A polygon of more than three vertices (some writers) as a fan of triangles.
            const std::size_t corners = polygon.size() / 3;
            for (std::size_t i = 1; i + 1 < corners; ++i) {
                if (++triangles > kRefuseTriangles)
                    return tl::unexpected(failure(ErrorCode::InvalidArgument, tooLarge(triangles)));
                const std::array<double, 9> c{polygon[0],         polygon[1],         polygon[2],
                                              polygon[3 * i],     polygon[3 * i + 1], polygon[3 * i + 2],
                                              polygon[3 * i + 3], polygon[3 * i + 4], polygon[3 * i + 5]};
                if (!builder.add(c))
                    return damaged("a coordinate is not a number.");
            }
            polygon.clear();
        } else if (sameWord(word, "facet") || sameWord(word, "outer") || sameWord(word, "loop")) {
            if (sameWord(word, "facet") && !polygon.empty())
                return damaged("a facet is not closed.");
        } else {
            return damaged("'" + std::string(word.substr(0, 40)) + "' is not an STL keyword.");
        }
    }
    if (!polygon.empty() || (inSolid && !sawEnd))
        return tl::unexpected(failure(ErrorCode::FormatError, "The STL file is incomplete: it does not end with "
                                                              "'endsolid'."));
    return std::monostate{};
}

Result<Mesh> readMesh(const std::filesystem::path& path, double scale, IoTask& task)
{
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec)
        return tl::unexpected(failure(ErrorCode::IoError, "The file cannot be read: " + detail::utf8Of(path)));
    if (size == 0)
        return tl::unexpected(failure(ErrorCode::FormatError, "The file is empty."));
    std::FILE* file = detail::openFile(path, false);
    if (file == nullptr)
        return tl::unexpected(failure(ErrorCode::IoError, "The file cannot be opened: " + detail::utf8Of(path)));
    const FileCloser closer(file);
    std::array<unsigned char, 84> head{};
    const std::size_t headSize = std::fread(head.data(), 1, head.size(), file);
    if (headSize < head.size() && std::ferror(file) != 0)
        return tl::unexpected(failure(ErrorCode::IoError, "Reading the file failed: " + detail::utf8Of(path)));

    Mesh mesh;
    MeshBuilder builder(mesh, scale);
    const std::uint64_t count = headSize == head.size() ? le32(head.data() + 80) : 0;
    const bool sizeFits = headSize == head.size() && 84 + 50 * count == size;
    std::size_t first = 0;
    while (first < headSize && std::isspace(head[first]) != 0)
        ++first;
    const bool startsWithSolid =
        headSize - first >= 5 &&
        sameWord(std::string_view(reinterpret_cast<const char*>(head.data() + first), 5), "solid");
    if (sizeFits || (!startsWithSolid && headSize == head.size())) {
        if (count == 0)
            return tl::unexpected(failure(ErrorCode::FormatError, "The STL file holds no triangles."));
        if (count > kRefuseTriangles)
            return tl::unexpected(failure(ErrorCode::InvalidArgument, tooLarge(count)));
        if (84 + 50 * count > size)
            return tl::unexpected(failure(ErrorCode::FormatError, "The binary STL file is incomplete: it declares " +
                                                                      withThousands(count) + " triangles but holds " +
                                                                      withThousands((size - 84) / 50) + "."));
        if (auto read = readBinary(file, size, static_cast<std::uint32_t>(count), task, builder); !read)
            return tl::unexpected(std::move(read.error()));
    } else if (startsWithSolid) {
        if (std::fseek(file, 0, SEEK_SET) != 0)
            return tl::unexpected(failure(ErrorCode::IoError, "Reading the file failed."));
        if (auto read = readAscii(file, size, task, builder, mesh); !read)
            return tl::unexpected(std::move(read.error()));
    } else {
        return tl::unexpected(failure(ErrorCode::FormatError, "This is not an STL file, or it is damaged."));
    }
    if (mesh.tris.empty())
        return tl::unexpected(failure(ErrorCode::FormatError, mesh.degenerate > 0
                                                                  ? "Every triangle of the STL file has no area."
                                                                  : "The STL file holds no triangles."));
    return mesh;
}

// ---------- Orientation and pieces ----------

std::uint64_t edgeKey(std::uint32_t a, std::uint32_t b)
{
    return a < b ? (std::uint64_t{a} << 32) | b : (std::uint64_t{b} << 32) | a;
}

struct EdgeUse {
    std::uint32_t tri[2]{};
    std::uint32_t count = 0;
};

// +1 when triangle t runs along its edge from the lower to the higher vertex index, -1 the other way.
int directionOf(const std::array<std::uint32_t, 3>& t, std::uint64_t key)
{
    for (int k = 0; k < 3; ++k) {
        const std::uint32_t a = t[static_cast<std::size_t>(k)], b = t[static_cast<std::size_t>((k + 1) % 3)];
        if (edgeKey(a, b) == key)
            return a < b ? 1 : -1;
    }
    return 0;
}

struct Pieces {
    std::vector<std::uint32_t> pieceOf; // per triangle
    std::uint32_t count = 0;
    std::uint64_t flipped = 0;
    std::vector<char> orientable; // per piece
};

using EdgeMap = std::unordered_map<std::uint64_t, EdgeUse>;

EdgeMap edgeUses(const Mesh& mesh)
{
    EdgeMap edges;
    edges.reserve(mesh.tris.size() * 2);
    for (std::uint32_t t = 0; t < mesh.tris.size(); ++t) {
        const auto& tri = mesh.tris[t];
        for (int k = 0; k < 3; ++k) {
            EdgeUse& use = edges[edgeKey(tri[static_cast<std::size_t>(k)], tri[static_cast<std::size_t>((k + 1) % 3)])];
            if (use.count < 2)
                use.tri[use.count] = t;
            ++use.count;
        }
    }
    return edges;
}

// Splits the triangles into edge-connected pieces and turns triangles round so that every edge shared by exactly two
// triangles is run in opposite directions by them (where the piece allows it: a Moebius band does not).
Pieces orient(Mesh& mesh, const EdgeMap& edges, IoTask& task, bool& stopped)
{
    Pieces out;
    const std::size_t n = mesh.tris.size();
    out.pieceOf.assign(n, UINT32_MAX);
    std::vector<char> flip(n, 0);
    std::deque<std::uint32_t> queue;
    std::size_t visited = 0;
    for (std::uint32_t start = 0; start < n; ++start) {
        if (out.pieceOf[start] != UINT32_MAX)
            continue;
        const std::uint32_t piece = out.count++;
        out.orientable.push_back(1);
        out.pieceOf[start] = piece;
        queue.push_back(start);
        while (!queue.empty()) {
            const std::uint32_t t = queue.front();
            queue.pop_front();
            if (++visited % kPollEvery == 0 && task.stopRequested()) {
                stopped = true;
                return out;
            }
            const auto& tri = mesh.tris[t];
            for (int k = 0; k < 3; ++k) {
                const std::uint64_t key =
                    edgeKey(tri[static_cast<std::size_t>(k)], tri[static_cast<std::size_t>((k + 1) % 3)]);
                const EdgeUse& use = edges.at(key);
                if (use.count < 2)
                    continue;
                if (use.count > 2) {
                    // Non-manifold: the pieces still join, but no orientation is imposed across it.
                    continue;
                }
                const std::uint32_t u = use.tri[0] == t ? use.tri[1] : use.tri[0];
                const int dt = directionOf(tri, key) * (flip[t] != 0 ? -1 : 1);
                const int du = directionOf(mesh.tris[u], key);
                const char wanted = du == dt ? 1 : 0; // u must run the edge the other way
                if (out.pieceOf[u] == UINT32_MAX) {
                    out.pieceOf[u] = piece;
                    flip[u] = wanted;
                    queue.push_back(u);
                } else if (flip[u] != wanted) {
                    out.orientable[piece] = 0;
                }
            }
        }
    }
    // Pieces joined only through non-manifold edges are still separate pieces above; that is fine.
    for (std::size_t t = 0; t < n; ++t) {
        if (flip[t] != 0) {
            std::swap(mesh.tris[t][1], mesh.tris[t][2]);
            ++out.flipped;
        }
    }
    return out;
}

// ---------- Building ----------

struct Built {
    TopoDS_Shape shape;
    std::uint32_t solids = 0;
    std::uint32_t openPieces = 0;
    std::uint64_t openEdges = 0;
    std::uint64_t nonManifoldEdges = 0;
};

TopoDS_Shape solidOf(const TopoDS_Shell& shell)
{
    BRepBuilderAPI_MakeSolid maker(shell);
    if (!maker.IsDone())
        return {};
    TopoDS_Solid solid = maker.Solid();
    if (!BRepLib::OrientClosedSolid(solid))
        return {};
    return solid;
}

bool build(const Mesh& mesh, const EdgeMap& edges, const Pieces& pieces, IoTask& task, Built& out)
{
    BRep_Builder builder;
    const double tol = Precision::Confusion();
    std::vector<TopoDS_Vertex> vertices(mesh.points.size());
    const auto vertex = [&](std::uint32_t i) -> const TopoDS_Vertex& {
        if (vertices[i].IsNull())
            builder.MakeVertex(vertices[i], mesh.points[i], tol);
        return vertices[i];
    };
    std::unordered_map<std::uint64_t, TopoDS_Edge> made;
    made.reserve(edges.size());

    std::vector<TopoDS_Shell> shells(pieces.count);
    for (TopoDS_Shell& shell : shells)
        builder.MakeShell(shell);
    // Open and non-manifold edges, per piece.
    std::vector<std::uint64_t> open(pieces.count, 0), nonManifold(pieces.count, 0);
    for (const auto& [key, use] : edges) {
        const std::uint32_t piece = pieces.pieceOf[use.tri[0]];
        if (use.count == 1)
            ++open[piece];
        else if (use.count > 2)
            ++nonManifold[piece];
    }

    const std::size_t n = mesh.tris.size();
    for (std::size_t t = 0; t < n; ++t) {
        if (t % kPollEvery == 0) {
            if (task.stopRequested())
                return false;
            task.report(kReadEnd + (kBuildEnd - kReadEnd) * static_cast<double>(t) / static_cast<double>(n),
                        kStageBuild);
        }
        const auto& tri = mesh.tris[t];
        TopoDS_Wire wire;
        builder.MakeWire(wire);
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t a = tri[static_cast<std::size_t>(k)], b = tri[static_cast<std::size_t>((k + 1) % 3)];
            const std::uint64_t key = edgeKey(a, b);
            auto it = made.find(key);
            if (it == made.end()) {
                const std::uint32_t lo = std::min(a, b), hi = std::max(a, b);
                BRepLib_MakeEdge maker(vertex(lo), vertex(hi));
                if (!maker.IsDone())
                    return false;
                it = made.emplace(key, maker.Edge()).first;
            }
            builder.Add(wire, a < b ? it->second : TopoDS::Edge(it->second.Reversed()));
        }
        wire.Closed(true);
        const gp_Pnt& p0 = mesh.points[tri[0]];
        const gp_Vec normal = gp_Vec(p0, mesh.points[tri[1]]).Crossed(gp_Vec(p0, mesh.points[tri[2]]));
        const gp_Vec xDir(p0, mesh.points[tri[1]]);
        const gp_Pln plane(gp_Ax3(p0, gp_Dir(normal), gp_Dir(xDir)));
        TopoDS_Face face;
        builder.MakeFace(face, new Geom_Plane(plane), tol);
        builder.Add(face, wire);
        builder.Add(shells[pieces.pieceOf[t]], face);
    }

    std::vector<TopoDS_Shape> parts;
    for (std::uint32_t p = 0; p < pieces.count; ++p) {
        out.openEdges += open[p];
        out.nonManifoldEdges += nonManifold[p];
        TopoDS_Shell& shell = shells[p];
        const bool closed = open[p] == 0 && nonManifold[p] == 0 && pieces.orientable[p] != 0;
        shell.Closed(closed);
        TopoDS_Shape part;
        if (closed)
            part = solidOf(shell);
        if (part.IsNull()) {
            part = shell;
            ++out.openPieces;
        } else {
            ++out.solids;
        }
        parts.push_back(part);
    }
    if (parts.size() == 1) {
        out.shape = parts.front();
    } else {
        TopoDS_Compound compound;
        builder.MakeCompound(compound);
        for (const TopoDS_Shape& part : parts)
            builder.Add(compound, part);
        out.shape = compound;
    }
    return true;
}

double volumeOf(const TopoDS_Shape& shape)
{
    GProp_GProps props;
    BRepGProp::VolumeProperties(shape, props);
    return props.Mass();
}

int countOf(const TopoDS_Shape& shape, TopAbs_ShapeEnum kind)
{
    int n = 0;
    for (TopExp_Explorer it(shape, kind); it.More(); it.Next())
        ++n;
    return n;
}

// Coplanar triangles merged into one face each; the input if that fails or changes the body.
TopoDS_Shape merged(const TopoDS_Shape& shape, std::uint32_t solids)
{
    ShapeUpgrade_UnifySameDomain unifier(shape, true, true, false);
    unifier.SetSafeInputMode(true);
    unifier.Build();
    const TopoDS_Shape result = unifier.Shape();
    if (result.IsNull() || countOf(result, TopAbs_SOLID) != static_cast<int>(solids) ||
        countOf(result, TopAbs_SHELL) != countOf(shape, TopAbs_SHELL) || !detail::checkedValid(result))
        return shape;
    if (solids > 0) {
        const double before = volumeOf(shape);
        if (std::abs(volumeOf(result) - before) > 1e-6 * std::max(1.0, std::abs(before)))
            return shape;
    }
    return result;
}

std::string stemOf(const std::filesystem::path& path)
{
    const std::u8string stem = path.stem().u8string();
    return std::string(reinterpret_cast<const char*>(stem.data()), stem.size());
}

// The ASCII solid name when it says something, else the file name.
std::string bodyName(const Mesh& mesh, const std::filesystem::path& path)
{
    std::string name = mesh.solidName;
    std::string lower = name;
    for (char& c : lower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const bool printable =
        std::all_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x20; });
    const bool generic = lower.empty() || lower == "ascii" || lower == "mesh" || lower == "stl" || lower == "solid" ||
                         lower == "model" || lower == "unnamed" || lower.rfind("stl ", 0) == 0 ||
                         lower.find("generated by") != std::string::npos || lower.find("exported") != std::string::npos;
    if (!generic && printable && name.size() <= 80)
        return name;
    std::string stem = stemOf(path);
    return stem.empty() ? std::string("Mesh") : stem;
}

Result<ImportResult> runStl(IoTask& task, const std::filesystem::path& path, double scale)
{
    task.report(0.0, kStageRead);
    Result<Mesh> read = readMesh(path, scale, task);
    if (!read)
        return tl::unexpected(std::move(read.error()));
    Mesh& mesh = *read;
    ImportResult result;
    result.sourceUnits = std::abs(scale - 25.4) < 1e-9 ? UnitSystem::Inch : UnitSystem::Metric;
    const std::uint64_t triangles = mesh.tris.size();
    if (triangles > kRefuseTriangles)
        return tl::unexpected(failure(ErrorCode::InvalidArgument, tooLarge(triangles)));

    const EdgeMap edges = edgeUses(mesh);
    bool stopped = false;
    const Pieces pieces = orient(mesh, edges, task, stopped);
    if (stopped || task.stopRequested())
        return tl::unexpected(failure(ErrorCode::Cancelled, "Cancelled."));
    task.report(kReadEnd, kStageBuild);

    Built built;
    if (!build(mesh, edges, pieces, task, built)) {
        if (task.stopRequested())
            return tl::unexpected(failure(ErrorCode::Cancelled, "Cancelled."));
        return tl::unexpected(failure(ErrorCode::KernelFailure, "The mesh could not be turned into faces."));
    }
    task.report(kBuildEnd, kStageMerge);
    TopoDS_Shape shape = built.shape;
    if (triangles <= kUnifyLimit) {
        shape = merged(shape, built.solids);
        if (task.stopRequested())
            return tl::unexpected(failure(ErrorCode::Cancelled, "Cancelled."));
    }
    task.report(kMergeEnd, kStageCheck);
    const bool valid =
        triangles <= kWarnTriangles ? detail::checkedValid(shape) : !detail::structuralFault(shape).has_value();
    if (task.stopRequested())
        return tl::unexpected(failure(ErrorCode::Cancelled, "Cancelled."));

    ImportedBody body;
    body.name = bodyName(mesh, path);
    body.color = kMeshColor;
    body.shape = detail::wrap(shape);

    std::vector<std::string>& w = result.warnings;
    if (triangles > kWarnTriangles)
        w.push_back("Large mesh: " + withThousands(triangles) +
                    " triangles. It is slow to display and to machine; reduce it in a mesh tool if you can.");
    if (mesh.degenerate > 0)
        w.push_back(withThousands(mesh.degenerate) + (mesh.degenerate == 1 ? " triangle" : " triangles") +
                    " with no area " + (mesh.degenerate == 1 ? "was" : "were") + " left out.");
    if (pieces.flipped > 0)
        w.push_back(withThousands(pieces.flipped) + (pieces.flipped == 1 ? " triangle faced" : " triangles faced") +
                    " the wrong way and " + (pieces.flipped == 1 ? "was" : "were") + " turned round.");
    if (pieces.count > 1)
        w.push_back("The mesh is " + std::to_string(pieces.count) + " separate pieces; they are imported as one body.");
    if (built.openPieces > 0) {
        std::string why;
        if (built.openEdges > 0)
            why = withThousands(built.openEdges) + (built.openEdges == 1 ? " edge belongs" : " edges belong") +
                  " to one triangle only";
        if (built.nonManifoldEdges > 0)
            why += (why.empty() ? "" : ", ") + withThousands(built.nonManifoldEdges) +
                   (built.nonManifoldEdges == 1 ? " edge is" : " edges are") + " shared by more than two triangles";
        if (why.empty())
            why = "its triangles cannot all face outwards";
        w.push_back("'" + body.name + "' is an open mesh, not a closed solid (" + why +
                    "): it is kept as surfaces and cannot be used as stock.");
    }
    if (!valid)
        w.push_back("Body '" + body.name + "' is not valid geometry after import; operations on it may fail.");
    result.bodies.push_back(std::move(body));
    task.report(1.0, kStageDone);
    return result;
}

} // namespace

Result<ImportResult> importStl(const std::string& path, double scaleToMm, JobContext& ctx)
{
    if (!(std::isfinite(scaleToMm) && scaleToMm > 0.0))
        return tl::unexpected(failure(ErrorCode::InvalidArgument, "The STL scale must be a positive number."));
    Result<std::filesystem::path> fsPath = detail::pathFromUtf8(path, kWhere);
    if (!fsPath)
        return tl::unexpected(std::move(fsPath.error()));
    if (auto readable = detail::checkReadable(*fsPath, kWhere); !readable)
        return tl::unexpected(std::move(readable.error()));
    return detail::runAbandonable<ImportResult>(
        ctx, kWhere, [file = std::move(*fsPath), scaleToMm](IoTask& task) -> Result<ImportResult> {
            return detail::guarded(kWhere, [&]() -> Result<ImportResult> { return runStl(task, file, scaleToMm); });
        });
}

} // namespace ray::kernel
