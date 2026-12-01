#include "sheet_item.h"

#include "drawing_model.h"

#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QStyleHints>
#include <QtGui/QWheelEvent>

#include <algorithm>
#include <cmath>
#include <set>

namespace ray::ui {

using namespace ray::drawing;

namespace {

constexpr double kFitMarginPx = 24;
constexpr double kMinScale = 0.05; // px per mm
constexpr double kMaxScale = 400;

bool boxEmpty(const Box3& b)
{
    return b.min.x > b.max.x || b.min.y > b.max.y;
}

QString idText(const ViewId& id)
{
    return QString::fromStdString(id.value.toString());
}

} // namespace

SheetItem::SheetItem(QQuickItem* parent) : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAntialiasing(true);
    setOpaquePainting(true);
    setFlag(ItemIsFocusScope, false);
    connect(this, &SheetItem::coloursChanged, this, [this] { update(); });
}

SheetItem::~SheetItem() = default;

QObject* SheetItem::model() const
{
    return model_;
}

void SheetItem::setModel(QObject* model)
{
    auto* m = qobject_cast<DrawingModel*>(model);
    if (m == model_)
        return;
    if (model_)
        disconnect(model_, nullptr, this, nullptr);
    model_ = m;
    if (model_) {
        connect(model_, &DrawingModel::sheetChanged, this, [this] { onSheetChanged(); });
        connect(model_, &DrawingModel::selectionChanged, this, [this] { update(); });
        connect(model_, &DrawingModel::openChanged, this, [this] { onSheetChanged(); });
    }
    onSheetChanged();
    emit modelChanged();
}

void SheetItem::onSheetChanged()
{
    const auto g = model_ ? model_->graphics() : nullptr;
    const Vec2 before = picture_.size();
    if (g)
        picture_.set(*g);
    else
        picture_.clear();
    // The preview of a committed drag stays until the sheet shows the view moved.
    if (!pending_.empty()) {
        bool moved = true;
        for (const PlacedView& v : g ? g->views : std::vector<PlacedView>{}) {
            if (idText(v.id) == pendingView_)
                moved = v.position.x != pendingFrom_.x || v.position.y != pendingFrom_.y;
        }
        if (moved)
            pending_.clear();
    }
    const QString open = model_ && model_->isOpen() ? model_->drawingId() : QString();
    if (open != openId_ || (fitted_ && (before.x != picture_.size().x || before.y != picture_.size().y))) {
        openId_ = open;
        fitToSheet();
    }
    update();
}

QTransform SheetItem::transform() const
{
    return sheetToDevice(picture_.size().y, scale_, origin_);
}

QPointF SheetItem::toSheet(QPointF p) const
{
    return QPointF((p.x() - origin_.x()) / scale_, picture_.size().y - (p.y() - origin_.y()) / scale_);
}

QPointF SheetItem::toItem(QPointF s) const
{
    return transform().map(s);
}

void SheetItem::fitToSheet()
{
    const Vec2 size = picture_.size();
    const double w = width() - 2 * kFitMarginPx, h = height() - 2 * kFitMarginPx;
    if (size.x <= 0 || size.y <= 0 || w <= 1 || h <= 1) {
        fitted_ = true;
        update();
        return;
    }
    scale_ = std::clamp(std::min(w / size.x, h / size.y), kMinScale, kMaxScale);
    origin_ = QPointF((width() - size.x * scale_) / 2, (height() - size.y * scale_) / 2);
    fitted_ = true;
    emit viewChanged();
    update();
}

void SheetItem::zoomBy(double factor)
{
    zoomAt(QPointF(width() / 2, height() / 2), factor);
}

void SheetItem::zoomAt(QPointF p, double factor)
{
    const QPointF s = toSheet(p);
    scale_ = std::clamp(scale_ * factor, kMinScale, kMaxScale);
    origin_ = QPointF(p.x() - s.x() * scale_, p.y() - (picture_.size().y - s.y()) * scale_);
    fitted_ = false;
    emit viewChanged();
    update();
}

void SheetItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size())
        fitToSheet();
}

QPointF SheetItem::constrained(const QString& id, QPointF delta) const
{
    const Sheet* s = model_ ? model_->sheet() : nullptr;
    const View* v = s != nullptr ? findView(*s, ViewId{Uuid::fromString(id.toStdString())}) : nullptr;
    if (v == nullptr || v->kind != ViewKind::Projected)
        return delta;
    // A projected view keeps its parent's y (left, right) or x (top, bottom).
    return v->side == Side::Left || v->side == Side::Right ? QPointF(delta.x(), 0) : QPointF(0, delta.y());
}

std::map<ViewId, QPointF> SheetItem::dragOffsets(QPointF delta) const
{
    std::map<ViewId, QPointF> out;
    const Sheet* s = model_ ? model_->sheet() : nullptr;
    if (s == nullptr || dragView_.isEmpty())
        return out;
    const ViewId moved{Uuid::fromString(dragView_.toStdString())};
    out[moved] = delta;
    // The views projected from a moved view follow it along their alignment, and theirs from them.
    for (bool changed = true; changed;) {
        changed = false;
        for (const View& v : s->views) {
            if (v.kind != ViewKind::Projected || !v.parent || out.count(v.id))
                continue;
            auto parent = out.find(*v.parent);
            if (parent == out.end())
                continue;
            const QPointF follow = v.side == Side::Left || v.side == Side::Right ? QPointF(0, parent->second.y())
                                                                                 : QPointF(parent->second.x(), 0);
            out[v.id] = follow;
            changed = true;
        }
    }
    return out;
}

void SheetItem::paint(QPainter* p)
{
    p->fillRect(boundingRect(), background_);
    if (!model_ || !model_->isOpen())
        return;
    const auto g = model_->graphics();
    if (!g)
        return;
    const QTransform t = transform();
    const QRectF paper = t.mapRect(QRectF(0, 0, g->size.x, g->size.y));
    p->fillRect(paper, paper_);
    p->setPen(QPen(edge_, 1));
    p->setBrush(Qt::NoBrush);
    p->drawRect(paper.adjusted(-0.5, -0.5, 0.5, 0.5));

    const std::map<ViewId, QPointF> offsets = drag_ == Drag::View ? dragOffsets(dragDelta_) : pending_;
    SheetStyle style;
    style.paper = paper_;
    style.ink = ink_;
    style.minimumPixel = true;
    style.fillPaper = false;
    p->save();
    p->setClipRect(paper);
    picture_.paint(*p, t, style, &offsets);
    p->restore();

    // The views' marks: out of date (dashed), failed (dashed, error colour), selected (solid).
    p->setRenderHint(QPainter::Antialiasing, true);
    const QString selected = model_->selectedView();
    for (const PlacedView& v : g->views) {
        QPointF off;
        if (auto it = offsets.find(v.id); it != offsets.end())
            off = it->second;
        const bool isSelected = idText(v.id) == selected;
        QRectF r;
        if (boxEmpty(v.box)) {
            const QPointF c = t.map(QPointF(v.position.x + off.x(), v.position.y + off.y()));
            r = QRectF(c.x() - 16, c.y() - 16, 32, 32);
        } else {
            r = t.mapRect(QRectF(v.box.min.x + off.x(), v.box.min.y + off.y(), v.box.max.x - v.box.min.x,
                                 v.box.max.y - v.box.min.y))
                    .adjusted(-6, -6, 6, 6);
        }
        if (!v.error.empty() || v.stale || v.missing) {
            QPen pen(v.error.empty() ? stale_ : error_, 1.5);
            pen.setStyle(Qt::DashLine);
            p->setPen(pen);
            p->drawRect(r);
        }
        if (isSelected) {
            p->setPen(QPen(selection_, 2));
            p->drawRect(r.adjusted(-2, -2, 2, 2));
        }
    }
}

void SheetItem::mousePressEvent(QMouseEvent* e)
{
    forceActiveFocus(Qt::MouseFocusReason);
    pressItem_ = e->position();
    lastItem_ = e->position();
    dragMoved_ = false;
    if (e->button() == Qt::MiddleButton || e->button() == Qt::RightButton ||
        (e->button() == Qt::LeftButton && spaceHeld_)) {
        drag_ = Drag::Pan;
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton || !model_) {
        e->ignore();
        return;
    }
    const QPointF s = toSheet(e->position());
    const QString id = model_->viewAt(s.x(), s.y());
    model_->setSelectedView(id);
    if (!id.isEmpty()) {
        drag_ = Drag::View;
        dragView_ = id;
        dragDelta_ = QPointF();
        emit draggingChanged();
    }
    e->accept();
}

void SheetItem::mouseMoveEvent(QMouseEvent* e)
{
    if (drag_ == Drag::Pan) {
        origin_ += e->position() - lastItem_;
        lastItem_ = e->position();
        fitted_ = false;
        emit viewChanged();
        update();
        return;
    }
    if (drag_ != Drag::View)
        return;
    const QPointF moved = e->position() - pressItem_;
    if (!dragMoved_ && std::abs(moved.x()) + std::abs(moved.y()) < QGuiApplication::styleHints()->startDragDistance())
        return;
    dragMoved_ = true;
    dragDelta_ = constrained(dragView_, QPointF(moved.x() / scale_, -moved.y() / scale_));
    update();
}

void SheetItem::mouseReleaseEvent(QMouseEvent* e)
{
    const Drag was = drag_;
    drag_ = Drag::None;
    if (was == Drag::View) {
        emit draggingChanged();
        const auto g = model_ ? model_->graphics() : nullptr;
        if (dragMoved_ && g && (dragDelta_.x() != 0 || dragDelta_.y() != 0)) {
            for (const PlacedView& v : g->views) {
                if (idText(v.id) != dragView_)
                    continue;
                pending_ = dragOffsets(dragDelta_);
                pendingView_ = dragView_;
                pendingFrom_ = v.position;
                model_->moveView(dragView_, v.position.x + dragDelta_.x(), v.position.y + dragDelta_.y());
                // Should the move fail, the preview goes after a moment.
                QTimer::singleShot(3000, this, [this] {
                    if (!pending_.empty()) {
                        pending_.clear();
                        update();
                    }
                });
            }
        }
        dragDelta_ = QPointF();
        update();
    }
    e->accept();
}

void SheetItem::wheelEvent(QWheelEvent* e)
{
    const double steps = e->angleDelta().y() / 120.0;
    if (steps == 0) {
        e->ignore();
        return;
    }
    zoomAt(e->position(), std::pow(1.2, steps));
    e->accept();
}

void SheetItem::nudge(double dx, double dy)
{
    if (!model_ || model_->selectedView().isEmpty())
        return;
    const auto g = model_->graphics();
    if (!g)
        return;
    const QString id = model_->selectedView();
    const QPointF step = constrained(id, QPointF(dx, dy));
    if (step.isNull())
        return;
    for (const PlacedView& v : g->views) {
        if (idText(v.id) == id)
            model_->moveView(id, v.position.x + step.x(), v.position.y + step.y());
    }
}

namespace {

bool claims(const QKeyEvent* e, bool hasSelection)
{
    const Qt::KeyboardModifiers mods = e->modifiers() & ~(Qt::KeypadModifier | Qt::ShiftModifier);
    if (mods != Qt::NoModifier)
        return false;
    switch (e->key()) {
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Delete:
    case Qt::Key_Escape:
        return hasSelection;
    case Qt::Key_F:
    case Qt::Key_Plus:
    case Qt::Key_Equal:
    case Qt::Key_Minus:
    case Qt::Key_Space:
        return true;
    default:
        return false;
    }
}

} // namespace

bool SheetItem::event(QEvent* e)
{
    if (e->type() == QEvent::ShortcutOverride) {
        auto* k = static_cast<QKeyEvent*>(e);
        if (claims(k, model_ && !model_->selectedView().isEmpty())) {
            e->accept();
            return true;
        }
    }
    return QQuickPaintedItem::event(e);
}

void SheetItem::keyPressEvent(QKeyEvent* e)
{
    if (!claims(e, model_ && !model_->selectedView().isEmpty())) {
        e->ignore();
        return;
    }
    const double step = (e->modifiers() & Qt::ShiftModifier) ? 10.0 : 1.0;
    switch (e->key()) {
    case Qt::Key_Left:
        nudge(-step, 0);
        break;
    case Qt::Key_Right:
        nudge(step, 0);
        break;
    case Qt::Key_Up:
        nudge(0, step);
        break;
    case Qt::Key_Down:
        nudge(0, -step);
        break;
    case Qt::Key_Delete:
        if (model_)
            model_->removeView(model_->selectedView());
        break;
    case Qt::Key_Escape:
        if (model_)
            model_->setSelectedView(QString());
        break;
    case Qt::Key_F:
        fitToSheet();
        break;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        zoomBy(1.25);
        break;
    case Qt::Key_Minus:
        zoomBy(0.8);
        break;
    case Qt::Key_Space:
        if (!e->isAutoRepeat())
            spaceHeld_ = true;
        break;
    default:
        break;
    }
    e->accept();
}

void SheetItem::keyReleaseEvent(QKeyEvent* e)
{
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        spaceHeld_ = false;
        e->accept();
        return;
    }
    QQuickPaintedItem::keyReleaseEvent(e);
}

void SheetItem::focusOutEvent(QFocusEvent* e)
{
    spaceHeld_ = false;
    QQuickPaintedItem::focusOutEvent(e);
}

} // namespace ray::ui
