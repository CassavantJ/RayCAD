// What the DXF reader behind sketch::importDxf (dxf.h, dxf_read.cpp) finds in a file besides sketch geometry, opened as
// a seam so that the drawing tests can read back the DIMENSION entities 2D drawings write (src/drawing output.h): the
// DIMENSION entities parsed into their definition (they are never sketch geometry: a sketch import still leaves them
// out, as before), and the file's structure: every record with a handle and its owner, the blocks and what they hold,
// the block records and the dimension styles. Written from the public DXF reference; not one of the contract headers
// in include/ray.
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

struct DxfContents {
    std::string version;                       // $ACADVER
    std::map<std::string, std::string> header; // header variables read (name -> its first value), e.g. "$DIMSTYLE"
    std::vector<DxfDimensionEntity> dimensions;
    std::vector<DxfHandleRecord> handles;     // every record with a handle, in file order
    std::vector<DxfBlockContent> blocks;      // in file order
    std::vector<DxfTableRecord> blockRecords; // BLOCK_RECORD table entries
    std::vector<DxfTableRecord> dimStyles;    // DIMSTYLE table entries
};

// Reads DXF text as the sketch import does (the same parser, limits and errors: FormatError for a damaged file), and
// returns what it found besides geometry.
Result<DxfContents> readDxfContents(std::string_view bytes);

} // namespace ray::sketch
