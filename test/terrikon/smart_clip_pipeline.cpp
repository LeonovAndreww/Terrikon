#include "terrikon/media_tools.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <cstdio>
#include <utility>

// Normally provided by the GUI plugin entry point.
extern "C" const char vlc_module_name[] = "terrikon-smart-clip-test";

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 2)
        return 2;
    QFile request(QString::fromLocal8Bit(argv[1]));
    if (!request.open(QIODevice::ReadOnly))
        return 2;
    const auto params = QJsonDocument::fromJson(request.readAll()).object().toVariantMap();
    terrikon::ClipExporter exporter;
    if (params.value(QStringLiteral("suggestOnly")).toBool())
    {
        const auto plan = terrikon::ClipExporter::plan(params, {}, {}, false,
            terrikon::ClipExporter::PlanUse::Suggestion);
        const QJsonObject reply{{QStringLiteral("output"), plan.output}};
        std::puts(QJsonDocument(reply).toJson(QJsonDocument::Compact).constData());
        return 0;
    }
    if (params.value(QStringLiteral("measureOnly")).toBool())
    {
        QObject::connect(&exporter, &terrikon::ClipExporter::measuredChanged, &app, [&] {
            if (exporter.measuring() || exporter.measuredBytes() <= 0.)
                return;
            const QJsonObject reply{{QStringLiteral("bytes"), exporter.measuredBytes()}};
            std::puts(QJsonDocument(reply).toJson(QJsonDocument::Compact).constData());
            app.quit();
        });
        QTimer::singleShot(0, &app, [&] { exporter.measure(params); });
        QTimer::singleShot(30000, &app, [&] { app.exit(4); });
        return app.exec();
    }
    auto next = params.value(QStringLiteral("next")).toMap();
    bool complete = false;
    bool progressValid = true;
    bool cancelledWhileWorking = false;
    const bool cancel = params.value(QStringLiteral("cancel")).toBool();
    const QString cancelProbe = params.value(QStringLiteral("cancelProbe")).toString();
    double progress = 0.;
    int heartbeats = 0;
    QTimer heartbeat;
    QObject::connect(&heartbeat, &QTimer::timeout, &app, [&] {
        ++heartbeats;
        if (!cancelProbe.isEmpty() && !cancelledWhileWorking && QFileInfo::exists(cancelProbe))
        {
            cancelledWhileWorking = true;
            exporter.cancel();
        }
    });
    heartbeat.start(10);
    QObject::connect(&exporter, &terrikon::ClipExporter::progressChanged, &app, [&] {
        const double updated = exporter.progress();
        progressValid &= updated >= progress && updated >= 0. && updated <= 1.;
        progress = updated;
        if (cancel && !cancelledWhileWorking && progress >= 0.12 && progress < 1.)
        {
            cancelledWhileWorking = true;
            exporter.cancel();
        }
    });
    QObject::connect(&exporter, &terrikon::ClipExporter::finished, &app,
                     [&](bool ok, const QString &output, const QString &error) {
        complete = true;
        const QJsonObject reply{
            {QStringLiteral("ok"), ok}, {QStringLiteral("output"), output},
            {QStringLiteral("error"), error}, {QStringLiteral("progress"), progress},
            {QStringLiteral("progressValid"), progressValid},
            {QStringLiteral("heartbeats"), heartbeats},
            {QStringLiteral("cancelledWhileWorking"), cancelledWhileWorking},
            {QStringLiteral("note"), exporter.note()},
        };
        const QByteArray json = QJsonDocument(reply).toJson(QJsonDocument::Compact);
        std::puts(json.constData());
        if (!next.isEmpty())
        {
            // Start another job on the same exporter before the cancelled
            // worker's late result arrives.
            progress = 0.;
            progressValid = true;
            const auto request = std::exchange(next, {});
            QTimer::singleShot(0, &app, [&exporter, request] { exporter.start(request); });
            return;
        }
        if (!cancelProbe.isEmpty())
            // The application stays open after Cancel; let the worker reap
            // the probe before this short-lived integration runner exits.
            QTimer::singleShot(1000, &app, &QCoreApplication::quit);
        else
            app.quit();
    });
    exporter.start(params);
    if (complete)
        return 0;
    QTimer::singleShot(90000, &app, [&] { exporter.cancel(); app.exit(3); });
    return app.exec();
}
