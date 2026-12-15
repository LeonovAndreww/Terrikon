#include "terrikon/media_tools.hpp"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QTimer>
#include <QThread>
#include <QWindow>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <thread>

extern "C" const char vlc_module_name[] = "terrikon-save-as-test";

using terrikon::ClipExporter;

static void check(bool condition, const char *message)
{
    if (!condition)
        qFatal("%s", message);
}

template<class Predicate>
static void until(Predicate f, const char *failure)
{
    QElapsedTimer wait;
    wait.start();
    while (!f())
    {
        check(wait.elapsed() < 8000, failure);
        QCoreApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QThread::msleep(2);
    }
}

static void touch(const QString &path)
{
    QFile f(path);
    check(f.open(QIODevice::WriteOnly | QIODevice::NewOnly), "could not open a probe gate");
}

static QVariantMap request(const QDir &dir, const QString &name)
{
    return {{QStringLiteral("input"), dir.filePath(name)},
            {QStringLiteral("start"), 0.},
            {QStringLiteral("end"), 1.},
            {QStringLiteral("preset"), QStringLiteral("copy")},
            {QStringLiteral("tracks"), QVariantList{
                QVariantMap{{QStringLiteral("index"),0},{QStringLiteral("enabled"),true}}}}};
}

static QFileDialog *visibleDialog()
{
    for (auto *widget : QApplication::topLevelWidgets())
        if (auto *dialog = qobject_cast<QFileDialog *>(widget); dialog && dialog->isVisible())
            return dialog;
    return nullptr;
}

static void enterDestination(QFileDialog *dialog, const QString &name)
{
    auto *edit = dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"));
    check(edit, "the offscreen chooser has no file name editor");
    edit->setText(name);
    check(QMetaObject::invokeMethod(dialog,"accept"), "dialog had no accept slot");
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    check(argc == 3, "expected fixture dir and test case");
    const QDir dir(QString::fromLocal8Bit(argv[1]));
    const QString which=QString::fromLocal8Bit(argv[2]);
    auto exporter = std::make_unique<ClipExporter>();
    const auto path = [&](const QString &f) { return dir.filePath(f); };
    const auto ready = [&](const QString &f) { return QFileInfo::exists(path(f + QStringLiteral(".ready"))); };
    const auto gate = [&](const QString &f) { touch(path(f + QStringLiteral(".release"))); };

    if (which == QStringLiteral("heartbeat"))
    {
        QElapsedTimer clock;
        clock.start();
        qint64 last = clock.elapsed(), maxGap = 0;
        int ticks = 0;
        std::atomic<bool> released(false);
        QTimer beat;
        beat.setTimerType(Qt::PreciseTimer);
        beat.setInterval(5);
        QObject::connect(&beat, &QTimer::timeout, &app, [&] {
            // Qt/the window system may have their own first-show cost.
            // Count only the deliberately blocked filesystem/probe window.
            if (released.load())
                return;
            const auto now = clock.elapsed();
            maxGap = std::max(maxGap, now - last);
            last = now;
            ++ticks;
        });
        beat.start();
        std::thread releaseProbe([&] {
            QThread::msleep(650);
            released.store(true);
            gate(QStringLiteral("a.mp4"));
        });
        QElapsedTimer call;
        call.start();
        exporter->chooseSavePath(request(dir, QStringLiteral("a.mp4")), nullptr);
        const auto callMs = call.elapsed();
        until([&] { return visibleDialog(); }, "dialog not opened after gated probe");
        auto *dialog = visibleDialog();
        check(dialog->selectedFiles().value(0).endsWith(QStringLiteral(".mp4")),
              "compatible fixture did not suggest MP4");
        std::printf("new call=%lld ms, heartbeat max=%lld ms, ticks=%d, hint=%s\n",
                    (long long)callMs, (long long)maxGap, ticks,
                    qPrintable(QFileInfo(dialog->selectedFiles().value(0)).fileName()));
        std::fflush(stdout);
        check(callMs < 200 && ticks >= 30 && maxGap < 300,
              "asynchronous Save As still held the interface thread");
        dialog->reject();
        check(!exporter->choosingSavePath(), "reject did not reset the chooser");
        releaseProbe.join();
        return 0;
    }

    QList<QVariantMap> chosen;
    QStringList errors;
    bool encoded = false;
    bool encodedOk = false;
    QString encodeError;
    QObject observer;
    QObject::connect(exporter.get(), &ClipExporter::savePathChosen, &observer,
                     [&](const QVariantMap &data) { chosen << data; });
    QObject::connect(exporter.get(), &ClipExporter::savePathError, &observer,
                     [&](const QString &error) { errors << error; });
    QObject::connect(exporter.get(), &ClipExporter::finished, &observer,
                     [&](bool ok, const QString &, const QString &error) {
        encoded = true;
        encodedOk = ok;
        encodeError = error;
    });

    if (which == QStringLiteral("snapshot"))
    {
        auto original=request(dir,QStringLiteral("a.mp4"));
        exporter->chooseSavePath(original,nullptr);
        until([&] { return ready(QStringLiteral("a.mp4")); }, "first probe missing");
        check(exporter->choosingSavePath()&&!visibleDialog(), "premature dialog");
        check(!exporter->start(request(dir,QStringLiteral("b.mkv"))),
              "a different export stole the pending destination");
        exporter->chooseSavePath(request(dir,QStringLiteral("b.mkv")),nullptr);
        original.insert(QStringLiteral("input"),path(QStringLiteral("b.mkv")));
        original.insert(QStringLiteral("start"),.5);
        gate(QStringLiteral("a.mp4"));
        until([&] { return visibleDialog(); }, "snapshot dialog absent");
        auto *dialog=visibleDialog();
        check(QFileInfo(dialog->selectedFiles().value(0)).fileName()
                  ==QStringLiteral("a_clip_00-00-00.mp4")
              && dialog->defaultSuffix()==QStringLiteral("mp4"), "dialog lost the original hint");
        const QString target=path(QStringLiteral("chosen with spaces"));
        check(!QFileInfo::exists(target), "chosen fixture already exists");
        enterDestination(dialog, QFileInfo(target).fileName());
        until([&] { return !chosen.isEmpty(); }, "Save As did not hand off parameters");
        check(chosen.size()==1 && errors.isEmpty()
              && chosen.first().value(QStringLiteral("input")).toString()==path(QStringLiteral("a.mp4"))
              && chosen.first().value(QStringLiteral("start")).toDouble()==0.
              && chosen.first().value(QStringLiteral("output")).toString()==target+QStringLiteral(".mp4")
              && !ready(QStringLiteral("b.mkv")), "chosen clip state was replaced in flight");
        check(exporter->start(chosen.first()), "selected clip not accepted");
        until([&] { return encoded; }, "selected clip did not finish");
        check(encodedOk, "ordinary selected export failed");
    }
    else if (which == QStringLiteral("latest"))
    {
        exporter->chooseSavePath(request(dir,QStringLiteral("a.mp4")),nullptr);
        until([&] { return ready(QStringLiteral("a.mp4")); }, "first probe missing");
        exporter->cancelSavePath();
        check(!exporter->choosingSavePath(), "cancel left pending state");
        exporter->chooseSavePath(request(dir,QStringLiteral("c.mp4")),nullptr);
        exporter->cancelSavePath();
        QElapsedTimer replacement;
        replacement.start();
        exporter->chooseSavePath(request(dir,QStringLiteral("b.mkv")),nullptr);
        // No gate release: the next request must run without waiting for
        // a timeout on the subprocess already owned by the old request.
        until([&] {
            check(!visibleDialog(), "stale completion opened a chooser");
            return ready(QStringLiteral("b.mkv"));
        }, "replacement probe never started");
        check(!visibleDialog() && !ready(QStringLiteral("c.mp4"))
                  && replacement.elapsed() < 2000, "discarded request ran or blocked its replacement");
        gate(QStringLiteral("b.mkv"));
        until([&] { return visibleDialog(); }, "replacement chooser never appeared");
        check(visibleDialog()->defaultSuffix()==QStringLiteral("mkv")
              && QFileInfo(visibleDialog()->selectedFiles().value(0)).fileName()
                   ==QStringLiteral("b_clip_00-00-00.mkv"),
              "incompatible copied streams incorrectly suggested MP4");
        visibleDialog()->reject();
        check(chosen.isEmpty()&&errors.isEmpty()&&!exporter->choosingSavePath(),
              "rejection selected a file or leaked the request");
    }
    else if (which == QStringLiteral("revalidate"))
    {
        exporter->chooseSavePath(request(dir,QStringLiteral("a.mp4")),nullptr);
        until([&] { return ready(QStringLiteral("a.mp4")); }, "probe missing");
        gate(QStringLiteral("a.mp4"));
        until([&] { return visibleDialog(); }, "revalidation chooser never appeared");
        check(visibleDialog()->defaultSuffix()==QStringLiteral("mp4"), "expected an MP4 suggestion");
        // After opening, the original path changes to data that MP4 cannot contain.
        check(QFile::remove(path(QStringLiteral("a.mp4")))
              && QFile::copy(path(QStringLiteral("b.mkv")),path(QStringLiteral("a.mp4"))),
              "could not replace the fixture with incompatible streams");
        auto *dialog = visibleDialog();
        const auto output=path(QStringLiteral("expected.mp4"));
        enterDestination(dialog, QFileInfo(output).fileName());
        until([&] { return !chosen.isEmpty(); }, "missing selection");
        check(chosen.first().value(QStringLiteral("output")).toString()==output,
              "user-selected extension was altered");
        check(exporter->start(chosen.first()), "validated request not started");
        until([&] { return encoded; }, "encode validation did not complete");
        check(!encodedOk && encodeError.contains(QStringLiteral("selected format"))
              && !QFileInfo::exists(output) && !QFileInfo::exists(path(QStringLiteral("expected.mkv"))),
              "format validation trusted the stale preview or switched container");
    }
    else if (which == QStringLiteral("window"))
    {
        auto window=std::make_unique<QWindow>();
        exporter->chooseSavePath(request(dir,QStringLiteral("a.mp4")),window.get());
        until([&] { return ready(QStringLiteral("a.mp4")); }, "probe missing");
        gate(QStringLiteral("a.mp4"));
        until([&] { return visibleDialog(); }, "chooser not opened");
        check(visibleDialog()->windowHandle()->transientParent()==window.get(),
              "chooser did not attach to the originating window");
        window.reset();
        until([&] { return !exporter->choosingSavePath(); }, "destroyed transient owner left chooser open");
        check(!visibleDialog()&&chosen.isEmpty(), "closed owner accepted a destination");
    }
    else if (which == QStringLiteral("window-during-probe"))
    {
        auto window=std::make_unique<QWindow>();
        exporter->chooseSavePath(request(dir,QStringLiteral("a.mp4")),window.get());
        until([&] { return ready(QStringLiteral("a.mp4")); }, "probe missing");
        window.reset();
        check(!exporter->choosingSavePath() && !visibleDialog(), "closing a window did not cancel preparation");
        exporter->chooseSavePath(request(dir,QStringLiteral("c.mp4")),nullptr);
        check(!ready(QStringLiteral("c.mp4")), "window closure multiplied format workers");
        until([&] { return ready(QStringLiteral("c.mp4")); }, "replacement after window closure not served");
        check(!QFileInfo::exists(path(QStringLiteral("a.mp4.release"))),
              "destroying a window waited for the former probe");
        gate(QStringLiteral("c.mp4"));
        until([&] { return visibleDialog(); }, "replacement chooser absent");
        check(visibleDialog()->selectedFiles().value(0).endsWith(QStringLiteral("c_clip_00-00-00.mp4")),
              "closed window's old suggestion was opened");
        visibleDialog()->reject();
        check(chosen.isEmpty() && errors.isEmpty(), "window closure submitted a path");
    }
    else if (which == QStringLiteral("timeout-control"))
    {
        int ticks=0;
        QTimer beat;
        beat.setInterval(5);
        QObject::connect(&beat,&QTimer::timeout,&observer,[&] { ++ticks; });
        beat.start();
        QElapsedTimer time;
        time.start();
        const auto params=request(dir,QStringLiteral("a.mp4"));
        exporter->chooseSavePath(params,nullptr);
        until([&] { return visibleDialog(); }, "FFprobe timeout did not return a safe suggestion");
        check(time.elapsed()>=3500 && ticks>=300
              && visibleDialog()->defaultSuffix()==QStringLiteral("mkv"),
              "timed-out probe stopped the interface or did not fall back to MKV");
        const auto first=time.elapsed();
        visibleDialog()->reject();
        gate(QStringLiteral("a.mp4"));
        exporter->chooseSavePath(params,nullptr);
        until([&] { return visibleDialog(); }, "second probe did not restore the chooser");
        check(visibleDialog()->defaultSuffix()==QStringLiteral("mp4"),
              "failed probe was cached as a permanent container constraint");
        visibleDialog()->reject();
        std::printf("timeout took %lld ms, interface stayed active and MP4 recovered\n",
                    (long long)first);
    }
    else if (which == QStringLiteral("destroy-open-chooser"))
    {
        auto window=std::make_unique<QWindow>();
        exporter->chooseSavePath(request(dir,QStringLiteral("a.mp4")),window.get());
        until([&] { return ready(QStringLiteral("a.mp4")); }, "probe missing");
        gate(QStringLiteral("a.mp4"));
        until([&] { return visibleDialog(); }, "chooser not opened");
        exporter.reset();
        check(!visibleDialog() && chosen.isEmpty() && errors.isEmpty(),
              "destroyed exporter kept a visible chooser or accepted its path");
    }
    else if (which == QStringLiteral("path-only"))
    {
        until([&] { return QFileInfo::exists(path(QStringLiteral("encoders.ready"))); },
              "encoder enumeration did not reach its independent gate");
        auto params=request(dir,QStringLiteral("a.mp4"));
        params.insert(QStringLiteral("preset"), QStringLiteral("quality"));
        params.insert(QStringLiteral("codec"), QStringLiteral("h264"));
        params.insert(QStringLiteral("temporary"), true);
        const QString tempClips = QDir::temp().filePath(QStringLiteral("terrikon-clips"));
        check(!QFileInfo::exists(tempClips), "isolated temporary clip directory already exists");
        gate(QStringLiteral("a.mp4"));
        exporter->chooseSavePath(params,nullptr);
        until([&] { return visibleDialog(); }, "format suggestion waited for encoder enumeration");
        check(!QFileInfo::exists(path(QStringLiteral("encoders.release"))) &&
              !QFileInfo::exists(path(QStringLiteral("encoders.forced-timeout"))) &&
              visibleDialog()->defaultSuffix()==QStringLiteral("mp4"),
              "path suggestion did not finish independently of encoder enumeration");
        check(!QFileInfo::exists(tempClips), "suggesting a filename created a directory");
        visibleDialog()->reject();
        touch(path(QStringLiteral("encoders.release")));
        until([&] { return exporter->canEncode(QStringLiteral("h264")); },
              "normal encoder enumeration did not recover after release");
    }
    else if (which == QStringLiteral("launch-failure"))
    {
        const auto params = request(dir, QStringLiteral("a.mp4"));
        exporter->chooseSavePath(params, nullptr);
        until([&] { return visibleDialog(); }, "failed probe launch left Save As pending");
        check(visibleDialog()->defaultSuffix() == QStringLiteral("mkv"),
              "failed launch gave an uncertified MP4 suggestion");
        visibleDialog()->reject();

        const QString ffprobe = terrikon::findTool(QStringLiteral("ffprobe"));
        check(QFile::exists(ffprobe + QStringLiteral(".real"))
                  && QFile::remove(ffprobe)
                  && QFile::rename(ffprobe + QStringLiteral(".real"), ffprobe),
              "failed to restore the real probe wrapper");
        exporter->chooseSavePath(params, nullptr);
        until([&] { return ready(QStringLiteral("a.mp4")); },
              "the probe was still unavailable after the failed launch");
        gate(QStringLiteral("a.mp4"));
        until([&] { return visibleDialog(); }, "did not recover after a failed launch");
        check(visibleDialog()->defaultSuffix() == QStringLiteral("mp4"),
              "a launch failure permanently removed MP4 support");
        visibleDialog()->reject();
    }
    else if (which == QStringLiteral("close-pending"))
    {
        auto window = std::make_unique<QWindow>();
        exporter->chooseSavePath(request(dir, QStringLiteral("a.mp4")), window.get());
        until([&] { return ready(QStringLiteral("a.mp4")); }, "probe was not waiting");
        // Destroy the exporter without first cancelling through the window.
        exporter.reset();
        check(!visibleDialog() && chosen.isEmpty() && errors.isEmpty(),
              "shutdown left a chooser or submitted an output");
    }
    else if (which == QStringLiteral("invalid-source"))
    {
        exporter->chooseSavePath(request(dir,QStringLiteral("missing.mp4")),nullptr);
        until([&] { return !errors.isEmpty(); }, "missing input was not reported");
        check(errors.size()==1 && errors.first().contains(QStringLiteral("not found"))
              && !visibleDialog() && !exporter->choosingSavePath(), "invalid source opened a chooser");
    }
    else
        qFatal("unknown case");

    check(dir.entryList({QStringLiteral(".terrikon-clip-*")}, QDir::Dirs|QDir::Hidden).isEmpty(),
          "validation left a staging directory");
    std::printf("%s passed\n",qPrintable(which));
}
