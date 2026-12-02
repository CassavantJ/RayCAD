#include "template_canvas.h"

#include "drawing_model.h"

#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>

#include <algorithm>

namespace ray::ui {

TemplateCanvas::TemplateCanvas(QQuickItem* parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    connect(this, &TemplateCanvas::regionChanged, this, [this] {
        emit mappingChanged();
        update();
    });
    connect(this, &TemplateCanvas::coloursChanged, this, [this] { update(); });
}

QObject* TemplateCanvas::model() const
{
    return model_.data();
}

void TemplateCanvas::setModel(QObject* model)
{
    auto* m = qobject_cast<DrawingModel*>(model);
    if (m == model_)
        return;
    disconnect(changed_);
    model_ = m;
    if (m != nullptr)
        changed_ = connect(m, &DrawingModel::drawingChanged, this, &TemplateCanvas::reload);
    emit modelChanged();
    reload();
}

void TemplateCanvas::reload()
{
    // Hidden (the editor closed): made when shown again.
    if (!isVisible()) {
        stale_ = true;
        return;
    }
    stale_ = false;
    const auto g = model_ ? model_->templateGraphics() : nullptr;
    if (g)
        picture_.set(*g);
    else
        picture_.clear();
    ++revision_;
    emit mappingChanged();
    update();
}

double TemplateCanvas::pxPerMm() const
{
    if (!(regionW_ > 0) || !(regionH_ > 0) || width() <= 0 || height() <= 0)
        return 1;
    return std::min(width() / regionW_, height() / regionH_);
}

QTransform TemplateCanvas::transform() const
{
    const double k = pxPerMm();
    // The region centred in the item; its top (regionY + regionHeight) at the top.
    const double left = (width() - regionW_ * k) / 2, top = (height() - regionH_ * k) / 2;
    return QTransform(k, 0, 0, -k, left - regionX_ * k, top + (regionY_ + regionH_) * k);
}

QPointF TemplateCanvas::toItem(double sheetX, double sheetY) const
{
    return transform().map(QPointF(sheetX, sheetY));
}

QPointF TemplateCanvas::toSheet(double itemX, double itemY) const
{
    return transform().inverted().map(QPointF(itemX, itemY));
}

void TemplateCanvas::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        emit mappingChanged();
        update();
    }
}

void TemplateCanvas::itemChange(ItemChange change, const ItemChangeData& value)
{
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged && value.boolValue && stale_)
        reload();
}

void TemplateCanvas::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) {
        e->ignore();
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    setKeepMouseGrab(true);
    emit pointerPressed(e->position().x(), e->position().y(), static_cast<int>(e->modifiers()));
    e->accept();
}

void TemplateCanvas::mouseMoveEvent(QMouseEvent* e)
{
    emit pointerMoved(e->position().x(), e->position().y());
    e->accept();
}

void TemplateCanvas::mouseReleaseEvent(QMouseEvent* e)
{
    setKeepMouseGrab(false);
    emit pointerReleased(e->position().x(), e->position().y());
    e->accept();
}

void TemplateCanvas::paint(QPainter* p)
{
    p->fillRect(QRectF(0, 0, width(), height()), background_);
    if (picture_.empty())
        return;
    const QTransform t = transform();
    const QRectF region = t.mapRect(QRectF(regionX_, regionY_, regionW_, regionH_));
    p->save();
    p->fillRect(region, paper_);
    p->setPen(QPen(edge_, 1));
    p->drawRect(region);
    p->setClipRect(region);
    SheetStyle style;
    style.paper = paper_;
    style.ink = ink_;
    style.minimumPixel = true;
    style.fillPaper = false;
    picture_.paint(*p, t, style);
    p->restore();
}

} // namespace ray::ui
