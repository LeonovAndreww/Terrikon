#include "player_style_fixture.hpp"
#include <QColor>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickRenderControl>
#include <QQuickRenderTarget>
#include <QQuickWindow>
#include <QQuickView>
#include <QVulkanInstance>
#include <rhi/qrhi.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <memory>

namespace
{
struct Profile
{
    const char *id;
    const char *fallback;
};

constexpr Profile profiles[] = {
    {"frosted", "#202631"},
    {"fluid", "#1a2534"},
    {"layered", "#262a38"},
    {"graphite", "#1c1e24"},
};
double channel(int value)
{
    const double s = value / 255.0;
    return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
}

double luminance(QColor color)
{
    return 0.2126 * channel(color.red()) + 0.7152 * channel(color.green()) + 0.0722 * channel(color.blue());
}

int separation(QColor a, QColor b)
{
    return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
}
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    assert(argc == 3 || argc == 4);
    const auto availableStyles = playerStyleFixture(argv[1]);
    if (argc == 4)
    {
        assert(QByteArray(argv[3]) == "--software");
        QQuickView view;
        view.setInitialProperties({{QStringLiteral("styleCatalog"), availableStyles}});
        view.setSource(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
        assert(view.status() == QQuickView::Ready);
        auto *panel = view.rootObject()->findChild<QQuickItem *>(QStringLiteral("frostedPanel"));
        assert(panel);
        view.show();
        QCoreApplication::processEvents();
        for (const auto &profile : profiles)
        {
            const auto id = QString::fromLatin1(profile.id);
            if (!availableStyles.contains(id))
                continue;
            assert(view.rootObject()->setProperty("testPreset", id));
            assert(!panel->property("drawMaterial").toBool());
            const auto shot = view.grabWindow();
            assert(!shot.isNull() && shot.pixelColor(56, 302) == QColor(profile.fallback));
        }
        return 0;
    }
    QVulkanInstance instance;
    assert(instance.create());
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Vulkan);
    QQuickRenderControl control;
    QQuickWindow scene(&control);
    scene.setVulkanInstance(&instance);
    const QSize size(720, 420);
    scene.resize(size);
    assert(control.initialize());
    auto *rhi = control.rhi();
    assert(rhi);
    std::unique_ptr<QRhiTexture> image(rhi->newTexture(QRhiTexture::RGBA8, size, 1,
        QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource));
    assert(image->create());
    std::unique_ptr<QRhiTextureRenderTarget> target(
        rhi->newTextureRenderTarget(QRhiTextureRenderTargetDescription(QRhiColorAttachment(image.get()))));
    std::unique_ptr<QRhiRenderPassDescriptor> pass(target->newCompatibleRenderPassDescriptor());
    target->setRenderPassDescriptor(pass.get());
    assert(target->create());
    scene.setRenderTarget(QQuickRenderTarget::fromRhiRenderTarget(target.get()));

    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
    if (component.isError())
        qFatal("%s", qPrintable(component.errorString()));
    std::unique_ptr<QQuickItem> root(qobject_cast<QQuickItem *>(component.createWithInitialProperties(
        {{QStringLiteral("styleCatalog"), playerStyleFixture(argv[1])}})));
    assert(root);
    root->setParentItem(scene.contentItem());
    auto *host = root->findChild<QQuickItem *>(QStringLiteral("panelHost"));
    auto *panel = root->findChild<QQuickItem *>(QStringLiteral("frostedPanel"));
    assert(host && panel);

    const auto render = [&] {
        QImage pixels;
        for (int i = 0; i < 4; ++i)
        {
            QCoreApplication::processEvents();
            control.polishItems();
            control.beginFrame();
            control.sync();
            control.render();
            QRhiReadbackResult result;
            result.completed = [&] {
                assert(result.pixelSize == size);
                pixels = QImage(reinterpret_cast<const uchar *>(result.data.constData()),
                                size.width(), size.height(), QImage::Format_RGBA8888).copy();
            };
            auto *readback = rhi->nextResourceUpdateBatch();
            readback->readBackTexture(QRhiReadbackDescription(image.get()), &result);
            control.commandBuffer()->resourceUpdate(readback);
            control.endFrame();
            assert(!pixels.isNull());
        }
        return pixels;
    };

    const QDir output(QString::fromLocal8Bit(argv[2]));
    for (const auto &profile : profiles)
    {
        const QString preset = QString::fromLatin1(profile.id);
        if (!availableStyles.contains(preset))
            continue;
        const bool subtle = preset == QStringLiteral("layered") || preset == QStringLiteral("graphite");
        assert(root->setProperty("testPreset", preset));
        assert(root->setProperty("hasBackdrop", true));
        QImage bright;
        for (bool light : {true, false})
        {
            assert(root->setProperty("bright", light));
            const auto picture = render();
            assert(panel->property("drawMaterial").toBool());
            const auto left = picture.pixelColor(56, 302);
            const auto right = picture.pixelColor(604, 287);
            assert(separation(left, right) > (subtle ? 2 : 7));
            assert(1.05 / (luminance(left) + 0.05) >= 4.5);
            assert(1.05 / (luminance(right) + 0.05) >= 4.5);
            const auto suffix = light ? QStringLiteral("-bright.png") : QStringLiteral("-dark.png");
            assert(picture.save(output.filePath(preset + suffix)));
            if (light)
                bright = picture;
        }
        assert(root->setProperty("whiteBackdrop", true));
        const auto whiteGlass = render();
        for (int y : {125, 302})
            for (int x : {49, 56, 170, 315})
                assert(1.05 / (luminance(whiteGlass.pixelColor(x, y)) + 0.05) >= 4.5);
        assert(root->setProperty("whiteBackdrop", false));
        assert(root->setProperty("bright", true));
        const auto originalMap = render();
        assert(root->setProperty("sceneShift", 80));
        const auto shifted = render();
        int maxDifference = 0;
        for (int x = 375; x < 675; x += 10)
            maxDifference = std::max(maxDifference, separation(shifted.pixelColor(x, 251),
                                                               originalMap.pixelColor(x, 251)));
        assert(maxDifference > (subtle ? 4 : 14));
        assert(root->setProperty("sceneShift", 0));
        host->setX(85);
        const auto moved = render();
        // At its center the panel leaves its scene-space sample fixed.
        assert(separation(moved.pixelColor(210, 310), bright.pixelColor(210, 310)) <= 3);
        host->setX(30);
        assert(root->setProperty("hasBackdrop", false));
        const auto fallback = render();
        assert(!panel->property("drawMaterial").toBool());
        assert(fallback.pixelColor(56, 302) == QColor(profile.fallback));
        assert(fallback.save(output.filePath(preset + QStringLiteral("-fallback.png"))));
    }

    assert(root->setProperty("hasBackdrop", true));
    assert(root->setProperty("testPreset", QStringLiteral("fluid")));
    assert(root->setProperty("refractionTarget", true));
    const auto refracted = render();
    assert(root->setProperty("refractionTarget", false));
    assert(root->setProperty("whiteBackdrop", true));
    const auto white = render();
    // The light sample has bent inward under the left rim: a plain tint
    // at x=33 would see black. The center still samples the same white.
    assert(separation(refracted.pixelColor(33, 274), white.pixelColor(33, 274)) < 35);
    assert(separation(refracted.pixelColor(90, 274), white.pixelColor(90, 274)) <= 3);

    // Keep the selected material while moving its visual strength towards
    // the opaque palette, then restore it without rebuilding the surface.
    const QPoint sample(56, 302);
    const QColor opaque("#1a2534");
    const auto full = white.pixelColor(sample);
    assert(root->setProperty("testTransparency", 0.5));
    const auto halfway = render().pixelColor(sample);
    assert(panel->property("drawMaterial").toBool());
    for (const auto channels : {std::array{full.red(), opaque.red(), halfway.red()},
                                std::array{full.green(), opaque.green(), halfway.green()},
                                std::array{full.blue(), opaque.blue(), halfway.blue()}})
        assert(std::abs((channels[0] + channels[1]) / 2.0 - channels[2]) <= 1.5);
    assert(root->setProperty("testTransparency", 0.0));
    assert(render().pixelColor(sample) == opaque);
    assert(!panel->property("drawMaterial").toBool());
    assert(root->setProperty("testTransparency", 1.0));
    assert(render().pixelColor(sample) == full);
    assert(panel->property("drawMaterial").toBool());

    assert(root->setProperty("testPreset", QStringLiteral("classic")));
    assert(root->setProperty("testTransparency", 0.0));
    assert(render().pixelColor(sample) == QColor(23, 23, 23));
    assert(!panel->property("drawMaterial").toBool());

    root.reset();
    scene.setRenderTarget(QQuickRenderTarget());
    target.reset();
    pass.reset();
    image.reset();
    control.invalidate();
}
