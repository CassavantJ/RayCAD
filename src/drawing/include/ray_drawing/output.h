// Writing a drawing sheet out (feature-gaps.md 2.4): DXF here (through the sketch module's DXF writer, so drawings and
// sketches write the same R2000 file layout); PDF and print are drawn with QPainter in src/ui from the same
// SheetGraphics.
#pragma once

#include <ray_drawing/sheet.h>

#include <memory>
#include <string>
#include <vector>

namespace ray::drawing {

// The dash pattern of a line kind in sheet mm: dashes positive, gaps negative; empty for a solid line. The screen,
// PDF and DXF all use it.
std::vector<double> dashPatternMm(Dash);

// How a DXF holds the dimensions: exploded into the lines, arcs, SOLIDs and TEXT that draw them (the default: it looks
// the same in every reader), or as DIMENSION entities (an option: not yet checked in any third-party reader).
enum class DxfDimensionForm : std::uint8_t { Entities, Exploded };
struct DxfOptions {
    DxfDimensionForm dimensions = DxfDimensionForm::Exploded;
    // The start of the names of the picture files written beside the DXF (sheetDxfImages): "<imageStem>-image1.png".
    // exportSheetDxf sets it from the DXF's file name when empty.
    std::string imageStem;
};

// A picture of the sheet (a title block's logo) as a file of its own beside the DXF: DXF holds no pixels, its IMAGE
// entity names a file. `name` is the file's name (no folder), `bytes` its content (the PNG or JPEG as the template
// holds it, unchanged). One per different picture, in the order the sheet first draws them.
struct DxfImageFile {
    std::string name;
    std::shared_ptr<const std::string> bytes;
};
std::vector<DxfImageFile> sheetDxfImages(const SheetGraphics&, const DxfOptions& options = {});

// The sheet as R2000 ASCII DXF, one layer per Pen (VISIBLE, HIDDEN, CENTER, ...) with its line type and weight, text
// as TEXT entities (Ø, ° and ± as the %%c, %%d and %%p codes, other non-ASCII characters as \U+XXXX), arrowheads as
// SOLIDs. `units` Inch writes inches (sheet mm / 25.4), Metric millimetres. Deterministic.
//
// With DxfDimensionForm::Entities, dimensions (Linear, Diameter, Radius, Angular, Ordinate that resolved:
// PlacedAnnotation::dimensions) are written per the public DXF reference as DIMENSION entities on the DIMENSION layer,
// one per value, each with its anonymous block
// "*D<n>" (a BLOCK_RECORD and a BLOCK) holding exactly the lines, arcs, SOLIDs and TEXT the sheet draws for it, so a
// reader that shows the block shows what RayCAD draws, and one that reads the definition points gets the dimension:
//   type (group 70, plus 32: the block is this dimension's own, and 128: the text is where it was put; 64 for an
//   ordinate measuring x): 0 rotated (horizontal, vertical, a diameter seen edge on), 1 aligned, 2 angular (2 lines),
//   3 diameter, 4 radius, 6 ordinate; definition points 10, 13, 14, 15, 16 as sheet.h DimEntity says; 11 the text's
//   middle (71 = 5, middle centre); 50 a rotated one's angle; 40 a diameter's or radius's leader length; 42 the
//   measurement (model mm in the drawing's units, radians for an angle); 1 the text override when the text is not the
//   measured value alone (annotations.h dimensionTextOverride: "2X <> TYP", "Ø<>" for a diameter seen edge on, a fit
//   class); 3 the style.
//   The style is a DIMSTYLE "RAYCAD-ISO" or "RAYCAD-ASME" ($DIMSTYLE) from the drawing's DimStyle: DIMTXT the text
//   height, DIMASZ the arrow length, DIMEXE the extension lines' overshoot, DIMEXO their gap, DIMGAP the text's gap
//   (0.3 x the text height above the line, 1 mm in a break of it), DIMDLI the baseline spacing, DIMDEC (and DIMTDEC)
//   the decimals, DIMADEC the angle decimals, DIMTAD 1 for text above the line (ISO) or 0 in it (ASME), DIMTIH and
//   DIMTOH 1 for horizontal text (unidirectional), DIMLUNIT 2 (decimal), DIMZIN and DIMTZIN 8 (no trailing zeros) or 4
//   (no leading zero: ASME inches), DIMAZIN 2, DIMTFAC 0.7, DIMTSZ half the arrow length for oblique ticks; DIMTOL and
//   DIMLIM 0.
//   Per dimension (XDATA "ACAD" DSTYLE overrides): DIMLFAC 1 / the view's scale when the view is not 1:1 (the
//   definition points are on the sheet, the measurement is the model's), DIMDEC or DIMADEC its own decimals, DIMTOL 1
//   with DIMTP and DIMTM for a symmetric or deviation tolerance, DIMLIM 1 with them for limits, DIMTDEC a tolerance's
//   own decimals.
// Everything else (notes, hole callouts, datums, frames, finishes, centre marks and lines, and a broken dimension, on
// BROKEN) is written as plain entities, as is every dimension with DxfDimensionForm::Exploded (the default).
//
// A picture (Prim::Kind::Image: a title block's logo) is an IMAGE entity on the THIN layer filling its rectangle, its
// IMAGEDEF naming the file sheetDxfImages gives it (a bare file name: a reader finds it in the DXF's folder), with the
// objects and classes the public DXF reference asks for (sketch dxf_writer.h image). A DXF read without that file
// shows the picture's frame or nothing, as the reader does for a missing image.
std::string sheetDxf(const SheetGraphics&, UnitSystem units, const DxfOptions& options = {});
// Writes it to a file (UTF-8 path), and its pictures beside it (sheetDxfImages, named after the DXF's file name unless
// options.imageStem is set: "part-Sheet1.dxf" writes "part-Sheet1-image1.png"). IoError when a file cannot be written.
// `imagesWritten`, when given, gets the pictures' file names.
Status exportSheetDxf(const std::string& utf8Path, const SheetGraphics&, UnitSystem units,
                      const DxfOptions& options = {}, std::vector<std::string>* imagesWritten = nullptr);

// The DIMSTYLE name sheetDxf writes for a dimension style: "RAYCAD-ISO", "RAYCAD-ASME".
std::string dxfDimStyleName(const DimStyle&);

// DXF text for a UTF-8 string (the codes above).
std::string dxfText(const std::string& utf8);

} // namespace ray::drawing
