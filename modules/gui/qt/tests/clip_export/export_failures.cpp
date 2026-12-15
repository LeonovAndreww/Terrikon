/*****************************************************************************
 * Regression tests for clip export failures.
 *****************************************************************************
 * Copyright (C) 2026 Terrikon authors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/

#include "terrikon/media_tools.hpp"

#include <QApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMimeData>
#include <QTest>
#include <QThread>

#include <cerrno>
#include <functional>
#include <sys/wait.h>

extern "C" const char vlc_module_name[] = "qt";

using terrikon::ClipExporter;
using namespace Qt::StringLiterals;

struct Result { bool ok; QString path; QString error; };

static void demand(bool condition, const char *message)
{
    if (!condition)
        qFatal("%s", message);
}

static void until(const std::function<bool()> &condition, const char *failure)
{
    QElapsedTimer time;
    time.start();
    while (!condition() && time.elapsed() < 12000)
        QTest::qWait(10);
    demand(condition(), failure);
}

static QByteArray hash(const QString &path)
{
    QFile file(path);
    demand(file.open(QIODevice::ReadOnly), "protected path disappeared");
    QCryptographicHash digest(QCryptographicHash::Sha256);
    demand(digest.addData(&file), "could not hash expected file");
    return digest.result().toHex();
}

static bool partial(const QDir &root)
{
    QDirIterator it(root.absolutePath(), {u"clip.mkv"_s}, QDir::Files | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        if (QFileInfo(it.next()).size() > 0)
            return true;
    }
    return false;
}

static bool staging(const QDir &root)
{
    return !root.entryList({u".terrikon-clip-*"_s}, QDir::Dirs | QDir::Hidden).isEmpty();
}

/* Hold dispatch on the UI thread until the encoder has exited successfully.
 * The exporter still owns the job because QProcess::finished is pending. */
static void waitForSuccessfulExit(const QDir &root)
{
    QFile ready(root.filePath(u"encoder-ready"_s));
    demand(ready.open(QIODevice::ReadOnly), "encoder did not write its PID");
    bool ok = false;
    const auto pid = ready.readAll().trimmed().toUInt(&ok);
    demand(ok && pid > 0, "invalid encoder PID");
    ready.close();
    QFile release(root.filePath(u"allow-encoder-exit"_s));
    demand(release.open(QIODevice::WriteOnly), "could not release successful encoder");
    release.close();

    QElapsedTimer time;
    time.start();
    while (time.elapsed() < 4000)
    {
        siginfo_t status{};
        if (waitid(P_PID, pid, &status, WEXITED | WNOWAIT | WNOHANG) == 0)
        {
            if (status.si_pid != 0)
            {
                demand(status.si_code == CLD_EXITED && status.si_status == 0,
                       "encoder did not exit normally with status 0");
                qInfo("encoder exited successfully before Qt received completion");
                return;
            }
        }
        else
            demand(errno == EINTR, "failed to observe the Qt child without reaping it");
        QThread::msleep(2);
    }
    qFatal("successful encoder exit not observed without dispatching Qt events");
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    demand(argc == 3, "need private case directory and mode");
    const QDir dir(QString::fromLocal8Bit(argv[1]));
    demand(QFile::decodeName(qgetenv("CLIP_TEST_ROOT")) == dir.absolutePath()
           && QFileInfo::exists(dir.filePath(u".clip-test-fixture"_s)),
           "test input must come from the isolated fixture runner");
    const auto mode = QString::fromLocal8Bit(argv[2]);
    const auto source = dir.filePath(u"input.mp4"_s);
    const auto old = dir.filePath(u"prior.mkv"_s);
    const auto recovery = dir.filePath(u"recovered.mkv"_s);
    const auto sourceHash = hash(source);
    const auto oldHash = hash(old);

    ClipExporter exporter;
    QList<Result> results;
    QObject::connect(&exporter, &ClipExporter::finished, &app,
                     [&](bool ok, const QString &path, const QString &error) {
        results.append({ok, path, error});
        qInfo().noquote() << "signal ok=" << ok << "file=" << QFileInfo(path).fileName()
                          << "error=" << QString(error).replace(u'\n', u' ');
    });
    QApplication::clipboard()->setText(u"clip-test-unchanged"_s);
    const bool same = mode == u"same"_s || mode == u"symlink"_s;
    auto request = [&](const QString &path) {
        return QVariantMap{{u"input"_s, source}, {u"output"_s, path},
                           {u"start"_s, 0.2}, {u"end"_s, 2.3},
                           {u"preset"_s, u"quality"_s}, {u"codec"_s, u"h264"_s},
                           {u"copyToClipboard"_s, true}};
    };
    demand(exporter.start(request(mode == u"symlink"_s ? dir.filePath(u"source-link.mp4"_s) : same ? source : old)), "initial request not accepted");
    if (mode == u"cancel"_s) {
        until([&]{ return partial(dir) && exporter.progress() > 0; },
              "encoder did not report progress and write private bytes");
        demand(results.isEmpty() && exporter.running(), "cancel did not occur during encode");
        exporter.cancel();
    }
    else if (mode == u"cancel-exited"_s)
    {
        until([&]{ return QFileInfo::exists(dir.filePath(u"encoder-ready"_s)); },
              "real encode did not finish before the cancellation test");
        demand(partial(dir), "completed encoder did not leave staged bytes");
        waitForSuccessfulExit(dir);
        demand(results.isEmpty() && exporter.running(), "export completed before dispatch");
        exporter.cancel();
    }
    until([&]{return !results.isEmpty();}, "missing terminal export signal");
    if (mode == u"sibling"_s)
    {
        const auto sibling = dir.filePath(u"prior_2.mkv"_s);
        demand(results.size() == 1 && results[0].ok && results[0].path == sibling
               && QFileInfo(sibling).size() > 1024 && !staging(dir) && !exporter.running(),
               "successful encode did not use the first unoccupied name");
        demand(hash(source) == sourceHash && hash(old) == oldHash,
               "success with occupied destination replaced a protected file");
        demand(QApplication::clipboard()->mimeData()->urls() == QList<QUrl>{QUrl::fromLocalFile(sibling)},
               "clipboard did not point to the actual unoccupied name");
        qInfo().noquote() << "sibling control: old file and source unchanged; published prior_2.mkv";
        return 0;
    }
    demand(results.size() == 1 && !results[0].ok && results[0].path.isEmpty()
           && !exporter.running() && !staging(dir), "failure did not cleanly terminate");
    const auto &err = results[0].error;
    if (mode == u"full"_s)
        demand(QFileInfo::exists(dir.filePath(u"write-enospc"_s))
               && err.contains(u"No space left"_s, Qt::CaseInsensitive)
               && !QFileInfo::exists(dir.filePath(u"publish-eacces"_s)),
               "failure was not an actual encoder ENOSPC");
    else if (mode == u"volume"_s)
        demand(err.contains(u"No space left"_s, Qt::CaseInsensitive)
               && QFileInfo::exists(dir.filePath(u"ballast"_s)),
               "small private volume did not exhaust during the native write");
    else if (mode == u"occupied"_s)
    {
        demand(QFileInfo::exists(dir.filePath(u"encoder-ok"_s))
               && err.startsWith(u"The clip could not be saved as "_s),
               "occupied-name publication did not follow a successful encode");
        for (int n = 2; n <= 100; ++n)
            demand(hash(dir.filePath(u"prior_%1.mkv"_s.arg(n))) == oldHash,
                   "an occupied sibling was replaced");
    }
    else if (mode == u"publish"_s)
        demand(QFileInfo::exists(dir.filePath(u"publish-eacces"_s))
               && QFileInfo::exists(dir.filePath(u"encoder-ok"_s))
               && err.startsWith(u"The clip could not be saved as "_s),
               "publication phase not isolated from a successful encode");
    else if (mode == u"encoder"_s)
        demand(QFileInfo::exists(dir.filePath(u"encoder-ok"_s))
               && err.contains(u"Test encoder failure"_s),
               "nonzero exit did not propagate after bytes were produced");
    else if (mode == u"cancel"_s || mode == u"cancel-exited"_s)
        demand(err == u"Cancelled."_s, "unexpected cancel result");
    else if (mode == u"empty"_s)
        demand(err == u"ffmpeg made an empty file."_s,
               "successful child without media was not detected before publish");
    else if (same)
        demand(err == u"The clip cannot replace the video it is made from."_s
               && !QFileInfo::exists(dir.filePath(u"encoder-started"_s)),
               "source alias was not rejected before encode");
    else
        qFatal("invalid mode");

    demand(hash(source) == sourceHash && hash(old) == oldHash, "protected contents changed");
    demand((mode == u"occupied"_s || !QFileInfo::exists(dir.filePath(u"prior_2.mkv"_s)))
           && !QFileInfo::exists(dir.filePath(u"prior_101.mkv"_s))
           && QApplication::clipboard()->text() == u"clip-test-unchanged"_s,
           "failure published a sibling or touched the clipboard");

    if (mode == u"volume"_s)
        demand(QFile::remove(dir.filePath(u"ballast"_s)), "could not free the test volume");
    qputenv("CLIP_TEST_MODE","recovery");
    demand(exporter.start(request(recovery)), "next export refused after the fault");
    until([&]{return results.size() >= 2;}, "next export did not complete");
    demand(results.size() == 2 && results[1].ok && results[1].path == recovery
           && results[1].error.isEmpty() && QFileInfo(recovery).size() > 1024
           && !staging(dir) && !exporter.running(), "next export did not recover");
    demand(hash(source) == sourceHash && hash(old) == oldHash, "recovery changed protected files");
    demand(QApplication::clipboard()->mimeData()->urls() == QList<QUrl>{QUrl::fromLocalFile(recovery)},
           "clipboard did not receive the actual recovered file");
    qInfo().noquote() << mode << "source sha256" << sourceHash << "previous sha256" << oldHash
                      << "both unchanged; stage cleaned and recovery succeeded";
    return 0;
}
