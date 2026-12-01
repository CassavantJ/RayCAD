// Sketch text (the text tool): a string's outline in a system font turned into sketch geometry. Qt finds the font (no
// fonts are bundled); QPainterPath::addText gives the glyph outlines, whose elements are walked as they are: a straight
// piece becomes a Line, a cubic Bezier piece a degree-3 Spline with its 4 control points (a clamped spline with one
// span IS that Bezier, exactly). Consecutive pieces share their end points, so every glyph contour is a closed loop
// (regions for extrude and pocket). The geometry is static: the text cannot be edited as text afterwards.
#pragma once

#include "sketch_tools.h"

#include <QtCore/QString>

#include <vector>

namespace ray::ui::sketchui {

struct TextOutline {
    // A line: p[0] to p[1]; a cubic Bezier: p[0] (start), p[1], p[2] (control points), p[3] (end).
    struct Segment {
        bool cubic = false;
        Vec2 p[4]{};
        Vec2 start() const { return p[0]; }
        Vec2 end() const { return cubic ? p[3] : p[1]; }
    };
    // Closed contours (the last segment ends where the first starts), in mm relative to the insertion point: the left
    // end of the baseline, y up.
    std::vector<std::vector<Segment>> contours;
};

// The font a new text starts with: the system's general font (a plain sans).
QString defaultTextFamily();
// `text` in font `family` ("" the default) with its capital letters `capHeightMm` high. Empty when nothing has an
// outline (blank text, a zero height).
TextOutline textOutline(const QString& text, const QString& family, double capHeightMm);
// Polylines of the outline, for the preview.
std::vector<std::vector<Vec2>> outlinePolylines(const TextOutline& outline);
// The outline at `at` as sketch entities: points, lines and splines (their inner control points construction points),
// no constraints.
Batch textBatch(const TextOutline& outline, Vec2 at, bool construction);

} // namespace ray::ui::sketchui
