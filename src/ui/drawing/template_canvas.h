// TemplateCanvas (QML element): the title block template editor's canvas (qml/drawing/TitleTemplateEditor.qml). It
// draws the sheet's border, zones and title block as the sheet does (DrawingModel::templateGraphics, painted by
// sheet_painter.h in the theme's ink on the theme's paper), showing the region of the sheet given in sheet mm
// (regionX, regionY, regionWidth, regionHeight), fitted into the item and centred. The editor's selection, grips and
// mouse handling are QML over it; toItem and toSheet map between item pixels and sheet mm (y up). Colours are
// properties (QML binds them to Theme tokens).
#pragma once

#include "sheet_painter.h"

#include <QtCore/QPointer>
#include <QtGui/QColor>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickPaintedItem>

namespace ray::ui {

class DrawingModel;

class TemplateCanvas : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QObject* model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(double regionX MEMBER regionX_ NOTIFY regionChanged)
    Q_PROPERTY(double regionY MEMBER regionY_ NOTIFY regionChanged)
    Q_PROPERTY(double regionWidth MEMBER regionW_ NOTIFY regionChanged)
    Q_PROPERTY(double regionHeight MEMBER regionH_ NOTIFY regionChanged)
    Q_PROPERTY(QColor backgroundColor MEMBER background_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor paperColor MEMBER paper_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkColor MEMBER ink_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor edgeColor MEMBER edge_ NOTIFY coloursChanged)
    // Item pixels per sheet mm, as fitted.
    Q_PROPERTY(double pxPerMm READ pxPerMm NOTIFY mappingChanged)
    // How many times the canvas was painted from a new template (tests wait for it).
    Q_PROPERTY(int revision READ revision NOTIFY mappingChanged)

public:
    explicit TemplateCanvas(QQuickItem* parent = nullptr);
    QObject* model() const;
    void setModel(QObject* model);
    double pxPerMm() const;
    int revision() const { return revision_; }
    Q_INVOKABLE QPointF toItem(double sheetX, double sheetY) const;
    Q_INVOKABLE QPointF toSheet(double itemX, double itemY) const;
    void paint(QPainter* painter) override;

signals:
    void pointerPressed(double x, double y, int modifiers);
    void pointerMoved(double x, double y);
    void pointerReleased(double x, double y);
    void modelChanged();
    void regionChanged();
    void coloursChanged();
    void mappingChanged();

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    void reload();
    QTransform transform() const; // sheet mm -> item pixels

    QPointer<DrawingModel> model_;
    QMetaObject::Connection changed_;
    SheetPicture picture_;
    double regionX_ = 0, regionY_ = 0, regionW_ = 100, regionH_ = 50;
    QColor background_, paper_, ink_, edge_;
    int revision_ = 0;
    bool stale_ = true; // the template changed while hidden
};

} // namespace ray::ui
