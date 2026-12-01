// A drawing sheet's DXF with DIMENSION entities (ray_drawing/output.h sheetDxf) read back with RayCAD's own DXF reader
// (ray_sketch/dxf_reader.h readDxfContents) and checked against what the sheet drew (SheetGraphics: each annotation's
// PlacedAnnotation::dimensions and the prims that draw them):
//   - every dimension is there, in order, with the right DXF type (and the ordinate's x flag), its own block (flag 32)
//     and the text-moved flag (128), on the DIMENSION layer, owned by model space, in the drawing's style;
//   - its definition points give the measurement written (group 42) within 1e-9 relative, by the DXF reference's rule
//     for its type (times DIMLFAC), and the measurement is the value the drawing measured (in the file's units);
//   - its text override is the one the drawing wrote, and its style overrides (DIMLFAC, decimals, tolerances) are
//   there;
//   - its anonymous block exists, has a BLOCK_RECORD of the same name whose handle owns the block and every entity in
//     it, and holds one entity per prim the sheet draws for the dimension;
//   - every handle in the file is unique and every owner is a handle of the file;
//   - the DIMSTYLE has the drawing style's values and is the header's $DIMSTYLE.
#pragma once

#include <ray_drawing/output.h>
#include <ray_drawing/sheet.h>
#include <ray_sketch/dxf_reader.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ray::drawtest {

inline bool sameValue(double a, double b, double rel = 1e-9)
{
    return std::abs(a - b) <= rel * std::max({std::abs(a), std::abs(b), 1e-3});
}

inline double numberOf(const std::map<int, std::string>& values, int code)
{
    const auto it = values.find(code);
    REQUIRE(it != values.end());
    return std::stod(it->second);
}

// What a DIMENSION's definition points measure, by the public DXF reference's rule for its type: a length times
// `lengthFactor` (DIMLFAC), an angle in radians. nullopt when a point it needs is missing.
inline std::optional<double> measuredByPoints(const sketch::DxfDimensionEntity& d, double lengthFactor)
{
    const auto sub = [](Vec2 a, Vec2 b) {
        return Vec2{a.x - b.x, a.y - b.y};
    };
    const auto cross = [](Vec2 a, Vec2 b) {
        return a.x * b.y - a.y * b.x;
    };
    switch (d.type()) {
    case 0: {
        if (!d.p13 || !d.p14) {
            return std::nullopt;
        }
        const double r = d.rotationDeg * std::numbers::pi / 180;
        const Vec2 v = sub(*d.p14, *d.p13);
        return std::abs(v.x * std::cos(r) + v.y * std::sin(r)) * lengthFactor;
    }
    case 1:
        if (!d.p13 || !d.p14) {
            return std::nullopt;
        }
        return std::hypot(d.p14->x - d.p13->x, d.p14->y - d.p13->y) * lengthFactor;
    case 2: {
        // Line 1 from 13 to 14, line 2 from 15 to 10: the angle between them in the sector that holds 16.
        if (!d.p13 || !d.p14 || !d.p15 || !d.p10 || !d.p16) {
            return std::nullopt;
        }
        const Vec2 d1 = sub(*d.p14, *d.p13), d2 = sub(*d.p10, *d.p15);
        const double c = cross(d1, d2);
        if (std::abs(c) < 1e-15) {
            return std::nullopt;
        }
        const double t = cross(sub(*d.p15, *d.p13), d2) / c;
        const Vec2 V{d.p13->x + t * d1.x, d.p13->y + t * d1.y};
        const Vec2 w = sub(*d.p16, V);
        for (const double s1 : {1.0, -1.0}) {
            for (const double s2 : {1.0, -1.0}) {
                const Vec2 r1{s1 * d1.x, s1 * d1.y}, r2{s2 * d2.x, s2 * d2.y};
                const double turn = cross(r1, r2);
                if (cross(r1, w) * turn > 0 && cross(w, r2) * turn > 0) {
                    return std::acos(std::clamp(
                        (r1.x * r2.x + r1.y * r2.y) / (std::hypot(r1.x, r1.y) * std::hypot(r2.x, r2.y)), -1.0, 1.0));
                }
            }
        }
        return std::nullopt;
    }
    case 3:
    case 4:
        if (!d.p10 || !d.p15) {
            return std::nullopt;
        }
        return std::hypot(d.p15->x - d.p10->x, d.p15->y - d.p10->y) * lengthFactor;
    case 6:
        if (!d.p10 || !d.p13) {
            return std::nullopt;
        }
        return (d.ordinateX() ? d.p13->x - d.p10->x : d.p13->y - d.p10->y) * lengthFactor;
    default:
        return std::nullopt;
    }
}

// The checks above. Returns how many DIMENSION entities were checked.
inline std::size_t checkDimensionDxf(const std::string& dxf, const drawing::SheetGraphics& g, UnitSystem units)
{
    using drawing::DimEntity;
    auto read = sketch::readDxfContents(dxf);
    REQUIRE(read);
    const sketch::DxfContents& c = *read;
    const double unit = units == UnitSystem::Inch ? 1 / 25.4 : 1.0;
    const drawing::DimStyle& style = g.style;
    const std::string styleName = drawing::dxfDimStyleName(style);

    // Handles unique; owners resolve.
    std::set<std::string> handles;
    for (const sketch::DxfHandleRecord& h : c.handles) {
        INFO(h.type << " " << h.handle << " in " << h.section);
        CHECK(handles.insert(h.handle).second);
    }
    for (const sketch::DxfHandleRecord& h : c.handles) {
        INFO(h.type << " " << h.handle << " owned by " << h.owner);
        CHECK((h.owner.empty() || h.owner == "0" || handles.count(h.owner) == 1));
    }
    std::map<std::string, std::string> recordOf; // block record name -> handle
    for (const sketch::DxfTableRecord& r : c.blockRecords) {
        recordOf[r.name] = r.handle;
    }
    REQUIRE(recordOf.count("*Model_Space") == 1);
    const std::string modelSpace = recordOf.at("*Model_Space");

    // The style.
    REQUIRE(c.header.count("$DIMSTYLE") == 1);
    CHECK(c.header.at("$DIMSTYLE") == styleName);
    const sketch::DxfTableRecord* st = nullptr;
    for (const sketch::DxfTableRecord& r : c.dimStyles) {
        st = r.name == styleName ? &r : st;
    }
    REQUIRE(st != nullptr);
    CHECK(sameValue(numberOf(st->values, 140), style.textHeight * unit));                          // DIMTXT
    CHECK(sameValue(numberOf(st->values, 41), style.arrowLength * unit));                          // DIMASZ
    CHECK(sameValue(numberOf(st->values, 44), style.extensionOvershoot * unit));                   // DIMEXE
    CHECK(sameValue(numberOf(st->values, 42), style.extensionGap * unit));                         // DIMEXO
    CHECK(sameValue(numberOf(st->values, 43), style.baselineSpacing * unit));                      // DIMDLI
    CHECK(numberOf(st->values, 271) == style.decimals);                                            // DIMDEC
    CHECK(numberOf(st->values, 179) == style.angleDecimals);                                       // DIMADEC
    CHECK(numberOf(st->values, 77) == (style.placement == drawing::TextPlacement::Above ? 1 : 0)); // DIMTAD
    CHECK(numberOf(st->values, 73) == (style.unidirectional ? 1 : 0));                             // DIMTIH
    CHECK(numberOf(st->values, 74) == (style.unidirectional ? 1 : 0));                             // DIMTOH
    CHECK(numberOf(st->values, 277) == 2);                                                         // DIMLUNIT decimal
    const bool inchZeros = style.standard == drawing::DimStandard::Asme && units == UnitSystem::Inch;
    CHECK(numberOf(st->values, 78) == (inchZeros ? 4 : 8)); // DIMZIN
    CHECK(numberOf(st->values, 71) == 0);                   // DIMTOL
    CHECK(numberOf(st->values, 72) == 0);                   // DIMLIM
    CHECK(numberOf(st->values, 144) == 1);                  // DIMLFAC
    const double styleFactor = numberOf(st->values, 144);

    // The dimensions, in the sheet's order.
    std::vector<std::pair<const drawing::PlacedAnnotation*, std::size_t>> expected;
    for (const drawing::PlacedAnnotation& a : g.annotations) {
        for (std::size_t i = 0; i < a.dimensions.size(); ++i) {
            expected.emplace_back(&a, i);
        }
    }
    REQUIRE(c.dimensions.size() == expected.size());
    std::map<std::string, const sketch::DxfBlockContent*> blocks;
    for (const sketch::DxfBlockContent& b : c.blocks) {
        blocks[b.name] = &b;
    }
    std::set<std::string> blockNames;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const sketch::DxfDimensionEntity& d = c.dimensions[i];
        const DimEntity& e = expected[i].first->dimensions[expected[i].second];
        INFO("DIMENSION " << i + 1 << " (" << d.handle << "), type " << d.type() << ", text \"" << d.text << "\"");
        CHECK(d.owner == modelSpace);
        CHECK(d.layer == "DIMENSION");
        CHECK(d.style == styleName);
        CHECK(d.ownBlock());
        CHECK((d.flags & 128) == 128);
        const int type = e.type == DimEntity::Type::Rotated    ? 0
                         : e.type == DimEntity::Type::Aligned  ? 1
                         : e.type == DimEntity::Type::Angular  ? 2
                         : e.type == DimEntity::Type::Diameter ? 3
                         : e.type == DimEntity::Type::Radius   ? 4
                                                               : 6;
        CHECK(d.type() == type);
        if (type == 6) {
            CHECK(d.ordinateX() == e.ordinateX);
        }
        // The measurement: the drawing's value, and what the definition points give.
        REQUIRE(d.measurement);
        const bool angle = type == 2;
        CHECK(sameValue(*d.measurement, angle ? e.value : e.value * unit));
        double factor = styleFactor;
        if (const auto o = d.overrides.find(144); o != d.overrides.end()) {
            factor = std::stod(o->second);
        }
        const std::optional<double> byPoints = measuredByPoints(d, factor);
        REQUIRE(byPoints);
        INFO("measured " << *d.measurement << ", by the definition points " << *byPoints);
        CHECK(sameValue(*byPoints, *d.measurement));
        CHECK(d.p11.has_value());
        // The text override and the style overrides.
        CHECK(d.text == drawing::dxfText(e.text));
        if (!angle && std::abs(e.lengthFactor - 1) > 1e-12) {
            REQUIRE(d.overrides.count(144) == 1);
            CHECK(sameValue(std::stod(d.overrides.at(144)), e.lengthFactor, 1e-12));
        }
        if (e.decimals) {
            CHECK(d.overrides.count(angle ? 179 : 271) == 1);
        }
        using TK = drawing::Tolerance::Kind;
        if (e.tolerance.kind == TK::Symmetric || e.tolerance.kind == TK::Deviation) {
            CHECK((d.overrides.count(71) == 1 && d.overrides.at(71) == "1"));
            REQUIRE(d.overrides.count(47) == 1);
            REQUIRE(d.overrides.count(48) == 1);
            CHECK(sameValue(std::stod(d.overrides.at(47)), std::abs(e.tolerance.upper) * unit));
            CHECK(sameValue(std::stod(d.overrides.at(48)),
                            (e.tolerance.kind == TK::Symmetric ? std::abs(e.tolerance.upper) : -e.tolerance.lower) *
                                unit));
        } else if (e.tolerance.kind == TK::Limits) {
            CHECK((d.overrides.count(72) == 1 && d.overrides.at(72) == "1"));
        }
        // Its block: there, its own, holding what the sheet draws for it.
        CHECK(blockNames.insert(d.block).second);
        CHECK(d.block.rfind("*D", 0) == 0);
        REQUIRE(blocks.count(d.block) == 1);
        const sketch::DxfBlockContent& b = *blocks.at(d.block);
        REQUIRE(recordOf.count(d.block) == 1);
        CHECK(b.owner == recordOf.at(d.block));
        CHECK(b.endOwner == recordOf.at(d.block));
        std::size_t prims = 0;
        for (const drawing::Prim& p : g.prims) {
            if (p.annotation == expected[i].first->id && p.dimension == static_cast<std::int32_t>(expected[i].second) &&
                (p.kind != drawing::Prim::Kind::Fill || p.pts.size() >= 3)) {
                ++prims;
            }
        }
        CHECK(prims > 0);
        CHECK(b.entities.size() == prims);
        for (const sketch::DxfHandleRecord& x : b.entities) {
            CHECK(x.owner == b.owner);
        }
    }
    return c.dimensions.size();
}

} // namespace ray::drawtest
