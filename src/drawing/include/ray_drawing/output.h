// Writing a drawing sheet out (feature-gaps.md 2.4): DXF here (through the sketch module's DXF writer, so drawings and
// sketches write the same R2000 file layout); PDF and print are drawn with QPainter in src/ui from the same
// SheetGraphics.
#pragma once

#include <ray_drawing/sheet.h>

#include <string>
#include <vector>

namespace ray::drawing {

// The dash pattern of a line kind in sheet mm: dashes positive, gaps negative; empty for a solid line. The screen,
// PDF and DXF all use it.
std::vector<double> dashPatternMm(Dash);

// The sheet as R2000 ASCII DXF, one layer per Pen (VISIBLE, HIDDEN, CENTER, ...) with its line type and weight, text
// as TEXT entities (Ø, ° and ± as the %%c, %%d and %%p codes, other non-ASCII characters as \U+XXXX), arrowheads as
// SOLIDs. Dimensions are written exploded (LINE, ARC, LWPOLYLINE, SOLID and TEXT on the DIMENSION layer), not as
// DIMENSION entities. `units` Inch writes inches (sheet mm / 25.4), Metric millimetres. Deterministic.
std::string sheetDxf(const SheetGraphics&, UnitSystem units);
// Writes it to a file (UTF-8 path). IoError when the file cannot be written.
Status exportSheetDxf(const std::string& utf8Path, const SheetGraphics&, UnitSystem units);

// DXF text for a UTF-8 string (the codes above).
std::string dxfText(const std::string& utf8);

} // namespace ray::drawing
