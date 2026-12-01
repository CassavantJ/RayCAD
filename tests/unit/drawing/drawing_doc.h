// A document built by the real features for the drawing tests (annotation_refs_test.cpp, asme_drawing_test.cpp):
// commands run through the builtin command registry, rebuilt by the real rebuilder, and helpers that find model edges
// and vertices by their geometry and make persistent references to them, as a pick on the sheet does.
#pragma once

#include "test_dispatcher.h"

#include <ray/document.h>
#include <ray/kernel.h>
#include <ray/naming.h>
#include <ray_api/drawing.h>
#include <ray_drawing/model.h>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace ray::drawtest {

// "<kind>0000000-0000-4000-8000-<n in hex>".
inline std::string uuidText(char kind, std::uint64_t n)
{
    static const char* const hex = "0123456789abcdef";
    std::string tail(12, '0');
    for (int i = 11; i >= 0; --i) {
        tail[static_cast<std::size_t>(i)] = hex[n % 16];
        n /= 16;
    }
    return std::string(1, kind) + "0000000-0000-4000-8000-" + tail;
}
inline Uuid uuidOf(char kind, std::uint64_t n)
{
    return Uuid::fromString(uuidText(kind, n));
}

inline std::string num(double v)
{
    std::ostringstream s;
    s.precision(17);
    s << v;
    return s.str();
}

inline std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

// Sketch entities as JSON: points and lines (ids 'e' n), a rectangle of four points and lines from id `first` on.
inline std::string point(int id, double x, double y)
{
    return R"({"id":")" + uuidText('e', static_cast<std::uint64_t>(id)) + R"(","type":"point","x":)" + num(x) +
           R"(,"y":)" + num(y) + "}";
}
inline std::string line(int id, int a, int b)
{
    return R"({"id":")" + uuidText('e', static_cast<std::uint64_t>(id)) + R"(","type":"line","a":")" +
           uuidText('e', static_cast<std::uint64_t>(a)) + R"(","b":")" + uuidText('e', static_cast<std::uint64_t>(b)) +
           R"("})";
}
inline std::string rectangle(int first, double x0, double y0, double x1, double y1)
{
    return point(first, x0, y0) + "," + point(first + 1, x1, y0) + "," + point(first + 2, x1, y1) + "," +
           point(first + 3, x0, y1) + "," + line(first + 4, first, first + 1) + "," +
           line(first + 5, first + 1, first + 2) + "," + line(first + 6, first + 2, first + 3) + "," +
           line(first + 7, first + 3, first);
}

struct Doc {
    ray::test::TestDispatcher ui;
    std::unique_ptr<IJobSystem> jobs = makeJobSystem(ui, 2);
    std::shared_ptr<doc::IRebuilder> rebuilder = doc::makeRebuilder(*jobs, doc::builtinFeatureRegistry());
    doc::DocStatePtr state = std::make_shared<const doc::DocState>();
    doc::BuildResultPtr built;

    void run(const std::string& name, const std::string& args)
    {
        const doc::ICommandHandler* h = doc::builtinCommandRegistry()->find(name);
        REQUIRE(h != nullptr);
        auto next = h->apply(state, args);
        if (!next) {
            FAIL(name << " failed: " << next.error().message);
        }
        state = *next;
    }
    void run(const doc::Command& c) { run(c.name, c.argsJson); }
    const doc::BuildResult& build()
    {
        JobContext ctx;
        auto r = rebuilder->rebuild(state, ctx);
        if (!r) {
            FAIL("rebuild failed: " << r.error().message);
        }
        built = *r;
        for (const doc::FeatureReport& rep : built->reports) {
            INFO(rep.message);
            CHECK(rep.status == doc::FeatureStatus::Ok);
        }
        return *built;
    }
    void addFeature(const std::string& type, int n, const std::string& props)
    {
        run("feature." + type + ".add",
            R"({"id":")" + uuidText('f', static_cast<std::uint64_t>(n)) + R"(","props":)" + props + "}");
    }
    // A sketch on the XY plane (or a datum plane's feature number) holding `entities`.
    void addSketch(int n, const std::string& entities, int datum = 0)
    {
        const std::string plane = datum == 0
                                      ? R"({"principal":"xy"})"
                                      : R"({"datum":")" + uuidText('f', static_cast<std::uint64_t>(datum)) + R"("})";
        addFeature("sketch", n,
                   R"({"plane":)" + plane + R"(,"sketch":{"schema":1,"entities":[)" + entities +
                       R"(],"constraints":[]}})");
    }
    // An extrude of sketch `sketch` by `distance` mm: "new", "join" or "cut" on body 'b' 1.
    void addExtrude(int n, int sketch, double distance, const std::string& operation)
    {
        addFeature("extrude", n,
                   R"({"sketch":")" + uuidText('f', static_cast<std::uint64_t>(sketch)) + R"(","distance":)" +
                       num(distance) + R"(,"operation":")" + operation + R"(","target":")" + uuidText('b', 1) +
                       R"("})");
    }
    BodyId body() const { return BodyId{uuidOf('b', 1)}; }
    const kernel::Shape& shape() const { return built->bodies.at(body()).shape; }
};

inline bool near3(Vec3 a, Vec3 b, double tol = 1e-6)
{
    return std::abs(a.x - b.x) < tol && std::abs(a.y - b.y) < tol && std::abs(a.z - b.z) < tol;
}

inline kernel::SubId vertexAt(const kernel::Shape& s, Vec3 p)
{
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Vertex); ++i) {
        auto v = kernel::vertexPoint(s, {kernel::SubKind::Vertex, i});
        if (v && near3(*v, p)) {
            return {kernel::SubKind::Vertex, i};
        }
    }
    FAIL("no vertex at " << p.x << " " << p.y << " " << p.z);
    return {};
}
inline kernel::SubId lineEdge(const kernel::Shape& s, Vec3 a, Vec3 b)
{
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Edge); ++i) {
        auto c = kernel::curveInfo(s, {kernel::SubKind::Edge, i});
        if (c && c->type == kernel::CurveType::Line &&
            ((near3(c->start, a) && near3(c->end, b)) || (near3(c->start, b) && near3(c->end, a)))) {
            return {kernel::SubKind::Edge, i};
        }
    }
    FAIL("no line edge from " << a.x << " " << a.y << " " << a.z << " to " << b.x << " " << b.y << " " << b.z);
    return {};
}
inline kernel::SubId circleEdge(const kernel::Shape& s, Vec3 centre, double r)
{
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Edge); ++i) {
        auto c = kernel::curveInfo(s, {kernel::SubKind::Edge, i});
        if (c && c->type == kernel::CurveType::Circle && near3(c->center, centre) && std::abs(c->radius - r) < 1e-6) {
            return {kernel::SubKind::Edge, i};
        }
    }
    FAIL("no circle edge at " << centre.x << " " << centre.y << " " << centre.z << " of radius " << r);
    return {};
}

// A reference to an element of the document's body, as a pick on the sheet makes it (its persistent name and the
// pick-time evidence).
inline drawing::GeomRef refTo(const Doc& d, kernel::SubId sub, drawing::RefPoint point = drawing::RefPoint::Edge)
{
    const doc::BuiltBody& b = d.built->bodies.at(d.body());
    auto resolver = naming::makeResolver({naming::ResolverBody{d.body(), b.map, b.shape}});
    drawing::GeomRef g;
    g.topo = resolver->makeRef(d.body(), sub);
    REQUIRE_FALSE(g.topo->names.empty());
    g.point = point;
    return g;
}
// How the document's current build resolves a reference.
inline naming::Resolved resolveNow(const Doc& d, const naming::TopoRef& ref)
{
    const doc::BuiltBody& b = d.built->bodies.at(d.body());
    auto resolver = naming::makeResolver({naming::ResolverBody{d.body(), b.map, b.shape}});
    return resolver->resolve(ref);
}

// A new drawing of the document's part (its views' frames are those of every drawing test), added to the document.
inline drawing::Drawing addDrawing(Doc& d, UnitSystem units, const std::string& name)
{
    api::drawing::NewDrawingOptions o;
    o.name = name;
    o.date = "2026-12-01";
    o.units = units;
    o.seed = uuidOf('d', 1);
    auto made = api::drawing::newDrawing(*d.state, *d.built, o);
    REQUIRE(made);
    d.run(api::drawing::addCommand(*made, "New Drawing"));
    return *made;
}

} // namespace ray::drawtest
