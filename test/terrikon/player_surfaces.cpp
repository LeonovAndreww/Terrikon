#include <QColor>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QQuickItem>
#include <QQuickView>

#include <cassert>
#include <cmath>

static bool near(qreal a, qreal b) { return std::abs(a - b) < 0.005; }

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    assert(argc == 3);
    QDir output(QString::fromLocal8Bit(argv[2]));
    for (bool bright : {false, true})
        for (bool mono : {false, true})
        {
            QQuickView view;
            view.setInitialProperties({{QStringLiteral("bright"), bright},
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
        }
}
