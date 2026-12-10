#include "terrikon/media_tools.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>
#include <cassert>
#include <limits>

// Module name normally provided by the GUI plugin entry point.
extern "C" const char vlc_module_name[] = "terrikon-clip-test";

static QList<QByteArray> firstAudioHashes(const QString &path, const QString &stream)
{
    QProcess probe;
    probe.start(QStringLiteral("ffprobe"), { QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-select_streams"), stream, QStringLiteral("-read_intervals"), QStringLiteral("%+#20"),
        QStringLiteral("-show_packets"), QStringLiteral("-show_data_hash"), QStringLiteral("sha256"),
        QStringLiteral("-show_entries"), QStringLiteral("packet=pts_time,data_hash"),
        QStringLiteral("-of"), QStringLiteral("csv=p=0"), path });
    assert(probe.waitForFinished(10000) && probe.exitCode() == 0);

    QList<QByteArray> hashes;
    for (const auto &line : probe.readAllStandardOutput().split('\n'))
    {
        const auto fields = line.split(',');
        bool valid = false;
        const double timestamp = fields.value(0).toDouble(&valid);
        if (valid && timestamp >= 0 && fields.value(1).startsWith("SHA256:"))
            hashes.append(fields.at(1));
        if (hashes.size() == 3)
            break;
    }
    return hashes;
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    assert(argc == 4);
    const QString input = QString::fromLocal8Bit(argv[1]);
    const QDir output(QString::fromLocal8Bit(argv[2]));
    terrikon::ClipExporter exporter;
    auto exportClip = [&exporter](const QVariantMap &params) {
        QEventLoop loop;
        QTimer alarm;
        alarm.setSingleShot(true);
        QObject::connect(&alarm, &QTimer::timeout, &loop, &QEventLoop::quit);
        QString path;
        bool complete = false;
        QObject::connect(&exporter, &terrikon::ClipExporter::finished, &loop,
                         [&](bool ok, const QString &result, const QString &) {
            path = ok ? result : QString();
            complete = true;
            loop.quit();
        });
        assert(exporter.start(params));
        alarm.start(15000);
        if (!complete)
            loop.exec();
        assert(complete);
        return path;
    };

    QVariantMap clip{
        { QStringLiteral("input"), input },
        { QStringLiteral("start"), 0. },
        { QStringLiteral("end"), 2. },
        { QStringLiteral("preset"), QStringLiteral("copy") },
        { QStringLiteral("output"), output.filePath(QStringLiteral("selected")) },
        { QStringLiteral("tracks"), QVariantList {
            QVariantMap{{QStringLiteral("index"), 0}, {QStringLiteral("enabled"), false}},
            QVariantMap{{QStringLiteral("index"), 1}, {QStringLiteral("enabled"), true}},
        } },
    };
    const QString compatible = exportClip(clip);
    assert(compatible.endsWith(QStringLiteral("selected.mp4")));
    const auto sourceHashes = firstAudioHashes(input, QStringLiteral("a:1"));
    assert(sourceHashes.size() == 3 && firstAudioHashes(compatible, QStringLiteral("a:0")) == sourceHashes);

    clip[QStringLiteral("output")] = output.filePath(QStringLiteral("incompatible.mp4"));
    clip[QStringLiteral("tracks")] = QVariantList{
        QVariantMap{{QStringLiteral("index"), 0}, {QStringLiteral("enabled"), true}},
    };
    assert(exportClip(clip).isEmpty());
    assert(!QFileInfo::exists(clip.value(QStringLiteral("output")).toString()));
    clip[QStringLiteral("start")] = std::numeric_limits<double>::quiet_NaN();
    assert(exportClip(clip).isEmpty());

    clip[QStringLiteral("input")] = QString::fromLocal8Bit(argv[3]);
    clip[QStringLiteral("preset")] = QStringLiteral("smart");
    clip[QStringLiteral("start")] = 1.2;
    clip[QStringLiteral("end")] = 7.5;
    clip[QStringLiteral("output")] = output.filePath(QStringLiteral("cancelled.mp4"));
    bool cancelled = false;
    const auto cancellation = QObject::connect(&exporter, &terrikon::ClipExporter::finished,
        [&cancelled](bool ok, const QString &path, const QString &error) {
            assert(!ok && path.isEmpty() && error == QStringLiteral("Cancelled."));
            cancelled = true;
        });
    assert(exporter.start(clip));
    assert(exporter.running());
    exporter.cancel();
    QObject::disconnect(cancellation);
    assert(cancelled && !exporter.running());

    // An old asynchronous plan must not interfere with a new export.
    clip[QStringLiteral("output")] = output.filePath(QStringLiteral("exact.mp4"));
    const auto exact = exportClip(clip);
    assert(exact == clip.value(QStringLiteral("output")).toString());
    QProcess packets;
    packets.start(QStringLiteral("ffprobe"), { QStringLiteral("-v"), QStringLiteral("error"),
        QStringLiteral("-select_streams"), QStringLiteral("v:0"), QStringLiteral("-count_packets"),
        QStringLiteral("-show_entries"), QStringLiteral("stream=nb_read_packets"),
        QStringLiteral("-of"), QStringLiteral("csv=p=0"), exact });
    assert(packets.waitForFinished(10000) && packets.exitCode() == 0);
    assert(packets.readAllStandardOutput().trimmed() == "189");
    assert(!output.exists(QStringLiteral("cancelled.mp4")));

    // An unsupported input must fail without publishing anything.
    clip[QStringLiteral("input")] = input;
    clip[QStringLiteral("output")] = output.filePath(QStringLiteral("unsupported.mp4"));
    assert(exportClip(clip).isEmpty());
    assert(!QFileInfo::exists(clip.value(QStringLiteral("output")).toString()));
}
