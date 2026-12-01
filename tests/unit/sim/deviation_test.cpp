// The as-machined against design comparison (gap B8): sim::DeviationField on a box part.
#include <ray/kernel.h>
#include <ray/sim.h>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using Catch::Approx;
using namespace ray;

namespace {
kernel::TriSoup boxSoup()
{
    auto box = kernel::makeBox(Vec3{0, 0, 0}, Vec3{10, 10, 10});
    REQUIRE(box);
    JobContext ctx;
    auto soup = kernel::triangulateExact(*box, 0.01, ctx);
    REQUIRE(soup);
    return *soup;
}
} // namespace

TEST_CASE("the deviation field: stock left outside the part, gouges inside, clamped", "[sim][deviation]")
{
    auto field = sim::DeviationField::make(boxSoup(), 3.0);
    REQUIRE(field);
    const sim::DeviationField& f = **field;
    CHECK(f.at(Vec3{5, 5, 11}) == Approx(1.0).margin(1e-9));                     // 1 mm of stock left on the top
    CHECK(f.at(Vec3{5, 5, 9.5}) == Approx(-0.5).margin(1e-9));                   // a 0.5 mm gouge into the top
    CHECK(f.at(Vec3{-2, 5, 5}) == Approx(2.0).margin(1e-9));                     // beside a wall
    CHECK(f.at(Vec3{5, 5, 20}) == Approx(3.0).margin(1e-9));                     // far: the clamp ("at least")
    CHECK(f.at(Vec3{5, 5, 5}) == Approx(-3.0).margin(1e-9));                     // deep inside: the clamp
    CHECK(f.at(Vec3{10.5, 10.5, 10.5}) == Approx(std::sqrt(0.75)).margin(1e-9)); // off a corner
    const std::vector<double> points{5, 5, 11, 5, 5, 9.8, 5, 5, 10};
    JobContext ctx;
    auto map = f.map(points, ctx);
    REQUIRE(map);
    REQUIRE(map->perVertexMm.size() == 3);
    CHECK(map->maxLeftover == Approx(1.0).margin(1e-6));
    CHECK(map->maxGouge == Approx(0.2).margin(1e-6));
    CHECK(std::abs(map->perVertexMm[2]) < 1e-6); // on the surface
    CHECK_FALSE(sim::DeviationField::make(kernel::TriSoup{}, 1.0));
    CHECK_FALSE(sim::DeviationField::make(boxSoup(), 0.0));
}
