// Drawing dimensions and annotations onto a sheet, private to src/drawing (sheet.cpp's composeSheet calls it).
#pragma once

#include <ray_drawing/sheet.h>

#include <map>

namespace ray::drawing {

// The placement of one view: view coordinates -> sheet.
struct Placement {
    Vec2 position{};
    Vec2 anchor{};
    double scale = 1;
    Vec2 map(Vec2 p) const { return {position.x + scale * (p.x - anchor.x), position.y + scale * (p.y - anchor.y)}; }
};

// Every annotation of `sheet` whose view has geometry (`placed` holds those views) into g.prims and g.annotations.
void composeAnnotations(const Drawing&, const Sheet&, const std::map<ViewId, Placement>& placed, const SheetState&,
                        SheetGraphics& g);

} // namespace ray::drawing
