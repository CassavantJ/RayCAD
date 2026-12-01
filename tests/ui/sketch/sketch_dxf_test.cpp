// Feature gap A1: a DXF file read for the sketch mode (api sketch_edit::readDxf), without a window: fresh ids that
// keep the shared end points shared, and the unit the file declares.
#include <ray_api/sketch_edit.h>

#include <catch2/catch_test_macros.hpp>

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>

#include <cmath>
#include <set>
#include <variant>

using namespace ray;

namespace {

std::string writeTemp(const QTemporaryDir& dir, const std::string& name, const std::string& text)
{
    const QString path = QDir(dir.path()).filePath(QString::fromStdString(name));
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(text.data(), static_cast<qint64>(text.size()));
    f.close();
    return path.toStdString();
}

// Two lines meeting at (10, 0), in inches.
const std::string kCorner = "0\nSECTION\n2\nHEADER\n9\n$INSUNITS\n70\n1\n0\nENDSEC\n"
                            "0\nSECTION\n2\nENTITIES\n"
                            "0\nLINE\n8\n0\n10\n0\n20\n0\n11\n10\n21\n0\n"
                            "0\nLINE\n8\n0\n10\n10\n20\n0\n11\n10\n21\n5\n"
                            "0\nENDSEC\n0\nEOF\n";

std::vector<sketch::Line> linesOf(const sketch::Sketch& s)
{
    std::vector<sketch::Line> out;
    for (const sketch::Entity& e : s.entities) {
        if (const auto* l = std::get_if<sketch::Line>(&e.geom))
            out.push_back(*l);
    }
    return out;
}

} // namespace

TEST_CASE("readDxf gives fresh ids that keep shared points shared", "[sketch][dxf]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string path = writeTemp(dir, "corner.dxf", kCorner);

    const auto a = api::sketch_edit::readDxf(path, UnitSystem::Metric, true);
    const auto b = api::sketch_edit::readDxf(path, UnitSystem::Metric, true);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(a->declaredUnits == UnitSystem::Inch);

    const auto la = linesOf(a->sketch);
    REQUIRE(la.size() == 2);
    // The corner is one point used by both lines, and every reference names an entity of the sketch.
    std::set<SketchEntId> ids;
    for (const sketch::Entity& e : a->sketch.entities)
        ids.insert(e.id);
    for (const sketch::Line& l : la) {
        CHECK(ids.count(l.a) == 1);
        CHECK(ids.count(l.b) == 1);
    }
    CHECK((la[0].a == la[1].a || la[0].a == la[1].b || la[0].b == la[1].a || la[0].b == la[1].b));
    // Read twice: no id in common (the same file imported twice into one sketch).
    for (const sketch::Entity& e : b->sketch.entities)
        CHECK(ids.count(e.id) == 0);
    // Inches came in as mm: the second line's far end at 5 in.
    bool found = false;
    for (const sketch::Entity& e : a->sketch.entities) {
        if (const auto* p = std::get_if<sketch::Point>(&e.geom))
            found = found || (std::abs(p->p.y - 127.0) < 1e-9);
    }
    CHECK(found);
}

TEST_CASE("readDxf names a unitless file's assumed unit", "[sketch][dxf]")
{
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const std::string path = writeTemp(
        dir, "plain.dxf", "0\nSECTION\n2\nENTITIES\n0\nCIRCLE\n8\n0\n10\n0\n20\n0\n40\n3\n0\nENDSEC\n0\nEOF\n");
    const auto r = api::sketch_edit::readDxf(path, UnitSystem::Metric, false);
    REQUIRE(r.has_value());
    CHECK_FALSE(r->declaredUnits.has_value());
    CHECK_FALSE(r->warnings.empty());
}
