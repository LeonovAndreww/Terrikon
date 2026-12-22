#include "terrikon/window_theme.hpp"

#include <QApplication>
#include <QImage>
#include <QMenu>
#include <QPainter>
#include <QRadioButton>
#include <QStyleOption>
#include <cassert>
#include <cstdlib>

static QColor radioCenter(const QRadioButton &button, const QPalette &palette, bool checked)
{
    QStyleOptionButton option;
    option.initFrom(&button);
    option.palette = palette;
    option.state = QStyle::State_Enabled | QStyle::State_Active
                 | (checked ? QStyle::State_On : QStyle::State_Off);
    option.rect = QRect(2, 2, 16, 16);
    QImage image(24, 24, QImage::Format_ARGB32_Premultiplied);
    image.fill(palette.window().color());
    QPainter painter(&image);
    button.style()->drawPrimitive(QStyle::PE_IndicatorRadioButton, &option, &painter, &button);
    return image.pixelColor(10, 10);
}

static void checkIcon(const QIcon &source, const QPalette &palette)
{
    constexpr qreal dpr = 2;
    const QSize size(48, 48);
    const auto icon = terrikon::WindowTheme::categoryIcon(source, size, dpr, palette);
    for (auto mode : {QIcon::Normal, QIcon::Disabled})
    {
        const auto pixmap = icon.pixmap(size, dpr, mode);
        assert(pixmap.size() == size * dpr && pixmap.devicePixelRatio() == dpr);
        const auto image = pixmap.toImage();
        assert(image.pixelColor(0, 0).alpha() == 0);
        const auto group = mode == QIcon::Disabled ? QPalette::Disabled : QPalette::Active;
        int solidPixels = 0;
        for (int y = 0; y < image.height(); ++y)
            for (int x = 0; x < image.width(); ++x)
            {
                const auto pixel = image.pixelColor(x, y);
                if (pixel.alpha() == 255)
                {
                    assert(pixel == palette.color(group, QPalette::ButtonText));
                    ++solidPixels;
                }
            }
        assert(solidPixels > 50);
    }
}

static void checkMenu(QMenu &menu, const QColor &background, const QColor &text)
{
    QPalette colors = QApplication::palette();
    for (auto role : {QPalette::Window, QPalette::Base, QPalette::Button})
        colors.setColor(role, background);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        colors.setColor(role, text);

    QApplication::setPalette(colors);
    menu.ensurePolished();
    menu.resize(menu.sizeHint());
    menu.show();
    QApplication::processEvents();
    assert(menu.width() > 0 && menu.height() > 0);

    QImage rendered(menu.size(), QImage::Format_RGB32);
    rendered.fill(Qt::magenta);
    menu.render(&rendered);
    // Fusion shades the panel and antialiases the glyphs; compare the
    // rendered colours with a tolerance rather than matching raw brushes.
    const auto near = [](const QColor &a, const QColor &b, int tolerance) {
        return std::abs(a.red() - b.red()) <= tolerance
            && std::abs(a.green() - b.green()) <= tolerance
            && std::abs(a.blue() - b.blue()) <= tolerance;
    };
    int backgroundPixels = 0, textPixels = 0;
    for (int y = 0; y < rendered.height(); ++y)
        for (int x = 0; x < rendered.width(); ++x)
        {
            const QColor color = rendered.pixelColor(x, y);
            backgroundPixels += near(color, background, 22);
            textPixels += near(color, text, 45);
        }

    assert(backgroundPixels > rendered.width());
    assert(textPixels > 10);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    assert(argc == 2);
    assert(QApplication::setStyle(QStringLiteral("Fusion")));
    const QRadioButton radio(QStringLiteral("Choice"));
    const QIcon source(QString::fromLocal8Bit(argv[1]));
    assert(!source.isNull());

    QPalette dark;
    for (auto group : {QPalette::Active, QPalette::Inactive})
    {
        dark.setColor(group, QPalette::Base, QColor(220, 147, 30));
        dark.setColor(group, QPalette::Accent, QColor(220, 147, 30));
        dark.setColor(group, QPalette::Window, QColor(28, 28, 28));
        dark.setColor(group, QPalette::Text, Qt::white);
        dark.setColor(group, QPalette::ButtonText, Qt::white);
    }
    dark.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(120, 120, 120));
    const auto original = radioCenter(radio, dark, false);
    const auto offPalette = terrikon::WindowTheme::radioPalette(dark, false);
    const auto onPalette = terrikon::WindowTheme::radioPalette(dark, true);
    const auto off = radioCenter(radio, offPalette, false);
    const auto on = radioCenter(radio, onPalette, true);
    assert(original.red() > original.blue() + 80);
    assert(off == dark.window().color());
    assert(on.red() > on.blue() + 40 && on != off);
    assert(onPalette.highlight() == dark.highlight());
    assert(onPalette.color(QPalette::Disabled, QPalette::Text)
        == dark.color(QPalette::Disabled, QPalette::Text));
    checkIcon(source, dark);

    QPalette light;
    light.setColor(QPalette::Active, QPalette::ButtonText, QColor(28, 28, 28));
    light.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(100, 100, 100));
    checkIcon(source, light);

    // Categories must remain readable with arbitrary system contrast colors.
    light.setColor(QPalette::Active, QPalette::ButtonText, Qt::yellow);
    checkIcon(source, light);
    const auto palette = app.palette();
    auto *const explicitStyle = app.style();
    terrikon::WindowTheme::install(app, false);
    assert(app.style() == explicitStyle && app.palette() == palette && app.styleSheet().isEmpty());

    terrikon::WindowTheme::install(app, true);
    assert(!app.styleSheet().isEmpty()); // Player menu spacing.
    QMenu menu;
    menu.addAction(QStringLiteral("Open media"));
    menu.addAction(QStringLiteral("Preferences"));
    checkMenu(menu, QColor("#f7f4e7"), QColor("#1b2823"));
    checkMenu(menu, QColor("#202025"), QColor("#efeded"));
    checkMenu(menu, Qt::black, Qt::yellow); // Runtime switch to high-contrast colours.
}
