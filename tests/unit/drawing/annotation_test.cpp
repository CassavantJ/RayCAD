// Dimensions and annotations on drawings (feature-gaps.md 2.4): values measured from the model through a real document
// (a block with a chamfered corner and a hole made by the hole feature), the hole callout from the feature's data,
// tolerances and units written per ISO and ASME, associativity (a model edit moves the value; a deleted edge breaks the
// dimension, which then shows "?" and never another edge's value), picking projected geometry, the commands with undo,
// the JSON form of every kind, every dimension style option, and the DXF goldens of a dimensioned sheet: exploded, and
// with DIMENSION entities read back with RayCAD's DXF reader (dxf_dimension_check.h).
#include "dxf_dimension_check.h"
#include "test_dispatcher.h"

#include <ray/document.h>
#include <ray/kernel.h>
#include <ray/naming.h>
#include <ray_api/drawing.h>
#include <ray_drawing/annotations.h>
#include <ray_drawing/model.h>
#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>

using namespace ray;
using namespace ray::drawing;
using Catch::Approx;

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string uuidText(char kind, std::uint64_t n)
{
    static const char* const hex = "0123456789abcdef";
    std::string tail(12, '0');
    for (int i = 11; i >= 0; --i) {
        tail[static_cast<std::size_t>(i)] = hex[n % 16];
        n /= 16;
    }
    return std::string(1, kind) + "0000000-0000-4000-8000-" + tail;
}
Uuid uuidOf(char kind, std::uint64_t n)
{
    return Uuid::fromString(uuidText(kind, n));
}

std::string num(double v)
{
    std::ostringstream s;
    s.precision(17);
    s << v;
    return s.str();
}

const double kChamferX = 40 - 10 * std::sqrt(3.0); // the top edge's end: a 30 degree chamfer down to (40, 20)

// A document built by the real features: parameter h (the height), a 40 x 30 profile with its corner at (40, 30) cut
// at 30 degrees, extruded h (body 'b'), a datum plane at z = h and a 10 mm through hole at (15, 12) made by the hole
// feature from it.
struct Model {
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
    static std::string point(int id, double x, double y)
    {
        return R"({"id":")" + uuidText('e', static_cast<std::uint64_t>(id)) + R"(","type":"point","x":)" + num(x) +
               R"(,"y":)" + num(y) + "}";
    }
    static std::string line(int id, int a, int b)
    {
        return R"({"id":")" + uuidText('e', static_cast<std::uint64_t>(id)) + R"(","type":"line","a":")" +
               uuidText('e', static_cast<std::uint64_t>(a)) + R"(","b":")" +
               uuidText('e', static_cast<std::uint64_t>(b)) + R"("})";
    }
    void addFeature(const std::string& type, int n, const std::string& props)
    {
        run("feature." + type + ".add",
            R"({"id":")" + uuidText('f', static_cast<std::uint64_t>(n)) + R"(","props":)" + props + "}");
    }

    Model()
    {
        run("param.set", R"({"expression":"20 mm","id":")" + uuidText('a', 1) + R"(","kind":"length","name":"h"})");
        const std::string profile = point(1, 0, 0) + "," + point(2, 40, 0) + "," + point(3, 40, 20) + "," +
                                    point(4, kChamferX, 30) + "," + point(5, 0, 30) + "," + line(6, 1, 2) + "," +
                                    line(7, 2, 3) + "," + line(8, 3, 4) + "," + line(9, 4, 5) + "," + line(10, 5, 1);
        addFeature("sketch", 2,
                   R"({"plane":{"principal":"xy"},"sketch":{"schema":1,"entities":[)" + profile +
                       R"(],"constraints":[]}})");
        addFeature("extrude", 3,
                   R"({"sketch":")" + uuidText('f', 2) + R"(","distance":"h","operation":"new","target":")" +
                       uuidText('b', 1) + R"("})");
        addFeature("datum_plane", 4, R"({"base":{"principal":"xy"},"offset":"h"})");
        addFeature("sketch", 5,
                   R"({"plane":{"datum":")" + uuidText('f', 4) + R"("},"sketch":{"schema":1,"entities":[)" +
                       point(1, 15, 12) + R"(],"constraints":[]}})");
        addFeature("hole", 6,
                   R"({"diameter":10,"end":"through","kind":"simple","sketch":")" + uuidText('f', 5) +
                       R"(","target":")" + uuidText('b', 1) + R"("})");
        build();
    }

    BodyId body() const { return BodyId{uuidOf('b', 1)}; }
    const kernel::Shape& shape() const { return built->bodies.at(body()).shape; }
};

bool near3(Vec3 a, Vec3 b)
{
    return std::abs(a.x - b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6 && std::abs(a.z - b.z) < 1e-6;
}

kernel::SubId vertexAt(const kernel::Shape& s, Vec3 p)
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
kernel::SubId lineEdge(const kernel::Shape& s, Vec3 a, Vec3 b)
{
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Edge); ++i) {
        auto c = kernel::curveInfo(s, {kernel::SubKind::Edge, i});
        if (c && c->type == kernel::CurveType::Line &&
            ((near3(c->start, a) && near3(c->end, b)) || (near3(c->start, b) && near3(c->end, a)))) {
            return {kernel::SubKind::Edge, i};
        }
    }
    FAIL("no line edge");
    return {};
}
kernel::SubId circleEdge(const kernel::Shape& s, Vec3 centre, double r)
{
    for (std::uint32_t i = 0; i < s.count(kernel::SubKind::Edge); ++i) {
        auto c = kernel::curveInfo(s, {kernel::SubKind::Edge, i});
        if (c && c->type == kernel::CurveType::Circle && near3(c->center, centre) && std::abs(c->radius - r) < 1e-6) {
            return {kernel::SubKind::Edge, i};
        }
    }
    FAIL("no circle edge");
    return {};
}

GeomRef refTo(const Model& m, kernel::SubId sub, RefPoint point = RefPoint::Edge)
{
    const doc::BuiltBody& b = m.built->bodies.at(m.body());
    auto resolver = naming::makeResolver({naming::ResolverBody{m.body(), b.map, b.shape}});
    GeomRef g;
    g.topo = resolver->makeRef(m.body(), sub);
    REQUIRE_FALSE(g.topo->names.empty());
    g.point = point;
    return g;
}

std::string readFile(const std::filesystem::path& p)
{
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

// The drawing of the model and its sheet as drawn, for placing text and picking.
struct Fixture {
    Model m;
    Drawing d;
    std::shared_ptr<api::drawing::ViewCache> cache = std::make_shared<api::drawing::ViewCache>();
    SheetGraphics plain; // the sheet without annotations

    Fixture()
    {
        api::drawing::NewDrawingOptions o;
        o.name = "Block drawing";
        o.date = "2026-12-01";
        o.seed = uuidOf('d', 1);
        auto made = api::drawing::newDrawing(*m.state, *m.built, o);
        REQUIRE(made);
        d = *made;
        m.run("drawing.add", api::drawing::addCommand(d, "New Drawing").argsJson);
        JobContext ctx;
        auto s = api::drawing::makeSheet(*m.state, *m.built, d.id, 0, ctx, cache.get());
        REQUIRE(s);
        plain = *s;
    }
    const Sheet& sheet() const { return m.state->drawings->drawings[0].sheets[0]; }
    ViewId front() const { return d.sheets[0].views[0].id; }
    ViewId top() const { return d.sheets[0].views[1].id; }
    const PlacedView& placed(const ViewId& v) const
    {
        for (const PlacedView& p : plain.views) {
            if (p.id == v) {
                return p;
            }
        }
        FAIL("no view");
        return plain.views[0];
    }
    // A sheet point of a view point.
    Vec2 sheetAt(const ViewId& v, Vec2 p) const
    {
        const PlacedView& pv = placed(v);
        return {pv.position.x + pv.scale * (p.x - pv.anchor.x), pv.position.y + pv.scale * (p.y - pv.anchor.y)};
    }
    // A text position (sheet mm from the view's position) at a view point.
    Vec2 textAt(const ViewId& v, Vec2 p) const
    {
        const PlacedView& pv = placed(v);
        const Vec2 s = sheetAt(v, p);
        return {s.x - pv.position.x, s.y - pv.position.y};
    }
    Annotation make(int n, AnnotationKind kind, const ViewId& view, std::vector<GeomRef> refs, Vec2 viewText) const
    {
        Annotation a;
        a.id = AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))};
        a.view = view;
        a.kind = kind;
        a.refs = std::move(refs);
        a.textPos = textAt(view, viewText);
        return a;
    }
    void add(const Annotation& a)
    {
        const doc::Command c = api::drawing::annotationAddCommand(d.id, d.sheets[0].id, a);
        m.run(c.name, c.argsJson);
    }
    ResolvedAnnotations resolve() const
    {
        auto r = api::drawing::resolveAnnotations(*m.state, *m.built, m.state->drawings->drawings[0], 0);
        REQUIRE(r);
        return *r;
    }
    SheetGraphics sheetNow() const
    {
        JobContext ctx;
        auto s = api::drawing::makeSheet(*m.state, *m.built, d.id, 0, ctx, cache.get());
        REQUIRE(s);
        return *s;
    }
};

const ResolvedAnnotation& of(const ResolvedAnnotations& r, int n)
{
    const auto it = r.find(AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))});
    REQUIRE(it != r.end());
    return it->second;
}

const PlacedAnnotation& placedOf(const SheetGraphics& g, int n)
{
    for (const PlacedAnnotation& p : g.annotations) {
        if (p.id == AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))}) {
            return p;
        }
    }
    FAIL("annotation not placed");
    return g.annotations[0];
}

std::vector<std::string> textsOf(const SheetGraphics& g, int n)
{
    std::vector<std::string> out;
    for (const Prim& p : g.prims) {
        if (p.kind == Prim::Kind::Text && p.annotation == AnnotationId{uuidOf('c', static_cast<std::uint64_t>(n))}) {
            out.push_back(p.text);
        }
    }
    return out;
}

// Adds the test's dimensions: 1 the width 40 (front, two vertices, horizontal), 2 the height h (front, the left edge
// vertical), 3 the hole's diameter and 4 its radius (top), 5 the chamfer's 30 degrees (top), 6 the hole callout (top),
// 7 a baseline set from the left edge to the hole's centre and the right edge (top), 8 an ordinate from the origin
// corner to the hole's centre (top).
void addDimensions(Fixture& f)
{
    const kernel::Shape& s = f.m.shape();
    const double h = 20;
    f.add(f.make(1, AnnotationKind::Linear, f.front(),
                 {refTo(f.m, vertexAt(s, {0, 0, 0})), refTo(f.m, vertexAt(s, {40, 0, 0}))}, {20, -8}));
    Annotation height =
        f.make(2, AnnotationKind::Linear, f.front(), {refTo(f.m, lineEdge(s, {0, 0, 0}, {0, 0, h}))}, {-8, h / 2});
    height.dir = LinearDir::Vertical;
    f.add(height);
    const kernel::SubId hole = circleEdge(s, {15, 12, h}, 5);
    f.add(f.make(3, AnnotationKind::Diameter, f.top(), {refTo(f.m, hole)}, {-10, 40}));
    f.add(f.make(4, AnnotationKind::Radius, f.top(), {refTo(f.m, hole)}, {15, 14}));
    f.add(f.make(5, AnnotationKind::Angular, f.top(),
                 {refTo(f.m, lineEdge(s, {kChamferX, 30, h}, {0, 30, h})),
                  refTo(f.m, lineEdge(s, {40, 20, h}, {kChamferX, 30, h}))},
                 {kChamferX + 14.49, 26.1}));
    f.add(f.make(6, AnnotationKind::HoleCallout, f.top(), {refTo(f.m, hole)}, {50, 40}));
    Annotation base = f.make(7, AnnotationKind::Linear, f.top(),
                             {refTo(f.m, lineEdge(s, {0, 0, h}, {0, 30, h})), refTo(f.m, hole, RefPoint::Centre),
                              refTo(f.m, lineEdge(s, {40, 0, h}, {40, 20, h}))},
                             {20, -8});
    base.arrangement = Arrangement::Baseline;
    f.add(base);
    f.add(f.make(8, AnnotationKind::Ordinate, f.top(),
                 {refTo(f.m, vertexAt(s, {0, 0, h})), refTo(f.m, hole, RefPoint::Centre)}, {10, 36}));
}

// Every other kind: a note, surface finish, datum, feature control frame, centre mark and line, a chain, limits and a
// vertical ordinate set, on the front, top and right views.
void addOtherKinds(Fixture& f)
{
    const kernel::Shape& s = f.m.shape();
    const double h = 20;
    const ViewId right = f.d.sheets[0].views[2].id;
    const kernel::SubId holeEdge = circleEdge(s, {15, 12, h}, 5);
    const GeomRef hole = refTo(f.m, holeEdge);
    Annotation note =
        f.make(40, AnnotationKind::Note, f.top(), {refTo(f.m, lineEdge(s, {0, 0, h}, {0, 30, h}))}, {-22, 22});
    note.text = "BREAK SHARP EDGES\nDEBURR";
    f.add(note);
    Annotation finish =
        f.make(41, AnnotationKind::SurfaceFinish, right, {refTo(f.m, lineEdge(s, {0, 0, h}, {0, 30, h}))}, {12, h + 5});
    finish.roughness = 1.6;
    finish.process = FinishProcess::RemovalRequired;
    f.add(finish);
    Annotation datum =
        f.make(42, AnnotationKind::Datum, f.front(), {refTo(f.m, lineEdge(s, {0, 0, 0}, {40, 0, 0}))}, {8, -14});
    datum.label = "A";
    f.add(datum);
    Annotation fcf = f.make(43, AnnotationKind::FeatureControl, f.top(), {hole}, {-45, 8});
    fcf.characteristic = Gdt::Position;
    fcf.tolValue = 0.05;
    fcf.diameterZone = true;
    fcf.modifier = MaterialModifier::Mmc;
    fcf.datums = {"A", "B"};
    f.add(fcf);
    f.add(f.make(44, AnnotationKind::CentreMark, f.top(), {hole}, {15, 12}));
    f.add(f.make(45, AnnotationKind::CentreLine, f.front(),
                 {refTo(f.m, lineEdge(s, {0, 0, 0}, {0, 0, h})), refTo(f.m, lineEdge(s, {40, 0, 0}, {40, 0, h}))},
                 {20, 10}));
    Annotation chain = f.make(46, AnnotationKind::Linear, f.front(),
                              {refTo(f.m, vertexAt(s, {0, 0, h})), refTo(f.m, holeEdge, RefPoint::Centre),
                               refTo(f.m, vertexAt(s, {40, 0, h}))},
                              {20, h + 7});
    chain.arrangement = Arrangement::Chain;
    f.add(chain);
    Annotation limits = f.make(47, AnnotationKind::Linear, right,
                               {refTo(f.m, vertexAt(s, {0, 0, 0})), refTo(f.m, vertexAt(s, {0, 30, 0}))}, {15, -9});
    limits.tolerance = {Tolerance::Kind::Limits, 0.1, -0.05, {}};
    f.add(limits);
    Annotation ordinate = f.make(48, AnnotationKind::Ordinate, right,
                                 {refTo(f.m, vertexAt(s, {0, 0, 0})), refTo(f.m, vertexAt(s, {40, 20, h}))}, {38, 0});
    ordinate.dir = LinearDir::Vertical;
    f.add(ordinate);
    Annotation deviation =
        f.make(49, AnnotationKind::Linear, right, {refTo(f.m, lineEdge(s, {0, 30, 0}, {0, 30, h}))}, {-9, h / 2});
    deviation.dir = LinearDir::Vertical;
    deviation.tolerance = {Tolerance::Kind::Deviation, 0.1, -0.2, {}};
    f.add(deviation);
}

} // namespace

TEST_CASE("Dimensions measure the model exactly and keep up with it", "[drawing][annotations]")
{
    Fixture f;
    addDimensions(f);
    const ResolvedAnnotations r = f.resolve();
    for (int n = 1; n <= 8; ++n) {
        INFO("annotation " << n << ": " << of(r, n).reason);
        CHECK(of(r, n).status == AnnotationStatus::Ok);
    }
    REQUIRE(of(r, 1).values.size() == 1);
    CHECK(of(r, 1).values[0] == Approx(40).margin(1e-9));
    CHECK(of(r, 1).text == std::vector<std::string>{"40"});
    CHECK(of(r, 2).values[0] == Approx(20).margin(1e-9));
    CHECK(of(r, 3).values[0] == Approx(10).margin(1e-9));
    CHECK(of(r, 3).text == std::vector<std::string>{"Ø10"});
    CHECK(of(r, 4).values[0] == Approx(5).margin(1e-9));
    CHECK(of(r, 4).text == std::vector<std::string>{"R5"});
    CHECK(of(r, 5).values[0] == Approx(kPi / 6).margin(1e-9));
    CHECK(of(r, 5).text == std::vector<std::string>{"30°"});
    CHECK(of(r, 6).text == std::vector<std::string>{"Ø10 THRU"});
    REQUIRE(of(r, 6).hole);
    CHECK(of(r, 6).hole->count == 1);
    REQUIRE(of(r, 7).values.size() == 2);
    CHECK(of(r, 7).values[0] == Approx(15).margin(1e-9));
    CHECK(of(r, 7).values[1] == Approx(40).margin(1e-9));
    REQUIRE(of(r, 8).values.size() == 2);
    CHECK(of(r, 8).values[1] == Approx(15).margin(1e-9));
    CHECK(of(r, 8).text == std::vector<std::string>{"0", "15"});

    // Drawn: every one placed, with its text on the sheet.
    const SheetGraphics g = f.sheetNow();
    REQUIRE(g.annotations.size() == 8);
    for (int n = 1; n <= 8; ++n) {
        INFO("annotation " << n);
        const PlacedAnnotation& p = placedOf(g, n);
        CHECK(p.status == AnnotationStatus::Ok);
        CHECK(p.box.min.x <= p.box.max.x);
        CHECK_FALSE(p.grips.empty());
    }
    CHECK(textsOf(g, 1) == std::vector<std::string>{"40"});
    CHECK(textsOf(g, 5) == std::vector<std::string>{"30°"});
    int dimensionPrims = 0;
    for (const Prim& p : g.prims) {
        dimensionPrims += p.pen == Pen::Dimension ? 1 : 0;
        CHECK(p.pen != Pen::Broken);
    }
    CHECK(dimensionPrims > 40);

    SECTION("a taller part: the height follows; the others stay")
    {
        f.m.run("param.set", R"({"expression":"25 mm","id":")" + uuidText('a', 1) + R"("})");
        f.m.build();
        const ResolvedAnnotations r2 = f.resolve();
        for (int n = 1; n <= 8; ++n) {
            INFO("annotation " << n << ": " << of(r2, n).reason);
            CHECK(of(r2, n).status == AnnotationStatus::Ok);
        }
        CHECK(of(r2, 2).values[0] == Approx(25).margin(1e-9));
        CHECK(of(r2, 2).text == std::vector<std::string>{"25"});
        CHECK(of(r2, 1).values[0] == Approx(40).margin(1e-9));
        CHECK(of(r2, 3).values[0] == Approx(10).margin(1e-9));
        CHECK(of(r2, 5).values[0] == Approx(kPi / 6).margin(1e-9));
    }
    SECTION("the hole deleted: its dimensions are Broken, drawn with '?', never another edge's value")
    {
        f.m.run("feature.remove", R"({"id":")" + uuidText('f', 6) + R"("})");
        f.m.build();
        const ResolvedAnnotations r2 = f.resolve();
        for (const int n : {3, 4, 6, 7, 8}) {
            INFO("annotation " << n);
            CHECK(of(r2, n).status == AnnotationStatus::Broken);
            CHECK_FALSE(of(r2, n).reason.empty());
            CHECK(of(r2, n).values.empty());
            for (const std::string& t : of(r2, n).text) {
                CHECK(t.find('?') != std::string::npos);
                CHECK(t.find('5') == std::string::npos);
                CHECK(t.find("10") == std::string::npos);
            }
        }
        CHECK(of(r2, 3).text == std::vector<std::string>{"Ø?"});
        CHECK(of(r2, 1).status == AnnotationStatus::Ok);
        CHECK(of(r2, 5).status == AnnotationStatus::Ok);
        const SheetGraphics g2 = f.sheetNow();
        CHECK(placedOf(g2, 3).status == AnnotationStatus::Broken);
        CHECK(placedOf(g2, 3).reason.find("Reference 1") != std::string::npos);
        int broken = 0;
        for (const Prim& p : g2.prims) {
            if (p.annotation == AnnotationId{uuidOf('c', 3)}) {
                CHECK(p.pen == Pen::Broken);
                ++broken;
                if (p.kind == Prim::Kind::Text) {
                    CHECK(p.text == "Ø?");
                }
            }
        }
        CHECK(broken >= 2);
        CHECK(sheetDxf(g2, UnitSystem::Metric).find("\nBROKEN\n") != std::string::npos);
    }
}

TEST_CASE("A dimensioned sheet: DXF on the DIMENSION layer, exploded, matching the golden", "[drawing][annotations]")
{
    Fixture f;
    addDimensions(f);
    addOtherKinds(f);

    const SheetGraphics g = f.sheetNow();
    for (const PlacedAnnotation& p : g.annotations) {
        INFO(p.reason);
        CHECK(p.status == AnnotationStatus::Ok);
    }
    CHECK(textsOf(g, 40) == std::vector<std::string>{"BREAK SHARP EDGES", "DEBURR"});
    CHECK(textsOf(g, 47) == std::vector<std::string>{"30.1", "29.95"});
    // Exploded is the default (DxfOptions{}): the same bytes as asking for it.
    const std::string dxf = sheetDxf(g, UnitSystem::Metric);
    CHECK(sheetDxf(g, UnitSystem::Metric, DxfOptions{DxfDimensionForm::Exploded}) == dxf);
    CHECK(dxf.find("\nDIMENSION\n") != std::string::npos);
    CHECK(dxf.find("%%c10") != std::string::npos);
    CHECK(dxf.find("30%%d") != std::string::npos);
    CHECK(dxf.find("  0\nDIMENSION\n") == std::string::npos); // exploded: lines, solids and text only
    CHECK(sheetDxf(f.sheetNow(), UnitSystem::Metric) == dxf);
    if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
        std::filesystem::create_directories(dir);
        std::ofstream(std::filesystem::path(dir) / "block_dims_a3.dxf", std::ios::binary) << dxf;
    }
    const std::string golden = readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / "block_dims_a3.dxf");
    INFO("golden tests/golden/drawing/block_dims_a3.dxf (tools/update_golden.py --suite drawing)");
    CHECK(golden == dxf);
}

TEST_CASE("A dimensioned sheet as DXF DIMENSION entities, read back by RayCAD's DXF reader, matching the golden",
          "[drawing][annotations][dxf]")
{
    // The same sheet as the exploded golden, at 2:1 (so every length has its DIMLFAC), with more kinds: an aligned
    // dimension of the chamfer, a diameter of the hole seen edge on (a rotated DIMENSION writing its "Ø"), prefix and
    // suffix, a symmetric tolerance, a fit class, a value of the dimension's own decimals and a text override.
    Fixture f;
    f.d.sheets[0].scale = {2, 1};
    f.m.run("drawing.set", api::drawing::setCommand(f.d, "Scale").argsJson);
    {
        JobContext ctx;
        auto s = api::drawing::makeSheet(*f.m.state, *f.m.built, f.d.id, 0, ctx, f.cache.get());
        REQUIRE(s);
        f.plain = *s;
    }
    addDimensions(f);
    addOtherKinds(f);
    const kernel::Shape& s = f.m.shape();
    const double h = 20;
    Annotation aligned = f.make(50, AnnotationKind::Linear, f.top(),
                                {refTo(f.m, lineEdge(s, {40, 20, h}, {kChamferX, 30, h}))}, {40, 32});
    aligned.dir = LinearDir::Aligned;
    f.add(aligned);
    Annotation edgeOn =
        f.make(51, AnnotationKind::Diameter, f.front(), {refTo(f.m, circleEdge(s, {15, 12, h}, 5))}, {15, h + 12});
    f.add(edgeOn);
    Annotation typ = f.make(52, AnnotationKind::Linear, f.front(),
                            {refTo(f.m, vertexAt(s, {0, 0, h})), refTo(f.m, vertexAt(s, {40, 0, h}))}, {20, h + 20});
    typ.prefix = "2X";
    typ.suffix = "TYP";
    typ.tolerance = {Tolerance::Kind::Symmetric, 0.05, 0, {}};
    f.add(typ);
    Annotation fit =
        f.make(53, AnnotationKind::Diameter, f.top(), {refTo(f.m, circleEdge(s, {15, 12, h}, 5))}, {-12, 20});
    fit.tolerance = {Tolerance::Kind::Fit, 0, 0, "H7"};
    fit.decimals = 3;
    f.add(fit);
    Annotation ref =
        f.make(54, AnnotationKind::Linear, f.front(), {refTo(f.m, lineEdge(s, {40, 0, 0}, {40, 0, h}))}, {50, h / 2});
    ref.dir = LinearDir::Vertical;
    ref.text = "(<>)";
    f.add(ref);

    const SheetGraphics g = f.sheetNow();
    for (const PlacedAnnotation& p : g.annotations) {
        INFO(p.reason);
        CHECK(p.status == AnnotationStatus::Ok);
    }
    const DxfOptions entities{DxfDimensionForm::Entities};
    const std::string dxf = sheetDxf(g, UnitSystem::Metric, entities);
    CHECK(sheetDxf(f.sheetNow(), UnitSystem::Metric, entities) == dxf); // deterministic
    // Read back: every dimension, its measurement from its definition points, its block, the handles and the style.
    const std::size_t n = drawtest::checkDimensionDxf(dxf, g, UnitSystem::Metric);
    // 1, 2: linear; 3 diameter; 4 radius; 5 angle; 7: two (baseline); 8: two ordinates; 46: two (chain); 47 limits;
    // 48: two ordinates; 49 deviation; 50 to 54 one each.
    CHECK(n == 2 + 1 + 1 + 1 + 2 + 2 + 2 + 1 + 2 + 1 + 5);
    auto read = sketch::readDxfContents(dxf);
    REQUIRE(read);
    std::map<int, int> types;
    std::set<std::string> texts;
    for (const sketch::DxfDimensionEntity& d : read->dimensions) {
        ++types[d.type()];
        texts.insert(d.text);
    }
    CHECK(types[0] > 0);  // rotated
    CHECK(types[1] == 1); // aligned: the chamfer
    CHECK(types[2] == 1); // angular
    CHECK(types[3] == 2); // diameter (the edge-on one is rotated)
    CHECK(types[4] == 1); // radius
    CHECK(types[6] == 4); // ordinate
    CHECK(texts.count("2X <> TYP") == 1);
    CHECK(texts.count("<> H7") == 1);
    CHECK(texts.count("(<>)") == 1);
    CHECK(texts.count("%%c<>") == 1); // the diameter seen edge on, a rotated dimension: its symbol written
    // The exploded form of the same sheet (the default) has no DIMENSION entity and no anonymous block.
    const std::string exploded = sheetDxf(g, UnitSystem::Metric);
    CHECK(exploded.find("  0\nDIMENSION\n") == std::string::npos);
    CHECK(exploded.find("*D1") == std::string::npos);
    if (const char* dir = std::getenv("RAYCAD_GOLDEN_PRODUCED")) {
        std::filesystem::create_directories(dir);
        std::ofstream(std::filesystem::path(dir) / "block_dims_a3_dimension.dxf", std::ios::binary) << dxf;
    }
    const std::string golden = readFile(std::filesystem::path(RAY_GOLDEN_DRAWING_DIR) / "block_dims_a3_dimension.dxf");
    INFO("golden tests/golden/drawing/block_dims_a3_dimension.dxf (tools/update_golden.py --suite drawing)");
    CHECK(golden == dxf);
}

TEST_CASE("Picking projected geometry makes references and suggests the dimension", "[drawing][annotations]")
{
    Fixture f;
    api::drawing::ViewCache::Lookup look =
        f.cache->lookup(api::drawing::sheetInputs(*f.m.state, *f.m.built, f.m.state->drawings->drawings[0], 0));
    REQUIRE(look.missing.empty());
    const Drawing& d = f.m.state->drawings->drawings[0];

    // The front view's lower left corner: a vertex first.
    const Vec2 corner = f.sheetAt(f.front(), {0, 0});
    auto picks = api::drawing::pickGeometry(*f.m.state, *f.m.built, d, 0, f.plain, look.state,
                                            {corner.x + 0.2, corner.y + 0.1}, 1.0);
    REQUIRE_FALSE(picks.empty());
    CHECK(picks[0].shape == api::drawing::PickCandidate::Shape::Point);
    CHECK(picks[0].sub.kind == kernel::SubKind::Vertex);
    CHECK(picks[0].at.x == Approx(corner.x).margin(1e-9));
    auto ref = api::drawing::makeReference(*f.m.built, picks[0]);
    REQUIRE(ref);
    REQUIRE(ref->topo);
    CHECK(ref->topo->kind == kernel::SubKind::Vertex);

    // The hole's circle in the top view: the whole edge and its centre.
    const Vec2 rim = f.sheetAt(f.top(), {20, 12});
    picks = api::drawing::pickGeometry(*f.m.state, *f.m.built, d, 0, f.plain, look.state, rim, 0.5, f.top());
    bool circle = false;
    for (const auto& p : picks) {
        circle = circle || (p.shape == api::drawing::PickCandidate::Shape::Circle && p.distance < 1e-6);
    }
    CHECK(circle);
    const Vec2 centre = f.sheetAt(f.top(), {15, 12});
    auto atCentre = api::drawing::pickGeometry(*f.m.state, *f.m.built, d, 0, f.plain, look.state, centre, 0.5, f.top());
    REQUIRE_FALSE(atCentre.empty());
    CHECK(atCentre[0].point == RefPoint::Centre);

    // Suggestions: a circle gives a diameter; two corners a distance by where the text goes; two crossing lines an
    // angle.
    std::vector<api::drawing::PickCandidate> one;
    for (const auto& p : picks) {
        if (p.shape == api::drawing::PickCandidate::Shape::Circle) {
            one.push_back(p);
            break;
        }
    }
    REQUIRE(one.size() == 1);
    CHECK(api::drawing::suggestDimension(one, rim)->kind == AnnotationKind::Diameter);
    api::drawing::PickCandidate a, b;
    a.shape = b.shape = api::drawing::PickCandidate::Shape::Point;
    a.at = {100, 100};
    b.at = {140, 120};
    CHECK(api::drawing::suggestDimension({a, b}, {120, 140})->dir == LinearDir::Horizontal);
    CHECK(api::drawing::suggestDimension({a, b}, {160, 110})->dir == LinearDir::Vertical);
    CHECK(api::drawing::suggestDimension({a, b}, {170, 150})->dir == LinearDir::Aligned);
    a.shape = b.shape = api::drawing::PickCandidate::Shape::Line;
    a.a = {0, 0};
    a.b = {10, 0};
    b.a = {0, 0};
    b.b = {10, 10};
    CHECK(api::drawing::suggestDimension({a, b}, {5, 2})->kind == AnnotationKind::Angular);
    CHECK_FALSE(api::drawing::suggestDimension({}, {0, 0}));

    // A reference from a pick measures what was picked.
    auto edge = api::drawing::pickGeometry(*f.m.state, *f.m.built, d, 0, f.plain, look.state,
                                           f.sheetAt(f.front(), {20, 0}), 0.3, f.front());
    const api::drawing::PickCandidate* bottom = nullptr;
    for (const auto& p : edge) {
        if (p.shape == api::drawing::PickCandidate::Shape::Line) {
            bottom = &p;
            break;
        }
    }
    REQUIRE(bottom != nullptr);
    auto bottomRef = api::drawing::makeReference(*f.m.built, *bottom);
    REQUIRE(bottomRef);
    f.add(f.make(20, AnnotationKind::Linear, f.front(), {*bottomRef}, {20, -10}));
    CHECK(of(f.resolve(), 20).values[0] == Approx(40).margin(1e-9));
}

TEST_CASE("The annotation commands are undoable steps; removing a view takes its annotations", "[drawing][annotations]")
{
    Fixture f;
    ray::test::TestDispatcher ui;
    auto document = doc::makeDocument(ui, nullptr, f.m.state);
    REQUIRE(document);
    const Hash256 start = document->state()->stateHash();
    const Annotation a =
        f.make(1, AnnotationKind::Linear, f.front(),
               {refTo(f.m, vertexAt(f.m.shape(), {0, 0, 0})), refTo(f.m, vertexAt(f.m.shape(), {40, 0, 0}))}, {20, -8});
    REQUIRE(document->execute(api::drawing::annotationAddCommand(f.d.id, f.d.sheets[0].id, a)));
    CHECK(document->state()->drawings->drawings[0].sheets[0].annotations.size() == 1);
    // The same id twice, or a view of another sheet, is refused.
    CHECK_FALSE(document->execute(api::drawing::annotationAddCommand(f.d.id, f.d.sheets[0].id, a)));
    Annotation elsewhere = a;
    elsewhere.id = AnnotationId{uuidOf('c', 2)};
    elsewhere.view = ViewId{uuidOf('9', 9)};
    CHECK_FALSE(document->execute(api::drawing::annotationAddCommand(f.d.id, f.d.sheets[0].id, elsewhere)));
    // A diameter needs one edge.
    Annotation bad = a;
    bad.id = AnnotationId{uuidOf('c', 3)};
    bad.kind = AnnotationKind::Diameter;
    CHECK_FALSE(document->execute(api::drawing::annotationAddCommand(f.d.id, f.d.sheets[0].id, bad)));

    REQUIRE(document->execute(api::drawing::annotationMoveCommand(f.d.id, a.id, {12, -34})));
    CHECK(document->state()->drawings->drawings[0].sheets[0].annotations[0].textPos.y == Approx(-34));
    Annotation edited = document->state()->drawings->drawings[0].sheets[0].annotations[0];
    edited.tolerance = {Tolerance::Kind::Symmetric, 0.1, -0.1, {}};
    REQUIRE(document->execute(api::drawing::annotationEditCommand(f.d.id, edited)));
    CHECK(document->state()->drawings->drawings[0].sheets[0].annotations[0].tolerance.kind ==
          Tolerance::Kind::Symmetric);
    REQUIRE(document->undo());
    CHECK(document->state()->drawings->drawings[0].sheets[0].annotations[0].tolerance.kind == Tolerance::Kind::None);
    REQUIRE(document->redo());
    REQUIRE(document->execute(api::drawing::annotationRemoveCommand(f.d.id, {a.id})));
    CHECK(document->state()->drawings->drawings[0].sheets[0].annotations.empty());
    REQUIRE(document->undo());
    CHECK(document->state()->drawings->drawings[0].sheets[0].annotations.size() == 1);

    // Removing the front view removes the dimension on it.
    const std::string remove =
        R"({"drawing":")" + f.d.id.value.toString() + R"(","view":")" + f.front().value.toString() + R"("})";
    REQUIRE(document->execute(doc::Command{"drawing.view.remove", remove, "Delete View"}));
    CHECK(document->state()->drawings->drawings[0].sheets[0].annotations.empty());
    while (document->undo()) {
    }
    CHECK(document->state()->stateHash() == start);
}

TEST_CASE("Every annotation kind and the dimension style round-trip through JSON", "[drawing][annotations][storage]")
{
    Model m;
    const kernel::Shape& s = m.shape();
    const GeomRef v0 = refTo(m, vertexAt(s, {0, 0, 0}));
    const GeomRef v1 = refTo(m, vertexAt(s, {40, 0, 0}));
    const GeomRef edge = refTo(m, lineEdge(s, {0, 0, 0}, {40, 0, 0}));
    const GeomRef edge2 = refTo(m, lineEdge(s, {40, 0, 0}, {40, 20, 0}));
    const GeomRef hole = refTo(m, circleEdge(s, {15, 12, 20}, 5));
    GeomRef free;
    free.free = {12.5, -3};

    Drawing d;
    d.id = DrawingId{uuidOf('d', 1)};
    d.name = "All kinds";
    Sheet sheet;
    sheet.id = SheetId{uuidOf('d', 2)};
    sheet.name = "Sheet 1";
    View view;
    view.id = ViewId{uuidOf('d', 3)};
    view.name = "Front";
    sheet.views.push_back(view);
    int n = 0;
    auto add = [&](AnnotationKind kind, std::vector<GeomRef> refs, const std::function<void(Annotation&)>& more) {
        Annotation a;
        a.id = AnnotationId{uuidOf('c', static_cast<std::uint64_t>(++n))};
        a.view = view.id;
        a.kind = kind;
        a.refs = std::move(refs);
        a.textPos = {1.5 * n, -2.25 * n};
        if (more) {
            more(a);
        }
        sheet.annotations.push_back(std::move(a));
    };
    add(AnnotationKind::Linear, {v0, v1}, [](Annotation& a) {
        a.tolerance = {Tolerance::Kind::Deviation, 0.1, -0.2, {}};
        a.prefix = "2X ";
        a.suffix = " TYP";
    });
    add(AnnotationKind::Linear, {edge}, [](Annotation& a) { a.dir = LinearDir::Aligned; });
    add(AnnotationKind::Linear, {v0, v1, edge2}, [](Annotation& a) {
        a.arrangement = Arrangement::Chain;
        a.tolerance = {Tolerance::Kind::Limits, 0.05, -0.02, {}};
    });
    add(AnnotationKind::Diameter, {hole}, [](Annotation& a) { a.tolerance = {Tolerance::Kind::Fit, 0, 0, "H7"}; });
    add(AnnotationKind::Radius, {hole}, [](Annotation& a) { a.text = "<> MAX"; });
    add(AnnotationKind::Angular, {edge, edge2},
        [](Annotation& a) { a.tolerance = {Tolerance::Kind::Symmetric, 0.01, 0, {}}; });
    add(AnnotationKind::Ordinate, {v0, v1, hole}, [](Annotation& a) { a.dir = LinearDir::Vertical; });
    add(AnnotationKind::HoleCallout, {hole}, nullptr);
    add(AnnotationKind::Note, {edge, free}, [](Annotation& a) { a.text = "BREAK SHARP EDGES\nDEBURR"; });
    add(AnnotationKind::SurfaceFinish, {edge}, [](Annotation& a) {
        a.roughness = 1.6;
        a.process = FinishProcess::RemovalRequired;
    });
    add(AnnotationKind::Datum, {edge}, [](Annotation& a) { a.label = "A"; });
    add(AnnotationKind::FeatureControl, {hole}, [](Annotation& a) {
        a.characteristic = Gdt::Position;
        a.tolValue = 0.05;
        a.diameterZone = true;
        a.modifier = MaterialModifier::Mmc;
        a.datums = {"A", "B", "C(M)"};
        a.extraJson = R"({"future":true})";
    });
    add(AnnotationKind::CentreMark, {hole}, nullptr);
    add(AnnotationKind::CentreLine, {edge, refTo(m, lineEdge(s, {0, 30, 0}, {kChamferX, 30, 0}))}, nullptr);
    add(AnnotationKind::SurfaceFinish, {}, [](Annotation& a) { a.process = FinishProcess::RemovalProhibited; });
    d.sheets.push_back(sheet);
    d.style = defaultDimStyle(DimStandard::Asme, UnitSystem::Inch);
    d.style.arrow = ArrowStyle::Open;
    d.style.extraJson = R"({"later":1})";

    const std::string text = doc::drawingToJson(d);
    auto back = doc::drawingFromJson(text);
    if (!back) {
        FAIL(back.error().message);
    }
    CHECK(doc::drawingToJson(*back) == text);
    REQUIRE(back->sheets[0].annotations.size() == sheet.annotations.size());
    CHECK(back->style == d.style);
    for (std::size_t i = 0; i < sheet.annotations.size(); ++i) {
        const Annotation &a = sheet.annotations[i], &b = back->sheets[0].annotations[i];
        INFO("annotation " << i + 1);
        CHECK(b.kind == a.kind);
        CHECK(b.textPos.x == a.textPos.x);
        CHECK(b.tolerance == a.tolerance);
        CHECK(b.text == a.text);
        CHECK(b.datums == a.datums);
        REQUIRE(b.refs.size() == a.refs.size());
        for (std::size_t k = 0; k < a.refs.size(); ++k) {
            CHECK(b.refs[k].point == a.refs[k].point);
            CHECK(b.refs[k].topo.has_value() == a.refs[k].topo.has_value());
            if (a.refs[k].topo) {
                CHECK(naming::toJson(*b.refs[k].topo) == naming::toJson(*a.refs[k].topo));
            }
        }
    }
    CHECK(text.find("\"future\":true") != std::string::npos);
    CHECK(text.find("\"later\":1") != std::string::npos);

    // A drawing without annotations or a style of its own writes neither (documents of the first slice hash the same).
    Drawing plain = d;
    plain.sheets[0].annotations.clear();
    plain.style = DimStyle{};
    const std::string plainText = doc::drawingToJson(plain);
    CHECK(plainText.find("annotations") == std::string::npos);
    CHECK(plainText.find("dimStyle") == std::string::npos);
    // ... and a first-slice drawing still reads.
    CHECK(doc::drawingFromJson(plainText));

    // Bad annotations are refused with a reason.
    Drawing wrong = d;
    wrong.sheets[0].annotations[0].view = ViewId{uuidOf('9', 1)};
    auto refused = doc::drawingFromJson(doc::drawingToJson(wrong));
    REQUIRE_FALSE(refused);
    CHECK(refused.error().message.find("view") != std::string::npos);
    Drawing noLetter = d;
    noLetter.sheets[0].annotations[10].label.clear();
    CHECK_FALSE(doc::drawingFromJson(doc::drawingToJson(noLetter)));
}

TEST_CASE("A hole callout counts every hole of its feature and reads its counterbore", "[drawing][annotations]")
{
    Fixture f;
    // Two counterbored holes from one hole feature.
    f.m.addFeature("sketch", 7,
                   R"({"plane":{"datum":")" + uuidText('f', 4) + R"("},"sketch":{"schema":1,"entities":[)" +
                       Model::point(1, 32, 5) + "," + Model::point(2, 6, 24) + R"(],"constraints":[]}})");
    f.m.addFeature("hole", 8,
                   R"({"counterbore":{"depth":2,"diameter":7},"diameter":4,"end":"through","kind":"counterbore",)"
                   R"("sketch":")" +
                       uuidText('f', 7) + R"(","target":")" + uuidText('b', 1) + R"("})");
    f.m.build();
    const kernel::SubId rim = circleEdge(f.m.shape(), {32, 5, 20}, 3.5);
    f.add(f.make(50, AnnotationKind::HoleCallout, f.top(), {refTo(f.m, rim)}, {50, -5}));
    const ResolvedAnnotations r = f.resolve();
    INFO(of(r, 50).reason);
    REQUIRE(of(r, 50).status == AnnotationStatus::Ok);
    REQUIRE(of(r, 50).hole);
    CHECK(of(r, 50).hole->count == 2);
    CHECK(of(r, 50).text == std::vector<std::string>{"2x Ø4 THRU", "⌴ Ø7 ↧2"});
    // The counterbore and depth signs are drawn as lines, the text around them as text.
    const SheetGraphics g = f.sheetNow();
    CHECK(textsOf(g, 50) == std::vector<std::string>{"2x Ø4 THRU", " Ø7 ", "2"});
}

TEST_CASE("Values, tolerances and hole callouts are written per ISO and ASME", "[drawing][annotations][format]")
{
    const DimStyle iso;
    const DimStyle asmeInch = defaultDimStyle(DimStandard::Asme, UnitSystem::Inch);
    const DimStyle asmeMm = defaultDimStyle(DimStandard::Asme, UnitSystem::Metric);
    CHECK(formatLength(12.7, iso, UnitSystem::Metric) == "12.7");
    CHECK(formatLength(0.5, iso, UnitSystem::Metric) == "0.5");
    CHECK(formatLength(40, iso, UnitSystem::Metric) == "40");
    CHECK(formatLength(12.7, asmeInch, UnitSystem::Inch) == ".500");
    CHECK(formatLength(25.4, asmeInch, UnitSystem::Inch) == "1.000");
    CHECK(formatLength(12.7, iso, UnitSystem::Inch) == "0.5");
    CHECK(formatLength(0.5, asmeMm, UnitSystem::Metric) == "0.5");
    CHECK(formatLength(-0.001, iso, UnitSystem::Metric) == "0");
    CHECK(formatNumber(-0.25, 3, false, true) == "-.250");
    CHECK(formatAngle(kPi / 6, iso) == "30°");
    CHECK(formatAngle(kPi / 8, iso) == "22.5°");

    Annotation a;
    a.kind = AnnotationKind::Linear;
    a.tolerance = {Tolerance::Kind::Symmetric, 0.1, 0, {}};
    CHECK(valueText(a, 40, false, iso, UnitSystem::Metric).plain() == "40 ±0.1");
    a.tolerance = {Tolerance::Kind::Symmetric, 0.127, 0, {}};
    CHECK(valueText(a, 25.4, false, asmeInch, UnitSystem::Inch).plain() == "1.000 ±.005");
    a.tolerance = {Tolerance::Kind::Deviation, 0.1, -0.2, {}};
    const ValueText dev = valueText(a, 10, false, iso, UnitSystem::Metric);
    CHECK(dev.text == "10");
    CHECK(dev.upper == "+0.1");
    CHECK(dev.lower == "-0.2");
    a.tolerance = {Tolerance::Kind::Deviation, 0, -0.2, {}};
    CHECK(valueText(a, 10, false, iso, UnitSystem::Metric).upper == "0");
    a.tolerance = {Tolerance::Kind::Limits, 0.1, -0.1, {}};
    CHECK(valueText(a, 10, false, iso, UnitSystem::Metric).plain() == "10.1/9.9");
    a.tolerance = {Tolerance::Kind::Limits, 0.0254, -0.0254, {}};
    CHECK(valueText(a, 12.7, false, asmeInch, UnitSystem::Inch).plain() == ".501/.499");
    a.kind = AnnotationKind::Diameter;
    a.tolerance = {Tolerance::Kind::Fit, 0, 0, "H7"};
    CHECK(valueText(a, 10, false, iso, UnitSystem::Metric).plain() == "Ø10 H7");
    CHECK(valueText(a, std::nullopt, false, iso, UnitSystem::Metric).plain() == "Ø?");
    a.kind = AnnotationKind::Radius;
    a.tolerance = {};
    a.text = "<> MAX";
    CHECK(valueText(a, 5, false, iso, UnitSystem::Metric).plain() == "R5 MAX");

    HoleSpec h;
    h.diameter = 6.6;
    h.through = true;
    h.count = 4;
    CHECK(holeCalloutLines(h, iso, UnitSystem::Metric) == std::vector<std::string>{"4x Ø6.6 THRU"});
    CHECK(holeCalloutLines(h, asmeMm, UnitSystem::Metric) == std::vector<std::string>{"4X Ø6.6 THRU"});
    h.count = 1;
    h.through = false;
    h.depth = 12;
    CHECK(holeCalloutLines(h, iso, UnitSystem::Metric) == std::vector<std::string>{"Ø6.6 ↧12"});
    h.kind = HoleSpec::Kind::Counterbore;
    h.through = true;
    h.counterboreDiameter = 11;
    h.counterboreDepth = 6.4;
    CHECK(holeCalloutLines(h, iso, UnitSystem::Metric) == std::vector<std::string>{"Ø6.6 THRU", "⌴ Ø11 ↧6.4"});
    h.kind = HoleSpec::Kind::Countersink;
    h.countersinkDiameter = 12;
    h.countersinkAngle = kPi / 2;
    CHECK(holeCalloutLines(h, iso, UnitSystem::Metric) == std::vector<std::string>{"Ø6.6 THRU", "⌵ Ø12 X 90°"});
    HoleSpec t;
    t.kind = HoleSpec::Kind::Tapped;
    t.diameter = 6.8;
    t.depth = 19;
    t.thread = "M8x1.25";
    t.threadClass = "6H";
    t.threadDepth = 16;
    CHECK(holeCalloutLines(t, iso, UnitSystem::Metric) == std::vector<std::string>{"M8x1.25 - 6H ↧16", "Ø6.8 ↧19"});
    t.thread = "1/4-20 UNC";
    t.threadClass = "2B";
    t.inchThread = true;
    t.diameter = 0.201 * 25.4;
    t.depth = 0.75 * 25.4;
    t.threadDepth = 0.5 * 25.4;
    t.count = 2;
    CHECK(holeCalloutLines(t, asmeInch, UnitSystem::Inch) ==
          std::vector<std::string>{"2X 1/4-20 UNC-2B ↧.500", "Ø.201 ↧.750"});
}

TEST_CASE("Every dimension style option changes the drawn sheet", "[drawing][annotations][style]")
{
    Fixture f;
    addDimensions(f);
    Annotation dev = f.make(
        30, AnnotationKind::Linear, f.front(),
        {refTo(f.m, vertexAt(f.m.shape(), {0, 0, 0})), refTo(f.m, vertexAt(f.m.shape(), {40, 0, 0}))}, {20, -20});
    dev.tolerance = {Tolerance::Kind::Deviation, 0.1, -0.2, {}};
    f.add(dev);
    // The top edge, 40 - 10 sqrt 3 long (decimals show), and the chamfer's angle to +-0.25 degrees.
    f.add(f.make(31, AnnotationKind::Linear, f.top(),
                 {refTo(f.m, lineEdge(f.m.shape(), {kChamferX, 30, 20}, {0, 30, 20}))}, {10, 40}));
    Annotation angle = f.make(32, AnnotationKind::Angular, f.top(),
                              {refTo(f.m, lineEdge(f.m.shape(), {kChamferX, 30, 20}, {0, 30, 20})),
                               refTo(f.m, lineEdge(f.m.shape(), {40, 20, 20}, {kChamferX, 30, 20}))},
                              {kChamferX + 24, 27});
    angle.tolerance = {Tolerance::Kind::Symmetric, 0.25 * kPi / 180, 0, {}};
    f.add(angle);
    CHECK(of(f.resolve(), 31).text == std::vector<std::string>{"22.68"});
    const SheetGraphics base = f.sheetNow();
    const DxfOptions entities{DxfDimensionForm::Entities}; // the DIMSTYLE too
    const std::string baseDxf = sheetDxf(base, UnitSystem::Metric, entities);
    const std::vector<std::pair<const char*, std::function<void(DimStyle&)>>> changes = {
        {"standard", [](DimStyle& s) { s.standard = DimStandard::Asme; }},
        {"decimals", [](DimStyle& s) { s.decimals = 4; }},
        {"angleDecimals", [](DimStyle& s) { s.angleDecimals = 0; }},
        {"textHeight", [](DimStyle& s) { s.textHeight = 5; }},
        {"arrowLength", [](DimStyle& s) { s.arrowLength = 4; }},
        {"arrow", [](DimStyle& s) { s.arrow = ArrowStyle::Oblique; }},
        {"extensionGap", [](DimStyle& s) { s.extensionGap = 2; }},
        {"extensionOvershoot", [](DimStyle& s) { s.extensionOvershoot = 3; }},
        {"placement", [](DimStyle& s) { s.placement = TextPlacement::InLine; }},
        {"unidirectional", [](DimStyle& s) { s.unidirectional = true; }},
        {"baselineSpacing", [](DimStyle& s) { s.baselineSpacing = 10; }},
    };
    for (const auto& [name, change] : changes) {
        INFO(name);
        Drawing styled = f.m.state->drawings->drawings[0];
        change(styled.style);
        auto st = std::make_shared<doc::DocState>(*f.m.state);
        auto set = std::make_shared<DrawingSet>();
        set->drawings.push_back(styled);
        st->drawings = set;
        JobContext ctx;
        auto g = api::drawing::makeSheet(*st, *f.m.built, styled.id, 0, ctx, f.cache.get());
        REQUIRE(g);
        CHECK(sheetDxf(*g, UnitSystem::Metric, entities) != baseDxf);
    }
    // ASME in inches: the 40 mm width is 1.575.
    Drawing inch = f.m.state->drawings->drawings[0];
    inch.units = UnitSystem::Inch;
    inch.style = defaultDimStyle(DimStandard::Asme, UnitSystem::Inch);
    auto r = api::drawing::resolveAnnotations(*f.m.state, *f.m.built, inch, 0);
    REQUIRE(r);
    CHECK(of(*r, 1).text == std::vector<std::string>{"1.575"});
    CHECK(of(*r, 3).text == std::vector<std::string>{"Ø.394"});
}
