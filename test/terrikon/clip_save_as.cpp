/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/media_tools.hpp"
#include "terrikon/clipboard_clips.hpp"

#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QWindow>
#include <cassert>
#include <memory>

// Normally supplied by the GUI plugin entry point.
extern "C" const char vlc_module_name[] = "terrikon-clip-save-as-test";

static QFileDialog *chooser()
{
    for (auto *widget : QApplication::topLevelWidgets())
        if (auto *dialog = qobject_cast<QFileDialog *>(widget); dialog && dialog->isVisible())
            return dialog;
    return nullptr;
}

static QByteArray waitForProbe(const QString &marker)
{
    for (int i = 0; i < 100; ++i)
    {
        if (QFile file(marker); file.open(QIODevice::ReadOnly))
        {
            const QByteArray pid = file.readAll().trimmed();
            if (!pid.isEmpty())
                return pid;
        }
        QTest::qWait(10);
    }
    return {};
}

static void assertReaped(const QByteArray &pid)
{
    const QString path = QStringLiteral("/proc/%1").arg(QString::fromLatin1(pid));
    for (int i = 0; i < 100 && QFileInfo::exists(path); ++i)
        QTest::qWait(10);
    assert(!QFileInfo::exists(path));
}

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    assert(argc == 2);
    QWidget host;
    host.show();
    host.activateWindow();
    assert(QTest::qWaitForWindowActive(host.windowHandle()));
    QTemporaryDir tools;
    assert(tools.isValid());
    const QString marker = tools.filePath(QStringLiteral("probe-pid"));
    const QString realProbe = QStandardPaths::findExecutable(QStringLiteral("ffprobe"));
    assert(!realProbe.isEmpty());
    QFile probe(tools.filePath(QStringLiteral("ffprobe")));
    assert(probe.open(QIODevice::WriteOnly));
    const QByteArray script = R"PY(#!/usr/bin/env python3
import os
from pathlib import Path
import sys
import time
if os.environ.get("SAVE_AS_DELAY") == "1":
    Path(os.environ["SAVE_AS_MARKER"]).write_text(str(os.getpid()))
    time.sleep(60)
real = os.environ["SAVE_AS_PROBE"]
os.execv(real, [real, *sys.argv[1:]])
)PY";
    assert(probe.write(script) == script.size());
    probe.close();
    assert(probe.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    qputenv("PATH", QByteArray(tools.path().toLocal8Bit() + ':' + qgetenv("PATH")));
    qputenv("SAVE_AS_MARKER", marker.toLocal8Bit());
    qputenv("SAVE_AS_PROBE", realProbe.toLocal8Bit());
    qputenv("SAVE_AS_DELAY", "1");

    terrikon::ClipExporter exporter;
    QVariantMap params{
        {QStringLiteral("input"), QString::fromLocal8Bit(argv[1])},
        {QStringLiteral("start"), 1.25},
        {QStringLiteral("end"), 2.75},
        {QStringLiteral("tracks"), QVariantList{
            QVariantMap{{QStringLiteral("index"), 0}, {QStringLiteral("enabled"), false}}}},
    };
    QSignalSpy accepted(&exporter, &terrikon::ClipExporter::saveAsAccepted);
    QSignalSpy failed(&exporter, &terrikon::ClipExporter::saveAsFailed);
    QTimer pulse;
    int beats = 0;
    QObject::connect(&pulse, &QTimer::timeout, &app, [&] { ++beats; });
    pulse.start(10);

    QElapsedTimer elapsed;
    elapsed.start();
    assert(exporter.requestSaveAs(params) && elapsed.elapsed() < 150);
    assert(exporter.saveAsPending() && !exporter.running());
    assert(!exporter.requestSaveAs(params));
    assert(!exporter.start(params));
    const QByteArray firstPid = waitForProbe(marker);
    assert(!firstPid.isEmpty());
    QTest::qWait(150);
    assert(beats >= 5 && chooser() == nullptr); // GUI keeps working during the probe
    exporter.cancelSaveAs();
    assert(!exporter.saveAsPending() && accepted.isEmpty() && failed.isEmpty());
    assertReaped(firstPid);

    // Destruction is also cancellation; it must not produce an orphan chooser.
    assert(QFile::remove(marker));
    auto disappearing = std::make_unique<terrikon::ClipExporter>();
    assert(disappearing->requestSaveAs(params));
    const QByteArray secondPid = waitForProbe(marker);
    assert(!secondPid.isEmpty());
    disappearing.reset();
    assertReaped(secondPid);
    assert(chooser() == nullptr);

    qputenv("SAVE_AS_DELAY", "0");
    assert(exporter.requestSaveAs(params));
    for (int i = 0; i < 100 && !chooser(); ++i)
        QTest::qWait(10);
    auto *dialog = chooser();
    assert(dialog && exporter.saveAsPending());
    assert(dialog->windowHandle()->transientParent() == host.windowHandle());
    assert(dialog->selectedNameFilter() == QStringLiteral("MP4 (*.mp4)"));
    exporter.cancelSaveAs();
    assert(!chooser() && accepted.isEmpty() && failed.isEmpty());

    // Change the caller's parameters after making the request. The
    // accepted path is paired with exactly the range that was planned.
    assert(exporter.requestSaveAs(params));
    params[QStringLiteral("start")] = 2.5;
    for (int i = 0; i < 100 && !chooser(); ++i)
        QTest::qWait(10);
    dialog = chooser();
    assert(dialog);
    const QString chosen = tools.filePath(QStringLiteral("chosen.mkv"));
    auto *editor = dialog->findChild<QLineEdit *>(QStringLiteral("fileNameEdit"));
    assert(editor);
    editor->setFocus();
    editor->selectAll();
    QTest::keyClicks(editor, chosen);
    assert(QMetaObject::invokeMethod(dialog, "accept"));
    for (int i = 0; i < 100 && accepted.isEmpty(); ++i)
        QTest::qWait(10);
    assert(accepted.size() == 1 && failed.isEmpty() && !exporter.saveAsPending() && chooser() == nullptr);
    const auto selected = accepted.at(0).at(0).toMap();
    if (selected.value(QStringLiteral("output")).toString() != chosen)
        qCritical() << "Expected destination" << chosen << "got" << selected.value(QStringLiteral("output"));
    assert(selected.value(QStringLiteral("output")).toString() == chosen);
    assert(selected.value(QStringLiteral("start")).toDouble() == 1.25);
    assert(selected.value(QStringLiteral("end")).toDouble() == 2.75);

    // Ordinary Copy (not Save As) publishes a real file URL and ownership
    // marker. Destroying the exporter must not break the receiver's URL.
    auto copier = std::make_unique<terrikon::ClipExporter>();
    QVariantMap copy = params;
    copy[QStringLiteral("start")] = 0.;
    copy[QStringLiteral("end")] = 2.;
    copy[QStringLiteral("preset")] = QStringLiteral("keyframe");
    copy[QStringLiteral("temporary")] = true;
    copy[QStringLiteral("copyToClipboard")] = true;
    QSignalSpy copied(copier.get(), &terrikon::ClipExporter::finished);
    assert(copier->start(copy));
    copy[QStringLiteral("input")] = tools.filePath(QStringLiteral("next.mkv"));
    copy[QStringLiteral("end")] = 4.;
    const auto activeOrigin = copier->jobOrigin();
    assert(activeOrigin.value(QStringLiteral("name")).toString() ==
           QFileInfo(QString::fromLocal8Bit(argv[1])).fileName());
    assert(activeOrigin.value(QStringLiteral("start")).toDouble() == 0.);
    assert(activeOrigin.value(QStringLiteral("end")).toDouble() == 2.);
    if (copied.isEmpty())
        assert(copied.wait(15000));
    assert(copied.size() == 1 && copied.at(0).at(0).toBool());
    assert(copied.at(0).at(3).toMap() == activeOrigin);
    const QString copiedPath = copied.at(0).at(1).toString();
    const QFileInfo copiedFile(copiedPath);
    assert(copiedFile.isFile() && copiedFile.size() > 0);
    assert(QFileInfo(copiedFile.absolutePath()).absolutePath() == terrikon::clipboardClipRoot());
    assert(QFileInfo::exists(copiedFile.dir().filePath(terrikon::clipboardClipMarker)));
    const auto clipboardUrls = QApplication::clipboard()->mimeData()->urls();
    assert(clipboardUrls == QList<QUrl>{QUrl::fromLocalFile(copiedPath)});
    copier.reset();
    assert(QFileInfo::exists(copiedPath));

    params[QStringLiteral("input")] = tools.filePath(QStringLiteral("missing.mkv"));
    assert(exporter.requestSaveAs(params));
    assert(failed.wait(2000) && failed.size() == 1);
    const auto failedOrigin = failed.at(0).at(1).toMap();
    assert(failedOrigin.value(QStringLiteral("name")).toString() == QStringLiteral("missing.mkv"));
    assert(failedOrigin.value(QStringLiteral("start")).toDouble() == 2.5);
    assert(!exporter.saveAsPending() && chooser() == nullptr && accepted.size() == 1);
    return 0;
}
