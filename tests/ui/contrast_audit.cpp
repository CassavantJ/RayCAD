#include "contrast_audit.h"

#include "a11y_audit.h" // itemPath

#include <QtCore/QCoreApplication>
#include <QtCore/QRegularExpression>
#include <QtGui/QImage>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>
#include <QtTest/QTest>

#include <algorithm>
#include <cmath>
#include <sstream>

namespace ray::test {

namespace {

double linear(double encoded)
{
    return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}

double luminance(double r, double g, double b)
{
    return 0.2126 * linear(r) + 0.7152 * linear(g) + 0.0722 * linear(b);
}

double ratioOf(double l1, double l2)
{
    const double hi = std::max(l1, l2);
    const double lo = std::min(l1, l2);
    return (hi + 0.05) / (lo + 0.05);
}

bool isText(const QQuickItem* item)
{
    return item->inherits("QQuickText") || item->inherits("QQuickTextInput") || item->inherits("QQuickTextEdit");
}

double effectiveOpacity(const QQuickItem* item)
{
    double o = 1;
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem())
        o *= p->opacity();
    return o;
}

bool isAncestor(const QQuickItem* a, const QQuickItem* item)
{
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        if (p == a)
            return true;
    }
    return false;
}

// On a panel (a PanelBase's content), a popup or a dialog card: what glass and the backdrop tests are about.
bool onPanel(const QQuickItem* item)
{
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        const QString name = p->objectName();
        if (name == QLatin1String("panelContent") || name == QLatin1String("dialogCard") ||
            p->inherits("QQuickPopupItem"))
            return true;
    }
    return false;
}

QString exemptReason(const QQuickItem* item, const std::vector<std::pair<QString, QString>>& list)
{
    for (const QQuickItem* p = item; p != nullptr; p = p->parentItem()) {
        const QString name = p->objectName();
        if (name.isEmpty())
            continue;
        for (const auto& [prefix, reason] : list) {
            if (name.startsWith(prefix))
                return reason;
        }
    }
    return {};
}

// The part of the item where its text is painted, in scene coordinates, clipped by every clipping ancestor and the
// window; empty when nothing of it shows.
QRectF paintedRect(const QQuickItem* item, const QRectF& windowRect)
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
    QRectF r = item->mapRectToScene(QRectF(x, y, cw, ch));
    for (const QQuickItem* p = item->parentItem(); p != nullptr; p = p->parentItem()) {
        if (p->clip())
            r = r.intersected(p->mapRectToScene(QRectF(0, 0, p->width(), p->height())));
    }
    return r.intersected(windowRect);
}

void collect(QQuickItem* item, std::vector<QQuickItem*>& out)
{
    out.push_back(item);
    for (QQuickItem* c : item->childItems())
        collect(c, out);
}

} // namespace

double contrastRatio(QColor a, QColor b)
{
    return ratioOf(luminance(a.redF(), a.greenF(), a.blueF()), luminance(b.redF(), b.greenF(), b.blueF()));
}

std::string ContrastReport::describe() const
{
    std::ostringstream s;
    s << texts << " texts, worst " << worst << ":1 (" << worstWhere.toStdString() << "); " << covered << " covered; "
      << issues.size() << " below the limit";
    for (const QString& c : coveredWhere)
        s << "\n  covered: " << c.toStdString();
    for (const ContrastIssue& i : issues)
        s << "\n  " << i.where.toStdString() << " \"" << i.text.toStdString() << "\": " << i.ratio << ":1, text "
          << i.fg.name(QColor::HexArgb).toStdString() << " on " << i.bg.name().toStdString();
    return s.str();
}

ContrastReport auditContrast(QQuickWindow* window, const ContrastOptions& options)
{
    ContrastReport report;
    // The window as it is, first: that frame also places what positioners hold, so the geometry read below is the one
    // in the picture.
    const QImage shown = window->grabWindow().convertToFormat(QImage::Format_ARGB32);
    const QRectF windowRect(0, 0, window->width(), window->height());

    // ---- The text items shown, and what to judge of them ----
    std::vector<QQuickItem*> items;
    collect(window->contentItem(), items);
    struct Judged {
        QQuickItem* item;
        QRectF rect;
        QColor color;
        double opacity;
    };
    std::vector<Judged> judged;
    std::vector<std::pair<QQuickItem*, qreal>> texts; // every text item shown, to hide
    for (QQuickItem* item : items) {
        if (!isText(item) || !item->isVisible())
            continue;
        const double opacity = effectiveOpacity(item);
        if (opacity < 0.05)
            continue;
        texts.emplace_back(item, item->opacity());
        if (options.scope != nullptr && !isAncestor(options.scope, item))
            continue;
        if (!item->isEnabled() || item->property("text").toString().trimmed().isEmpty())
            continue;
        if (options.panelsOnly && !onPanel(item))
            continue;
        if (!exemptReason(item, options.exempt).isEmpty())
            continue;
        const QColor color = item->property("color").value<QColor>();
        if (std::any_of(options.inactiveColors.begin(), options.inactiveColors.end(),
                        [&](const QColor& c) { return c.rgb() == color.rgb(); }))
            continue;
        const QRectF r = paintedRect(item, windowRect);
        if (r.width() < 1 || r.height() < 1)
            continue;
        judged.push_back({item, r, color, opacity});
    }

    // ---- What lies behind them: the window with every text hidden (`shown`, above: as it is) ----
    for (auto& [item, was] : texts)
        item->setOpacity(0);
    QCoreApplication::processEvents();
    QTest::qWait(50);
    const QImage behind = window->grabWindow().convertToFormat(QImage::Format_ARGB32);
    if (const QString dir = qEnvironmentVariable("RAY_CONTRAST_DUMP"); !dir.isEmpty()) {
        static int n = 0;
        QString name = options.dumpName.isEmpty() ? QStringLiteral("behind") : options.dumpName;
        name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9]+")), QStringLiteral("_"));
        behind.save(QStringLiteral("%1/%2_%3.png").arg(dir).arg(++n, 3, 10, QLatin1Char('0')).arg(name));
    }
    for (auto& [item, was] : texts)
        item->setOpacity(was);
    QCoreApplication::processEvents();
    const double dpr = behind.devicePixelRatio();

    // ---- Each text against its background pixels ----
    for (const Judged& j : judged) {
        const QRect px(
            QPoint(static_cast<int>(std::floor(j.rect.left() * dpr)), static_cast<int>(std::floor(j.rect.top() * dpr))),
            QPoint(static_cast<int>(std::ceil(j.rect.right() * dpr)) - 1,
                   static_cast<int>(std::ceil(j.rect.bottom() * dpr)) - 1));
        const QRect inside = px.intersected(behind.rect());
        if (inside.isEmpty())
            continue;
        const double a = j.color.alphaF() * j.opacity;
        // Outlined text (Text.Outline: a halo round each glyph) is read against its outline: judged on styleColor.
        const bool outlined = j.item->property("style").toInt() == 1;
        const QColor halo = j.item->property("styleColor").value<QColor>();
        struct Sample {
            double ratio;
            QRgb bg;
        };
        std::vector<Sample> samples;
        samples.reserve(static_cast<std::size_t>(inside.width()) * static_cast<std::size_t>(inside.height()));
        int changed = 0; // pixels where the text shows (it differs from the picture without it)
        for (int y = inside.top(); y <= inside.bottom(); ++y) {
            const auto* line = reinterpret_cast<const QRgb*>(behind.constScanLine(y));
            const auto* withText = reinterpret_cast<const QRgb*>(shown.constScanLine(y));
            for (int x = inside.left(); x <= inside.right(); ++x) {
                if (std::abs(qRed(line[x]) - qRed(withText[x])) + std::abs(qGreen(line[x]) - qGreen(withText[x])) +
                        std::abs(qBlue(line[x]) - qBlue(withText[x])) >
                    12)
                    ++changed;
                const QRgb bg = outlined ? halo.rgb() : line[x];
                const double br = qRed(bg) / 255.0, bgg = qGreen(bg) / 255.0, bb = qBlue(bg) / 255.0;
                // The text over this pixel, blended on encoded values as Qt Quick blends.
                const double fr = a * j.color.redF() + (1 - a) * br;
                const double fg = a * j.color.greenF() + (1 - a) * bgg;
                const double fb = a * j.color.blueF() + (1 - a) * bb;
                samples.push_back({ratioOf(luminance(fr, fg, fb), luminance(br, bgg, bb)), bg});
            }
        }
        if (samples.empty())
            continue;
        const std::size_t at = samples.size() / 10;
        std::nth_element(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(at), samples.end(),
                         [](const Sample& x, const Sample& y) { return x.ratio < y.ratio; });
        const Sample s = samples[at];
        // Nothing of it shows although it would stand out: something covers it (another panel). Not a contrast
        // question; counted. (A text too faint to show at all is judged: its ratio is low.)
        if (changed == 0 && s.ratio >= 1.5) {
            ++report.covered;
            report.coveredWhere.append(itemPath(j.item));
            continue;
        }
        ++report.texts;
        if (s.ratio < report.worst) {
            report.worst = s.ratio;
            report.worstWhere = itemPath(j.item);
        }
        if (s.ratio < options.minRatio) {
            QString text = j.item->property("text").toString().simplified();
            if (text.size() > 40)
                text = text.left(37) + QStringLiteral("...");
            QColor fg = j.color;
            fg.setAlphaF(static_cast<float>(a));
            report.issues.push_back({itemPath(j.item), text, std::round(s.ratio * 100) / 100, fg, QColor(s.bg)});
        }
    }
    return report;
}

} // namespace ray::test
