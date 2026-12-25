#!/usr/bin/env python3
"""Run the actual ClipExporter probe handlers with local file/process fixtures."""
import os
from pathlib import Path
import re
import shlex
import subprocess
from tempfile import TemporaryDirectory

repo = Path(__file__).resolve().parents[2]
qt = repo / "modules/gui/qt"
source = (qt / "terrikon/media_tools.cpp").read_text()
header = (qt / "terrikon/media_tools.hpp").read_text()

def function(start):
    first = source.index(start)
    return source[first:source.index("\n}", first)+2]

source_fields = re.search(
    r"(?ms)^    (?:struct SourceSizeEntry.*?\n    };\n    )?mutable QHash<QString, .*?m_sourceRevision = 0;",
    header)[0]
encoder_fields = re.search(r"(?ms)^    QStringList m_encoders;.*?bool m_prepared = false;.*?\n(?=    (?:quint64|bool) m_measureRequest)", header)
if not encoder_fields:
    encoder_fields = re.search(r"(?ms)^    QStringList m_encoders;.*?\n(?=    quint64 m_measureRequest)", header)
refresh = re.search(r"    void refreshEncoders\([^;]*;", header)[0]
fixture = r'''
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QPointer>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTextStream>
#include <QTimer>
#include <QVariantMap>
#include <atomic>
#include <cassert>
#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

QString findTool(const QString &) { return QCoreApplication::applicationFilePath(); }
enum class MediaTaskScope { EncoderProbe, SourceSize };
enum class MediaTaskLane { Background, Playback };
template<class Work, class Done, class Current>
void offThreadLatest(QObject *context, MediaTaskScope, Work work, Done done,
                     MediaTaskLane, Current current, std::function<void()> = {})
{
    QTimer::singleShot(0, context, [work, done, current] {
        if (current()) done(work());
    });
}
'''
if "struct ClipProbeCache" in source:
    cache_start = source.index("struct ClipProbeCache")
    cache_end = source.index("\n};", cache_start) + 3
    fixture += source[cache_start:cache_end] + "\n"
fixture += function("static bool waitForClipHelper") + "\n" + function("static QStringList probeEncoders")
fixture += r'''
class ClipExporter : public QObject {
public:
    qint64 sourceSize(const QString &) const;
    void prepare();
    int sourceNotifications = 0;
    void sourceChanged() {
        ++sourceNotifications;
        // The real estimate binding is reactive; a zero result must not
        // immediately start another failed stat on every notification.
        sourceSize(m_sourceLookup);
    }
    void encodersChanged() {}
    void measuredChanged() {}
    void measure(const QVariantMap &) { m_measureWaiting = false; }
'''
if "struct ClipProbeCache" in source:
    fixture += """
    std::shared_ptr<ClipProbeCache> m_probeCache = std::make_shared<ClipProbeCache>();
    std::shared_ptr<std::atomic_bool> m_encoderCancelled;
"""
fixture += source_fields + "\n" + encoder_fields[0] + "\n" + refresh
fixture += r'''
    bool m_measureWaiting = false;
    QVariantMap m_measureParams;
};
'''
fixture += function("qint64 ClipExporter::sourceSize") + "\n" + function("void ClipExporter::prepare") + "\n" + function("void ClipExporter::refreshEncoders")
fixture += r'''
static void settle(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}
static void put(const QString &path, const QByteArray &data)
{
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    assert(file.write(data) == data.size());
}
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (app.arguments().contains(QStringLiteral("-encoders"))) {
        QFile marker(qEnvironmentVariable("ENCODER_PROBE_FIXTURE"));
        if (!marker.exists()) {
            put(marker.fileName(), "first");
            return 1;
        }
        assert(marker.open(QIODevice::WriteOnly | QIODevice::Append));
        assert(marker.write("hit") == 3);
        marker.close();
        QTextStream(stdout) << " V..... libx264\n";
        return 0;
    }
    QTemporaryDir dir;
    assert(dir.isValid());
    qputenv("ENCODER_PROBE_FIXTURE", dir.filePath("probe").toUtf8());
    ClipExporter c;
    bool passed = true;
    QString path = dir.filePath("missing.mp4");
    assert(c.sourceSize(path) < 0);
    settle(100);
    assert(c.sourceSize(path) == 0 && c.sourceNotifications == 1);
    put(path, "abc");
    // Explicit panel reopen: should not reuse a failed stat forever.
    c.prepare();
    settle(100);
    if (c.sourceSize(path) != 3) {
        qWarning("zero size persisted after reopening the clip panel");
        passed = false;
    }
    // Failed encoder probe must be retried rather than disabling codec UI for the session.
    settle(2000);
    if (!c.m_encoders.contains(QStringLiteral("libx264"))) {
        qWarning("failed encoder probe persisted");
        passed = false;
    }

    // Cache ownership is local to an exporter, not a process-static
    // Qt container that can die while a detached probe is using it.
    const auto probeMarker = dir.filePath("probe");
    const qint64 before = QFileInfo(probeMarker).size();
    ClipExporter independent;
    independent.prepare();
    settle(150);
    if (!independent.m_encoders.contains(QStringLiteral("libx264"))
        || QFileInfo(probeMarker).size() != before + 3) {
        qWarning("the probe cache survived its exporter");
        passed = false;
    }

    const QString other = dir.filePath("later.mp4");
    assert(c.sourceSize(other) < 0);
    settle(100);
    assert(c.sourceSize(other) == 0);
    put(other, "abcd");
    settle(2200);
    c.sourceSize(other);
    settle(100);
    if (c.sourceSize(other) != 4) {
        qWarning("zero size persisted beyond retry interval");
        passed = false;
    }
    // A destroyed exporter cannot receive a delayed result.
    auto *gone = new ClipExporter;
    gone->sourceSize(dir.filePath("absent.mp4"));
    gone->prepare();
    delete gone;
    settle(100);
    return passed ? 0 : 1;
}
'''
def flags(env, option):
    return shlex.split(os.environ.get(env) or subprocess.check_output(
        ["pkg-config", option, "Qt6Core"], text=True))
with TemporaryDirectory() as scratch:
    work = Path(scratch)
    (work / "probe.cpp").write_text(fixture)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-fPIC",
                    *flags("QT_CFLAGS", "--cflags"), str(work / "probe.cpp"),
                    *flags("QT_LIBS", "--libs"), "-o", str(work / "probe")], check=True)
    subprocess.run([str(work / "probe")], check=True)
