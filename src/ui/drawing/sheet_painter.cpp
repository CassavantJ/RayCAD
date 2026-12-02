#include "sheet_painter.h"

#include <QtCore/QBuffer>
#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QSaveFile>
#include <QtCore/QUuid>
#include <QtGui/QFont>
#include <QtGui/QFontDatabase>
#include <QtGui/QFontMetricsF>
#include <QtGui/QPageLayout>
#include <QtGui/QPageSize>
#include <QtGui/QPainter>
#include <QtGui/QPdfWriter>
#include <QtGui/QPen>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ray::ui {

using drawing::Prim;

namespace {

QString tr(const char* text)
{
    return QCoreApplication::translate("ray::ui::Drawings", text);
}

// The reference size text is laid out at, in device units, before it is scaled to its height.
constexpr double kRefPixels = 100.0;

QFont textFont(const QString& family)
{
    QFont f(family.isEmpty() ? QFontDatabase::systemFont(QFontDatabase::GeneralFont).family() : family);
    f.setPixelSize(static_cast<int>(kRefPixels));
    f.setStyleHint(QFont::SansSerif);
    f.setKerning(false); // the same advance whatever the device
    return f;
}

double pixelsPerMm(const QTransform& t)
{
    return std::sqrt(std::abs(t.determinant()));
}

void addArc(QPainterPath& path, const Prim& a)
{
    const double r = a.radius;
    if (!(r > 0))
        return;
    const QRectF rect(a.centre.x - r, a.centre.y - r, 2 * r, 2 * r);
    if (std::abs(a.sweep) >= 2 * std::numbers::pi - 1e-12) {
        path.addEllipse(rect);
        return;
    }
    // Qt's arcs go counter-clockwise on a y-down device; the sheet is y up, so the angles are negated (the point at
    // Qt angle -s is centre + r (cos s, sin s)).
    const double startDeg = a.start * 180.0 / std::numbers::pi;
    const double sweepDeg = a.sweep * 180.0 / std::numbers::pi;
    path.moveTo(a.centre.x + r * std::cos(a.start), a.centre.y + r * std::sin(a.start));
    path.arcTo(rect, -startDeg, -sweepDeg);
}

QPen inkPen(drawing::Pen pen, const QColor& ink, double pxPerMm, bool minimumPixel)
{
    const double widthMm = drawing::penWidthMm(pen);
    const std::vector<double> dashes = drawing::dashPatternMm(drawing::penDash(pen));
    QPen p(ink);
    p.setCapStyle(Qt::RoundCap);
    p.setJoinStyle(Qt::RoundJoin);
    double unit = widthMm; // Qt's dash pattern is in pen widths: sheet mm per pattern unit
    if (minimumPixel && widthMm * pxPerMm < 1.0) {
        p.setCosmetic(true);
        p.setWidthF(1.0);
        unit = 1.0 / pxPerMm; // one device pixel, in sheet mm
    } else {
        p.setWidthF(widthMm);
    }
    if (!dashes.empty()) {
        QList<qreal> pattern;
        for (const double d : dashes)
            pattern << std::max(0.01, std::abs(d) / unit);
        if (pattern.size() % 2 == 1)
            pattern << pattern.back();
        p.setDashPattern(pattern);
    }
    return p;
}

void paintText(QPainter& p, const Prim& t, const QTransform& toDevice, const QFont& font, const QFontMetricsF& fm,
               const QColor& ink)
{
    if (t.pts.empty() || t.text.empty() || !(t.height > 0))
        return;
    const QPointF anchor = toDevice.map(QPointF(t.pts[0].x, t.pts[0].y));
    double cap = fm.capHeight();
    if (!(cap > 0))
        cap = fm.ascent() * 0.7;
    const QString s = QString::fromStdString(t.text);
    const double w = fm.horizontalAdvance(s);
    const double dx = t.halign == drawing::HAlign::Left ? 0.0 : t.halign == drawing::HAlign::Centre ? -w / 2 : -w;
    const double dy = t.valign == drawing::VAlign::Bottom ? 0.0 : t.valign == drawing::VAlign::Middle ? cap / 2 : cap;
    const double k = t.height * pixelsPerMm(toDevice) / cap;
    QTransform m;
    m.translate(anchor.x(), anchor.y());
    m.rotateRadians(-t.angle); // counter-clockwise on the sheet is clockwise in Qt's angles on a y-down device
    m.scale(k, k);
    p.setWorldTransform(m);
    p.setFont(font);
    p.setPen(QPen(ink));
    p.setBrush(Qt::NoBrush);
    p.drawText(QPointF(dx, dy), s);
}

QPageLayout pageLayout(const drawing::SheetGraphics& g)
{
    const double w = std::max(1.0, g.size.x), h = std::max(1.0, g.size.y);
    const QPageSize size(QSizeF(std::min(w, h), std::max(w, h)), QPageSize::Millimeter, QString(),
                         QPageSize::ExactMatch);
    return QPageLayout(size, w > h ? QPageLayout::Landscape : QPageLayout::Portrait, QMarginsF(0, 0, 0, 0),
                       QPageLayout::Millimeter);
}

} // namespace

SheetStyle paperStyle()
{
    SheetStyle s;
    s.paper = QColor(Qt::white); // colour-lint: allow paper output (PDF and print are black on white)
    s.ink = QColor(Qt::black);   // colour-lint: allow paper output
    s.minimumPixel = false;
    return s;
}

QTransform sheetToDevice(double sheetHeightMm, double pxPerMm, QPointF topLeft)
{
    // x' = topLeft.x + x k, y' = topLeft.y + (H - y) k
    return QTransform(pxPerMm, 0, 0, -pxPerMm, topLeft.x(), topLeft.y() + sheetHeightMm * pxPerMm);
}

void SheetPicture::set(const drawing::SheetGraphics& g)
{
    groups_.clear();
    size_ = g.size;
    // One group per (view, pen, annotation), in the order first met, so the paint order follows the sheet's (an
    // annotation's prims apart, so the screen can colour, move or hide one annotation).
    using Key = std::tuple<std::optional<drawing::ViewId>, drawing::Pen, std::optional<drawing::AnnotationId>>;
    std::map<Key, std::size_t> index;
    for (const Prim& prim : g.prims) {
        const Key key{prim.view, prim.pen, prim.annotation};
        auto it = index.find(key);
        if (it == index.end()) {
            it = index.emplace(key, groups_.size()).first;
            Group grp;
            grp.view = prim.view;
            grp.annotation = prim.annotation;
            grp.pen = prim.pen;
            grp.fills.setFillRule(Qt::OddEvenFill);
            groups_.push_back(std::move(grp));
        }
        Group& grp = groups_[it->second];
        switch (prim.kind) {
        case Prim::Kind::Line:
            if (prim.pts.size() >= 2) {
                grp.strokes.moveTo(prim.pts[0].x, prim.pts[0].y);
                grp.strokes.lineTo(prim.pts[1].x, prim.pts[1].y);
            }
            break;
        case Prim::Kind::Polyline:
            if (prim.pts.size() >= 2) {
                grp.strokes.moveTo(prim.pts[0].x, prim.pts[0].y);
                for (std::size_t i = 1; i < prim.pts.size(); ++i)
                    grp.strokes.lineTo(prim.pts[i].x, prim.pts[i].y);
            }
            break;
        case Prim::Kind::Arc:
            addArc(grp.strokes, prim);
            break;
        case Prim::Kind::Fill:
            if (prim.pts.size() >= 3) {
                grp.fills.moveTo(prim.pts[0].x, prim.pts[0].y);
                for (std::size_t i = 1; i < prim.pts.size(); ++i)
                    grp.fills.lineTo(prim.pts[i].x, prim.pts[i].y);
                grp.fills.closeSubpath();
            }
            break;
        case Prim::Kind::Text:
            grp.texts.push_back(prim);
            break;
        case Prim::Kind::Image:
            if (prim.pts.size() >= 2 && !prim.image.empty()) {
                const QRectF r =
                    QRectF(QPointF(prim.pts[0].x, prim.pts[0].y), QPointF(prim.pts[1].x, prim.pts[1].y)).normalized();
                QImage img = QImage::fromData(reinterpret_cast<const uchar*>(prim.image.bytes->data()),
                                              static_cast<int>(prim.image.bytes->size()));
                if (img.isNull()) // not decoded: its outline, so the sheet shows where it goes
                    grp.strokes.addRect(r);
                else
                    grp.images.emplace_back(r, std::move(img));
            }
            break;
        }
    }
}

void SheetPicture::paint(QPainter& p, const QTransform& toDevice, const SheetStyle& style,
                         const std::map<drawing::ViewId, QPointF>* offsets) const
{
    SheetPaintOptions o;
    o.viewOffsets = offsets;
    paint(p, toDevice, style, o);
}

void SheetPicture::paint(QPainter& p, const QTransform& toDevice, const SheetStyle& style,
                         const SheetPaintOptions& options) const
{
    const std::map<drawing::ViewId, QPointF>* offsets = options.viewOffsets;
    // A group's colour: its annotation's own, else the broken colour for Pen::Broken, else the ink.
    const auto colourOf = [&](const Group& g) {
        if (g.annotation && options.annotationColours != nullptr) {
            if (auto it = options.annotationColours->find(*g.annotation); it != options.annotationColours->end())
                return it->second;
        }
        if (g.pen == drawing::Pen::Broken && style.broken.isValid())
            return style.broken;
        return style.ink;
    };
    const auto shown = [&](const Group& g) {
        return !g.annotation || options.hiddenAnnotations == nullptr ||
               !options.hiddenAnnotations->count(*g.annotation);
    };
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    // The painter's own transform stays under ours (a Qt Quick item's painter is scaled by the device pixel ratio).
    const QTransform base = p.worldTransform();
    const double pxPerMm = pixelsPerMm(toDevice * base);
    const QFont font = textFont(style.fontFamily);
    const QFontMetricsF fm(font);
    const auto transformOf = [&](const std::optional<drawing::ViewId>& view) {
        if (offsets != nullptr && view) {
            auto it = offsets->find(*view);
            if (it != offsets->end())
                return QTransform::fromTranslate(it->second.x(), it->second.y()) * toDevice * base;
        }
        return toDevice * base;
    };
    // Pictures, fills, then lines, then text over them. A picture is drawn in device space (its rectangle mapped
    // there), so it is not mirrored by the sheet's y-up transform.
    for (const Group& g : groups_) {
        if (g.images.empty() || !shown(g))
            continue;
        const QTransform t = transformOf(g.view);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        for (const auto& [rect, image] : g.images) {
            p.setWorldTransform(QTransform());
            p.drawImage(t.mapRect(rect), image);
        }
    }
    for (const Group& g : groups_) {
        if (g.fills.isEmpty() || !shown(g))
            continue;
        p.setWorldTransform(transformOf(g.view));
        p.setPen(Qt::NoPen);
        p.setBrush(colourOf(g));
        p.drawPath(g.fills);
    }
    for (const Group& g : groups_) {
        if (g.strokes.isEmpty() || !shown(g))
            continue;
        p.setWorldTransform(transformOf(g.view));
        p.setPen(inkPen(g.pen, colourOf(g), pxPerMm, style.minimumPixel));
        p.setBrush(Qt::NoBrush);
        p.drawPath(g.strokes);
    }
    for (const Group& g : groups_) {
        if (g.texts.empty() || !shown(g))
            continue;
        const QTransform t = transformOf(g.view);
        const QColor ink = colourOf(g);
        for (const Prim& text : g.texts)
            paintText(p, text, t, font, fm, ink);
    }
    p.restore();
}

void paintSheet(QPainter& p, const drawing::SheetGraphics& g, const QTransform& toDevice, const SheetStyle& style)
{
    if (style.fillPaper) {
        p.save();
        p.setWorldTransform(toDevice, true);
        p.fillRect(QRectF(0, 0, g.size.x, g.size.y), style.paper);
        p.restore();
    }
    SheetPicture(g).paint(p, toDevice, style);
}

QByteArray pdfBytes(const std::vector<drawing::SheetGraphics>& sheets, const QString& title, QString* error)
{
    if (sheets.empty()) {
        if (error != nullptr)
            *error = tr("There is no sheet to write");
        return {};
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    {
        QPdfWriter writer(&buffer);
        writer.setResolution(1200);
        writer.setTitle(title);
        writer.setCreator(QStringLiteral("RayCAD"));
        // The same title gives the same id (Qt would make a random one); Qt's creation date still differs per run.
        writer.setDocumentId(
            QUuid::createUuidV5(QUuid::createUuidV5(QUuid(), QStringLiteral("RayCAD drawing")), title));
        writer.setPageLayout(pageLayout(sheets.front()));
        QPainter p;
        if (!p.begin(&writer)) {
            if (error != nullptr)
                *error = tr("The PDF could not be started");
            return {};
        }
        const SheetStyle style = paperStyle();
        const double pxPerMm = writer.resolution() / 25.4;
        for (std::size_t i = 0; i < sheets.size(); ++i) {
            if (i > 0) {
                writer.setPageLayout(pageLayout(sheets[i]));
                if (!writer.newPage()) {
                    if (error != nullptr)
                        *error = tr("The PDF could not take a new page");
                    p.end();
                    return {};
                }
            }
            paintSheet(p, sheets[i], sheetToDevice(sheets[i].size.y, pxPerMm, QPointF(0, 0)), style);
        }
        p.end();
    }
    buffer.close();
    if (bytes.isEmpty() && error != nullptr)
        *error = tr("The PDF could not be written");
    return bytes;
}

bool writePdf(const std::vector<drawing::SheetGraphics>& sheets, const QString& path, const QString& title,
              QString* error)
{
    const QByteArray bytes = pdfBytes(sheets, title, error);
    if (bytes.isEmpty())
        return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error != nullptr)
            *error = tr("Could not write %1").arg(QDir::toNativeSeparators(path));
        return false;
    }
    return true;
}

} // namespace ray::ui
