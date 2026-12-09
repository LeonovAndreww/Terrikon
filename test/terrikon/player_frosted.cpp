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
#include <cassert>
#include <cmath>
#include <memory>

namespace
{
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
    if (argc == 4)
    {
        assert(QByteArray(argv[3]) == "--software");
        QQuickView view;
        view.setSource(QUrl::fromLocalFile(QString::fromLocal8Bit(argv[1])));
        assert(view.status() == QQuickView::Ready);
        auto *panel = view.rootObject()->findChild<QQuickItem *>(QStringLiteral("frostedPanel"));
        assert(panel);
        view.show();
        QCoreApplication::processEvents();
        assert(!panel->property("drawFrost").toBool());
        const auto shot = view.grabWindow();
        assert(!shot.isNull() && shot.pixelColor(56, 302) == QColor("#202631"));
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
    std::unique_ptr<QQuickItem> root(qobject_cast<QQuickItem *>(component.create()));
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
    QImage bright;
    for (bool light : {true, false})
    {
        assert(root->setProperty("bright", light));
        const auto picture = render();
        assert(panel->property("drawFrost").toBool());
        const auto left = picture.pixelColor(56, 302);
        const auto right = picture.pixelColor(604, 287);
        assert(separation(left, right) > 7);
        assert(1.05 / (luminance(left) + 0.05) >= 4.5);
        assert(1.05 / (luminance(right) + 0.05) >= 4.5);
        assert(picture.save(output.filePath(light ? "frosted-bright.png" : "frosted-dark.png")));
        if (light)
            bright = picture;
    }
    assert(root->setProperty("whiteBackdrop", true));
    const auto whiteGlass = render().pixelColor(56, 302);
    assert(1.05 / (luminance(whiteGlass) + 0.05) >= 4.5);
    assert(root->setProperty("whiteBackdrop", false));
    assert(root->setProperty("bright", true));
    const auto originalMap = render();
    assert(root->setProperty("sceneShift", 80));
    const auto shifted = render();
    int maxDifference = 0;
    for (int x = 375; x < 675; x += 10)
        maxDifference = std::max(maxDifference, separation(shifted.pixelColor(x, 251),
                                                           originalMap.pixelColor(x, 251)));
    assert(maxDifference > 14);
    assert(root->setProperty("sceneShift", 0));
    host->setX(85);
    const auto moved = render();
    // Moving the panel leaves the backdrop sample fixed in scene coordinates.
    assert(separation(moved.pixelColor(210, 310), bright.pixelColor(210, 310)) <= 3);
    host->setX(30);
    assert(root->setProperty("hasBackdrop", false));
    const auto fallback = render();
    assert(!panel->property("drawFrost").toBool());
    assert(fallback.pixelColor(56, 302) == QColor("#202631"));
    assert(fallback.save(output.filePath("frosted-fallback.png")));

    root.reset();
    scene.setRenderTarget(QQuickRenderTarget());
    target.reset();
    pass.reset();
    image.reset();
    control.invalidate();
}
