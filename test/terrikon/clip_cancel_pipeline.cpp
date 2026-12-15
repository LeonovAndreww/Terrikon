#include "terrikon/media_tools.hpp"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMimeData>
#include <QSaveFile>
#include <QTimer>

// Module name normally provided by the GUI plugin entry point.
extern "C" const char vlc_module_name[] = "terrikon-clip-cancel-test";

namespace {

using terrikon::ClipExporter;

const QString cancelled = QStringLiteral("Cancelled.");
const QString occupied = QStringLiteral("take.mkv");
const QByteArray original = "an existing clip";
const QString clipboardMarker = QStringLiteral("leave this on the clipboard");

struct Result
{
    int completions = 0;
    bool ok = false;
    QString output;
    QString error;
};

void expect(bool condition, const char *what)
{
    if (!condition)
        qFatal("%s", what);
}

QByteArray contents(const QString &path)
{
    QFile file(path);
    expect(file.open(QIODevice::ReadOnly), "could not read fixture or output");
    return file.readAll();
}

void writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    expect(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "could not write fixture");
    expect(file.write(bytes) == bytes.size() && file.flush(), "incomplete fixture write");
}

enum class Action { Keep, CancelPlanning, CancelRunning, CancelExited, CannotStart };

Result exportClip(ClipExporter &exporter, const QString &input, const QString &output,
                  Action action)
{
    QEventLoop loop;
    QTimer watchdog;
    watchdog.setSingleShot(true);
    QObject::connect(&watchdog, &QTimer::timeout, &loop, &QEventLoop::quit);
    Result result;
    bool acted = false;

    QObject::connect(&exporter, &ClipExporter::finished, &loop,
                     [&](bool ok, const QString &path, const QString &error) {
        ++result.completions;
        result.ok = ok;
        result.output = path;
        result.error = error;
        expect(!exporter.running(), "exporter still busy when finished was delivered");
        // Give an abandoned planning reply or repeated process notification
        // a chance to arrive before checking that the terminal signal is unique.
        QTimer::singleShot(100, &loop, &QEventLoop::quit);
    });
    if (action == Action::CancelPlanning)
        QObject::connect(&exporter, &ClipExporter::runningChanged, &loop, [&] {
            if (exporter.running() && !acted)
            {
                acted = true;
                exporter.cancel();
                exporter.cancel();
            }
        });

    QTimer gate;
    gate.setInterval(2);
    QObject::connect(&gate, &QTimer::timeout, &loop, [&] {
        for (auto *child : exporter.findChildren<QProcess *>())
        {
            const qint64 pid = child->processId();
            if (pid <= 0 || child->state() != QProcess::Running)
                continue;
            gate.stop();
            if (action == Action::CancelExited)
                QObject::connect(child, &QProcess::readChannelFinished, &loop, [&, child] {
                    // Qt has reaped the process but has not delivered finished().
                    expect(child->state() == QProcess::NotRunning
                           && child->exitStatus() == QProcess::NormalExit && child->exitCode() == 0,
                           "encoder did not exit successfully before cancellation");
                    expect(result.completions == 0 && exporter.running(),
                           "Qt handled encoder completion too early");
                    acted = true;
                    exporter.cancel();
                    exporter.cancel();
                });
            else if (action == Action::CancelRunning)
                QObject::connect(child, &QProcess::readyReadStandardOutput, &loop, [&, child] {
                    if (!acted && child->state() == QProcess::Running)
                    {
                        acted = true;
                        exporter.cancel();
                        exporter.cancel();
                    }
                });
            else
                acted = true;

            // Pace only the live-cancel fixture so the first encoder progress
            // update arrives before the child has finished.
            QSaveFile release(qEnvironmentVariable("TERRIKON_TEST_GATE") + QString::number(pid));
            const QByteArray mode = action == Action::CancelRunning ? QByteArray("pace") : QByteArray();
            expect(release.open(QIODevice::WriteOnly) && release.write(mode) == mode.size()
                   && release.commit(), "could not release the encoder gate");
            break;
        }
    });

    const QVariantMap params{
        {QStringLiteral("input"), input},
        {QStringLiteral("start"), 0.},
        {QStringLiteral("end"), 2.},
        {QStringLiteral("preset"), QStringLiteral("copy")},
        {QStringLiteral("output"), output},
        {QStringLiteral("copyToClipboard"), true},
    };
    if (action != Action::CancelPlanning && action != Action::CannotStart)
        gate.start();
    expect(exporter.start(params), "export refused a new job");
    watchdog.start(12000);
    loop.exec();
    expect(result.completions == 1, "expected exactly one export completion");
    expect(acted || action == Action::CannotStart, "test did not reach its planned action");
    return result;
}

void verifyDiscarded(const Result &result, const QDir &dir)
{
    expect(!result.ok && result.output.isEmpty() && result.error == cancelled,
           "cancelled export reported completion or lost the cancellation");
    expect(contents(dir.filePath(occupied)) == original, "existing clip was modified");
    expect(dir.entryList({QStringLiteral("*.mkv")}, QDir::Files) == QStringList{occupied},
           "cancelled export left a visible clip");
    expect(dir.entryList({QStringLiteral(".terrikon-clip-*")}, QDir::Dirs | QDir::Hidden).isEmpty(),
           "cancelled export left a staging directory");
    expect(QApplication::clipboard()->text() == clipboardMarker,
           "cancelled export changed the clipboard");
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    expect(argc == 4, "expected input, output directory and encoder wrapper");
    expect(!qEnvironmentVariableIsEmpty("TERRIKON_TEST_GATE"), "no encoder gate configured");
    const QString input = QString::fromLocal8Bit(argv[1]);
    const QDir output(QString::fromLocal8Bit(argv[2]));
    const QString wrapper = QString::fromLocal8Bit(argv[3]);
    const QString destination = output.filePath(occupied);
    const QByteArray inputBefore = contents(input);
    const QByteArray wrapperBefore = contents(wrapper);
    writeFile(destination, original);
    QApplication::clipboard()->setText(clipboardMarker);

    ClipExporter exporter;
    verifyDiscarded(exportClip(exporter, input, destination, Action::CancelExited), output);
    qInfo("late cancellation after successful child exit: no output, one completion");
    verifyDiscarded(exportClip(exporter, input, destination, Action::CancelRunning), output);
    qInfo("running cancellation: no output, one completion");
    verifyDiscarded(exportClip(exporter, input, destination, Action::CancelPlanning), output);
    qInfo("planning cancellation: no output, one completion");

    // Keep the executable bit, but give the process an unavailable interpreter.
    writeFile(wrapper, "#!/terrikon-test/no-such-interpreter\n");
    const auto failed = exportClip(exporter, input, destination, Action::CannotStart);
    writeFile(wrapper, wrapperBefore);
    expect(!failed.ok && failed.output.isEmpty()
           && failed.error == QStringLiteral("ffmpeg could not be started."),
           "launch failure was not distinguished from cancellation");
    expect(contents(destination) == original && QApplication::clipboard()->text() == clipboardMarker,
           "launch failure changed the existing clip or clipboard");
    expect(output.entryList({QStringLiteral(".terrikon-clip-*")}, QDir::Dirs | QDir::Hidden).isEmpty(),
           "launch failure left a staging directory");
    qInfo("failed launch: one error, no lost file");

    const auto saved = exportClip(exporter, input, destination, Action::Keep);
    const QString sibling = output.filePath(QStringLiteral("take_2.mkv"));
    expect(saved.ok && saved.output == sibling && saved.error.isEmpty(),
           "reuse after cancellation/failure did not publish to a free sibling");
    expect(QApplication::clipboard()->mimeData()->urls() == QList<QUrl>{QUrl::fromLocalFile(sibling)},
           "successful clip did not reach the clipboard");
    const QByteArray savedBytes = contents(sibling);
    expect(!savedBytes.isEmpty(), "saved clip is empty");
    exporter.cancel();
    expect(contents(sibling) == savedBytes && contents(destination) == original
           && contents(input) == inputBefore,
           "a late no-op cancellation changed a published, pre-existing or source file");
    qInfo("normal reuse: one published sibling and correct clipboard URL");
}
