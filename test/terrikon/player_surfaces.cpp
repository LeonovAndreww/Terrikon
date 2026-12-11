#include "surface_styles_fixture.hpp"

#include <QColor>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QQuickItem>
#include <QQuickView>

#include <cassert>
#include <cmath>

static bool near(qreal a, qreal b) { return std::abs(a - b) < 0.005; }

static qreal luminance(const QColor &color)
{
    const auto linear = [](qreal channel) {
        return channel <= 0.04045 ? channel / 12.92
                                  : std::pow((channel + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF())
         + 0.0722 * linear(color.blueF());
}

static QColor overWhite(const QColor &color)
{
    const auto mix = [alpha = color.alphaF()](qreal channel) {
        return channel * alpha + (1 - alpha);
    };
    return QColor::fromRgbF(mix(color.redF()), mix(color.greenF()), mix(color.blueF()));
}

static void checkControls(QQuickItem *root, QObject *tokens)
{
    const auto color = [tokens](const char *name) {
        return tokens->property(name).value<QColor>();
    };
    for (const char *preset : {"classic", "mono", "frosted", "fluid", "layered", "graphite"})
    {
        assert(root->setProperty("preset", QString::fromLatin1(preset)));
        for (int level : {0, 1})
        {
            assert(tokens->setProperty("transparency", level));
            const auto idle = color("mediaControlFill");
            const auto hover = color("mediaControlHoverFill");
            assert(idle != hover);
            assert(near(idle.alphaF(), hover.alphaF()));
            if (level == 0 || QString::fromLatin1(preset) != "classic")
                assert(near(idle.alphaF(), 1));
            assert((luminance(color("overlayText")) + 0.05)
                   / (luminance(overWhite(hover)) + 0.05) >= 4.5);
            assert((luminance(color("optionSelectedFill")) + 0.05)
                   / (luminance(color("optionSelectedText")) + 0.05) >= 4.5);
            assert(color("optionFill") != color("optionHoverFill"));
            // White is the worst plausible opaque artwork behind these scrims.
            const auto artist = color("overlaySecondaryText");
            for (const char *role : {"artworkTextScrim", "secondaryNoticeFill"})
            {
                const auto backing = color(role);
                assert((luminance(artist) + 0.05) / (luminance(overWhite(backing)) + 0.05) >= 4.5);
                if (level == 0)
                    assert(near(backing.alphaF(), 1));
            }
            assert((luminance(color("overlayText")) + 0.05)
                   / (luminance(overWhite(color("gestureFill"))) + 0.05) >= 4.5);
        }
    }
}


int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    assert(argc == 3);
    QDir output(QString::fromLocal8Bit(argv[2]));
    const QVariantMap styles = builtinStyleValues(QFileInfo(QString::fromLocal8Bit(argv[1])).dir().filePath(QStringLiteral("../..")));
    for (bool bright : {false, true})
        for (bool mono : {false, true})
        {
            QQuickView view;
            view.setInitialProperties({{QStringLiteral("bright"), bright}, {QStringLiteral("styles"), styles},
                                       {QStringLiteral("preset"),
                                        mono ? QStringLiteral("mono") : QStringLiteral("classic")}});
            view.setSource(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
            assert(view.status() == QQuickView::Ready);
            auto *root = view.rootObject();
            auto *tokens = root->findChild<QObject *>(QStringLiteral("surfaceTokens"));
            auto *panel = root->findChild<QObject *>(QStringLiteral("floatingPanel"));
            auto *compact = root->findChild<QObject *>(QStringLiteral("compactPanel"));
            auto *sheet = root->findChild<QObject *>(QStringLiteral("editingSheet"));
            auto *notice = root->findChild<QObject *>(QStringLiteral("noticeSample"));
            assert(tokens && panel && compact && sheet && notice);
            assert(panel->property("color").value<QColor>() == compact->property("color").value<QColor>());
            assert(panel->property("radius").toReal() == 13);
            assert(compact->property("radius").toReal() == 10);
            const auto fill = [panel] { return panel->property("color").value<QColor>(); };
            const auto noticeAlpha = [notice] {
                return notice->property("color").value<QColor>().alphaF();
            };
            assert(near(sheet->property("opacity").toReal(), mono ? 1 : 0.94 * 0.8));
            assert(near(noticeAlpha(), mono ? 1 : 0.73 * 0.9));
            assert(root->setProperty("panelLevel", 0.5));
            assert(root->setProperty("overlayLevel", 0.5));
            assert(near(sheet->property("opacity").toReal(), mono ? 1 : 0.47));
            assert(near(fill().alphaF(), mono ? 1 : 0.47));
            assert(near(noticeAlpha(), mono ? 1 : 0.73 * 0.5));
            if (mono)
            {
                assert(fill() == QColor("#181818"));
                assert(sheet->property("color").value<QColor>() ==
                       QColor(bright ? "#f5f5f5" : "#212121"));
            }
            assert(root->setProperty("panelLevel", 0.8));
            assert(root->setProperty("overlayLevel", 0.9));
            view.show();
            QCoreApplication::processEvents();
            const QImage shot = view.grabWindow();
            assert(!shot.isNull() && shot.size() == QSize(852, 460));
            assert(shot.pixelColor(210, 315) != shot.pixelColor(290, 315));
            const auto prefix = mono ? QStringLiteral("mono") : QStringLiteral("surfaces");
            const auto suffix = bright ? QStringLiteral("-bright.png") : QStringLiteral("-dark.png");
            assert(shot.save(output.filePath(prefix + suffix)));
            checkControls(root, tokens);
        }
}
