// DXF export (task T-091). See dxf.h. The file layout (sections, tables, block records, owner handles and subclass
// markers) follows the R2000 part of the public DXF reference.
#include "dxf.h"

#include <ray_sketch/dxf_writer.h>

#include "loops_curves.h"
#include "model.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <numbers>
#include <set>
#include <tuple>

namespace ray::sketch {

using namespace detail;

namespace {

constexpr double kPi = std::numbers::pi;

std::string number(double v)
{
    if (v == 0) {
        v = 0; // no "-0"
    }
    char buf[64];
    const auto [end, ec] = std::to_chars(buf, buf + sizeof(buf), v);
    std::string s(buf, ec == std::errc() ? end : buf);
    if (s.find_first_of(".eEn") == std::string::npos) {
        s += ".0";
    }
    return s;
}

std::string hex(unsigned v)
{
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%X", v);
    return buf;
}

// Degrees in [0, 360) of the direction from c to p; exact at multiples of 90.
double degreesOf(Vec2 c, Vec2 p)
{
    double deg = dmath::atan2(p.y - c.y, p.x - c.x) * 180 / kPi;
    const double quarter = std::round(deg / 90) * 90;
    if (std::fabs(deg - quarter) < 1e-10) {
        deg = quarter;
    }
    if (deg < 0) {
        deg += 360;
    }
    if (deg >= 360) {
        deg -= 360;
    }
    return deg;
}

class Out {
public:
    void pair(int code, std::string_view value)
    {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%3d", code);
        text_ += buf;
        text_ += '\n';
        text_ += value;
        text_ += '\n';
    }
    void num(int code, double v) { pair(code, number(v)); }
    void integer(int code, long long v) { pair(code, std::to_string(v)); }
    std::string& text() { return text_; }
    const std::string& text() const { return text_; }

private:
    std::string text_;
};

// Fixed handles of the tables, blocks and objects; entities are numbered from kFirstEntity.
namespace h {
constexpr unsigned BlockRecordTable = 0x1, LayerTable = 0x2, StyleTable = 0x3, LtypeTable = 0x5, ViewTable = 0x6,
                   UcsTable = 0x7, VportTable = 0x8, AppidTable = 0x9, DimstyleTable = 0xA, RootDict = 0xC,
                   GroupDict = 0xD, PlotStyleDict = 0xE, PlotStyleNormal = 0xF, Layer0 = 0x10, LayerConstruction = 0x11,
                   AppidAcad = 0x12, LtypeByBlock = 0x14, LtypeByLayer = 0x15, LtypeContinuous = 0x16,
                   StyleStandard = 0x17, PaperSpaceRecord = 0x1B, PaperSpaceBlock = 0x1C, PaperSpaceEnd = 0x1D,
                   ModelSpaceRecord = 0x1F, ModelSpaceBlock = 0x20, ModelSpaceEnd = 0x21, DimstyleStandard = 0x27,
                   VportActive = 0x29;
constexpr unsigned kFirstEntity = 0x100;
} // namespace h

struct Bounds {
    bool any = false;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    void add(Vec2 p)
    {
        if (!any) {
            x0 = x1 = p.x;
            y0 = y1 = p.y;
            any = true;
            return;
        }
        x0 = std::min(x0, p.x);
        y0 = std::min(y0, p.y);
        x1 = std::max(x1, p.x);
        y1 = std::max(y1, p.y);
    }
};

// Layer and line type handles beyond the fixed ones: layers added by addLayer, then line types added by addLineType,
// then dimension styles added by addDimStyle.
constexpr unsigned kFirstExtraLayer = 0x40, kFirstExtraLtype = 0x80, kFirstExtraDimStyle = 0xC0;

} // namespace

struct DxfWriter::Impl {
    explicit Impl(double scale) : scale_(scale) {}

    double scale_;
    Out entities_;          // the ENTITIES section's
    Out* cur_ = &entities_; // where entities go: the ENTITIES section, or the anonymous block open
    unsigned owner_ = h::ModelSpaceRecord;
    unsigned next_ = h::kFirstEntity;
    Bounds bounds_;
    bool construction_ = false; // an entity is on CONSTRUCTION, which was not added
    std::vector<DxfLayer> layers_;
    std::vector<DxfLineType> ltypes_;
    std::vector<DxfDimStyle> dimStyles_;
    // The anonymous blocks of dimensions, in order ("*D1", ...): their handles and entities.
    struct AnonBlock {
        std::string name;
        unsigned record = 0, begin = 0, end = 0;
        Out body;
    };
    std::deque<AnonBlock> anon_; // a deque: cur_ points into the one open
    bool open_ = false;          // an anonymous block is open (beginDimension)
    // Raster images: one IMAGEDEF per file (its handle, name, pixels), one reactor per IMAGE (its handle and the
    // image's), and the image dictionary's and raster variables' handles (0 until the first image).
    struct ImageDef {
        std::string file, name;
        int px = 0, py = 0;
        unsigned handle = 0;
        std::vector<unsigned> reactors;
    };
    std::vector<ImageDef> imageDefs_;
    struct Reactor {
        unsigned handle = 0, image = 0;
    };
    std::vector<Reactor> reactors_;
    unsigned imageDict_ = 0, rasterVars_ = 0;

    Out& e() { return *cur_; }
    Vec2 s(Vec2 p) const { return {p.x * scale_, p.y * scale_}; }
    void xy(int code, Vec2 p)
    {
        e().num(code, p.x);
        e().num(code + 10, p.y);
        e().num(code + 20, 0);
        bounds_.add(p);
    }
    unsigned dimStyleHandle(std::size_t i) const { return kFirstExtraDimStyle + static_cast<unsigned>(i); }
    bool added(std::string_view layer) const
    {
        return std::any_of(layers_.begin(), layers_.end(), [&](const DxfLayer& l) { return l.name == layer; });
    }
    void start(const char* type, std::string_view layer)
    {
        if (layer == kDxfConstructionLayer && !added(layer)) {
            construction_ = true;
        }
        e().pair(0, type);
        e().pair(5, hex(next_++));
        e().pair(330, hex(owner_));
        e().pair(100, "AcDbEntity");
        e().pair(8, layer);
    }

    static void table(Out& o, const char* name, unsigned handle, int count)
    {
        o.pair(0, "TABLE");
        o.pair(2, name);
        o.pair(5, hex(handle));
        o.pair(330, "0");
        o.pair(100, "AcDbSymbolTable");
        o.integer(70, count);
    }
    static void record(Out& o, const char* type, unsigned handle, unsigned owner, const char* subclass)
    {
        o.pair(0, type);
        o.pair(5, hex(handle));
        o.pair(330, hex(owner));
        o.pair(100, "AcDbSymbolTableRecord");
        o.pair(100, subclass);
    }

    void header(Out& o, UnitSystem units)
    {
        const bool inch = units == UnitSystem::Inch;
        o.pair(0, "SECTION");
        o.pair(2, "HEADER");
        o.pair(9, "$ACADVER");
        o.pair(1, "AC1015");
        o.pair(9, "$HANDSEED");
        o.pair(5, hex(next_));
        o.pair(9, "$INSBASE");
        o.num(10, 0);
        o.num(20, 0);
        o.num(30, 0);
        o.pair(9, "$EXTMIN");
        o.num(10, bounds_.x0);
        o.num(20, bounds_.y0);
        o.num(30, 0);
        o.pair(9, "$EXTMAX");
        o.num(10, bounds_.x1);
        o.num(20, bounds_.y1);
        o.num(30, 0);
        o.pair(9, "$INSUNITS");
        o.integer(70, inch ? 1 : 4);
        o.pair(9, "$MEASUREMENT");
        o.integer(70, inch ? 0 : 1);
        if (!ltypes_.empty()) {
            o.pair(9, "$LTSCALE");
            o.num(40, 1);
        }
        if (!dimStyles_.empty()) {
            o.pair(9, "$DIMSTYLE");
            o.pair(2, dimStyles_.front().name);
        }
        o.pair(0, "ENDSEC");
    }

    // A DIMSTYLE record of an added style.
    void dimStyle(Out& o, const DxfDimStyle& d, unsigned handle) const
    {
        o.pair(0, "DIMSTYLE");
        o.pair(105, hex(handle));
        o.pair(330, hex(h::DimstyleTable));
        o.pair(100, "AcDbSymbolTableRecord");
        o.pair(100, "AcDbDimStyleTableRecord");
        o.pair(2, d.name);
        o.integer(70, 0);
        o.num(40, 1);                          // DIMSCALE
        o.num(41, d.arrowSize * scale_);       // DIMASZ
        o.num(42, d.offset * scale_);          // DIMEXO
        o.num(43, d.baselineSpacing * scale_); // DIMDLI
        o.num(44, d.extension * scale_);       // DIMEXE
        o.num(140, d.textHeight * scale_);     // DIMTXT
        o.num(142, d.tickSize * scale_);       // DIMTSZ
        o.num(144, 1);                         // DIMLFAC
        o.num(146, d.toleranceScale);          // DIMTFAC
        o.num(147, d.gap * scale_);            // DIMGAP
        o.integer(71, 0);                      // DIMTOL
        o.integer(72, 0);                      // DIMLIM
        o.integer(73, d.horizontalInside ? 1 : 0);
        o.integer(74, d.horizontalOutside ? 1 : 0);
        o.integer(77, d.textAbove);
        o.integer(78, d.zeros);
        o.integer(79, d.angleZeros);
        o.integer(172, 1); // DIMTOFL: the line between the extension lines when the text is outside
        o.integer(179, d.angleDecimals);
        o.integer(271, d.decimals);
        o.integer(272, d.decimals);
        o.integer(275, 0); // DIMAUNIT: decimal degrees
        o.integer(277, d.linearUnits);
        o.integer(278, 46); // DIMDSEP: '.'
        o.integer(284, d.zeros);
        o.pair(340, hex(h::StyleStandard)); // DIMTXSTY
    }

    void tables(Out& o) const
    {
        o.pair(0, "SECTION");
        o.pair(2, "TABLES");

        table(o, "VPORT", h::VportTable, 1);
        record(o, "VPORT", h::VportActive, h::VportTable, "AcDbViewportTableRecord");
        o.pair(2, "*Active");
        o.integer(70, 0);
        o.num(10, 0);
        o.num(20, 0);
        o.num(11, 1);
        o.num(21, 1);
        const double cx = (bounds_.x0 + bounds_.x1) / 2;
        const double cy = (bounds_.y0 + bounds_.y1) / 2;
        const double height = std::max({bounds_.y1 - bounds_.y0, (bounds_.x1 - bounds_.x0) / 1.5, 1.0}) * 1.1;
        o.num(12, cx);
        o.num(22, cy);
        o.num(13, 0);
        o.num(23, 0);
        o.num(14, 10);
        o.num(24, 10);
        o.num(15, 10);
        o.num(25, 10);
        o.num(16, 0);
        o.num(26, 0);
        o.num(36, 1);
        o.num(17, 0);
        o.num(27, 0);
        o.num(37, 0);
        o.num(40, height);
        o.num(41, 1.5);
        o.num(42, 50);
        o.num(43, 0);
        o.num(44, 0);
        o.num(50, 0);
        o.num(51, 0);
        o.integer(71, 0);
        o.integer(72, 100);
        o.integer(73, 1);
        o.integer(74, 3);
        o.integer(75, 0);
        o.integer(76, 0);
        o.integer(77, 0);
        o.integer(78, 0);
        o.pair(0, "ENDTAB");

        table(o, "LTYPE", h::LtypeTable, 3 + static_cast<int>(ltypes_.size()));
        for (const auto& [handle, name] : {std::pair{h::LtypeByBlock, "ByBlock"}, std::pair{h::LtypeByLayer, "ByLayer"},
                                           std::pair{h::LtypeContinuous, "Continuous"}}) {
            record(o, "LTYPE", handle, h::LtypeTable, "AcDbLinetypeTableRecord");
            o.pair(2, name);
            o.integer(70, 0);
            o.pair(3, handle == h::LtypeContinuous ? "Solid line" : "");
            o.integer(72, 65);
            o.integer(73, 0);
            o.num(40, 0);
        }
        for (std::size_t i = 0; i < ltypes_.size(); ++i) {
            const DxfLineType& lt = ltypes_[i];
            record(o, "LTYPE", kFirstExtraLtype + static_cast<unsigned>(i), h::LtypeTable, "AcDbLinetypeTableRecord");
            o.pair(2, lt.name);
            o.integer(70, 0);
            o.pair(3, lt.description);
            o.integer(72, 65);
            o.integer(73, static_cast<long long>(lt.pattern.size()));
            double total = 0;
            for (const double d : lt.pattern) {
                total += std::fabs(d) * scale_;
            }
            o.num(40, total);
            for (const double d : lt.pattern) {
                o.num(49, d * scale_);
                o.integer(74, 0);
            }
        }
        o.pair(0, "ENDTAB");

        table(o, "LAYER", h::LayerTable, 1 + (construction_ ? 1 : 0) + static_cast<int>(layers_.size()));
        const auto layer = [&o](unsigned handle, std::string_view name, int colour, std::string_view ltype,
                                int weight) {
            record(o, "LAYER", handle, h::LayerTable, "AcDbLayerTableRecord");
            o.pair(2, name);
            o.integer(70, 0);
            o.integer(62, colour);
            o.pair(6, ltype);
            o.integer(370, weight);
            o.pair(390, hex(h::PlotStyleNormal));
        };
        layer(h::Layer0, "0", 7, "Continuous", -3);
        if (construction_) {
            layer(h::LayerConstruction, kDxfConstructionLayer, 8, "Continuous", -3);
        }
        for (std::size_t i = 0; i < layers_.size(); ++i) {
            const DxfLayer& l = layers_[i];
            layer(kFirstExtraLayer + static_cast<unsigned>(i), l.name, l.colour, l.lineType, l.lineWeight);
        }
        o.pair(0, "ENDTAB");

        table(o, "STYLE", h::StyleTable, 1);
        record(o, "STYLE", h::StyleStandard, h::StyleTable, "AcDbTextStyleTableRecord");
        o.pair(2, "Standard");
        o.integer(70, 0);
        o.num(40, 0);
        o.num(41, 1);
        o.num(50, 0);
        o.integer(71, 0);
        o.num(42, 2.5);
        o.pair(3, "txt");
        o.pair(4, "");
        o.pair(0, "ENDTAB");

        table(o, "VIEW", h::ViewTable, 0);
        o.pair(0, "ENDTAB");
        table(o, "UCS", h::UcsTable, 0);
        o.pair(0, "ENDTAB");

        table(o, "APPID", h::AppidTable, 1);
        record(o, "APPID", h::AppidAcad, h::AppidTable, "AcDbRegAppTableRecord");
        o.pair(2, "ACAD");
        o.integer(70, 0);
        o.pair(0, "ENDTAB");

        table(o, "DIMSTYLE", h::DimstyleTable, 1 + static_cast<int>(dimStyles_.size()));
        o.pair(100, "AcDbDimStyleTable");
        o.integer(71, 0);
        o.pair(0, "DIMSTYLE");
        o.pair(105, hex(h::DimstyleStandard));
        o.pair(330, hex(h::DimstyleTable));
        o.pair(100, "AcDbSymbolTableRecord");
        o.pair(100, "AcDbDimStyleTableRecord");
        o.pair(2, "Standard");
        o.integer(70, 0);
        for (std::size_t i = 0; i < dimStyles_.size(); ++i) {
            dimStyle(o, dimStyles_[i], dimStyleHandle(i));
        }
        o.pair(0, "ENDTAB");

        table(o, "BLOCK_RECORD", h::BlockRecordTable, 2 + static_cast<int>(anon_.size()));
        record(o, "BLOCK_RECORD", h::ModelSpaceRecord, h::BlockRecordTable, "AcDbBlockTableRecord");
        o.pair(2, "*Model_Space");
        record(o, "BLOCK_RECORD", h::PaperSpaceRecord, h::BlockRecordTable, "AcDbBlockTableRecord");
        o.pair(2, "*Paper_Space");
        for (const AnonBlock& b : anon_) {
            record(o, "BLOCK_RECORD", b.record, h::BlockRecordTable, "AcDbBlockTableRecord");
            o.pair(2, b.name);
        }
        o.pair(0, "ENDTAB");

        o.pair(0, "ENDSEC");
    }

    void blocks(Out& o) const
    {
        o.pair(0, "SECTION");
        o.pair(2, "BLOCKS");
        for (const auto& [block, end, owner, name, paper] :
             {std::tuple{h::ModelSpaceBlock, h::ModelSpaceEnd, h::ModelSpaceRecord, "*Model_Space", false},
              std::tuple{h::PaperSpaceBlock, h::PaperSpaceEnd, h::PaperSpaceRecord, "*Paper_Space", true}}) {
            o.pair(0, "BLOCK");
            o.pair(5, hex(block));
            o.pair(330, hex(owner));
            o.pair(100, "AcDbEntity");
            if (paper) {
                o.integer(67, 1);
            }
            o.pair(8, "0");
            o.pair(100, "AcDbBlockBegin");
            o.pair(2, name);
            o.integer(70, 0);
            o.num(10, 0);
            o.num(20, 0);
            o.num(30, 0);
            o.pair(3, name);
            o.pair(1, "");
            o.pair(0, "ENDBLK");
            o.pair(5, hex(end));
            o.pair(330, hex(owner));
            o.pair(100, "AcDbEntity");
            if (paper) {
                o.integer(67, 1);
            }
            o.pair(8, "0");
            o.pair(100, "AcDbBlockEnd");
        }
        // The dimensions' anonymous blocks (flag 1), at the origin: their entities where the sheet has them.
        for (const AnonBlock& b : anon_) {
            o.pair(0, "BLOCK");
            o.pair(5, hex(b.begin));
            o.pair(330, hex(b.record));
            o.pair(100, "AcDbEntity");
            o.pair(8, "0");
            o.pair(100, "AcDbBlockBegin");
            o.pair(2, b.name);
            o.integer(70, 1);
            o.num(10, 0);
            o.num(20, 0);
            o.num(30, 0);
            o.pair(3, b.name);
            o.pair(1, "");
            o.text() += b.body.text();
            o.pair(0, "ENDBLK");
            o.pair(5, hex(b.end));
            o.pair(330, hex(b.record));
            o.pair(100, "AcDbEntity");
            o.pair(8, "0");
            o.pair(100, "AcDbBlockEnd");
        }
        o.pair(0, "ENDSEC");
    }

    // The CLASSES section: the classes the raster image records need (none without images).
    void classes(Out& o) const
    {
        o.pair(0, "SECTION");
        o.pair(2, "CLASSES");
        if (!imageDefs_.empty()) {
            // Record name, C++ class, application, proxy flags (127: every edit allowed on a proxy), was a proxy,
            // is an entity.
            for (const auto& [record, cls, flags, entity] :
                 {std::tuple{"IMAGE", "AcDbRasterImage", 127, 1}, std::tuple{"IMAGEDEF", "AcDbRasterImageDef", 0, 0},
                  std::tuple{"IMAGEDEF_REACTOR", "AcDbRasterImageDefReactor", 1, 0},
                  std::tuple{"RASTERVARIABLES", "AcDbRasterVariables", 0, 0}}) {
                o.pair(0, "CLASS");
                o.pair(1, record);
                o.pair(2, cls);
                o.pair(3, "ISM");
                o.integer(90, flags);
                o.integer(280, 0);
                o.integer(281, entity);
            }
        }
        o.pair(0, "ENDSEC");
    }

    void objects(Out& o) const
    {
        const bool images = !imageDefs_.empty();
        o.pair(0, "SECTION");
        o.pair(2, "OBJECTS");
        o.pair(0, "DICTIONARY");
        o.pair(5, hex(h::RootDict));
        o.pair(330, "0");
        o.pair(100, "AcDbDictionary");
        o.integer(281, 1);
        o.pair(3, "ACAD_GROUP");
        o.pair(350, hex(h::GroupDict));
        if (images) {
            o.pair(3, "ACAD_IMAGE_DICT");
            o.pair(350, hex(imageDict_));
            o.pair(3, "ACAD_IMAGE_VARS");
            o.pair(350, hex(rasterVars_));
        }
        o.pair(3, "ACAD_PLOTSTYLENAME");
        o.pair(350, hex(h::PlotStyleDict));
        o.pair(0, "DICTIONARY");
        o.pair(5, hex(h::GroupDict));
        o.pair(330, hex(h::RootDict));
        o.pair(100, "AcDbDictionary");
        o.integer(281, 1);
        o.pair(0, "ACDBDICTIONARYWDFLT");
        o.pair(5, hex(h::PlotStyleDict));
        o.pair(330, hex(h::RootDict));
        o.pair(100, "AcDbDictionary");
        o.integer(281, 1);
        o.pair(3, "Normal");
        o.pair(350, hex(h::PlotStyleNormal));
        o.pair(100, "AcDbDictionaryWithDefault");
        o.pair(340, hex(h::PlotStyleNormal));
        o.pair(0, "ACDBPLACEHOLDER");
        o.pair(5, hex(h::PlotStyleNormal));
        o.pair(330, hex(h::PlotStyleDict));
        if (images) {
            // The image dictionary: each file's IMAGEDEF by name.
            o.pair(0, "DICTIONARY");
            o.pair(5, hex(imageDict_));
            o.pair(330, hex(h::RootDict));
            o.pair(100, "AcDbDictionary");
            o.integer(281, 1);
            for (const ImageDef& d : imageDefs_) {
                o.pair(3, d.name);
                o.pair(350, hex(d.handle));
            }
            for (const ImageDef& d : imageDefs_) {
                o.pair(0, "IMAGEDEF");
                o.pair(5, hex(d.handle));
                o.pair(102, "{ACAD_REACTORS");
                o.pair(330, hex(imageDict_));
                for (const unsigned r : d.reactors) {
                    o.pair(330, hex(r));
                }
                o.pair(102, "}");
                o.pair(330, hex(imageDict_));
                o.pair(100, "AcDbRasterImageDef");
                o.integer(90, 0);
                o.pair(1, d.file);
                o.num(10, d.px);
                o.num(20, d.py);
                o.num(11, 1); // the size of a pixel in drawing units: none given (1)
                o.num(21, 1);
                o.integer(280, 1); // loaded
                o.integer(281, 0); // no resolution units
            }
            for (const Reactor& r : reactors_) {
                o.pair(0, "IMAGEDEF_REACTOR");
                o.pair(5, hex(r.handle));
                o.pair(330, hex(r.image));
                o.pair(100, "AcDbRasterImageDefReactor");
                o.integer(90, 2);
                o.pair(330, hex(r.image));
            }
            o.pair(0, "RASTERVARIABLES");
            o.pair(5, hex(rasterVars_));
            o.pair(330, hex(h::RootDict));
            o.pair(100, "AcDbRasterVariables");
            o.integer(90, 0);
            o.integer(70, 0); // no frame around images
            o.integer(71, 1); // high quality
            o.integer(72, 0); // no units
        }
        o.pair(0, "ENDSEC");
    }
};

DxfWriter::DxfWriter(double scale) : impl_(std::make_unique<Impl>(scale)) {}
DxfWriter::~DxfWriter() = default;

void DxfWriter::addLineType(DxfLineType lt)
{
    impl_->ltypes_.push_back(std::move(lt));
}

void DxfWriter::addLayer(DxfLayer layer)
{
    if (layer.name != "0" && !impl_->added(layer.name)) {
        impl_->layers_.push_back(std::move(layer));
    }
}

void DxfWriter::line(Vec2 a, Vec2 b, std::string_view layer)
{
    Impl& w = *impl_;
    a = w.s(a);
    b = w.s(b);
    w.start("LINE", layer);
    w.e().pair(100, "AcDbLine");
    w.xy(10, a);
    w.xy(11, b);
}

void DxfWriter::arc(Vec2 c, double radius, double startDeg, double endDeg, std::string_view layer)
{
    Impl& w = *impl_;
    const double r = radius * w.scale_;
    c = w.s(c);
    w.start("ARC", layer);
    w.e().pair(100, "AcDbCircle");
    w.xy(10, c);
    w.e().num(40, r);
    w.e().pair(100, "AcDbArc");
    w.e().num(50, startDeg);
    w.e().num(51, endDeg);
    w.bounds_.add({c.x - r, c.y - r});
    w.bounds_.add({c.x + r, c.y + r});
}

void DxfWriter::circle(Vec2 c, double r, std::string_view layer)
{
    Impl& w = *impl_;
    c = w.s(c);
    r *= w.scale_;
    w.start("CIRCLE", layer);
    w.e().pair(100, "AcDbCircle");
    w.xy(10, c);
    w.e().num(40, r);
    w.bounds_.add({c.x - r, c.y - r});
    w.bounds_.add({c.x + r, c.y + r});
}

void DxfWriter::ellipse(Vec2 c, Vec2 majorEnd, double minor, std::string_view layer, double t0, double t1)
{
    Impl& w = *impl_;
    const Vec2 cs = w.s(c);
    const Vec2 ms = w.s(majorEnd);
    const Vec2 axis{ms.x - cs.x, ms.y - cs.y};
    const double a = std::sqrt(axis.x * axis.x + axis.y * axis.y);
    w.start("ELLIPSE", layer);
    w.e().pair(100, "AcDbEllipse");
    w.xy(10, cs);
    w.e().num(11, axis.x);
    w.e().num(21, axis.y);
    w.e().num(31, 0.0);
    w.e().num(40, a > 0 ? minor * w.scale_ / a : 1.0);
    w.e().num(41, t0);
    w.e().num(42, t1);
    w.bounds_.add({cs.x - a, cs.y - a});
    w.bounds_.add({cs.x + a, cs.y + a});
}

void DxfWriter::point(Vec2 p, std::string_view layer)
{
    Impl& w = *impl_;
    p = w.s(p);
    w.start("POINT", layer);
    w.e().pair(100, "AcDbPoint");
    w.xy(10, p);
}

void DxfWriter::spline(std::vector<Vec2> poles, int degree, bool closed, std::string_view layer)
{
    Impl& w = *impl_;
    for (Vec2& q : poles) {
        q = w.s(q);
    }
    const int n = static_cast<int>(poles.size());
    std::vector<double> knots;
    if (closed) {
        // Periodic uniform: the first `degree` control points repeat at the end, knots 0, 1, 2, ...
        for (int i = 0; i < degree; ++i) {
            poles.push_back(poles[static_cast<std::size_t>(i)]);
        }
        for (int i = 0; i <= n + 2 * degree; ++i) {
            knots.push_back(static_cast<double>(i));
        }
    } else {
        knots = clampedUniformKnots(n, degree);
    }
    w.start("SPLINE", layer);
    w.e().pair(100, "AcDbSpline");
    w.e().num(210, 0);
    w.e().num(220, 0);
    w.e().num(230, 1);
    w.e().integer(70, closed ? 1 + 2 + 8 : 8);
    w.e().integer(71, degree);
    w.e().integer(72, static_cast<long long>(knots.size()));
    w.e().integer(73, static_cast<long long>(poles.size()));
    w.e().integer(74, 0);
    w.e().num(42, 1e-10);
    w.e().num(43, 1e-10);
    for (const double k : knots) {
        w.e().num(40, k);
    }
    for (const Vec2& q : poles) {
        w.xy(10, q);
    }
}

void DxfWriter::polyline(const std::vector<Vec2>& pts, bool closed, std::string_view layer)
{
    Impl& w = *impl_;
    w.start("LWPOLYLINE", layer);
    w.e().pair(100, "AcDbPolyline");
    w.e().integer(90, static_cast<long long>(pts.size()));
    w.e().integer(70, closed ? 1 : 0);
    w.e().num(43, 0);
    for (Vec2 p : pts) {
        p = w.s(p);
        w.e().num(10, p.x);
        w.e().num(20, p.y);
        w.bounds_.add(p);
    }
}

void DxfWriter::solid(const std::vector<Vec2>& corners, std::string_view layer)
{
    if (corners.size() < 3) {
        return;
    }
    Impl& w = *impl_;
    w.start("SOLID", layer);
    w.e().pair(100, "AcDbTrace");
    // SOLID's corners go 1, 2, 4, 3 around the outline.
    const Vec2 c0 = w.s(corners[0]), c1 = w.s(corners[1]), c2 = w.s(corners[2]);
    const Vec2 c3 = corners.size() > 3 ? w.s(corners[3]) : c2;
    w.xy(10, c0);
    w.xy(11, c1);
    w.xy(12, c3);
    w.xy(13, c2);
}

void DxfWriter::text(Vec2 at, double height, double angleDeg, std::string_view s, int hAlign, int vAlign,
                     std::string_view layer)
{
    Impl& w = *impl_;
    at = w.s(at);
    w.start("TEXT", layer);
    w.e().pair(100, "AcDbText");
    w.xy(10, at);
    w.e().num(40, height * w.scale_);
    w.e().pair(1, s);
    if (angleDeg != 0) {
        w.e().num(50, angleDeg);
    }
    w.e().pair(7, "Standard");
    if (hAlign != 0) {
        w.e().integer(72, hAlign);
    }
    if (hAlign != 0 || vAlign != 0) {
        w.xy(11, at);
    }
    w.e().pair(100, "AcDbText");
    if (vAlign != 0) {
        w.e().integer(73, vAlign);
    }
}

void DxfWriter::image(Vec2 lowerLeft, Vec2 upperRight, int pixelsX, int pixelsY, std::string_view file,
                      std::string_view name, std::string_view layer)
{
    Impl& w = *impl_;
    if (pixelsX <= 0 || pixelsY <= 0 || file.empty()) {
        return;
    }
    const Vec2 a = w.s(lowerLeft), b = w.s(upperRight);
    if (w.imageDict_ == 0) {
        w.imageDict_ = w.next_++;
        w.rasterVars_ = w.next_++;
    }
    auto def =
        std::find_if(w.imageDefs_.begin(), w.imageDefs_.end(), [&](const Impl::ImageDef& d) { return d.file == file; });
    if (def == w.imageDefs_.end()) {
        Impl::ImageDef d;
        d.file = std::string(file);
        d.name = std::string(name.empty() ? file : name);
        d.px = pixelsX;
        d.py = pixelsY;
        d.handle = w.next_++;
        w.imageDefs_.push_back(std::move(d));
        def = w.imageDefs_.end() - 1;
    }
    const unsigned entity = w.next_++;
    const unsigned reactor = w.next_++;
    def->reactors.push_back(reactor);
    w.reactors_.push_back({reactor, entity});
    // The entity (start() would take the next handle: written here with the one taken above).
    w.e().pair(0, "IMAGE");
    w.e().pair(5, hex(entity));
    w.e().pair(330, hex(w.owner_));
    w.e().pair(100, "AcDbEntity");
    w.e().pair(8, layer);
    w.e().pair(100, "AcDbRasterImage");
    w.e().integer(90, 0);
    w.xy(10, a); // the lower-left corner of the picture
    // One pixel along its width (U) and its height (V), in drawing units.
    w.e().num(11, (b.x - a.x) / def->px);
    w.e().num(21, 0);
    w.e().num(31, 0);
    w.e().num(12, 0);
    w.e().num(22, (b.y - a.y) / def->py);
    w.e().num(32, 0);
    w.e().num(13, def->px);
    w.e().num(23, def->py);
    w.e().pair(340, hex(def->handle));
    w.e().integer(70, 7); // shown, also when not aligned with the screen, inside its clipping boundary
    w.e().integer(280, 0);
    w.e().integer(281, 50); // brightness, contrast, fade: as they are
    w.e().integer(282, 50);
    w.e().integer(283, 0);
    w.e().pair(360, hex(reactor));
    w.e().integer(71, 1); // a rectangular boundary: the whole picture (pixel corners)
    w.e().integer(91, 2);
    w.e().num(14, -0.5);
    w.e().num(24, -0.5);
    w.e().num(14, def->px - 0.5);
    w.e().num(24, def->py - 0.5);
    w.bounds_.add(b);
}

void DxfWriter::addDimStyle(DxfDimStyle style)
{
    Impl& w = *impl_;
    const bool known = std::any_of(w.dimStyles_.begin(), w.dimStyles_.end(),
                                   [&](const DxfDimStyle& d) { return d.name == style.name; });
    if (!known && style.name != "Standard" && w.dimStyles_.size() < 64) {
        w.dimStyles_.push_back(std::move(style));
    }
}

void DxfWriter::beginDimension()
{
    Impl& w = *impl_;
    Impl::AnonBlock b;
    b.name = "*D" + std::to_string(w.anon_.size() + 1);
    b.record = w.next_++;
    b.begin = w.next_++;
    b.end = w.next_++;
    w.anon_.push_back(std::move(b));
    w.cur_ = &w.anon_.back().body;
    w.owner_ = w.anon_.back().record;
    w.open_ = true;
}

void DxfWriter::dimension(const DxfDimension& d, std::string_view layer)
{
    Impl& w = *impl_;
    if (!w.open_) {
        beginDimension();
    }
    const std::string block = w.anon_.back().name;
    w.cur_ = &w.entities_;
    w.owner_ = h::ModelSpaceRecord;
    w.open_ = false;
    using T = DxfDimension::Type;
    int flags = static_cast<int>(d.type) | 32 | 128;
    if (d.type == T::Ordinate && d.ordinateX) {
        flags |= 64;
    }
    w.start("DIMENSION", layer);
    w.e().pair(100, "AcDbDimension");
    w.e().pair(2, block);
    w.xy(10, w.s(d.p10));
    w.xy(11, w.s(d.p11));
    w.e().integer(70, flags);
    w.e().integer(71, 5); // the text's attachment: its middle (11 is the text's middle)
    w.e().num(42, d.angular ? d.measurement : d.measurement * w.scale_);
    if (!d.text.empty()) {
        w.e().pair(1, d.text);
    }
    w.e().pair(3, d.style);
    switch (d.type) {
    case T::Rotated:
    case T::Aligned:
        w.e().pair(100, "AcDbAlignedDimension");
        w.xy(13, w.s(d.p13));
        w.xy(14, w.s(d.p14));
        if (d.type == T::Rotated) {
            w.e().num(50, d.rotationDeg);
            w.e().pair(100, "AcDbRotatedDimension");
        }
        break;
    case T::Angular:
        w.e().pair(100, "AcDb2LineAngularDimension");
        w.xy(13, w.s(d.p13));
        w.xy(14, w.s(d.p14));
        w.xy(15, w.s(d.p15));
        w.xy(16, w.s(d.p16));
        break;
    case T::Diameter:
    case T::Radius:
        w.e().pair(100, d.type == T::Diameter ? "AcDbDiametricDimension" : "AcDbRadialDimension");
        w.xy(15, w.s(d.p15));
        w.e().num(40, d.leader * w.scale_);
        break;
    case T::Ordinate:
        w.e().pair(100, "AcDbOrdinateDimension");
        w.xy(13, w.s(d.p13));
        w.xy(14, w.s(d.p14));
        break;
    }
    if (!d.overrides.empty()) {
        // Its own style values (XDATA of the ACAD application: DSTYLE, then pairs of a group code and its value).
        w.e().pair(1001, "ACAD");
        w.e().pair(1000, "DSTYLE");
        w.e().pair(1002, "{");
        for (const DxfDimOverride& o : d.overrides) {
            w.e().integer(1070, o.code);
            if (o.kind == DxfDimOverride::Kind::Integer) {
                w.e().integer(1070, static_cast<long long>(std::llround(o.value)));
            } else {
                w.e().num(1040, o.kind == DxfDimOverride::Kind::Length ? o.value * w.scale_ : o.value);
            }
        }
        w.e().pair(1002, "}");
    }
}

std::string DxfWriter::document(UnitSystem units, std::string_view comment)
{
    Impl& w = *impl_;
    Out o;
    o.pair(999, comment);
    if (w.open_) {
        // A block begun and never given its dimension: closed, empty of a DIMENSION.
        w.cur_ = &w.entities_;
        w.owner_ = h::ModelSpaceRecord;
        w.open_ = false;
    }
    w.header(o, units);
    w.classes(o);
    w.tables(o);
    w.blocks(o);
    o.pair(0, "SECTION");
    o.pair(2, "ENTITIES");
    o.text() += w.entities_.text();
    o.pair(0, "ENDSEC");
    w.objects(o);
    o.pair(0, "EOF");
    return std::move(o.text());
}

Status writeTextFile(const std::string& path, std::string_view text, std::string_view what)
{
    const std::filesystem::path p(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    if (!out) {
        return tl::unexpected(Error{ErrorCode::IoError,
                                    "The " + std::string(what) + " file could not be created: " + path,
                                    {std::string(what) + " export"}});
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) {
        return tl::unexpected(Error{ErrorCode::IoError,
                                    "The " + std::string(what) + " file could not be written: " + path,
                                    {std::string(what) + " export"}});
    }
    return {};
}

Result<std::string> writeDxf(const Sketch& input, UnitSystem units)
{
    if (auto ok = validateSketch(input); !ok) {
        return tl::unexpected(ok.error());
    }
    const Sketch sk = canonicalSketch(input);
    const EntityIndex index(sk);
    std::set<SketchEntId> used;
    for (const Entity& e : sk.entities) {
        if (const auto* l = std::get_if<Line>(&e.geom)) {
            used.insert({l->a, l->b});
        } else if (const auto* a = std::get_if<Arc>(&e.geom)) {
            used.insert({a->center, a->start, a->end});
        } else if (const auto* c = std::get_if<Circle>(&e.geom)) {
            used.insert(c->center);
        } else if (const auto* sp = std::get_if<Spline>(&e.geom)) {
            used.insert(sp->controlPoints.begin(), sp->controlPoints.end());
        } else if (const auto* sl = std::get_if<Slot>(&e.geom)) {
            used.insert({sl->a, sl->b});
        } else if (const auto* el = std::get_if<Ellipse>(&e.geom)) {
            used.insert({el->center, el->majorEnd});
        } else if (const auto* ea = std::get_if<EllipseArc>(&e.geom)) {
            used.insert({ea->center, ea->majorEnd, ea->start, ea->end});
        }
    }
    const auto pt = [&](SketchEntId id) {
        return *pointOf(index, id);
    };
    // An arc from `from` to `to` about `c`, either way round, as DXF's counter-clockwise ARC.
    const auto arc = [](DxfWriter& w, Vec2 c, Vec2 from, Vec2 to, bool ccw, std::string_view layer) {
        if (!ccw) {
            std::swap(from, to);
        }
        w.arc(c, dist(from, c), degreesOf(c, from), degreesOf(c, to), layer);
    };
    DxfWriter w(units == UnitSystem::Inch ? 1 / 25.4 : 1.0);
    for (const Entity& e : sk.entities) {
        const std::string_view layer = e.construction ? std::string_view(kDxfConstructionLayer) : std::string_view("0");
        if (const auto* p = std::get_if<Point>(&e.geom)) {
            if (!used.count(e.id)) {
                w.point(p->p, layer);
            }
        } else if (const auto* l = std::get_if<Line>(&e.geom)) {
            w.line(pt(l->a), pt(l->b), layer);
        } else if (const auto* a = std::get_if<Arc>(&e.geom)) {
            arc(w, pt(a->center), pt(a->start), pt(a->end), a->ccw, layer);
        } else if (const auto* ci = std::get_if<Circle>(&e.geom)) {
            w.circle(pt(ci->center), ci->radius, layer);
        } else if (const auto* sp = std::get_if<Spline>(&e.geom)) {
            std::vector<Vec2> poles;
            for (SketchEntId id : sp->controlPoints) {
                poles.push_back(pt(id));
            }
            w.spline(std::move(poles), sp->degree, sp->closed, layer);
        } else if (const auto* sl = std::get_if<Slot>(&e.geom)) {
            // The slot's outline, as closedLoops builds it: side a->b, cap around b, side b->a, cap around a.
            const Vec2 A = pt(sl->a);
            const Vec2 B = pt(sl->b);
            const Vec2 n = (sl->width / 2 / dist(A, B)) * perpLeft(B - A);
            w.line(A - n, B - n, layer);
            arc(w, B, B - n, B + n, true, layer);
            w.line(B + n, A + n, layer);
            arc(w, A, A + n, A - n, true, layer);
        } else if (const auto* el = std::get_if<Ellipse>(&e.geom)) {
            w.ellipse(pt(el->center), pt(el->majorEnd), el->minorRadius, layer);
        } else if (const auto* ea = std::get_if<EllipseArc>(&e.geom)) {
            // ELLIPSE runs counter-clockwise from parameter 41 to 42 (eccentric angles): a clockwise arc reversed.
            const Vec2 ec = pt(ea->center), m = pt(ea->majorEnd);
            const double major = dist(ec, m);
            const Vec2 ux{(m.x - ec.x) / major, (m.y - ec.y) / major};
            const auto angle = [&](Vec2 p) {
                const Vec2 d{p.x - ec.x, p.y - ec.y};
                return dmath::atan2((-d.x * ux.y + d.y * ux.x) / ea->minorRadius, (d.x * ux.x + d.y * ux.y) / major);
            };
            double t0 = angle(pt(ea->ccw ? ea->start : ea->end));
            double t1 = angle(pt(ea->ccw ? ea->end : ea->start));
            while (t1 <= t0) {
                t1 += 2 * std::numbers::pi;
            }
            w.ellipse(ec, m, ea->minorRadius, layer, t0, t1);
        }
    }
    return w.document(units, "RayCAD sketch export");
}

Status exportDxf(const std::string& path, const Sketch& sketch, UnitSystem units)
{
    auto text = writeDxf(sketch, units);
    if (!text) {
        return tl::unexpected(text.error());
    }
    return writeTextFile(path, *text, "DXF");
}

} // namespace ray::sketch
