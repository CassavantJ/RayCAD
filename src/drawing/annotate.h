// Drawing dimensions and annotations onto a sheet, private to src/drawing (sheet.cpp's composeSheet calls it).
#pragma once

#include <ray_drawing/sheet.h>

#include <map>

namespace ray::drawing {

// Every annotation of `sheet` whose view has geometry (`placed`: every view's mapping to the sheet, sheet.h ViewMap)
// into g.prims and g.annotations.
void composeAnnotations(const Drawing&, const Sheet&, const std::map<ViewId, ViewMap>& placed, const SheetState&,
                        SheetGraphics& g);

} // namespace ray::drawing
