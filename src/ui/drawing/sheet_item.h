// SheetItem (QML element; feature-gaps.md 2.4): the open drawing's sheet on screen (qml/drawing/DrawingView.qml).
//
//   Paint      the paper with its edge, the sheet's vector graphics (sheet_painter.h) in the theme's ink, the selected
//              view's box in the selection colour; a view still being made from the model has a dashed outline in
//              the stale colour (its old lines stay until the new ones come; the view's status line says "Updating
//              views...").
//   Navigate   wheel: zoom about the cursor; middle drag, right drag or Space + left drag: pan. fitToSheet() on open
//              and when the item is resized.
//   Views      a left press on a view's box selects it; a drag moves it with a live preview (projected views only
//              along their parent's axis, and the views projected from it follow) and commits one drawing.view.move
//              on release. Keys: arrows nudge the selected view by 1 mm (Shift: 10 mm), Delete removes it, F fits the
//              sheet, + and - zoom, Esc clears the selection.
// Colours are properties (QML binds them to Theme tokens); nothing here names a colour of its own.
#pragma once

#include "sheet_painter.h"

#include <QtCore/QPointer>
#include <QtGui/QColor>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickPaintedItem>

#include <map>

namespace ray::ui {

class DrawingModel;

class SheetItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QObject* model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QColor backgroundColor MEMBER background_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor paperColor MEMBER paper_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkColor MEMBER ink_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor edgeColor MEMBER edge_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor staleColor MEMBER stale_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor errorColor MEMBER error_ NOTIFY coloursChanged)
    Q_PROPERTY(QColor selectionColor MEMBER selection_ NOTIFY coloursChanged)
    Q_PROPERTY(double zoom READ zoom NOTIFY viewChanged) // device pixels per sheet mm
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)

public:
    explicit SheetItem(QQuickItem* parent = nullptr);
    ~SheetItem() override;

    QObject* model() const;
    void setModel(QObject* model);
    double zoom() const { return scale_; }
    bool dragging() const { return drag_ == Drag::View; }

    Q_INVOKABLE void fitToSheet();
    Q_INVOKABLE void zoomBy(double factor); // about the item's centre
    // Sheet mm <-> item coordinates.
    Q_INVOKABLE QPointF toSheet(QPointF itemPoint) const;
    Q_INVOKABLE QPointF toItem(QPointF sheetPoint) const;

    void paint(QPainter* painter) override;

signals:
    void modelChanged();
    void coloursChanged();
    void viewChanged();
    void draggingChanged();

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    enum class Drag { None, Pan, View };
    void onSheetChanged();
    void zoomAt(QPointF itemPoint, double factor);
    QTransform transform() const;
    // The offsets in sheet mm of the dragged view and the views that follow it, for a drag of `delta`.
    std::map<drawing::ViewId, QPointF> dragOffsets(QPointF delta) const;
    QPointF constrained(const QString& id, QPointF delta) const;
    void nudge(double dx, double dy);

    QPointer<DrawingModel> model_;
    SheetPicture picture_;
    QColor background_, paper_, ink_, edge_, stale_, error_, selection_;
    double scale_ = 1;    // device px per mm
    QPointF origin_;      // the item point of the sheet's top-left corner
    bool fitted_ = false; // follows the item's size until the user pans or zooms
    QString openId_;      // the drawing fitted for
    Drag drag_ = Drag::None;
    QPointF pressItem_;
    QPointF lastItem_;
    QString dragView_;
    QPointF dragDelta_; // sheet mm
    bool dragMoved_ = false;
    bool spaceHeld_ = false;
    // After a drag is committed, the preview stays until the sheet shows the move.
    std::map<drawing::ViewId, QPointF> pending_;
    QString pendingView_;
    Vec2 pendingFrom_{};
};

} // namespace ray::ui
