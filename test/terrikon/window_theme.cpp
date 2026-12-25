#include "terrikon/window_theme.hpp"

#include <QApplication>
#include <QStyleHints>
#include <QImage>
#include <QMenu>
#include <QPainter>
#include <QRadioButton>
#include <QCheckBox>
#include <QTableWidget>
#include <QHeaderView>
#include <QStyleOption>
#include <QStyleFactory>
#include <memory>
#include <cassert>
#include <cstdlib>
#include <algorithm>
#include <cmath>

static QImage drawRadio(const QRadioButton &button, const QPalette &palette, bool checked,
                        qreal dpr, Qt::ColorScheme scheme, bool enabled = true)
{
    QStyleOptionButton option;
    option.initFrom(&button);
    option.palette = palette;
    option.state = QStyle::State_Active | (checked ? QStyle::State_On : QStyle::State_Off);
    if (enabled)
        option.state |= QStyle::State_Enabled;
    option.rect = QRect(4, 4, 16, 16);
    QImage image(QSize(24, 24) * dpr, QImage::Format_ARGB32_Premultiplied);
    image.setDevicePixelRatio(dpr);
    image.fill(palette.window().color());
    QPainter painter(&image);
    const bool custom = terrikon::WindowTheme::paintDarkRadio(painter, option, scheme);
    assert(custom == (enabled && scheme == Qt::ColorScheme::Dark));
    if (!custom)
        button.style()->drawPrimitive(QStyle::PE_IndicatorRadioButton, &option, &painter, &button);
    painter.end();
    return image;
}

static double pixelContrast(const QColor &a, const QColor &b)
{
    const auto light = [](QColor c) {
        const auto linear = [](int x) {
            const double k = x / 255.0;
            return k > 0.04045 ? std::pow((k + 0.055) / 1.055, 2.4) : k / 12.92;
        };
        return 0.2126 * linear(c.red()) + 0.7152 * linear(c.green()) + 0.0722 * linear(c.blue());
    };
    const auto ls = std::minmax({light(a), light(b)});
    return (ls.second + 0.05) / (ls.first + 0.05);
}

static void checkRadios(const QRadioButton &radio, QPalette palette)
{
    const QColor bg("#1e1e1e"), text("#dedede"), dim("#6c5609"), gold("#f8d15b");
    palette.setColor(QPalette::Window, bg);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Accent, dim);
    for (const qreal scale : {1.0, 1.25, 1.5, 2.0})
    {
        const auto off = drawRadio(radio, palette, false, scale, Qt::ColorScheme::Dark);
        const auto on = drawRadio(radio, palette, true, scale, Qt::ColorScheme::Dark);
        const int middle = qRound(12 * scale);
        assert(off.pixelColor(middle, middle) == bg);
        assert(on.pixelColor(middle, middle) == text);
        assert(pixelContrast(on.pixelColor(middle, middle), bg) >= 3.0);

        // At every quarter turn there is a sufficiently solid stroke pixel
        // even at fractional scale. Edges themselves are antialiased.
        for (QPoint axis : {QPoint(1, 0), QPoint(-1, 0), QPoint(0, 1), QPoint(0, -1)})
        {
            int contrastPixels = 0;
            for (int r = qFloor(4 * scale); r <= qCeil(8 * scale); ++r)
            {
                const auto pixel = off.pixelColor(QPoint(middle, middle) + r * axis);
                assert(pixel.red() == pixel.green() && pixel.green() == pixel.blue());
                contrastPixels += pixelContrast(pixel, bg) >= 3;
            }
            assert(contrastPixels > 0);
        }
        bool antialias = false;
        for (int y = 0; y < off.height(); ++y)
            for (int x = 0; x < off.width(); ++x)
            {
                const auto pixel = off.pixelColor(x, y);
                antialias |= pixel != bg && pixel != text;
            }
        assert(antialias);

        QPalette bright(palette);
        bright.setColor(QPalette::Accent, gold);
        const auto accentOn = drawRadio(radio, bright, true, scale, Qt::ColorScheme::Dark);
        assert(accentOn.pixelColor(middle, middle) == gold);
        assert(pixelContrast(accentOn.pixelColor(middle, middle), bg) >= 3.0);

        bright.setColor(QPalette::Accent, QColor(248, 209, 91, 32));
        assert(drawRadio(radio, bright, true, scale, Qt::ColorScheme::Dark)
                   .pixelColor(middle, middle) == text);
    }

    QPalette poor(palette);
    poor.setColor(QPalette::WindowText, dim);
    const auto stillReadable = drawRadio(radio, poor, true, 1, Qt::ColorScheme::Dark);
    assert(pixelContrast(stillReadable.pixelColor(12, 12), bg) >= 3.0);

    // Qt's Windows high-contrast palette reports an unknown color scheme.
    QPalette contrastPalette(palette);
    contrastPalette.setColor(QPalette::Window, Qt::black);
    contrastPalette.setColor(QPalette::Text, Qt::yellow);
    assert(drawRadio(radio, contrastPalette, false, 1, Qt::ColorScheme::Unknown)
        == drawRadio(radio, contrastPalette, false, 1, Qt::ColorScheme::Light));
    assert(drawRadio(radio, palette, true, 1, Qt::ColorScheme::Dark, false)
        == drawRadio(radio, palette, true, 1, Qt::ColorScheme::Unknown, false));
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

class FixtureCheckbox : public QCheckBox
{
public:
    using QCheckBox::QCheckBox;
    QRect indicator() const
    {
        QStyleOptionButton option;
        initStyleOption(&option);
        return style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this);
    }
};

static QImage renderCheck(FixtureCheckbox &box, Qt::CheckState state)
{
    box.setFocusPolicy(Qt::NoFocus);
    box.setCheckState(state);
    box.ensurePolished();
    box.resize(box.sizeHint());
    box.show();
    QApplication::processEvents();
    QImage image(box.size(), QImage::Format_RGB32);
    image.fill(Qt::magenta);
    box.render(&image);
    return image;
}

static void checkDarkWidgets(QApplication &app)
{
    const QColor bg("#1e1e1e"), text("#dedede"), dim("#6c5609"), gold("#f8d15b");
    QPalette palette = app.palette();
    for (auto role : {QPalette::Window, QPalette::Button, QPalette::Base, QPalette::AlternateBase})
        palette.setColor(role, bg);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(role, text);
    palette.setColor(QPalette::Accent, gold);
    palette.setColor(QPalette::Highlight, gold);
    // The actual Windows Fusion palette can expose the accent as Base.
    QPalette checkboxPalette(palette);
    checkboxPalette.setColor(QPalette::Base, dim);
    FixtureCheckbox box(QStringLiteral("Choice"));
    box.setTristate(true);
    box.setPalette(checkboxPalette);
    const auto off = renderCheck(box, Qt::Unchecked);
    const QRect indicator = box.indicator();
    const QPoint center = indicator.center();
    assert(off.pixelColor(center) == bg); // old Fusion fills with dark gold
    int visible = 0;
    for (int x = indicator.left(); x <= indicator.right(); ++x)
    {
        const auto pixel = off.pixelColor(x, center.y());
        assert(pixel.red() == pixel.green() && pixel.green() == pixel.blue());
        visible += pixelContrast(pixel, bg) >= 3.;
    }
    assert(visible >= 2);
    const auto checked = renderCheck(box, Qt::Checked);
    const auto mixed = renderCheck(box, Qt::PartiallyChecked);
    assert(checked != off && mixed != off && mixed != checked);
    int accent = 0;
    for (int y = indicator.top(); y <= indicator.bottom(); ++y)
        for (int x = indicator.left(); x <= indicator.right(); ++x)
            accent += checked.pixelColor(x, y) == gold;
    assert(accent > 10);
    checkboxPalette.setColor(QPalette::Accent, dim);
    checkboxPalette.setColor(QPalette::Highlight, dim);
    box.setPalette(checkboxPalette);
    const auto dimCheck = renderCheck(box, Qt::Checked);
    int readable = 0;
    for (int y = indicator.top(); y <= indicator.bottom(); ++y)
        for (int x = indicator.left(); x <= indicator.right(); ++x)
            readable += pixelContrast(dimCheck.pixelColor(x, y), bg) >= 3.;
    assert(readable > indicator.height());
    checkboxPalette.setColor(QPalette::Disabled, QPalette::Window, bg);
    checkboxPalette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#777777"));
    checkboxPalette.setColor(QPalette::Disabled, QPalette::Base, dim);
    box.setPalette(checkboxPalette);
    box.setEnabled(false);
    const auto disabled = renderCheck(box, Qt::Unchecked);
    assert(disabled.pixelColor(center) == bg);
    for (int y = indicator.top(); y <= indicator.bottom(); ++y)
        for (int x = indicator.left(); x <= indicator.right(); ++x)
        {
            const QColor pixel = disabled.pixelColor(x, y);
            assert(pixel.red() == pixel.green() && pixel.green() == pixel.blue());
        }
    const auto disabledChecked = renderCheck(box, Qt::Checked);
    assert(disabledChecked != disabled);

    // Actual item-view delegate painting, with neither selection nor focus,
    // not just checking a manually constructed QPalette.
    app.setPalette(palette);
    QTableWidget table(2, 1);
    table.setAlternatingRowColors(true);
    table.setSelectionMode(QAbstractItemView::NoSelection);
    table.setFocusPolicy(Qt::NoFocus);
    table.horizontalHeader()->hide();
    table.verticalHeader()->hide();
    table.setShowGrid(false);
    table.setColumnWidth(0, 140);
    table.setRowHeight(0, 28);
    table.setRowHeight(1, 28);
    table.setItem(0, 0, new QTableWidgetItem(QStringLiteral("First")));
    table.setItem(1, 0, new QTableWidgetItem(QStringLiteral("Second")));
    table.resize(160, 72);
    table.show();
    app.processEvents();
    QImage rows(table.viewport()->size(), QImage::Format_RGB32);
    table.viewport()->render(&rows);
    const QColor first = rows.pixelColor(125, 14), second = rows.pixelColor(125, 42);
    assert(first != second);
    assert(std::abs(first.red() - second.red()) >= 4
        && std::abs(first.red() - second.red()) <= 30);
    assert(first.red() == first.green() && first.green() == first.blue());
    assert(second.red() == second.green() && second.green() == second.blue());
}

static void checkBaseWidgets(QApplication &app, const QColor &background,
                             const QColor &text, const QColor &accent,
                             const QColor &alternate)
{
    QPalette palette = app.palette();
    for (auto role : {QPalette::Window, QPalette::Button, QPalette::Base})
        palette.setColor(role, background);
    palette.setColor(QPalette::AlternateBase, alternate);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(role, text);
    palette.setColor(QPalette::Accent, accent);
    palette.setColor(QPalette::Highlight, accent);
    app.setPalette(palette);

    // The initial platform style in this fixture is Fusion. Light and
    // high-contrast Unknown must render exactly that style's indicators.
    std::unique_ptr<QStyle> base(QStyleFactory::create(QStringLiteral("Fusion")));
    assert(base);
    FixtureCheckbox reference(QStringLiteral("Choice")), actual(QStringLiteral("Choice"));
    reference.setStyle(base.get());
    reference.setPalette(palette);
    actual.setPalette(palette);
    reference.setTristate(true);
    actual.setTristate(true);
    for (auto state : {Qt::Unchecked, Qt::Checked, Qt::PartiallyChecked})
    {
        const auto expected = renderCheck(reference, state).copy(reference.indicator());
        const auto observed = renderCheck(actual, state).copy(actual.indicator());
        assert(expected == observed);
    }

    QTableWidget table(2, 1);
    table.setAlternatingRowColors(true);
    table.setSelectionMode(QAbstractItemView::NoSelection);
    table.setFocusPolicy(Qt::NoFocus);
    table.horizontalHeader()->hide();
    table.verticalHeader()->hide();
    table.setShowGrid(false);
    table.setColumnWidth(0, 140);
    table.setRowHeight(0, 28);
    table.setRowHeight(1, 28);
    table.setItem(0, 0, new QTableWidgetItem(QStringLiteral("First")));
    table.setItem(1, 0, new QTableWidgetItem(QStringLiteral("Second")));
    table.resize(160, 72);
    table.show();
    app.processEvents();
    QImage rows(table.viewport()->size(), QImage::Format_RGB32);
    table.viewport()->render(&rows);
    assert(rows.pixelColor(125, 14) == background);
    assert(rows.pixelColor(125, 42) == alternate);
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
    checkRadios(radio, dark);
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

    // Offscreen does not implement the platform colour-scheme preference.
    // Deliver its public change signal to exercise the real controller and
    // QWidget style swap, independent of the host desktop theme.
    const auto changeScheme = [&app](Qt::ColorScheme scheme) {
        app.styleHints()->colorSchemeChanged(scheme);
        app.processEvents();
    };
    const auto styleName = [&app] {
        // Qt's stylesheet proxy deliberately has no public name.
        const QString sheet = app.styleSheet();
        app.setStyleSheet(QString());
        const QString name = app.style()->objectName();
        app.setStyleSheet(sheet);
        return name;
    };
    changeScheme(Qt::ColorScheme::Dark);
    assert(styleName() == QStringLiteral("terrikon-dark-fusion"));
    checkDarkWidgets(app);
    changeScheme(Qt::ColorScheme::Light);
    assert(styleName().compare(QStringLiteral("fusion"), Qt::CaseInsensitive) == 0);
    checkBaseWidgets(app, QColor("#f2f2f2"), QColor("#202020"), QColor("#c69522"), QColor("#e9e9e9"));
    changeScheme(Qt::ColorScheme::Dark);
    assert(styleName() == QStringLiteral("terrikon-dark-fusion"));
    changeScheme(Qt::ColorScheme::Unknown);
    assert(styleName().compare(QStringLiteral("fusion"), Qt::CaseInsensitive) == 0);
    checkBaseWidgets(app, Qt::black, Qt::yellow, Qt::cyan, QColor("#102050"));
    assert(terrikon::WindowTheme::applyStyle(app, QStringLiteral("Fusion")));
    changeScheme(Qt::ColorScheme::Dark);
    assert(styleName().compare(QStringLiteral("fusion"), Qt::CaseInsensitive) == 0);
    assert(app.styleSheet().isEmpty());
    assert(terrikon::WindowTheme::applyStyle(app, QString()));
    changeScheme(Qt::ColorScheme::Dark);
    assert(styleName() == QStringLiteral("terrikon-dark-fusion"));
    assert(!app.styleSheet().isEmpty());
}
