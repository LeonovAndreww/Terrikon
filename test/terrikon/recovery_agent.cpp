#include "util/model_recovery_agent.hpp"

#include <QApplication>
#include <QPushButton>
#include <QTemporaryDir>

// The prompt has no main player window in this test.
void QVLCDialog::setWindowTransientParent(QWidget*, QWindow*, qt_intf_t*) {}

class Queue : public QObject
{
    Q_OBJECT

public:
    QByteArray contents;

    bool isEmpty() const { return contents.isEmpty(); }

    bool restoreSnapshot(qt_intf_t *, const QString &path, const QString &)
    {
        // PlaylistController delivers add notifications through the UI queue.
        QTimer::singleShot(0, this, [this, path]() {
            QFile file(path);
            assert(file.open(QIODevice::ReadOnly));
            contents = file.readAll();
            emit itemsAdded();
        });
        return true;
    }

    void appendUserEntry()
    {
        contents += "#EXTINF:-1,added later\nfile:///later.wav\n";
        emit itemsAdded();
    }

    int serialize(const QString &path, const QString &) const
    {
        QFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size()
             ? VLC_SUCCESS : VLC_EGENERIC;
    }

signals:
    void itemsReset();
    void itemsAdded();
    void itemsMoved();
    void itemsRemoved();
    void itemsUpdated();
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    QSettings settings(dir.filePath("state.ini"), QSettings::IniFormat);
    const QString path = dir.filePath("queue.m3u");
    const QByteArray old = "#EXTM3U\n#EXTINF:-1,old\nfile:///old.wav\n";
    {
        QFile file(path);
        assert(file.open(QIODevice::WriteOnly) && file.write(old) == old.size());
    }
    settings.setValue("Playlist/RecoveryFilePath", path);
    settings.sync();

    Queue queue;
    ModelRecoveryAgent recovery(&settings, QStringLiteral("Playlist"), &queue);
    recovery.prompt(nullptr);

    QMessageBox *question = nullptr;
    for (auto *widget : QApplication::topLevelWidgets())
        if (auto *candidate = qobject_cast<QMessageBox*>(widget))
            question = candidate;
    assert(question && question->isVisible());

    // A user edit coalesced with the first queued update must not be dropped.
    QObject::connect(&queue, &Queue::itemsAdded, &queue, [&]() {
        assert(queue.contents == old);
        queue.appendUserEntry();
    }, Qt::SingleShotConnection);
    question->button(QMessageBox::Yes)->click();

    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &app, [&]() {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly) && file.readAll() != old)
        {
            file.seek(0);
            assert(file.readAll() == queue.contents);
            assert(queue.contents.contains("file:///old.wav"));
            assert(queue.contents.contains("file:///later.wav"));
            app.quit();
        }
    });
    poll.start(50);
    QTimer::singleShot(13000, &app, [&]() {
        qCritical("First recovery save did not include the user's edit");
        app.exit(1);
    });
    return app.exec();
}

#include "recovery_agent.moc"
