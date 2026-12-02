// Title block templates (2D drawings, feature-gaps.md 2.4): a sheet format as data, so a shop can make its own. A
// template gives the border's margins, optional zone markers along the border, the title block's cells, an optional
// revision table and an optional notes block. A drawing keeps a copy of the template it uses (model.h
// Drawing::titleBlock, and Sheet::titleBlock for a sheet of its own), so a document draws the same on any PC; one with
// none uses defaultTitleTemplate(). sheet.h draws it (composeSheet), from the drawing's fields (model.h Fields) and
// revision rows.
//
// The file and stored form is JSON (schemas/titleblock.schema.json; docs/user/drawings.md describes it for shops):
//   {"schema": 1, "id": "shop-a3", "name": "Shop A3", "comment"?: "...",
//    "margins"?: {"left": 10, "bottom": 10, "right": 10, "top": 10},
//    "zones"?: {"size": 50, "textHeight": 3.5, "from": "topLeft" | "bottomRight"},
//    "block": {"width": 180, "height": 40, "cells": [Cell...]},
//    "revisions"?: {"anchor": "aboveTitle" | "topRight", "title"?: "REVISIONS", "columns": [Column...],
//                   "rowHeight": 6, "textHeight"?: 2.5, "maxRows"?: 8, "showEmpty"?: false},
//    "notes"?: {"x": 0, "y": 45, "width": 100, "textHeight"?: 2.5, "lineSpacing"?: 1.6, "frame"?: true,
//               "lines": [Line...]}}
//   Cell   {"x", "y", "width", "height" (mm from the block's lower-left corner), "label"?, "labelHeight"?: 1.8,
//           "field"? | "text"? | "image"? | "projectionSymbol"?: true, "textHeight"?: 3.5,
//           "align"?: "left" | "centre" | "right", "lineWeight"?: "thin" | "thick", "wrap"?: true,
//           "minTextHeight"?: <0.5 to textHeight>, "comment"?}
//          "image" is a picture (a logo): a PNG or JPEG file of at most 512 KB, base64 encoded, so a drawing's copy of
//          the template carries it. "wrap" breaks the text over lines within the cell, shrinking it down to
//          "minTextHeight" when it would not fit at "textHeight" (sheet.h wrapText).
//   Column {"key": "rev" | "description" | "date" | "approved", "title", "width"}
//   Line   {"text"} fixed text, or {"field", "text"?} the field's text after `text` (left out when the field is empty)
// Lengths are millimetres. The reader is strict: an unknown key, a value of the wrong kind or out of range, a cell
// outside the block or a field name with spaces is an error naming where it is ("cell 3: 'width' must be ...").
// "schema" is 1, or 2 when a cell has an image or wraps (what RayCAD before those reads refuses as too new, instead of
// dropping them); the writer writes the lowest that holds the template, so a template without them is written as
// before.
#pragma once

#include <ray/core.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ray::drawing {

enum class TextAlign : std::uint8_t { Left, Centre, Right };
// A cell's outline: thin (0.25 mm, the THIN layer) or thick (0.7 mm, the BORDER layer).
enum class LineWeight : std::uint8_t { Thin, Thick };

// A raster picture (a title block's logo): the bytes of a PNG or JPEG file, kept as they are (src/drawing decodes no
// image: the screen and PDF decode it in src/ui; DXF refers to it as a file written beside the DXF, output.h). Its
// size in pixels is read from the file's header. Copies share the bytes; == compares them.
struct RasterImage {
    enum class Format : std::uint8_t { Png, Jpeg };
    Format format = Format::Png;
    std::shared_ptr<const std::string> bytes; // null or empty: no picture
    int width = 0, height = 0;                // pixels
    bool empty() const { return !bytes || bytes->empty(); }
    bool operator==(const RasterImage& o) const;
};
inline constexpr std::size_t kMaxRasterImageBytes = 512 * 1024;
// The picture in a file's bytes. FormatError when they are not a PNG or JPEG file, are larger than
// kMaxRasterImageBytes, or its size in pixels cannot be read (the message says which, in words for the user).
Result<RasterImage> rasterImageFromBytes(std::string bytes);
// "png" | "jpg": the extension of a file holding it.
const char* rasterImageExtension(RasterImage::Format);

// A cell of the title block: a rectangle (mm from the block's lower-left corner) with a small label at its top left
// and one field's text (or fixed text), the projection symbol, or a picture.
struct TitleCell {
    double x = 0, y = 0, w = 0, h = 0;
    std::string label;        // "" none
    double labelHeight = 1.8; // of the label
    std::string field;        // the field shown ("" none); model.h Fields and sheet.h fieldText
    std::string text;         // fixed text, when no field
    double textHeight = 3.5;  // of the field's or fixed text
    TextAlign align = TextAlign::Left;
    LineWeight lineWeight = LineWeight::Thin;
    bool projectionSymbol = false; // the cell holds the projection symbol instead of text
    // The text breaks over lines within the cell's width (words, then a word too long for a line), shrinking down to
    // minTextHeight (0: textHeight, no shrinking) when the lines would not fit its height; it never goes outside the
    // cell (sheet.h wrapText).
    bool wrap = false;
    double minTextHeight = 0;
    RasterImage image; // a picture (a logo) instead of text: scaled to fit below the label, aligned as `align` says
    std::string comment;
    bool operator==(const TitleCell&) const = default;
};

// The border's distance from each edge of the sheet, mm.
struct Margins {
    double left = 10, bottom = 10, right = 10, top = 10;
    bool operator==(const Margins&) const = default;
};

// Zone markers: the border divided into zones about `size` mm wide and tall (a whole number of equal zones along each
// side), ticks into the margin and the zones' numbers (along the top and bottom) and letters (along the sides, A to Z
// without I and O). TopLeft counts from the top-left corner (1, 2, ... to the right; A, B, ... down); BottomRight
// from the bottom-right corner (to the left; up).
struct ZoneMarkers {
    double size = 50;
    double textHeight = 3.5;
    enum class From : std::uint8_t { TopLeft, BottomRight } from = From::TopLeft;
    bool operator==(const ZoneMarkers&) const = default;
};

enum class RevisionColumn : std::uint8_t { Rev, Description, Date, Approved };
struct RevisionTableColumn {
    RevisionColumn key = RevisionColumn::Rev;
    std::string title; // the header's text
    double width = 20;
    bool operator==(const RevisionTableColumn&) const = default;
};
// The revision table: a header row (and a title row above it when `title` is set) and one row per revision of the
// drawing (model.h Drawing::revisions). AboveTitle: on the title block, right edges lined up, the header next to the
// block and the rows going up (the newest at the top). TopRight: in the border's top-right corner, the rows going down
// (the newest at the bottom). At most `maxRows` rows: the newest. With no revisions it is drawn only if `showEmpty`.
struct RevisionTable {
    enum class Anchor : std::uint8_t { AboveTitle, TopRight } anchor = Anchor::AboveTitle;
    std::string title;
    std::vector<RevisionTableColumn> columns;
    double rowHeight = 6;
    double textHeight = 2.5;
    int maxRows = 8;
    bool showEmpty = false;
    double width() const;
    bool operator==(const RevisionTable&) const = default;
};
// A line of the notes block: fixed `text`, or the field's text with `text` before it (a field with no text leaves
// its line out).
struct NoteLine {
    std::string text;
    std::string field;
    std::string comment;
    bool operator==(const NoteLine&) const = default;
};
// The general notes ("UNLESS OTHERWISE SPECIFIED: ..."): lines of text from its lower-left corner (mm from the title
// block's lower-left corner) up, one line per entry, in a frame when `frame`.
struct NotesBlock {
    double x = 0, y = 0;
    double width = 100;
    double textHeight = 2.5;
    double lineSpacing = 1.6; // the line pitch, a multiple of textHeight
    bool frame = true;
    std::vector<NoteLine> lines;
    bool operator==(const NotesBlock&) const = default;
};

struct TitleTemplate {
    std::string id;   // the file's name without ".titleblock.json": letters, digits, '-', '_' and '.'
    std::string name; // shown in the window
    std::string comment;
    Margins margins;
    std::optional<ZoneMarkers> zones;
    double width = 180, height = 40; // of the title block, in the border's bottom-right corner
    std::vector<TitleCell> cells;
    std::optional<RevisionTable> revisions;
    std::optional<NotesBlock> notes;
    bool operator==(const TitleTemplate&) const = default;
};

// RayCAD's own templates (drawn for RayCAD; not taken from any product or published standard sheet).
// The default, "raycad-metric": the 180 x 40 block RayCAD has always drawn (company, title, units, tolerances,
// material, part number, revision, projection, drawn by, date, scale, sheet, size) in a 10 mm border, with a revision
// table that grows up from the block once the drawing has revisions. Every drawing without a template of its own uses
// it, so an older drawing looks as it did.
TitleTemplate defaultTitleTemplate();
// "raycad-metric-notes": a metric drawing's with general notes and border zones (ISO style): a 20 mm filing margin on
// the left and 10 mm elsewhere, zone markers counted from the top left, a 180 x 44 block (title, drawing number,
// company, material, revision, size, drawn, checked, approved, date, units, scale, sheet, projection), the general
// notes in a frame above the block and the revision table in the top-right corner once the drawing has revisions.
TitleTemplate metricNotesTitleTemplate();
// "raycad-ansi": an inch drawing's (ANSI style): zone markers, a 180 x 48 block (company, title, drawing number,
// material, drawn, checked, size, revision, date, approved, scale, sheet, units, projection), the revision table in
// the top-right corner (always shown) and the general notes left of the block.
TitleTemplate ansiTitleTemplate();
// All three: the default, the metric one with notes, the ANSI style one.
std::vector<TitleTemplate> builtinTitleTemplates();
// The template a new drawing is given (ray_api/drawing.h newDrawing): metricNotesTitleTemplate() in millimetres,
// ansiTitleTemplate() in inches. A drawing made before keeps its own copy, or defaultTitleTemplate() without one.
TitleTemplate newDrawingTitleTemplate(UnitSystem units);

// The folder of a library holding templates, and a template file's ending: <library>/titleblocks/<id>.titleblock.json.
inline constexpr std::string_view kTitleTemplateFolder = "titleblocks";
inline constexpr std::string_view kTitleTemplateExtension = ".titleblock.json";

// The JSON form (above): compact with keys in order (the stored form), or as a file (two-space indents, keys in
// order, a final newline). Keys at their default are left out, except "schema", "id", "name", "block" and the cells'
// position and size.
std::string titleTemplateToJson(const TitleTemplate&);
std::string titleTemplateFileJson(const TitleTemplate&);
// FormatError naming the first problem ("cell 3: 'width' must be a number above 0"); FormatTooNew for a "schema" above
// this version's.
Result<TitleTemplate> titleTemplateFromJson(std::string_view json);
// An id made from a name ("Shop A3 (2026)" -> "shop-a3-2026"); "template" when nothing is left.
std::string titleTemplateId(std::string_view name);
// The fields a template shows, in order (the cells', then the notes block's), each once.
std::vector<std::string> titleTemplateFields(const TitleTemplate&);

} // namespace ray::drawing
