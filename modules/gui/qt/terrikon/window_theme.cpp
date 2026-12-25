/*****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * ( at your option ) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#include "window_theme.hpp"

#include <QApplication>
#include <QPainter>
#include <QProxyStyle>
#include <QStyleOption>
#include <QStyleHints>
#include <QScopedValueRollback>
#include <optional>
#include <algorithm>
#include <cmath>

namespace terrikon {

namespace
{
bool paintDarkCheckbox(QPainter &, const QStyleOptionButton &);
void ensureAlternateBase(QPalette &);

class DarkFusionStyle final : public QProxyStyle
{
public:
    DarkFusionStyle() : QProxyStyle(QStringLiteral("Fusion"))
    {
        setObjectName(QStringLiteral("terrikon-dark-fusion"));
    }

    void drawPrimitive(PrimitiveElement element, const QStyleOption *option,
                       QPainter *painter, const QWidget *widget) const override
    {
        // The controller only installs this style for the Dark scheme.
        // The Light/Unknown (including High Contrast) path uses the native
        // base style and its palette, without these indicator overrides.
        if (element == PE_IndicatorRadioButton || element == PE_IndicatorCheckBox)
            if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option))
            {
                const bool handled = element == PE_IndicatorRadioButton
                    ? WindowTheme::paintDarkRadio(*painter, *button, Qt::ColorScheme::Dark)
                    : paintDarkCheckbox(*painter, *button);
                if (handled)
                    return;
            }
        if (element == PE_PanelItemViewRow || element == PE_PanelItemViewItem)
            if (const auto *item = qstyleoption_cast<const QStyleOptionViewItem *>(option))
                if (item->features.testFlag(QStyleOptionViewItem::Alternate)
                    && !item->state.testFlag(State_Selected))
                {
                    QStyleOptionViewItem copy(*item);
                    ensureAlternateBase(copy.palette);
                    QProxyStyle::drawPrimitive(element, &copy, painter, widget);
                    return;
                }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }

};
}

namespace
{
double luminance(const QColor &color)
{
    const auto linear = [](int channel) {
        const double srgb = channel / 255.0;
        return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.red()) + 0.7152 * linear(color.green())
         + 0.0722 * linear(color.blue());
}

double contrast(const QColor &fg, const QColor &bg)
{
    const auto a = luminance(fg), b = luminance(bg);
    return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

QColor opaqueOn(const QColor &fg, const QColor &bg)
{
    const double alpha = fg.alphaF();
    const auto mix = [alpha](int f, int b) { return qRound(f * alpha + b * (1 - alpha)); };
    return QColor(mix(fg.red(), bg.red()), mix(fg.green(), bg.green()), mix(fg.blue(), bg.blue()));
}

struct IndicatorColors
{
    QColor background, outline, accent;
};

IndicatorColors indicatorColors(const QPalette &palette)
{
    const QColor bg = palette.window().color().toRgb();
    const QColor text = opaqueOn(palette.windowText().color(), bg);
    const QColor black(Qt::black), white(Qt::white);
    const QColor fallback = contrast(black, bg) > contrast(white, bg) ? black : white;
    const int gray = qGray(text.rgb());
    QColor outline(gray, gray, gray);
    if (contrast(outline, bg) < 3)
        outline = fallback;
    QColor accent = opaqueOn(palette.accent().color(), bg);
    if (contrast(accent, bg) < 3)
        accent = contrast(text, bg) >= 3 ? text : fallback;
    return {bg, outline, accent};
}

bool paintDarkCheckbox(QPainter &painter, const QStyleOptionButton &button)
{
    const bool enabled = button.state.testFlag(QStyle::State_Enabled);
    const QRectF bounds(button.rect);
    const qreal side = std::min(bounds.width(), bounds.height()) - 2;
    if (side < 6)
        return false;

    auto colors = indicatorColors(button.palette);
    if (!enabled)
    {
        // Use the disabled group's neutral text rather than a live accent.
        const QColor muted = opaqueOn(button.palette.windowText().color(), colors.background);
        const int gray = qGray(muted.rgb());
        colors.outline = colors.accent = QColor(gray, gray, gray);
    }
    const QRectF square(bounds.center().x() - side / 2, bounds.center().y() - side / 2,
                        side, side);
    qreal width = std::clamp(side * 0.12, 1.65, 2.5);
    if (button.state.testFlag(QStyle::State_HasFocus)
        && button.state.testFlag(QStyle::State_KeyboardFocusChange))
        width += 0.65;
    else if (button.state.testFlag(QStyle::State_MouseOver)
             || button.state.testFlag(QStyle::State_Sunken))
        width += 0.25;
    const bool mixed = button.state.testFlag(QStyle::State_NoChange);
    const bool checked = button.state.testFlag(QStyle::State_On) || mixed;

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colors.outline);
    painter.drawRoundedRect(square, 2, 2);
    painter.setBrush(checked ? colors.accent : colors.background);
    const auto inner = square.adjusted(width, width, -width, -width);
    painter.drawRoundedRect(inner, 1, 1);
    if (checked)
    {
        const QColor black(Qt::black), white(Qt::white);
        const QColor tick = contrast(black, colors.accent) > contrast(white, colors.accent)
                          ? black : white;
        QPen pen(tick, std::clamp(side * 0.15, 1.5, 2.5), Qt::SolidLine,
                 Qt::RoundCap, Qt::RoundJoin);
        painter.setPen(pen);
        const auto point = [&inner](qreal x, qreal y) {
            return inner.topLeft() + QPointF(x * inner.width(), y * inner.height());
        };
        if (mixed)
            painter.drawLine(point(.22, .5), point(.78, .5));
        else
            painter.drawPolyline(QPolygonF{point(.18, .5), point(.42, .76), point(.82, .25)});
    }
    painter.restore();
    return true;
}

void ensureAlternateBase(QPalette &palette)
{
    for (auto group : {QPalette::Active, QPalette::Inactive})
    {
        const QColor base = palette.color(group, QPalette::Base).toRgb();
        const QColor alternate = opaqueOn(palette.color(group, QPalette::AlternateBase), base);
        // Preserve the platform's existing alternating colour when it is
        // distinguishable. Otherwise use a subtle neutral shade of Base.
        if (contrast(base, alternate) >= 1.08)
            continue;
        const QColor target = contrast(Qt::black, base) > contrast(Qt::white, base)
                            ? QColor(Qt::black) : QColor(Qt::white);
        QColor shade = target;
        shade.setAlphaF(.07);
        palette.setColor(group, QPalette::AlternateBase, opaqueOn(shade, base));
    }
}
}

bool WindowTheme::paintDarkRadio(QPainter &painter, const QStyleOptionButton &button,
                                  Qt::ColorScheme scheme)
{
    // Windows reports Unknown in High Contrast; leave that and light mode
    // to the base style. Do not recolor disabled controls either.
    if (scheme != Qt::ColorScheme::Dark || !button.state.testFlag(QStyle::State_Enabled))
        return false;
    const QRectF bounds(button.rect);
    const qreal radius = std::min(bounds.width(), bounds.height()) / 2 - 1;
    if (radius < 3)
        return false;

    const auto colors = indicatorColors(button.palette);

    qreal width = std::clamp(radius * 0.27, 1.65, 2.5);
    if (button.state.testFlag(QStyle::State_HasFocus)
        && button.state.testFlag(QStyle::State_KeyboardFocusChange))
        width += 0.65;
    const qreal inner = radius - width;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colors.outline);
    painter.drawEllipse(bounds.center(), radius, radius);
    painter.setBrush(colors.background);
    painter.drawEllipse(bounds.center(), inner, inner);
    if (button.state.testFlag(QStyle::State_On))
    {
        painter.setBrush(colors.accent);
        painter.drawEllipse(bounds.center(), inner * 0.55, inner * 0.55);
    }
    painter.restore();
    return true;
}

QIcon WindowTheme::categoryIcon(const QIcon &source, const QSize &size,
                                qreal dpr, const QPalette &palette)
{
    QIcon result;
    for (const auto group : {QPalette::Active, QPalette::Disabled})
    {
        auto pixmap = source.pixmap(size, dpr);
        if (pixmap.isNull())
            return source;
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(QRectF(QPointF(), pixmap.deviceIndependentSize()),
                         palette.brush(group, QPalette::ButtonText));
        painter.end();
        result.addPixmap(pixmap, group == QPalette::Disabled ? QIcon::Disabled : QIcon::Normal);
    }
    return result;
}

namespace
{
class WidgetStyleController : public QObject
{
public:
    explicit WidgetStyleController(QApplication &app)
        : QObject(&app), m_app(app),
          m_initialStyle(app.property("initialStyle").toString().isEmpty()
                       ? app.style()->name() : app.property("initialStyle").toString()),
          m_initialStylesheet(app.styleSheet())
    {
        QObject::connect(app.styleHints(), &QStyleHints::colorSchemeChanged, this,
                         [this](Qt::ColorScheme scheme) {
            if (m_automatic)
                applyAutomatic(scheme);
        });
    }

    bool apply(const QString &style)
    {
        if (style.isEmpty())
        {
            m_automatic = true;
            m_dark.reset(); // Explicit preview may have replaced the style.
            const bool ok = applyAutomatic(m_app.styleHints()->colorScheme());
            if (ok)
                m_app.setStyleSheet(m_initialStylesheet + QStringLiteral(
                    "QMenu { padding: 6px 0px; }"
                    "QMenu::item { padding: 7px 32px 7px 30px; }"
                    "QMenu::separator { height: 1px; margin: 5px 12px; }"
                    "QMenu::icon { padding-left: 10px; }"
                    "QMenu::indicator { width: 14px; height: 14px; left: 9px; }"));
            return ok;
        }

        QScopedValueRollback applying(m_applying, true);
        QScopedValueRollback automatic(m_automatic, false);
        if (!QApplication::setStyle(style))
            return false;
        automatic.commit();
        m_dark.reset();
        m_app.setStyleSheet(m_initialStylesheet);
        return true;
    }

private:
    bool applyAutomatic(Qt::ColorScheme scheme)
    {
        const bool dark = scheme == Qt::ColorScheme::Dark;
        if (m_applying || m_dark == dark)
            return true;
        QScopedValueRollback applying(m_applying, true);
        // Qt owns the palette (including High Contrast) in both paths.
        if (dark)
            QApplication::setStyle(new DarkFusionStyle);
        else if (!QApplication::setStyle(m_initialStyle))
            return false;
        m_dark = dark;
        return true;
    }

    QApplication &m_app;
    const QString m_initialStyle;
    const QString m_initialStylesheet;
    bool m_automatic = false;
    bool m_applying = false;
    std::optional<bool> m_dark;
};

WidgetStyleController &styleController(QApplication &app)
{
    static constexpr const char key[] = "terrikonWidgetStyleController";
    auto *controller = static_cast<WidgetStyleController *>(app.property(key).value<QObject *>());
    if (!controller)
    {
        controller = new WidgetStyleController(app);
        app.setProperty(key, QVariant::fromValue(static_cast<QObject *>(controller)));
    }
    return *controller;
}
}

void WindowTheme::install(QApplication &app, bool automaticStyle)
{
    auto &controller = styleController(app);
    if (automaticStyle)
        controller.apply(QString());
}

bool WindowTheme::applyStyle(QApplication &app, const QString &style)
{
    return styleController(app).apply(style);
}

}
