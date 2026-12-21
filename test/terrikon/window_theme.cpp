#include "terrikon/window_theme.hpp"

#include <QApplication>
#include <QImage>
#include <QMenu>
#include <QPalette>
#include <QStyle>
#include <QStyleFactory>

#include <cassert>
#include <cstdlib>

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
    QApplication::setStyle(QStringLiteral("Fusion"));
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
