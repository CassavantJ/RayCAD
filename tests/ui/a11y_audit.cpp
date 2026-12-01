#include "a11y_audit.h"

#include <QtCore/QMetaMethod>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtGui/QAccessible>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

#include <algorithm>
#include <map>
#include <sstream>

namespace ray::test {

namespace {

// Roles of things a person acts on.
bool actingRole(QAccessible::Role r)
{
    switch (r) {
    case QAccessible::Button:
    case QAccessible::CheckBox:
    case QAccessible::RadioButton:
    case QAccessible::ComboBox:
    case QAccessible::EditableText:
    case QAccessible::Link:
    case QAccessible::ListItem:
    case QAccessible::TreeItem:
    case QAccessible::MenuItem:
    case QAccessible::PageTab:
    case QAccessible::Slider:
    case QAccessible::SpinBox:
    case QAccessible::Dial:
    case QAccessible::ButtonMenu:
    case QAccessible::ButtonDropDown:
    case QAccessible::ButtonDropGrid:
    case QAccessible::Cell:
    case QAccessible::Grip:
    case QAccessible::ScrollBar:
        return true;
    default:
        return false;
    }
}

QString shortClass(const QObject* o)
{
    QString c = QString::fromLatin1(o->metaObject()->className());
    static const QRegularExpression qmlSuffix(QStringLiteral("_QML(TYPE)?_\\d+$"));
    c.remove(qmlSuffix);
    if (c.startsWith(QLatin1String("QQuick")))
        c = c.mid(6);
    return c;
}

bool inherits(const QObject* o, const char* cls)
{
    return o->inherits(cls);
}

// A Qt Quick control that acts.
bool actingControl(const QQuickItem* item)
{
    if (inherits(item, "QQuickAbstractButton") || inherits(item, "QQuickComboBox") || inherits(item, "QQuickSlider") ||
        inherits(item, "QQuickRangeSlider") || inherits(item, "QQuickSpinBox") || inherits(item, "QQuickDial"))
        return true;
    if (inherits(item, "QQuickTextInput") || inherits(item, "QQuickTextEdit"))
        return !item->property("readOnly").toBool();
    return false;
}

// QObject::isSignalConnected is protected: reached through a pointer to member named in a derived class.
struct SignalPeek : QObject {
    static bool connected(const QObject* o, const QMetaMethod& m) { return (o->*(&SignalPeek::isSignalConnected))(m); }
};

bool signalConnected(const QObject* o, std::initializer_list<const char*> names)
{
    const QMetaObject* mo = o->metaObject();
    for (int i = 0; i < mo->methodCount(); ++i) {
        const QMetaMethod m = mo->method(i);
        if (m.methodType() != QMetaMethod::Signal)
            continue;
        for (const char* n : names) {
            if (m.name() == n && SignalPeek::connected(o, m))
                return true;
        }
    }
    return false;
}

// The item a MouseArea or TapHandler with a click handler makes clickable, or null.
const QQuickItem* clickTarget(const QObject* o)
{
    if (inherits(o, "QQuickMouseArea")) {
        const auto* area = static_cast<const QQuickItem*>(o);
        if (!area->isEnabled() || !(area->acceptedMouseButtons() & Qt::LeftButton))
            return nullptr;
        return signalConnected(o, {"clicked", "pressed", "doubleClicked", "released", "pressAndHold"}) ? area : nullptr;
    }
    if (inherits(o, "QQuickTapHandler")) {
        if (!o->property("enabled").toBool())
            return nullptr;
        if (!signalConnected(o, {"tapped", "singleTapped", "doubleTapped", "longPressed"}))
            return nullptr;
        return qobject_cast<const QQuickItem*>(o->parent());
    }
    return nullptr;
}

double effectiveOpacity(const QQuickItem* item)
{
    double o = 1;
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem())
        o *= p->opacity();
    return o;
}

bool shown(const QQuickItem* item, const QRectF& windowRect)
{
    if (!item->isVisible() || effectiveOpacity(item) < 0.01 || item->width() <= 0 || item->height() <= 0)
        return false;
    const QRectF r = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    return r.intersects(windowRect);
}

QAccessibleInterface* accessible(const QQuickItem* item)
{
    return QAccessible::queryAccessibleInterface(const_cast<QQuickItem*>(item));
}

bool isAncestor(const QQuickItem* a, const QQuickItem* item)
{
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        if (p == a)
            return true;
    }
    return false;
}

QString exemptReason(const QQuickItem* item, const std::vector<std::pair<QString, QString>>& list, bool subtree)
{
    for (const QQuickItem* p = item; p != nullptr; p = subtree ? p->parentItem() : nullptr) {
        const QString name = p->objectName();
        if (!name.isEmpty()) {
            for (const auto& [prefix, reason] : list) {
                if (name.startsWith(prefix))
                    return name + QStringLiteral(": ") + reason;
            }
        }
    }
    return {};
}

void collect(QQuickItem* item, std::vector<QQuickItem*>& out)
{
    out.push_back(item);
    for (QQuickItem* c : item->childItems())
        collect(c, out);
}

} // namespace

QString itemPath(const QQuickItem* item)
{
    QStringList parts;
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        if (!p->objectName().isEmpty())
            parts.prepend(p->objectName());
        else if (p == item)
            parts.prepend(shortClass(p));
        if (parts.size() >= 4)
            break;
    }
    return parts.join(QLatin1Char('/')) + QStringLiteral(" (") + shortClass(item) + QLatin1Char(')');
}

std::string A11yReport::describe() const
{
    std::ostringstream s;
    s << controls << " controls, " << tabStops << " Tab stops, Tab " << (tabCycled ? "cycles" : "does not cycle")
      << "; " << issues.size() << " issues";
    for (const A11yIssue& i : issues)
        s << "\n  " << i.where.toStdString() << ": " << i.problem.toStdString();
    return s.str();
}

A11yReport auditWindow(QQuickWindow* window, const A11yOptions& options)
{
    A11yReport report;
    (void)window->grabWindow(); // a frame first: the geometry read below is the one on screen
    const QRectF windowRect(0, 0, window->width(), window->height());

    // ---- Tab, round the window ----
    QSet<const QQuickItem*> stops;
    {
        if (options.scope != nullptr)
            const_cast<QQuickItem*>(options.scope)->forceActiveFocus(Qt::TabFocusReason);
        else
            window->contentItem()->forceActiveFocus();
        QCoreApplication::processEvents();
        const QQuickItem* first = nullptr;
        const QQuickItem* last = nullptr;
        int still = 0;
        for (int i = 0; i < options.maxTabs; ++i) {
            QTest::keyClick(window, Qt::Key_Tab);
            const QQuickItem* f = window->activeFocusItem();
            if (f == nullptr)
                break;
            if (f == first) {
                report.tabCycled = true;
                break;
            }
            if (f == last) {
                if (++still >= 3)
                    break; // Tab is kept by something
            } else {
                still = 0;
            }
            if (first == nullptr)
                first = f;
            last = f;
            stops.insert(f);
        }
    }
    report.tabStops = static_cast<int>(stops.size());
    if (options.scope != nullptr) {
        for (const QQuickItem* s : stops) {
            if (!isAncestor(options.scope, s))
                report.issues.push_back({itemPath(s), QStringLiteral("Tab left the dialog for this")});
        }
        // Shift+Tab round it too.
        for (int i = 0; i < report.tabStops + 2; ++i) {
            QTest::keyClick(window, Qt::Key_Backtab, Qt::ShiftModifier);
            const QQuickItem* f = window->activeFocusItem();
            if (f != nullptr && !isAncestor(options.scope, f)) {
                report.issues.push_back({itemPath(f), QStringLiteral("Shift+Tab left the dialog for this")});
                break;
            }
        }
    }
    // A list view hands the focus to its current row: Tab stopping in that row reaches the list (its other rows by the
    // arrow keys).
    {
        QSet<const QQuickItem*> lists;
        for (const QQuickItem* s : stops) {
            for (const QQuickItem* p = s->parentItem(); p != nullptr; p = p->parentItem()) {
                if (!inherits(p, "QQuickItemView"))
                    continue;
                const auto* current = p->property("currentItem").value<QQuickItem*>();
                if (current != nullptr && isAncestor(current, s))
                    lists.insert(p);
            }
        }
        for (const QQuickItem* l : lists)
            stops.insert(l);
    }

    // ---- The controls ----
    std::vector<QQuickItem*> items;
    collect(window->contentItem(), items);
    std::vector<const QQuickItem*> controls;
    QSet<const QQuickItem*> seen;
    const auto add = [&](const QQuickItem* c) {
        if (!seen.contains(c)) {
            seen.insert(c);
            controls.push_back(c);
        }
    };
    for (QQuickItem* item : items) {
        if (options.scope != nullptr && !isAncestor(options.scope, item))
            continue;
        if (!shown(item, windowRect) || !item->isEnabled())
            continue;
        if (actingControl(item)) {
            add(item);
            continue;
        }
        // A plain item made clickable: judged by the nearest item at or above it that says what it is.
        std::vector<const QQuickItem*> targets;
        if (const QQuickItem* t = clickTarget(item))
            targets.push_back(t);
        for (const QObject* child : item->children()) {
            if (inherits(child, "QQuickTapHandler")) {
                if (const QQuickItem* t = clickTarget(child))
                    targets.push_back(t);
            }
        }
        for (const QQuickItem* t : targets) {
            const QQuickItem* owner = nullptr;
            for (const QQuickItem* p = t; p != nullptr && owner == nullptr; p = p->parentItem()) {
                if (QAccessibleInterface* ai = accessible(p); ai != nullptr && actingRole(ai->role()))
                    owner = p;
                if (actingControl(p))
                    owner = p;
            }
            if (owner == nullptr) {
                if (const QString why = exemptReason(t, options.exempt, true); !why.isEmpty()) {
                    if (!report.exempted.contains(why))
                        report.exempted.append(why);
                    continue;
                }
                report.issues.push_back(
                    {itemPath(t), QStringLiteral("clickable, but nothing at or above it has an acting role")});
                continue;
            }
            add(owner);
        }
    }

    // ---- Each control: labelled, and reached by Tab ----
    for (const QQuickItem* c : controls) {
        if (const QString why = exemptReason(c, options.exempt, true); !why.isEmpty()) {
            if (!report.exempted.contains(why))
                report.exempted.append(why);
            continue;
        }
        if (inherits(c, "QQuickScrollBar"))
            continue; // the content it scrolls takes the keys (and a screen reader reads that content)
        ++report.controls;
        QAccessibleInterface* ai = accessible(c);
        if (ai == nullptr) {
            report.issues.push_back({itemPath(c), QStringLiteral("no accessible interface")});
            continue;
        }
        if (!actingRole(ai->role()))
            report.issues.push_back({itemPath(c), QStringLiteral("role %1 does not say it acts").arg(ai->role())});
        const QString name = ai->text(QAccessible::Name).trimmed();
        if (name.isEmpty())
            report.issues.push_back({itemPath(c), QStringLiteral("no accessible name")});
        else if (inherits(c, "QQuickComboBox") && name == c->property("displayText").toString().trimmed())
            report.issues.push_back(
                {itemPath(c),
                 QStringLiteral("named only by its current value (\"%1\"): what does it choose?").arg(name)});

        bool reached = stops.contains(c);
        for (auto it = stops.cbegin(); !reached && it != stops.cend(); ++it)
            reached = isAncestor(c, *it); // the focus inside it (a field in a spin box, ...)
        for (const QQuickItem* p = c->parentItem(); !reached && p != nullptr; p = p->parentItem()) {
            if (!stops.contains(p))
                continue;
            // A list view, or an item that says it is a list, tree, table or menu bar and takes the focus: its rows
            // (a menu bar's titles) by the arrow keys.
            if (inherits(p, "QQuickItemView"))
                reached = true;
            else if (QAccessibleInterface* pi = accessible(p); pi != nullptr) {
                const QAccessible::Role r = pi->role();
                reached = r == QAccessible::Tree || r == QAccessible::List || r == QAccessible::Table ||
                          r == QAccessible::MenuBar;
            }
        }
        if (!reached) {
            if (const QString why = exemptReason(c, options.keyboardExempt, true); !why.isEmpty()) {
                if (!report.exempted.contains(why))
                    report.exempted.append(why);
            } else {
                report.issues.push_back({itemPath(c), QStringLiteral("not reachable by Tab")});
            }
        }
    }
    return report;
}

} // namespace ray::test
