// Feature gap 7 testing pass: mirror, patterns, shell, draft and split body through save and reopen, undo and redo,
// edits of upstream features, and references to pattern copies judged by geometry after upstream edits (never a wrong
// element: an answer is right, or the reference reports Broken or Repaired). Also the kernel messages the copies and
// the split read to tell "changes nothing" from a failure, and that the copies do not depend on the worker count.
#include "parametric_test_util.h"

#include "json.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>

using namespace ray;
using namespace ray::doc;
using namespace ray::doc::test;

namespace {

struct Model {
    explicit Model(int workers = 4) : env(workers) {}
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
    BuildResultPtr build() { return env.rebuild(state); }
};

double cylinder(double r, double h)
{
    return kPi * r * r * h;
}

std::string blockSketch(double w = 40, double d = 20)
{
    return sketchProps(R"({"principal":"xy"})", SketchJson().rect(1, 0, 0, w, d));
}

std::string holeSketch(double x, double y)
{
    return sketchProps(R"({"datum":")" + uuid('f', 4) + R"("})", SketchJson().point(1, x, y));
}

std::string holeProps(double diameter)
{
    return R"({"sketch":")" + uuid('f', 5) + R"(","target":")" + uuid('b', 1) + R"(","kind":"simple","diameter":)" +
           num(diameter) + R"(,"end":"through"})";
}

// Block 'b' 40 x 20 x `height` (features 2, 3), datum 4 at its top, a hole of `diameter` at (x, y) (features 5, 6).
void blockWithHole(Model& m, double height = 10, double diameter = 6, double x = 10, double y = 10)
{
    m.run(addFeature("sketch", 2, blockSketch()));
    m.run(addFeature("extrude", 3, extrudeProps(2, num(height), "new", 'b')));
    m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":)" + num(height) + "}"));
    m.run(addFeature("sketch", 5, holeSketch(x, y)));
    m.run(addFeature("hole", 6, holeProps(diameter)));
}

std::string patternProps(int count, double spacing)
{
    return R"({"direction":{"principal":"x"},"count":)" + std::to_string(count) + R"(,"spacing":)" + num(spacing) +
           R"(,"features":[")" + uuid('f', 6) + R"("],"body":")" + uuid('b', 1) + R"("})";
}

std::string reports(const BuildResult& b)
{
    std::string out;
    for (const FeatureReport& r : b.reports) {
        out += r.id.value.toString() + " " + std::to_string(static_cast<int>(r.status)) + " " + r.message + "\n";
    }
    return out;
}

// What a face of the patterned block is, from its geometry: "wall<k>" (the wall of copy k, k = 0 the seed), or the
// outward direction of a planar face ("+x", "-z", ...).
std::string identity(const kernel::Shape& shape, kernel::SubId face, double x0, double spacing)
{
    auto s = kernel::surfaceInfo(shape, face);
    REQUIRE(s);
    if (s->type == kernel::SurfaceType::Cylinder) {
        return "wall" + std::to_string(std::lround((s->origin.x - x0) / spacing));
    }
    auto sample = kernel::faceSample(shape, face);
    REQUIRE(sample);
    const Vec3 n = sample->normal;
    const double ax = std::abs(n.x), ay = std::abs(n.y), az = std::abs(n.z);
    if (ax >= ay && ax >= az) {
        return n.x > 0 ? "+x" : "-x";
    }
    if (ay >= az) {
        return n.y > 0 ? "+y" : "-y";
    }
    return n.z > 0 ? "+z" : "-z";
}

struct Judged {
    int right = 0, broken = 0, wrong = 0, wrongSuggestion = 0;
    std::vector<std::string> wrongs, lost;
};

} // namespace

TEST_CASE("pattern copies: references survive upstream edits, never a wrong element", "[doc][gap7][gap7robust]")
{
    struct Edit {
        const char* name;
        std::vector<Command> commands;
        double x0, spacing;
        int count;
        bool wallsMustResolve; // every wall that still exists must resolve (or be repaired to itself)
    };
    const std::vector<Edit> edits = {
        {"block taller",
         {editFeature("extrude", 3, R"({"distance":12})"), editFeature("datum_plane", 4, R"({"offset":12})")},
         10,
         10,
         3,
         true},
        {"hole diameter", {editFeature("hole", 6, R"({"diameter":5})")}, 10, 10, 3, true},
        {"seed moved",
         {editFeature("sketch", 5, R"({"sketch":)" + SketchJson().point(1, 8, 12).json() + "}")},
         8,
         10,
         3,
         false},
        {"spacing", {editFeature("linear_pattern", 8, R"({"spacing":12})")}, 10, 12, 3, false},
        {"fewer copies", {editFeature("linear_pattern", 8, R"({"count":2})")}, 10, 10, 2, true},
        {"more copies", {editFeature("linear_pattern", 8, R"({"count":3,"spacing":9})")}, 10, 9, 3, false},
        {"one more copy", {editFeature("linear_pattern", 8, R"({"count":4,"spacing":9})")}, 10, 9, 4, false},
    };
    for (const Edit& e : edits) {
        DYNAMIC_SECTION(e.name)
        {
            Model m;
            blockWithHole(m);
            m.run(addFeature("linear_pattern", 8, patternProps(3, 10)));
            const BuildResultPtr base = m.build();
            REQUIRE(report(*base, 8).status == FeatureStatus::Ok);
            const kernel::Shape& shape = bodyOf(*base, 'b').shape;
            std::vector<std::pair<std::string, naming::TopoRef>> refs;
            for (std::uint32_t i = 0; i < shape.count(kernel::SubKind::Face); ++i) {
                const kernel::SubId face{kernel::SubKind::Face, i};
                refs.emplace_back(identity(shape, face, 10, 10), refTo(*base, 'b', face));
            }
            for (const Command& c : e.commands) {
                m.run(c);
            }
            const BuildResultPtr after = m.build();
            INFO(reports(*after));
            REQUIRE(report(*after, 8).status != FeatureStatus::Failed);
            const kernel::Shape& now = bodyOf(*after, 'b').shape;
            Judged j;
            for (const auto& [id, ref] : refs) {
                const naming::Resolved r = resolveOn(*after, 'b', ref);
                const bool exists = id.rfind("wall", 0) != 0 || std::stoi(id.substr(4)) < e.count;
                if (!r.usable()) {
                    ++j.broken;
                    // A repair suggests an element for the user to confirm: it must be the right one too.
                    bool suggested = r.state == naming::ResolveState::Repaired && !r.elements.empty() && exists;
                    for (const kernel::SubId& sub : r.elements) {
                        suggested =
                            suggested && sub.kind == kernel::SubKind::Face && identity(now, sub, e.x0, e.spacing) == id;
                    }
                    if (r.state == naming::ResolveState::Repaired && !r.elements.empty() && !suggested) {
                        ++j.wrongSuggestion;
                    }
                    if (exists && id.rfind("wall", 0) == 0 && !suggested) {
                        j.lost.push_back(id + " (" + std::to_string(static_cast<int>(r.state)) + ": " + r.reason + ")");
                    }
                    continue;
                }
                bool right = exists && !r.elements.empty();
                for (const kernel::SubId& sub : r.elements) {
                    right = right && sub.kind == kernel::SubKind::Face && identity(now, sub, e.x0, e.spacing) == id;
                }
                if (right) {
                    ++j.right;
                } else {
                    ++j.wrong;
                    j.wrongs.push_back(id);
                }
            }
            std::string wrong, lost;
            for (const std::string& w : j.wrongs) {
                wrong += w + " ";
            }
            for (const std::string& l : j.lost) {
                lost += l + " ";
            }
            INFO("right " << j.right << ", broken " << j.broken << ", wrong: " << wrong << ", lost walls: " << lost);
            CHECK(j.wrong == 0);
            CHECK(j.wrongSuggestion == 0);
            if (e.wallsMustResolve) {
                CHECK(j.lost.empty());
            }
        }
    }
}

TEST_CASE("gap 7 features save and reopen to the same model and the same references", "[doc][gap7][gap7robust]")
{
    Model m;
    blockWithHole(m);
    m.run(addFeature("linear_pattern", 8, patternProps(3, 10)));
    m.run(addFeature("datum_plane", 9, R"({"base":{"principal":"yz"},"offset":20})"));
    m.run(addFeature("mirror", 10,
                     R"({"plane":{"principal":"xz"},"bodies":[")" + uuid('b', 1) +
                         R"("],"merge":false,)"
                         R"("newBodies":[")" +
                         uuid('a', 1) + R"("]})"));
    const BuildResultPtr first = m.build();
    const std::string top = [&] {
        const auto face = findFace(bodyOf(*first, 'b').shape, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, 10, 1e-6);
        });
        REQUIRE(face);
        return refJson(refTo(*first, 'b', *face));
    }();
    m.run(addFeature("shell", 11, R"({"faces":[)" + top + R"(],"thickness":1})"));
    m.run(addFeature("split_body", 12,
                     R"({"body":")" + uuid('a', 1) + R"(","plane":{"datum":")" + uuid('f', 9) + R"("},"newBody":")" +
                         uuid('c', 1) + R"("})"));
    const BuildResultPtr built = m.build();
    INFO(reports(*built));
    for (const std::uint64_t n : {8, 10, 11, 12}) {
        REQUIRE(report(*built, n).status == FeatureStatus::Ok);
    }
    // Save: the snapshot's objects; reopen: read them back and rebuild on a fresh rebuilder.
    const StateObjects objects = serializeState(*m.state);
    std::map<Hash256, std::string> store(objects.features.begin(), objects.features.end());
    auto read = deserializeState(objects.manifest, [&](const Hash256& h) -> Result<std::string> {
        const auto it = store.find(h);
        if (it == store.end()) {
            return tl::unexpected(Error{ErrorCode::NotFound, "no object", {}});
        }
        return it->second;
    });
    REQUIRE(read);
    const DocStatePtr reopened = std::make_shared<const DocState>(std::move(*read));
    CHECK(reopened->stateHash() == m.state->stateHash());
    RebuildEnv fresh(2);
    const BuildResultPtr again = fresh.rebuild(reopened);
    for (const char body : {'b', 'a', 'c'}) {
        INFO(body);
        CHECK(bodyOf(*again, body).shape.contentHash() == bodyOf(*built, body).shape.contentHash());
        CHECK(bodyOf(*again, body).map.serialize() == bodyOf(*built, body).map.serialize());
    }
}

TEST_CASE("gap 7 features through undo and redo and an upstream edit", "[doc][gap7][gap7robust]")
{
    DocEnv env;
    const auto apply = [&](const Command& c) {
        REQUIRE(env.run(c));
    };
    apply(addFeature("sketch", 2, blockSketch()));
    apply(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    apply(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":10})"));
    apply(addFeature("sketch", 5, holeSketch(10, 10)));
    apply(addFeature("hole", 6, holeProps(6)));
    REQUIRE(env.settle());
    const double plain = volumeOf(*env.doc->build(), 'b');
    apply(addFeature("circular_pattern", 8,
                     R"({"axis":{"principal":"z"},"count":2,"angle":"180 deg","features":[")" + uuid('f', 6) +
                         R"("],"body":")" + uuid('b', 1) + R"("})"));
    REQUIRE(env.settle());
    // 180 degrees about Z puts the copy at (-10, -10): off the block, so it is left out with a warning.
    CHECK(report(*env.doc->build(), 8).status == FeatureStatus::Failed);
    REQUIRE(env.doc->undo());
    REQUIRE(env.settle());
    CHECK(volumeOf(*env.doc->build(), 'b') == Catch::Approx(plain));
    apply(addFeature("datum_plane", 7, R"({"base":{"principal":"yz"},"offset":20})"));
    apply(addFeature("mirror", 8,
                     R"({"plane":{"datum":")" + uuid('f', 7) + R"("},"features":[")" + uuid('f', 6) + R"("],"body":")" +
                         uuid('b', 1) + R"("})"));
    REQUIRE(env.settle());
    const double mirrored = volumeOf(*env.doc->build(), 'b');
    CHECK(mirrored == Catch::Approx(plain - cylinder(3, 10)).epsilon(1e-6));
    REQUIRE(env.doc->undo());
    REQUIRE(env.settle());
    CHECK(volumeOf(*env.doc->build(), 'b') == Catch::Approx(plain));
    REQUIRE(env.doc->redo());
    REQUIRE(env.settle());
    CHECK(volumeOf(*env.doc->build(), 'b') == Catch::Approx(mirrored));
    // An upstream edit (the hole's diameter) rebuilds the mirror with it; undo brings both back.
    apply(editFeature("hole", 6, R"({"diameter":4})"));
    REQUIRE(env.settle());
    CHECK(volumeOf(*env.doc->build(), 'b') == Catch::Approx(40 * 20 * 10 - 2 * cylinder(2, 10)).epsilon(1e-6));
    REQUIRE(env.doc->undo());
    REQUIRE(env.settle());
    CHECK(volumeOf(*env.doc->build(), 'b') == Catch::Approx(mirrored));
    // Draft and split on top, then an upstream edit of the block.
    const std::string side = [&] {
        const BuildResultPtr b = env.doc->build();
        const auto face = findFace(bodyOf(*b, 'b').shape, [](const kernel::SurfaceInfo& s) {
            return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, 40, 1e-6);
        });
        REQUIRE(face);
        return refJson(refTo(*b, 'b', *face));
    }();
    apply(addFeature("draft", 9, R"({"faces":[)" + side + R"(],"neutral":{"principal":"xy"},"angle":"3 deg"})"));
    apply(addFeature("split_body", 10,
                     R"({"body":")" + uuid('b', 1) + R"(","plane":{"datum":")" + uuid('f', 7) + R"("},"newBody":")" +
                         uuid('a', 1) + R"("})"));
    REQUIRE(env.settle());
    INFO(reports(*env.doc->build()));
    CHECK(report(*env.doc->build(), 9).status == FeatureStatus::Ok);
    CHECK(report(*env.doc->build(), 10).status == FeatureStatus::Ok);
    apply(editFeature("extrude", 3, R"({"distance":12})"));
    apply(editFeature("datum_plane", 4, R"({"offset":12})"));
    REQUIRE(env.settle());
    INFO(reports(*env.doc->build()));
    for (const std::uint64_t n : {6, 8, 9, 10}) {
        CHECK(report(*env.doc->build(), n).status == FeatureStatus::Ok);
    }
    REQUIRE(env.doc->undo());
    REQUIRE(env.doc->undo());
    REQUIRE(env.settle());
    for (const std::uint64_t n : {8, 9, 10}) {
        CHECK(report(*env.doc->build(), n).status == FeatureStatus::Ok);
    }
}

TEST_CASE("pattern copies do not depend on the worker count", "[doc][gap7][gap7robust]")
{
    std::vector<std::pair<Hash256, std::vector<std::byte>>> results;
    for (const int workers : {1, 4}) {
        Model m(workers);
        m.run(addFeature("sketch", 2, sketchProps(R"({"principal":"xy"})", SketchJson().circleAt(1, 0, 0, 30))));
        m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
        m.run(addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":10})"));
        m.run(addFeature("sketch", 5, holeSketch(20, 0)));
        m.run(addFeature("hole", 6, holeProps(6)));
        m.run(addFeature("circular_pattern", 8,
                         R"({"axis":{"principal":"z"},"count":8,"features":[")" + uuid('f', 6) + R"("],"body":")" +
                             uuid('b', 1) + R"("})"));
        const BuildResultPtr b = m.build();
        REQUIRE(report(*b, 8).status == FeatureStatus::Ok);
        results.emplace_back(bodyOf(*b, 'b').shape.contentHash(), bodyOf(*b, 'b').map.serialize());
    }
    CHECK(results[0].first == results[1].first);
    CHECK(results[0].second == results[1].second);
}

TEST_CASE("the kernel messages the copies and the split read to tell 'changes nothing'", "[doc][gap7][gap7robust]")
{
    // replicate.cpp noChangeMessage and split_body_feature.cpp read these words of kernel::boolean's messages; if the
    // kernel words change, this fails before a pattern copy off the body turns into a failure.
    JobContext ctx;
    auto box = kernel::makeBox({0, 0, 0}, {10, 10, 10});
    auto far = kernel::makeBox({20, 0, 0}, {30, 10, 10});
    auto inside = kernel::makeBox({2, 2, 2}, {8, 8, 8});
    auto around = kernel::makeBox({-1, -1, -1}, {11, 11, 11});
    REQUIRE(box);
    REQUIRE(far);
    REQUIRE(inside);
    REQUIRE(around);
    const auto message = [&](kernel::BoolOp op, const kernel::Shape& a, const kernel::Shape& b) {
        auto r = kernel::boolean(op, a, b, ctx);
        REQUIRE_FALSE(r);
        return r.error().message;
    };
    CHECK(message(kernel::BoolOp::Cut, *box, *far).find("does not remove any material") != std::string::npos);
    CHECK(message(kernel::BoolOp::Union, *box, *inside).find("adds no material") != std::string::npos);
    CHECK(message(kernel::BoolOp::Cut, *box, *around).find("whole body") != std::string::npos);
    CHECK(message(kernel::BoolOp::Intersect, *box, *far).find("is empty") != std::string::npos);
    CHECK(message(kernel::BoolOp::Intersect, *box, *around).find("whole body") != std::string::npos);
}

TEST_CASE("shell, draft and split faces are followed through an upstream edit", "[doc][gap7][gap7robust]")
{
    Model m;
    m.run(addFeature("sketch", 2, blockSketch()));
    m.run(addFeature("extrude", 3, extrudeProps(2, "10", "new", 'b')));
    const BuildResultPtr block = m.build();
    const auto faceWhere = [](const BuildResult& b, char body,
                              const std::function<bool(const kernel::SurfaceInfo&)>& p) {
        const auto face = findFace(bodyOf(b, body).shape, p);
        REQUIRE(face);
        return *face;
    };
    const std::string top = refJson(refTo(*block, 'b', faceWhere(*block, 'b', [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, 10);
    })));
    const std::string side = refJson(refTo(*block, 'b', faceWhere(*block, 'b', [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.y, 0);
    })));
    m.run(addFeature("draft", 5, R"({"faces":[)" + side + R"(],"neutral":{"principal":"xy"},"angle":"2 deg"})"));
    m.run(addFeature("shell", 6, R"({"faces":[)" + top + R"(],"thickness":1})"));
    m.run(addFeature("datum_plane", 7, R"({"base":{"principal":"yz"},"offset":15})"));
    m.run(addFeature("split_body", 8,
                     R"({"body":")" + uuid('b', 1) + R"(","plane":{"datum":")" + uuid('f', 7) + R"("},"newBody":")" +
                         uuid('a', 1) + R"("})"));
    const BuildResultPtr base = m.build();
    INFO(reports(*base));
    REQUIRE(report(*base, 8).status == FeatureStatus::Ok);
    // The shell's inner floor (z = 1) and inner far wall (x = 39), on the new body; the split face of the new body.
    const auto floor = [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.z, 1, 1e-6);
    };
    const auto innerWall = [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, 39, 1e-6);
    };
    const auto cutFace = [](const kernel::SurfaceInfo& s) {
        return s.type == kernel::SurfaceType::Plane && near(s.centroid.x, 15, 1e-6);
    };
    const naming::TopoRef floorRef = refTo(*base, 'a', faceWhere(*base, 'a', floor));
    const naming::TopoRef wallRef = refTo(*base, 'a', faceWhere(*base, 'a', innerWall));
    const naming::TopoRef cutRef = refTo(*base, 'a', faceWhere(*base, 'a', cutFace));
    m.run(editFeature("extrude", 3, R"({"distance":12})"));
    const BuildResultPtr after = m.build();
    INFO(reports(*after));
    REQUIRE(report(*after, 8).status == FeatureStatus::Ok);
    for (const auto& [name, ref, pred] :
         {std::tuple<const char*, const naming::TopoRef*, std::function<bool(const kernel::SurfaceInfo&)>>{
              "floor", &floorRef, floor},
          {"inner wall", &wallRef, innerWall},
          {"split face", &cutRef, cutFace}}) {
        INFO(name);
        const naming::Resolved r = resolveOn(*after, 'a', *ref);
        INFO(static_cast<int>(r.state) << " " << r.reason);
        if (!r.usable()) {
            continue; // honest (Broken or Repaired); never wrong is what is checked
        }
        REQUIRE(r.elements.size() == 1);
        auto info = kernel::surfaceInfo(bodyOf(*after, 'a').shape, r.elements.front());
        REQUIRE(info);
        CHECK(pred(*info));
    }
}
