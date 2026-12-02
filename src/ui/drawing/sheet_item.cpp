#include "sheet_item.h"

#include "drawing_model.h"

#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPolygonF>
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

template <class IdType>
QString idText(const IdType& id)
{
    return QString::fromStdString(id.value.toString());
}

} // namespace

SheetItem::SheetItem(QQuickItem* parent) : QQuickPaintedItem(parent)
{
    setAcceptedMouseButtons(Qt::LeftButton | Qt::MiddleButton | Qt::RightButton);
    setAcceptHoverEvents(true);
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
        connect(model_, &DrawingModel::snapChanged, this, [this] { update(); });
        connect(model_, &DrawingModel::previewChanged, this, [this] { onPreviewChanged(); });
        connect(model_, &DrawingModel::toolChanged, this, [this] {
            updateCursor();
            update();
        });
    }
    onSheetChanged();
    onPreviewChanged();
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
    if (v == nullptr)
        return delta;
    // A projected view (and a section through a level cut) keeps its parent's y (moves along x) or x (along y); an
    // auxiliary view slides along its edge's normal.
    switch (alignment(*s, *v)) {
    case AlignAxis::X:
        return QPointF(delta.x(), 0);
    case AlignAxis::Y:
        return QPointF(0, delta.y());
    case AlignAxis::Along:
        if (const auto dir = alignDirection(*s, *v)) {
            const double k = delta.x() * dir->x + delta.y() * dir->y;
            return QPointF(k * dir->x, k * dir->y);
        }
        break;
    case AlignAxis::Free:
        break;
    }
    return delta;
}

std::map<ViewId, QPointF> SheetItem::dragOffsets(QPointF delta) const
{
    std::map<ViewId, QPointF> out;
    const Sheet* s = model_ ? model_->sheet() : nullptr;
    if (s == nullptr || dragView_.isEmpty())
        return out;
    const ViewId moved{Uuid::fromString(dragView_.toStdString())};
    out[moved] = delta;
    // The views lined up with a moved view (projected from it, sections through a level cut of it, auxiliary views of
    // it) follow it across their alignment, and theirs from them.
    for (bool changed = true; changed;) {
        changed = false;
        for (const View& v : s->views) {
            const AlignAxis axis = alignment(*s, v);
            if (axis == AlignAxis::Free || !v.parent || out.count(v.id))
                continue;
            auto parent = out.find(*v.parent);
            if (parent == out.end())
                continue;
            QPointF follow;
            if (axis == AlignAxis::X) {
                follow = QPointF(0, parent->second.y());
            } else if (axis == AlignAxis::Y) {
                follow = QPointF(parent->second.x(), 0);
            } else if (const auto dir = alignDirection(*s, v)) {
                // Its parent's move less the part along its own direction.
                const QPointF p = parent->second;
                const double k = p.x() * dir->x + p.y() * dir->y;
                follow = QPointF(p.x() - k * dir->x, p.y() - k * dir->y);
            }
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
    style.broken = error_; // a broken annotation in the theme's error colour (PDF: ink, dashed, "?")
    style.minimumPixel = true;
    style.fillPaper = false;
    // The selected annotations in the selection colour; the one a preview stands for is not drawn.
    std::map<AnnotationId, QColor> colours;
    for (const QString& id : model_->selectedAnnotations())
        colours[AnnotationId{Uuid::fromString(id.toStdString())}] = selection_;
    std::set<AnnotationId> hidden;
    if (const auto of = model_->previewOf(); of && !previewPicture_.empty())
        hidden.insert(*of);
    SheetPaintOptions options;
    options.viewOffsets = &offsets;
    options.annotationColours = &colours;
    options.hiddenAnnotations = &hidden;
    p->save();
    p->setClipRect(paper);
    picture_.paint(*p, t, style, options);
    if (!previewPicture_.empty()) {
        SheetStyle ps = style;
        ps.ink = previewInk_;
        ps.broken = previewInk_;
        previewPicture_.paint(*p, t, ps);
    }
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
        if (!v.error.empty() || !v.brokenRef.empty() || v.stale || v.missing) {
            QPen pen(v.error.empty() && v.brokenRef.empty() ? stale_ : error_, 1.5);
            pen.setStyle(Qt::DashLine);
            p->setPen(pen);
            p->drawRect(r);
        }
        if (isSelected) {
            p->setPen(QPen(selection_, 2));
            p->drawRect(r.adjusted(-2, -2, 2, 2));
        }
    }
    // The selected annotations' boxes (thin), and the one under the pointer (dotted).
    const QStringList selectedAnnotations = model_->selectedAnnotations();
    for (const PlacedAnnotation& a : g->annotations) {
        if (boxEmpty(a.box))
            continue;
        const QString id = idText(a.id);
        const bool sel = selectedAnnotations.contains(id);
        const bool hov = !sel && id == hoverAnnotation_ && drag_ == Drag::None;
        if (!sel && !hov)
            continue;
        QPointF off;
        if (auto it = offsets.find(a.view); it != offsets.end())
            off = it->second;
        const QRectF r = t.mapRect(QRectF(a.box.min.x + off.x(), a.box.min.y + off.y(), a.box.max.x - a.box.min.x,
                                          a.box.max.y - a.box.min.y))
                             .adjusted(-3, -3, 3, 3);
        QPen pen(a.status == AnnotationStatus::Broken ? error_ : selection_, 1);
        pen.setStyle(sel ? Qt::SolidLine : Qt::DotLine);
        p->setPen(pen);
        p->setBrush(Qt::NoBrush);
        p->drawRect(r);
    }
    if (toolActive())
        paintSnap(p, t);
    else
        paintGrips(p, t);
}

std::optional<DrawingModel::Grip> SheetItem::gripAt(QPointF itemPoint) const
{
    if (!model_ || toolActive())
        return std::nullopt;
    const QTransform t = transform();
    const double reach = std::max(6.0, snapRadius_ * 0.6);
    std::optional<DrawingModel::Grip> best;
    double bestDistance = 0;
    for (const DrawingModel::Grip& g : model_->grips()) {
        const QPointF at = t.map(QPointF(g.at.x, g.at.y));
        const double dist = std::hypot(at.x() - itemPoint.x(), at.y() - itemPoint.y());
        if (dist <= reach && (!best || dist < bestDistance)) {
            best = g;
            bestDistance = dist;
        }
    }
    return best;
}

void SheetItem::paintGrips(QPainter* p, const QTransform& t) const
{
    if (!model_)
        return;
    p->setRenderHint(QPainter::Antialiasing, true);
    // While a grip is dragged: what it makes, the cutting line or the circle, in the selection colour.
    if (drag_ == Drag::Grip && dragGrip_ && dragMoved_) {
        if (const auto shape = model_->gripPreview(*dragGrip_, {gripTo_.x(), gripTo_.y()}, gripFree_)) {
            QPen pen(selection_, 2);
            pen.setStyle(Qt::DashDotLine);
            p->setPen(pen);
            p->setBrush(Qt::NoBrush);
            if (shape->circle) {
                const QPointF c = t.map(QPointF(shape->centre.x, shape->centre.y));
                p->drawEllipse(c, shape->radius * scale_, shape->radius * scale_);
            } else {
                p->drawLine(t.map(QPointF(shape->a.x, shape->a.y)), t.map(QPointF(shape->b.x, shape->b.y)));
            }
        }
    }
    const double r = std::max(4.0, snapRadius_ * 0.4);
    for (const DrawingModel::Grip& g : model_->grips()) {
        const QPointF at = t.map(QPointF(g.at.x, g.at.y));
        const bool hot = (hoverGrip_ && hoverGrip_->kind == g.kind) || (dragGrip_ && dragGrip_->kind == g.kind);
        p->setPen(QPen(selection_, hot ? 2.5 : 1.5));
        p->setBrush(hot ? QBrush(selection_) : QBrush(paper_));
        p->drawRect(QRectF(at.x() - r, at.y() - r, 2 * r, 2 * r));
    }
}

void SheetItem::paintSnap(QPainter* p, const QTransform& t) const
{
    const auto& snap = model_->snap();
    if (!snap)
        return;
    using S = api::drawing::PickCandidate::Shape;
    const double r = std::max(4.0, snapRadius_ * 0.6);
    QPen pen(snap_, 2);
    pen.setCapStyle(Qt::RoundCap);
    p->setRenderHint(QPainter::Antialiasing, true);
    p->setPen(pen);
    p->setBrush(Qt::NoBrush);
    const QPointF at = t.map(QPointF(snap->at.x, snap->at.y));
    if (snap->shape == S::Point) {
        if (snap->point == RefPoint::Mid) { // a midpoint: a triangle
            QPolygonF tri;
            tri << QPointF(at.x(), at.y() - r) << QPointF(at.x() + r * 0.87, at.y() + r * 0.5)
                << QPointF(at.x() - r * 0.87, at.y() + r * 0.5) << QPointF(at.x(), at.y() - r);
            p->drawPolyline(tri);
        } else if (snap->point == RefPoint::Centre) { // a centre: a ring with a cross
            p->drawEllipse(at, r, r);
            p->drawLine(at - QPointF(r * 1.5, 0), at + QPointF(r * 1.5, 0));
            p->drawLine(at - QPointF(0, r * 1.5), at + QPointF(0, r * 1.5));
        } else { // a vertex: a square
            p->drawRect(QRectF(at.x() - r * 0.8, at.y() - r * 0.8, r * 1.6, r * 1.6));
        }
        return;
    }
    // A whole edge: drawn over, and a dot where the pointer is on it.
    QPen edge(snap_, 3);
    edge.setCapStyle(Qt::RoundCap);
    p->setPen(edge);
    if (snap->shape == S::Line) {
        p->drawLine(t.map(QPointF(snap->a.x, snap->a.y)), t.map(QPointF(snap->b.x, snap->b.y)));
    } else if (snap->shape == S::Circle || snap->shape == S::Arc) {
        const QPointF c = t.map(QPointF(snap->centre.x, snap->centre.y));
        const double rr = snap->radius * scale_;
        p->drawEllipse(c, rr, rr);
    }
    p->setPen(Qt::NoPen);
    p->setBrush(snap_);
    p->drawEllipse(at, 3, 3);
}

bool SheetItem::toolActive() const
{
    return model_ && !model_->tool().isEmpty();
}

bool SheetItem::hasSelection() const
{
    return model_ && (!model_->selectedView().isEmpty() || !model_->selectedAnnotations().isEmpty());
}

void SheetItem::onPreviewChanged()
{
    const auto g = model_ ? model_->preview() : nullptr;
    if (g)
        previewPicture_.set(*g);
    else
        previewPicture_.clear();
    update();
}

void SheetItem::setHoverTip(const QString& tip, QPointF at)
{
    if (tip == hoverTip_ && (tip.isEmpty() || at == hoverPoint_))
        return;
    hoverTip_ = tip;
    hoverPoint_ = at;
    emit hoverChanged();
}

void SheetItem::updateCursor()
{
    if (drag_ == Drag::Pan)
        setCursor(Qt::ClosedHandCursor);
    else if (spaceHeld_)
        setCursor(Qt::OpenHandCursor);
    else if (toolActive())
        setCursor(Qt::CrossCursor);
    else if ((drag_ == Drag::Grip && dragGrip_) || (drag_ == Drag::None && hoverGrip_)) {
        // A grip: a detail's rim resizes its circle (sideways: the grip is at its right); the others move.
        const auto kind = (drag_ == Drag::Grip ? dragGrip_ : hoverGrip_)->kind;
        // A dimension line moves square to itself.
        const auto shape = kind == DrawingModel::Grip::Kind::DimLine && model_
                               ? model_->gripPreview(drag_ == Drag::Grip ? *dragGrip_ : *hoverGrip_,
                                                     (drag_ == Drag::Grip ? dragGrip_ : hoverGrip_)->at, false)
                               : std::nullopt;
        if (shape)
            setCursor(std::abs(shape->b.x - shape->a.x) >= std::abs(shape->b.y - shape->a.y) ? Qt::SizeVerCursor
                                                                                             : Qt::SizeHorCursor);
        else
            setCursor(kind == DrawingModel::Grip::Kind::DetailRim ? Qt::SizeHorCursor : Qt::SizeAllCursor);
    } else if (drag_ == Drag::View || drag_ == Drag::Annotation || hoverDraggable_)
        setCursor(Qt::SizeAllCursor);
    else
        setCursor(Qt::ArrowCursor);
}

void SheetItem::updateHover(QPointF itemPoint)
{
    if (!model_ || !model_->isOpen())
        return;
    const QPointF s = toSheet(itemPoint);
    if (toolActive()) {
        hoverGrip_.reset();
        hoverDraggable_ = false;
        if (!hoverAnnotation_.isEmpty()) {
            hoverAnnotation_.clear();
            update();
        }
        setHoverTip(QString(), itemPoint);
        model_->toolHover(s.x(), s.y(), snapToleranceMm());
        updateCursor();
        return;
    }
    const auto grip = gripAt(itemPoint);
    if (grip.has_value() != hoverGrip_.has_value() || (grip && grip->kind != hoverGrip_->kind)) {
        hoverGrip_ = grip;
        update();
    }
    const QString ann = model_->annotationAt(s.x(), s.y(), 2.0 / std::max(scale_, 1e-9));
    QString tip;
    if (!ann.isEmpty()) {
        for (const QVariant& v : model_->annotations()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("id")).toString() == ann &&
                m.value(QStringLiteral("status")).toString() == QLatin1String("broken"))
                tip = tr("Needs attention: %1").arg(m.value(QStringLiteral("reason")).toString());
        }
    }
    setHoverTip(tip, itemPoint);
    if (ann != hoverAnnotation_) {
        hoverAnnotation_ = ann;
        update();
    }
    hoverDraggable_ = !ann.isEmpty() || !model_->viewAt(s.x(), s.y()).isEmpty();
    updateCursor();
}

void SheetItem::hoverMoveEvent(QHoverEvent* e)
{
    lastItem_ = e->position();
    if (model_ && toolActive())
        model_->setToolFree((e->modifiers() & Qt::ControlModifier) != 0);
    updateHover(e->position());
    QQuickPaintedItem::hoverMoveEvent(e);
}

void SheetItem::hoverLeaveEvent(QHoverEvent* e)
{
    hoverDraggable_ = false;
    if (hoverGrip_) {
        hoverGrip_.reset();
        update();
    }
    setHoverTip(QString(), QPointF());
    if (!hoverAnnotation_.isEmpty()) {
        hoverAnnotation_.clear();
        update();
    }
    QQuickPaintedItem::hoverLeaveEvent(e);
}

void SheetItem::mouseDoubleClickEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton || !model_ || toolActive()) {
        QQuickPaintedItem::mouseDoubleClickEvent(e);
        return;
    }
    const QPointF s = toSheet(e->position());
    const QString ann = model_->annotationAt(s.x(), s.y(), 2.0 / std::max(scale_, 1e-9));
    if (!ann.isEmpty()) {
        model_->selectAnnotation(ann, false);
        emit model_->editRequested(ann);
    } else if (model_->viewAt(s.x(), s.y()).isEmpty()) {
        // The title block: the panel opens at the field (or revision row) under the pointer.
        const QVariantMap cell = model_->titleCellAt(s.x(), s.y());
        if (!cell.isEmpty())
            emit model_->titleEditRequested(
                cell.value(QStringLiteral("field")).toString(),
                cell.contains(QStringLiteral("revision")) ? cell.value(QStringLiteral("revision")).toInt() : -1);
    }
    e->accept();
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
        updateCursor();
        e->accept();
        return;
    }
    if (e->button() != Qt::LeftButton || !model_) {
        e->ignore();
        return;
    }
    const QPointF s = toSheet(e->position());
    if (toolActive()) {
        // The tool takes the click: a pick, or where the text goes (a detail's centre: a drag from it gives the
        // radius on release).
        model_->setToolFree((e->modifiers() & Qt::ControlModifier) != 0);
        pressStage_ = model_->toolTakesDrag() ? model_->toolStage() : -1;
        model_->toolClick(s.x(), s.y(), snapToleranceMm());
        e->accept();
        return;
    }
    if (const auto grip = gripAt(e->position())) {
        // A grip of the selected section or detail view.
        drag_ = Drag::Grip;
        dragGrip_ = grip;
        gripTo_ = s;
        gripFree_ = (e->modifiers() & Qt::ControlModifier) != 0;
        emit draggingChanged();
        updateCursor();
        update();
        e->accept();
        return;
    }
    const bool add = (e->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) != 0;
    const QString ann = model_->annotationAt(s.x(), s.y(), 2.0 / std::max(scale_, 1e-9));
    if (!ann.isEmpty()) {
        model_->selectAnnotation(ann, add);
        if (!add && model_->selectedAnnotations().contains(ann)) {
            drag_ = Drag::Annotation;
            dragAnnotation_ = ann;
            dragDelta_ = QPointF();
            emit draggingChanged();
        }
        updateCursor();
        e->accept();
        return;
    }
    if (add) {
        e->accept();
        return; // nothing added
    }
    model_->setSelectedAnnotations({});
    const QString id = model_->viewAt(s.x(), s.y());
    model_->setSelectedView(id);
    if (!id.isEmpty()) {
        drag_ = Drag::View;
        dragView_ = id;
        dragDelta_ = QPointF();
        emit draggingChanged();
    }
    updateCursor();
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
    if (drag_ == Drag::None) {
        // A press the tool took (or none): the pointer still snaps and previews as it moves.
        if (toolActive() && model_) {
            model_->setToolFree((e->modifiers() & Qt::ControlModifier) != 0);
            updateHover(e->position());
        }
        return;
    }
    if (drag_ == Drag::Grip) {
        const QPointF moved = e->position() - pressItem_;
        if (!dragMoved_ &&
            std::abs(moved.x()) + std::abs(moved.y()) < QGuiApplication::styleHints()->startDragDistance())
            return;
        dragMoved_ = true;
        gripTo_ = toSheet(e->position());
        gripFree_ = (e->modifiers() & Qt::ControlModifier) != 0;
        update();
        return;
    }
    const QPointF moved = e->position() - pressItem_;
    if (!dragMoved_ && std::abs(moved.x()) + std::abs(moved.y()) < QGuiApplication::styleHints()->startDragDistance())
        return;
    dragMoved_ = true;
    if (drag_ == Drag::Annotation) {
        dragDelta_ = QPointF(moved.x() / scale_, -moved.y() / scale_);
        if (model_)
            model_->dragPreview(dragAnnotation_, dragDelta_.x(), dragDelta_.y());
        update();
        return;
    }
    dragDelta_ = constrained(dragView_, QPointF(moved.x() / scale_, -moved.y() / scale_));
    update();
}

void SheetItem::mouseReleaseEvent(QMouseEvent* e)
{
    const Drag was = drag_;
    drag_ = Drag::None;
    if (was == Drag::None && toolActive() && model_ && pressStage_ == 1 && e->button() == Qt::LeftButton) {
        // A detail's centre pressed and dragged out: the release gives its radius.
        const QPointF moved = e->position() - pressItem_;
        if (std::abs(moved.x()) + std::abs(moved.y()) >= QGuiApplication::styleHints()->startDragDistance()) {
            const QPointF s = toSheet(e->position());
            model_->toolClick(s.x(), s.y(), snapToleranceMm());
        }
    }
    pressStage_ = -1;
    if (was == Drag::Grip) {
        emit draggingChanged();
        if (model_ && dragGrip_ && dragMoved_)
            model_->dropGrip(*dragGrip_, {gripTo_.x(), gripTo_.y()}, gripFree_);
        dragGrip_.reset();
        updateCursor();
        update();
        e->accept();
        return;
    }
    if (was == Drag::Annotation) {
        emit draggingChanged();
        if (model_) {
            if (dragMoved_ && (dragDelta_.x() != 0 || dragDelta_.y() != 0))
                model_->moveAnnotation(dragAnnotation_, dragDelta_.x(), dragDelta_.y());
            else
                model_->endDragPreview();
        }
        dragDelta_ = QPointF();
        updateCursor();
        update();
        e->accept();
        return;
    }
    if (was == Drag::Pan)
        updateCursor();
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
    if (!model_)
        return;
    if (model_->selectedAnnotations().size() == 1) {
        model_->moveAnnotation(model_->selectedAnnotations().front(), dx, dy); // its text
        return;
    }
    if (model_->selectedView().isEmpty())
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

bool claims(const QKeyEvent* e, bool hasSelection, bool tool, bool canFlip)
{
    const Qt::KeyboardModifiers mods = e->modifiers() & ~(Qt::KeypadModifier | Qt::ShiftModifier);
    if (mods != Qt::NoModifier)
        return false;
    if (e->key() == Qt::Key_F && (e->modifiers() & Qt::ShiftModifier) && canFlip)
        return true; // Shift+F: the section looks the other way
    switch (e->key()) {
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Delete:
        return hasSelection && !tool;
    case Qt::Key_Escape:
        return hasSelection || tool;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return tool;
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
        if (claims(k, hasSelection(), toolActive(), model_ && model_->canFlip())) {
            e->accept();
            return true;
        }
    }
    return QQuickPaintedItem::event(e);
}

void SheetItem::keyPressEvent(QKeyEvent* e)
{
    if (!claims(e, hasSelection(), toolActive(), model_ && model_->canFlip())) {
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
            model_->removeSelected(); // the selected annotations (one step), else the view
        break;
    case Qt::Key_Escape:
        if (model_ && toolActive())
            model_->cancelTool();
        else if (model_)
            model_->clearSelection();
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (model_)
            model_->finishTool();
        break;
    case Qt::Key_F:
        if ((e->modifiers() & Qt::ShiftModifier) && model_ && model_->canFlip())
            model_->flip();
        else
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
        if (!e->isAutoRepeat()) {
            spaceHeld_ = true;
            updateCursor();
        }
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
        updateCursor();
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
