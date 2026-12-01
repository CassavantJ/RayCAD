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
//   Annotate   a press on an annotation's box selects it (Ctrl or Shift: adds it, or takes it out); a drag moves its
//              text with a live preview made on a worker and commits one drawing.annotation.move on release; a
//              double-click asks the view to edit it (on the title block, away from views: its field or revision
//              row, DrawingModel::titleEditRequested). Arrows nudge the selected annotation's text, Delete removes
//              the selected annotations (one step). Broken annotations are drawn in the error colour and say why in
//              a tooltip (hoverTip). While an annotation tool is active (DrawingModel::tool) the pointer is a
//              crosshair: the hover is snapped (DrawingModel::toolHover, `snapRadius` pixels at the current zoom)
//              and marked (a square on a vertex, a triangle on a midpoint, a ringed cross on a centre, the edge
//              itself drawn over), the annotation being placed is previewed, a left click goes to toolClick, Enter
//              to finishTool, Esc to cancelTool.
//   Views      (drawing_views.cpp) the section and detail tools take clicks like the annotation tools; Ctrl held frees
//              a cutting line from horizontal and vertical, a detail's radius can be dragged out from its centre,
//              Shift+F turns the section being placed (or the selected one) round. The selected section view's
//              cutting line has a grip at each end, the selected detail view's circle one at its centre and one on
//              its rim, drawn on the parent: a drag moves them with a live outline and commits one edit on release
//              (a cut end stays horizontal or vertical with the other unless Ctrl is held). The one selected linear
//              dimension has a grip on its dimension line: a drag moves the line square to it (a live outline), its
//              text riding on it, one edit on release (DrawingModel::Grip::Kind::DimLine).
//   Cursors    a crosshair while a tool is active, an open hand while Space is held, a closed hand while panning,
//              the move cursor over a view, an annotation or a grip that a drag moves (a detail's rim grip: the
//              resize cursor).
// Colours are properties (QML binds them to Theme tokens); nothing here names a colour of its own.
#pragma once

#include "drawing_model.h"
#include "sheet_painter.h"

#include <QtCore/QPointer>
#include <QtGui/QColor>
#include <QtQml/QQmlEngine>
#include <QtQuick/QQuickPaintedItem>

#include <algorithm>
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
    Q_PROPERTY(QColor snapColor MEMBER snap_ NOTIFY coloursChanged)          // the snap marker
    Q_PROPERTY(QColor previewColor MEMBER previewInk_ NOTIFY coloursChanged) // the annotation being placed
    // The snap tolerance in item pixels (QML scales it with the UI).
    Q_PROPERTY(double snapRadius MEMBER snapRadius_ NOTIFY coloursChanged)
    Q_PROPERTY(double zoom READ zoom NOTIFY viewChanged) // device pixels per sheet mm
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)
    // What the pointer is over says (a broken annotation: why), and where (item coordinates); "" nothing.
    Q_PROPERTY(QString hoverTip READ hoverTip NOTIFY hoverChanged)
    Q_PROPERTY(QPointF hoverPoint READ hoverPoint NOTIFY hoverChanged)

public:
    explicit SheetItem(QQuickItem* parent = nullptr);
    ~SheetItem() override;

    QObject* model() const;
    void setModel(QObject* model);
    double zoom() const { return scale_; }
    bool dragging() const { return drag_ == Drag::View || drag_ == Drag::Annotation || drag_ == Drag::Grip; }
    QString hoverTip() const { return hoverTip_; }
    QPointF hoverPoint() const { return hoverPoint_; }
    // The snap tolerance in sheet mm at the current zoom.
    double snapToleranceMm() const { return snapRadius_ / std::max(scale_, 1e-9); }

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
    void hoverChanged();

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    bool event(QEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;

private:
    enum class Drag { None, Pan, View, Annotation, Grip };
    void onSheetChanged();
    void onPreviewChanged();
    void updateHover(QPointF itemPoint);
    void updateCursor();
    void setHoverTip(const QString& tip, QPointF at);
    bool toolActive() const;
    bool hasSelection() const; // a view or annotations
    void paintSnap(QPainter* p, const QTransform& t) const;
    void zoomAt(QPointF itemPoint, double factor);
    QTransform transform() const;
    // The offsets in sheet mm of the dragged view and the views that follow it, for a drag of `delta`.
    std::map<drawing::ViewId, QPointF> dragOffsets(QPointF delta) const;
    QPointF constrained(const QString& id, QPointF delta) const;
    void nudge(double dx, double dy);
    // The grip of the selected view under an item point (within a few pixels), if any.
    std::optional<DrawingModel::Grip> gripAt(QPointF itemPoint) const;
    void paintGrips(QPainter* p, const QTransform& t) const;

    QPointer<DrawingModel> model_;
    SheetPicture picture_;
    SheetPicture previewPicture_;
    QColor background_, paper_, ink_, edge_, stale_, error_, selection_, snap_, previewInk_;
    double snapRadius_ = 10;
    QString hoverTip_;
    QPointF hoverPoint_;
    QString hoverAnnotation_; // the annotation under the pointer (no tool), "" none
    bool hoverDraggable_ = false;
    std::optional<DrawingModel::Grip> hoverGrip_; // the grip under the pointer
    std::optional<DrawingModel::Grip> dragGrip_;  // the grip being dragged
    QPointF gripTo_;                              // sheet mm: where it is dragged to
    bool gripFree_ = false;                       // Ctrl held while dragging it
    int pressStage_ = -1;                         // the view tool's stage when the button went down
    QString dragAnnotation_;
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
