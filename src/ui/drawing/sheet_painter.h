// Drawing sheets (feature-gaps.md 2.4) painted with QPainter: the screen (sheet_item.h), PDF and print draw the same
// drawing::SheetGraphics the DXF writer writes, so every output shows the same thing.
//
//   Coordinates  the sheet is in millimetres from its lower-left corner, y up; a QTransform maps it to the device
//                (sheetToDevice: y flipped). Text is laid out in device space so it is never mirrored.
//   Pens         drawing::penWidthMm wide in sheet mm (on screen at least one device pixel: SheetStyle::minimumPixel),
//                dash patterns from drawing::dashPatternMm (converted to Qt's units of the pen width), round caps
//                and joins. Arcs: start and sweep in radians, counter-clockwise; a sweep of 2 pi or more is a full
//                circle. Fill prims are filled polygons (even-odd), with no outline.
//   Text         one line, Prim::height is the cap height in sheet mm; HAlign / VAlign place the anchor (Bottom is the
//                baseline, Middle half the cap height above it, Top the cap height); Prim::angle turns it about the
//                anchor, counter-clockwise. The family is the system's general sans-serif font (Segoe UI on Windows),
//                which every machine has and PDF embeds.
//   Images       Image prims (a title block's logo): the PNG or JPEG decoded once (QImage, Qt's own PNG and JPEG
//                readers) and drawn filling their rectangle, under the lines and text; in a PDF an image object (all
//                else stays vector). One that cannot be decoded is drawn as its rectangle's outline.
//   PDF          pdfBytes / writePdf: one page per sheet, each page exactly the sheet's size (zero margins), vector
//                output at 1200 dpi, black ink on white paper, title and creator "RayCAD", and a document id derived
//                from the title so the same sheets give the same file apart from Qt's creation date.
#pragma once

#include <ray_api/drawing.h>

#include <QtCore/QByteArray>
#include <QtCore/QPointF>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QImage>
#include <QtGui/QPainterPath>
#include <QtGui/QTransform>

#include <map>
#include <optional>
#include <set>
#include <vector>

class QPainter;

namespace ray::ui {

struct SheetStyle {
    QColor paper;
    QColor ink;
    // Pen::Broken (an annotation whose reference broke): on screen the theme's error colour; invalid (PDF, print): the
    // ink, the pen's dashes and the "?" values marking it.
    QColor broken;
    QString fontFamily;        // empty: the system's general font
    bool minimumPixel = false; // lines at least one device pixel wide (screen); false: true widths (PDF)
    bool fillPaper = true;
};
// Black ink on white paper, true widths: PDF and print.
SheetStyle paperStyle();

// What the screen changes as it paints (all optional): views moved by an offset in sheet mm (a view being dragged),
// annotations drawn in a colour of their own (selected, hovered) or not at all (one shown by its preview instead).
struct SheetPaintOptions {
    const std::map<drawing::ViewId, QPointF>* viewOffsets = nullptr;
    const std::map<drawing::AnnotationId, QColor>* annotationColours = nullptr;
    const std::set<drawing::AnnotationId>* hiddenAnnotations = nullptr;
};

// The transform from sheet millimetres (y up) to device coordinates: `pxPerMm` device units per mm, the sheet's
// top-left corner at `topLeft`.
QTransform sheetToDevice(double sheetHeightMm, double pxPerMm, QPointF topLeft);

// A sheet's prims sorted into paths by view and pen, made once and painted many times (the screen repaints on every
// pan, zoom and drag). Painting can move each view's prims by an offset in sheet mm (a view being dragged).
class SheetPicture {
public:
    SheetPicture() = default;
    explicit SheetPicture(const drawing::SheetGraphics& g) { set(g); }
    void set(const drawing::SheetGraphics& g);
    void clear() { groups_.clear(); }
    // `sheetToDevice` maps to the painter's coordinates (its own transform, such as a device pixel ratio, stays under
    // it). `offsets`: sheet mm per view (absent: not moved).
    void paint(QPainter& p, const QTransform& sheetToDevice, const SheetStyle& style,
               const std::map<drawing::ViewId, QPointF>* offsets = nullptr) const;
    void paint(QPainter& p, const QTransform& sheetToDevice, const SheetStyle& style,
               const SheetPaintOptions& options) const;
    Vec2 size() const { return size_; }
    bool empty() const { return groups_.empty(); }

private:
    struct Group {
        std::optional<drawing::ViewId> view;
        std::optional<drawing::AnnotationId> annotation;
        drawing::Pen pen = drawing::Pen::Visible;
        QPainterPath strokes;
        QPainterPath fills;
        std::vector<drawing::Prim> texts;
        std::vector<std::pair<QRectF, QImage>> images; // the sheet rectangle (mm) and the picture, decoded once
    };
    std::vector<Group> groups_;
    Vec2 size_{};
};

// Paints the whole sheet (the paper, when style.fillPaper, then every prim).
void paintSheet(QPainter& p, const drawing::SheetGraphics& g, const QTransform& sheetToDevice, const SheetStyle& style);

// The sheets as a PDF, one page per sheet. Empty, with `error` set, if Qt could not write it.
QByteArray pdfBytes(const std::vector<drawing::SheetGraphics>& sheets, const QString& title, QString* error);
// The same, written to `path` atomically. False, with `error` set, if it could not be written.
bool writePdf(const std::vector<drawing::SheetGraphics>& sheets, const QString& path, const QString& title,
              QString* error);
inline bool writePdf(const drawing::SheetGraphics& sheet, const QString& path, const QString& title, QString* error)
{
    return writePdf(std::vector<drawing::SheetGraphics>{sheet}, path, title, error);
}

} // namespace ray::ui
