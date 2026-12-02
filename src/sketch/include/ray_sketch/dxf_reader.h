// What the DXF reader behind sketch::importDxf (dxf.h, dxf_read.cpp) finds in a file besides sketch geometry, opened as
// a seam so that the drawing tests can read back the DIMENSION entities 2D drawings write (src/drawing output.h): the
// DIMENSION entities parsed into their definition (they are never sketch geometry: a sketch import still leaves them
// out, as before), and the file's structure: every record with a handle and its owner, the blocks and what they hold,
// the block records and the dimension styles; and the raster images drawings write for a title block's logo (IMAGE
// entities, their IMAGEDEF objects, every record of the OBJECTS section and the CLASSES section). Written from the
// public DXF reference; not one of the contract headers in include/ray.
#pragma once

#include <ray/core.h>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ray::sketch {

// A DIMENSION entity of the ENTITIES section (blocks' own DIMENSIONs are not read). Coordinates are as written (the
// file's units, not converted), x and y (z is dropped).
struct DxfDimensionEntity {
    std::string handle, owner, layer;
    std::string block; // group 2: the anonymous block that draws it
    std::string style; // group 3
    std::string text;  // group 1 ("" when absent)
    int flags = 0;     // group 70, whole
    // 0 rotated, 1 aligned, 2 angular, 3 diameter, 4 radius, 5 angular (3-point), 6 ordinate.
    int type() const { return flags & 7; }
    bool ownBlock() const { return (flags & 32) != 0; }
    bool ordinateX() const { return (flags & 64) != 0; }
    std::optional<Vec2> p10, p11, p12, p13, p14, p15, p16; // the definition points given
    std::optional<double> measurement;                     // group 42
    double rotationDeg = 0;                                // group 50
    double leader = 0;                                     // group 40
    // The dimension style overrides of its XDATA (application "ACAD", "DSTYLE" { code, value, ... }): each DIMSTYLE
    // group code and its value as written.
    std::map<int, std::string> overrides;
    std::vector<std::string> subclasses; // its 100 markers, in order
};

// A record that has a handle: a table, a table record, a block begin or end, an entity (in a block or not), an object.
struct DxfHandleRecord {
    std::string type;    // "LINE", "BLOCK_RECORD", "DICTIONARY", ...
    std::string handle;  // group 5 (105 for a DIMSTYLE)
    std::string owner;   // group 330 ("" when absent)
    std::string section; // "TABLES", "BLOCKS", "ENTITIES", "OBJECTS"
};

struct DxfBlockContent {
    std::string name, handle, owner;       // the BLOCK's group 2, 5 and 330 (its block record)
    std::vector<DxfHandleRecord> entities; // between BLOCK and ENDBLK
    std::string endHandle, endOwner;       // the ENDBLK's
};

struct DxfTableRecord {
    std::string type, name, handle, owner;
    std::map<int, std::string> values; // every other group of the record (the last one of a code given twice)
};

// Raster images (the public DXF reference's IMAGE entity and the objects it needs). Coordinates as written.
struct DxfImageEntity {
    std::string handle, owner, layer;
    std::optional<Vec2> insert, u, v; // 10: the lower-left corner; 11, 12: one pixel along the width and the height
    std::optional<Vec2> pixels;       // 13: the size in pixels
    std::string imageDef, reactor;    // 340, 360
    int flags = 0;                    // 70
    int clipType = 0;                 // 71
    std::vector<Vec2> clip;           // 14: the clipping boundary's vertices (pixels)
};
struct DxfImageDef {
    std::string handle, owner; // owner: the 330 after its reactors group
    std::string file;          // 1
    std::optional<Vec2> pixels;
    std::vector<std::string> reactors; // the 330s of its {ACAD_REACTORS ... } group
};
struct DxfObject {
    std::string type, handle, owner;                 // owner: the first 330 outside a 102 group
    std::vector<std::pair<int, std::string>> values; // every group outside 102 groups but 0, 5 and the owner, in order
};
struct DxfClass {
    std::string record, cppClass, application; // 1, 2, 3
    int flags = 0;                             // 90
    bool wasProxy = false, isEntity = false;   // 280, 281
};

struct DxfContents {
    std::string version;                       // $ACADVER
    std::map<std::string, std::string> header; // header variables read (name -> its first value), e.g. "$DIMSTYLE"
    std::vector<DxfDimensionEntity> dimensions;
    std::vector<DxfHandleRecord> handles;     // every record with a handle, in file order
    std::vector<DxfBlockContent> blocks;      // in file order
    std::vector<DxfTableRecord> blockRecords; // BLOCK_RECORD table entries
    std::vector<DxfTableRecord> dimStyles;    // DIMSTYLE table entries
    std::vector<DxfClass> classes;            // the CLASSES section
    std::vector<DxfImageEntity> images;       // IMAGE entities of the ENTITIES section
    std::vector<DxfImageDef> imageDefs;       // IMAGEDEF objects
    std::vector<DxfObject> objects;           // every record of the OBJECTS section, in file order
};

// Reads DXF text as the sketch import does (the same parser, limits and errors: FormatError for a damaged file), and
// returns what it found besides geometry.
Result<DxfContents> readDxfContents(std::string_view bytes);

} // namespace ray::sketch
