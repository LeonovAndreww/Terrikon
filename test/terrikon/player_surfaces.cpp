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
    {
        QQuickView view;
        view.setInitialProperties({{QStringLiteral("bright"), bright}});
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
        assert(near(sheet->property("opacity").toReal(), 0.94 * 0.8));
        assert(near(notice->property("color").value<QColor>().alphaF(), 0.73 * 0.9));
        assert(root->setProperty("panelLevel", 0.5));
        assert(near(sheet->property("opacity").toReal(), 0.47));
        assert(near(panel->property("color").value<QColor>().alphaF(), 0.47));
        assert(root->setProperty("panelLevel", 0.8));
        view.show();
        QCoreApplication::processEvents();
        const QImage shot = view.grabWindow();
        assert(!shot.isNull() && shot.size() == QSize(852, 460));
        assert(shot.pixelColor(210, 315) != shot.pixelColor(290, 315));
        assert(shot.save(output.filePath(bright ? QStringLiteral("surfaces-bright.png")
                                               : QStringLiteral("surfaces-dark.png"))));
    }
}
