#include "layout_audit.h"

#include "a11y_audit.h" // itemPath

#include <QtCore/QMetaObject>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>

#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>

namespace ray::test {

namespace {

constexpr double kSlack = 1.0; // pixels of rounding allowed

bool isText(const QQuickItem* item)
{
    return item->inherits("QQuickText") || item->inherits("QQuickTextInput") || item->inherits("QQuickTextEdit");
}

bool isControl(const QQuickItem* item)
{
    return item->inherits("QQuickControl") || item->inherits("QQuickTextInput") || item->inherits("QQuickTextEdit");
}

// A floating panel: a PanelBase (panels/PanelBase.qml) or a type made from one.
bool isPanel(const QQuickItem* item)
{
    for (const QMetaObject* mo = item->metaObject(); mo != nullptr; mo = mo->superClass()) {
        if (QLatin1String(mo->className()).startsWith(QLatin1String("PanelBase")))
            return true;
    }
    return false;
}

double effectiveOpacity(const QQuickItem* item)
{
    double o = 1;
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem())
        o *= p->opacity();
    return o;
}

bool shown(const QQuickItem* item)
{
    return item->isVisible() && effectiveOpacity(item) > 0.01 && item->width() > 0 && item->height() > 0;
}

bool isAncestor(const QQuickItem* a, const QQuickItem* item)
{
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        if (p == a)
            return true;
    }
    return false;
}

// In a popup or a dialog: meant to lie over everything else.
bool overlaying(const QQuickItem* item)
{
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        if (p->inherits("QQuickPopupItem") || p->objectName() == QLatin1String("dialogCard"))
            return true;
    }
    return false;
}

const QQuickItem* clipAncestor(const QQuickItem* item)
{
    for (const QQuickItem* p = item->parentItem(); p != nullptr; p = p->parentItem()) {
        if (p->clip())
            return p;
    }
    return nullptr;
}

const QQuickItem* panelOf(const QQuickItem* item)
{
    for (const QQuickItem* p = item->parentItem(); p != nullptr; p = p->parentItem()) {
        if (isPanel(p))
            return p;
    }
    return nullptr;
}

QString reasonFor(const QQuickItem* item, const std::vector<std::pair<QString, QString>>& list)
{
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        const QString name = p->objectName();
        if (name.isEmpty())
            continue;
        for (const auto& [prefix, reason] : list) {
            if (name.startsWith(prefix))
                return name + QStringLiteral(": ") + reason;
        }
    }
    return {};
}

QRectF sceneRect(const QQuickItem* item)
{
    return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
}

// Where a text item paints its text (its content size placed by its alignment and padding), in scene coordinates.
QRectF paintedRect(const QQuickItem* item)
{
    const double w = item->width();
    const double h = item->height();
    const double left = item->property("leftPadding").toDouble();
    const double right = item->property("rightPadding").toDouble();
    const double top = item->property("topPadding").toDouble();
    const double bottom = item->property("bottomPadding").toDouble();
    const double cw = std::min(item->property("contentWidth").toDouble(), std::max(0.0, w - left - right));
    const double ch = std::min(item->property("contentHeight").toDouble(), std::max(0.0, h - top - bottom));
    const int ha = item->property("effectiveHorizontalAlignment").toInt();
    const int va = item->property("verticalAlignment").toInt();
    double x = left;
    if (ha & Qt::AlignRight)
        x = w - right - cw;
    else if (ha & Qt::AlignHCenter)
        x = left + (w - left - right - cw) / 2;
    double y = top;
    if (va & Qt::AlignBottom)
        y = h - bottom - ch;
    else if (va & Qt::AlignVCenter)
        y = top + (h - top - bottom - ch) / 2;
    return item->mapRectToScene(QRectF(x, y, cw, ch));
}

bool inside(const QRectF& r, const QRectF& in)
{
    return r.left() >= in.left() - kSlack && r.top() >= in.top() - kSlack && r.right() <= in.right() + kSlack &&
           r.bottom() <= in.bottom() + kSlack;
}

void collect(QQuickItem* item, std::vector<QQuickItem*>& out)
{
    out.push_back(item);
    for (QQuickItem* c : item->childItems())
        collect(c, out);
}

} // namespace

std::string LayoutReport::describe() const
{
    std::ostringstream s;
    s << texts << " texts, " << panels << " panels; " << issues.size() << " issues";
    for (const LayoutIssue& i : issues)
        s << "\n  " << i.where.toStdString() << ": " << i.problem.toStdString();
    return s.str();
}

LayoutReport auditLayout(QQuickWindow* window, const LayoutOptions& options)
{
    LayoutReport report;
    // A frame first: positioners and layouts place their items when the window polishes before it renders, so the
    // geometry read below is the one on screen (not the one before a late change, such as a notice that appeared).
    (void)window->grabWindow();
    const QRectF windowRect(0, 0, window->width(), window->height());
    std::vector<QQuickItem*> items;
    collect(window->contentItem(), items);
    const auto inScope = [&](const QQuickItem* item) {
        return options.scope == nullptr || isAncestor(options.scope, item);
    };
    const auto exempted = [&](const QString& why) {
        if (!why.isEmpty() && !report.exempted.contains(why))
            report.exempted.append(why);
    };

    std::vector<const QQuickItem*> panels;
    std::map<const QQuickItem*, std::vector<std::pair<const QQuickItem*, QRectF>>> textsByPanel;
    for (QQuickItem* item : items) {
        if (!shown(item) || !inScope(item))
            continue;
        const QRectF r = sceneRect(item);
        if (!r.intersects(windowRect))
            continue; // off screen on purpose (a closed drawer)
        const QQuickItem* clip = clipAncestor(item);
        const bool clippedAway = clip != nullptr && !sceneRect(clip).intersects(r);
        if (clippedAway)
            continue; // scrolled out of its list

        // Nothing runs out of the window: a control or a text with no scroll area round it; a scroll area itself.
        if ((isControl(item) || isText(item)) && clip == nullptr && !inside(r, windowRect))
            report.issues.push_back({itemPath(item), QStringLiteral("runs out of the window (%1, %2, %3 x %4)")
                                                         .arg(r.x())
                                                         .arg(r.y())
                                                         .arg(r.width())
                                                         .arg(r.height())});
        if (item->clip() && !inside(r, windowRect))
            report.issues.push_back({itemPath(item), QStringLiteral("scroll area runs out of the window")});
        // A control cut by a clipping item that does not scroll (a toolbar too short for its tools): part of it is
        // out of reach.
        if (isControl(item) && clip != nullptr && !clip->inherits("QQuickFlickable") && !inside(r, sceneRect(clip))) {
            bool scrolls = false;
            for (const QQuickItem* p = item->parentItem(); p != nullptr && !scrolls; p = p->parentItem())
                scrolls = p->inherits("QQuickFlickable");
            if (!scrolls)
                report.issues.push_back(
                    {itemPath(item), QStringLiteral("cut off by %1, which does not scroll").arg(itemPath(clip))});
        }

        if (isPanel(item) && !overlaying(item))
            panels.push_back(item);

        if (!isText(item) || item->property("text").toString().trimmed().isEmpty())
            continue;
        ++report.texts;
        if (item->property("truncated").toBool()) {
            // A combo box past its width limit elides its value by design: the whole value is in its tooltip and
            // the open list is as wide as its longest choice (controls/ComboBox.qml).
            const QQuickItem* combo = nullptr;
            for (const QQuickItem* p = item->parentItem(); p != nullptr && combo == nullptr; p = p->parentItem()) {
                if (p->inherits("QQuickComboBox"))
                    combo = p;
            }
            const bool comboAtLimit = combo != nullptr && combo->property("widthLimit").isValid() &&
                                      combo->width() + 0.5 >= combo->property("widthLimit").toDouble();
            // A text with a tooltip that holds it in full (controls/HoverToolTip.qml: a long path cut in the middle).
            bool tooltip = false;
            for (const QQuickItem* c : item->childItems()) {
                if (QLatin1String(c->metaObject()->className()).startsWith(QLatin1String("HoverToolTip")) &&
                    c->property("text").toString() == item->property("text").toString())
                    tooltip = true;
            }
            if (comboAtLimit)
                exempted(QStringLiteral("a combo box at its width limit: its value is in full in its tooltip and the "
                                        "open list"));
            else if (tooltip)
                exempted(QStringLiteral("%1: cut short, in full in its tooltip").arg(itemPath(item)));
            else if (const QString why = reasonFor(item, options.elideExempt); !why.isEmpty())
                exempted(why);
            else
                report.issues.push_back(
                    {itemPath(item), QStringLiteral("cut short: \"%1\"").arg(item->property("text").toString())});
        }
        if (item->inherits("QQuickText") && item->property("contentHeight").toDouble() > item->height() + kSlack &&
            clip == nullptr)
            report.issues.push_back({itemPath(item), QStringLiteral("its lines (%1 px) do not fit its height (%2 px)")
                                                         .arg(item->property("contentHeight").toDouble())
                                                         .arg(item->height())});
        // Where it shows: its painted text, cut by every scroll area round it (a row half scrolled out of a list).
        QRectF painted = paintedRect(item);
        for (const QQuickItem* p = item->parentItem(); p != nullptr; p = p->parentItem()) {
            if (p->clip())
                painted = painted.intersected(sceneRect(p));
        }
        if (!painted.isEmpty())
            textsByPanel[panelOf(item)].emplace_back(item, painted);
    }

    // Floating panels: none over another (a panel within a panel is part of it).
    report.panels = static_cast<int>(panels.size());
    for (std::size_t i = 0; i < panels.size(); ++i) {
        for (std::size_t j = i + 1; j < panels.size(); ++j) {
            const QQuickItem* a = panels[i];
            const QQuickItem* b = panels[j];
            if (isAncestor(a, b) || isAncestor(b, a))
                continue;
            const QRectF overlap = sceneRect(a).intersected(sceneRect(b));
            if (overlap.width() <= 2 || overlap.height() <= 2)
                continue;
            const QString why = reasonFor(a, options.overlapExempt) + reasonFor(b, options.overlapExempt);
            if (!why.isEmpty()) {
                exempted(why);
                continue;
            }
            report.issues.push_back({itemPath(a), QStringLiteral("overlaps the panel %1 (%2 x %3 px)")
                                                      .arg(itemPath(b))
                                                      .arg(overlap.width())
                                                      .arg(overlap.height())});
        }
    }

    // Texts of one panel: none over another.
    for (const auto& [panel, texts] : textsByPanel) {
        for (std::size_t i = 0; i < texts.size(); ++i) {
            for (std::size_t j = i + 1; j < texts.size(); ++j) {
                const auto& [a, ra] = texts[i];
                const auto& [b, rb] = texts[j];
                if (isAncestor(a, b) || isAncestor(b, a))
                    continue;
                const QRectF overlap = ra.intersected(rb);
                if (overlap.width() > 2 && overlap.height() > 2)
                    report.issues.push_back({itemPath(a), QStringLiteral("overlaps the text %1 (\"%2\")")
                                                              .arg(itemPath(b), b->property("text").toString())});
            }
        }
    }
    return report;
}

} // namespace ray::test
