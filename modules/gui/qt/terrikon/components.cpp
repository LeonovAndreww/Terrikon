/*****************************************************************************
 * components.cpp: the outside tools Terrikon uses (ffmpeg, yt-dlp)
 *****************************************************************************
 * Copyright (C) 2026 Terrikon contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston MA 02110-1301, USA.
 *****************************************************************************/
#ifdef HAVE_CONFIG_H
# include "config.h"
#endif

#include "components.hpp"
#include "gui_media_process.hpp"
#include "media_tools.hpp"
#include "component_integrity.hpp"

#include <QDateTime>
#include <QTemporaryDir>
#include <QLockFile>
#include <QVBoxLayout>
#include <QUrl>
#include <QRegularExpression>
#include <QProgressBar>
#include <QHBoxLayout>
#include <QFrame>
#include <QDesktopServices>
#include <QCheckBox>
#include <QDialog>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QLabel>
#include <QMessageBox>
#include <QOperatingSystemVersion>
#include <QProcess>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#ifdef _WIN32
# include <windows.h>
#endif

namespace terrikon {

Components *Components::s_instance = nullptr;

namespace {
struct Spec
{
    const char *id;
    const char *name;
    const char *what;
    const char *url;     /* the file to download */
    const char *checksumUrl;
    const char *asset;
    bool bareHash;
    bool zip;            /* ffmpeg comes in a zip, its programs in bin/ */
    QStringList exes;
};

const QList<Spec> &specs()
{
    static const QList<Spec> list = {
        { "ffmpeg", "FFmpeg", N_("Clips, waveforms and the frames of the seek bar"),
#ifdef _WIN32
          /* the "essentials" release build, LGPL/GPL, about 90 MB */
          "https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip",
          "https://www.gyan.dev/ffmpeg/builds/ffmpeg-release-essentials.zip.sha256",
          "ffmpeg-release-essentials.zip", true, true,
          { QStringLiteral("ffmpeg.exe"), QStringLiteral("ffprobe.exe") } },
#else
          /* Use an upstream build with SHA-256 sums and architecture-specific assets. */
# if defined(Q_PROCESSOR_ARM_64)
#  define TERRIKON_FFMPEG_ASSET "ffmpeg-master-latest-linuxarm64-gpl.tar.xz"
# elif defined(Q_PROCESSOR_X86_64)
#  define TERRIKON_FFMPEG_ASSET "ffmpeg-master-latest-linux64-gpl.tar.xz"
# else
#  define TERRIKON_FFMPEG_ASSET ""
# endif
          "https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/latest/" TERRIKON_FFMPEG_ASSET,
          "https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/latest/checksums.sha256",
          TERRIKON_FFMPEG_ASSET, false, true,
# undef TERRIKON_FFMPEG_ASSET
          { QStringLiteral("ffmpeg"), QStringLiteral("ffprobe") } },
#endif
        { "yt-dlp", "yt-dlp", N_("Links to YouTube, TikTok, Bilibili and other sites"),
#ifdef _WIN32
# if defined(Q_PROCESSOR_ARM_64)
#  define TERRIKON_YTDLP_ASSET "yt-dlp_arm64.exe"
# elif defined(Q_PROCESSOR_X86_32)
#  define TERRIKON_YTDLP_ASSET "yt-dlp_x86.exe"
# else
#  define TERRIKON_YTDLP_ASSET "yt-dlp.exe"
# endif
          "https://github.com/yt-dlp/yt-dlp/releases/latest/download/" TERRIKON_YTDLP_ASSET,
          "https://github.com/yt-dlp/yt-dlp/releases/latest/download/SHA2-256SUMS",
          TERRIKON_YTDLP_ASSET, false, false,
# undef TERRIKON_YTDLP_ASSET
          { QStringLiteral("yt-dlp.exe") } },
#else
# if defined(Q_PROCESSOR_ARM_64)
#  define TERRIKON_YTDLP_ASSET "yt-dlp_linux_aarch64"
# elif defined(Q_PROCESSOR_X86_64)
#  define TERRIKON_YTDLP_ASSET "yt-dlp_linux"
# else
#  define TERRIKON_YTDLP_ASSET ""
# endif
          "https://github.com/yt-dlp/yt-dlp/releases/latest/download/" TERRIKON_YTDLP_ASSET,
          "https://github.com/yt-dlp/yt-dlp/releases/latest/download/SHA2-256SUMS",
          TERRIKON_YTDLP_ASSET, false, false,
# undef TERRIKON_YTDLP_ASSET
          { QStringLiteral("yt-dlp") } },
#endif
    };
    return list;
}

const Spec *specOf(const QString &id)
{
    for (const Spec &s : specs())
        if (id == QLatin1String(s.id))
            return &s;
    return nullptr;
}

bool supportsAutomaticTools()
{
#ifdef _WIN32
    // The Windows downloads rely on system curl/tar, and current
    // yt-dlp releases no longer run on older Windows.
    return QOperatingSystemVersion::current() >= QOperatingSystemVersion::Windows10;
#else
    return true;
#endif
}

QString manualInstallNotice()
{
    return qtr("Automatic component downloads and updates require Windows 10 or later. "
               "Put a compatible copy in the Terrikon tools folder or on PATH.");
}

QString systemTool(const char *name)
{
#ifndef _WIN32
    /* on Linux they are found on the PATH (the distribution's packages) */
    return QStandardPaths::findExecutable(QLatin1String(name));
#endif
    /* curl and tar come with Windows 10 and later */
    const QString directory = mediaSystemDirectory();
    return directory.isEmpty() ? QString{} : QDir(directory)
        .filePath(QStringLiteral("%1.exe").arg(QLatin1String(name)));
}

QString downloadBlock(const Spec &spec)
{
    if (!supportsAutomaticTools())
        return manualInstallNotice();
#ifdef _WIN32
    const auto missing = [](const char *tool) {
        const QFileInfo file(systemTool(tool));
        return !file.isFile() || !file.isExecutable();
    };
    const char *tool = missing("curl") ? "curl.exe"
                     : spec.zip && missing("tar") ? "tar.exe" : nullptr;
    if (tool)
        return qtr("Automatic download requires the Windows system tool %1. "
                   "Install a compatible copy of %2 in the Terrikon tools folder or on PATH.")
            .arg(QLatin1String(tool), QLatin1String(spec.name));
#else
    (void)spec;
#endif
    return {};
}
}

static QSettings componentSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("terrikon"), QStringLiteral("library"));
}

static QString noOfferKey(const QString &id)
{
    return QStringLiteral("Components/no-offer-") + id;
}

struct Components::InstallJob
{
    explicit InstallJob(const QDir &tools, const QString &id)
        : lock(tools.filePath(id + QStringLiteral(".lock"))) {}
    QLockFile lock;
    std::unique_ptr<QTemporaryDir> stage;
    QPointer<QProcess> process; // only touched on the interface thread
    std::atomic_bool cancelled{false};
    // GUI thread only. Pending verification has not opened the archive;
    // running verification retains the stage until its result is delivered.
    enum class Verification { None, Waiting, Running };
    Verification verification = Verification::None;

    void stop()
    {
        cancelled.store(true, std::memory_order_relaxed);
        if (process)
            killMediaHelper(process);
    }

};

Components::Components(qt_intf_t *intf, QObject *parent)
    : QObject(parent), m_intf(intf)
{
    s_instance = this;
    /* yt-dlp has to follow the sites: once a day, quietly */
    QTimer::singleShot(15000, this, &Components::updateYtdlpInBackground);
    QTimer::singleShot(3000, this, &Components::installAskedByInstaller);
}

/* Asked for by the installer (its "Components" box): the tools are
 * downloaded at the first start, with the window showing how far */
void Components::installAskedByInstaller()
{
#ifndef _WIN32
    /* the installer's registry key exists only on Windows; elsewhere
     * QSettings would make a file named after it in the profile */
    return;
#else
    if (!supportsAutomaticTools())
        return;
    const QSettings machine(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Terrikon"),
                            sizeof(void *) == 8 ? QSettings::Registry64Format : QSettings::Registry32Format);
    const QString installDir = machine.value(QStringLiteral("InstallDir")).toString();
    const QString registered = installDir.isEmpty() ? QString() : QDir(installDir).canonicalPath();
    if (registered.isEmpty() || registered.compare(QDir(QCoreApplication::applicationDirPath()).canonicalPath(),
                                                   Qt::CaseInsensitive) != 0)
        return; // a test or portable copy must not consume the installed copy's choice

    const QString registryUser = QStringLiteral("HKEY_CURRENT_USER\\Software\\Terrikon");
    QSettings legacy(registryUser, QSettings::NativeFormat);
    const QVariant requested = machine.value(QStringLiteral("InstallComponents"));
    if (!(requested.isValid() ? requested.toInt() != 0
                             : legacy.value(QStringLiteral("InstallComponents")).toInt() != 0))
        return;
    const auto stateKey = QStringLiteral("Components/installer-request-completed");
    QSettings profile(QSettings::IniFormat, QSettings::UserScope,
                      QStringLiteral("terrikon"), QStringLiteral("library"));
    if (profile.value(stateKey).toBool())
        return;

    // Consume the installer's one-shot request before starting any jobs.
    // Failure or cancellation remains retryable from Tools > Components.
    profile.setValue(stateKey, true);
    profile.sync();
    legacy.remove(QStringLiteral("InstallComponents"));
    bool any = false;
    for (const auto &tool : { QStringLiteral("ffmpeg"), QStringLiteral("yt-dlp") })
    {
        const Spec *spec = specOf(tool);
        if (spec && !installed(tool) && downloadBlock(*spec).isEmpty())
        {
            install(tool);
            any = true;
        }
    }
    if (any)
        showDialog();
#endif
}

Components::~Components()
{
    // Reap child processes before releasing their stage and before any
    // callbacks could observe a partially destroyed Components.
    if (m_dialog)
        m_dialog->close();
    const auto processes = findChildren<QProcess *>(QString(), Qt::FindDirectChildrenOnly);
    for (auto *process : processes)
        disconnect(process, nullptr, this, nullptr);
    for (const auto &job : m_installs)
        job->stop();
    GuiMediaProcess::stop(processes);
    for (auto *process : processes)
        delete process;
    if (s_instance == this)
        s_instance = nullptr;
}

Components *Components::instance()
{
    return s_instance;
}

QString Components::toolsDir() const
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
         + QStringLiteral("/terrikon/tools");
}

bool Components::installed(const QString &id) const
{
    const Spec *spec = specOf(id);
    if (!spec)
        return false;
    for (const QString &exe : spec->exes)
        if (findTool(QFileInfo(exe).completeBaseName()).isEmpty())
            return false;
    return true;
}

QString Components::version(const QString &id) const
{
    if (m_versions.contains(id))
        return m_versions.value(id);
    const QString tool = findTool(id);
    if (tool.isEmpty() || m_probing.contains(id))
        return {};
    /* asked without waiting: a slow disk or a scanner must not stop the
     * interface; changed() tells when the answer is there */
    m_probing.insert(id);
    auto self = const_cast<Components *>(this);
    auto process = new GuiMediaProcess(self);
    auto done = [self, id, process](const QString &out) {
        if (!self->m_probing.remove(id))
            return;
        QString text = out.section(QLatin1Char('\n'), 0, 0).trimmed();
        /* "ffmpeg version 8.0-essentials_build-www.gyan.dev Copyright..." */
        if (text.startsWith(QLatin1String("ffmpeg version ")))
            text = text.mid(15).section(QLatin1Char(' '), 0, 0).section(QLatin1Char('-'), 0, 0);
        self->m_versions.insert(id, text);
        emit self->changed(id);
    };
    /* deleted once it has ended, never while it runs: killing is not
     * immediate, and Qt warns of a process destroyed still running */
    connect(process, &QProcess::finished, self, [process, done] {
        done(QString::fromUtf8(process->readAllStandardOutput()));
        process->deleteLater();
    });
    connect(process, &QProcess::errorOccurred, self, [process, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
        {
            done(QString());
            process->deleteLater();
        }
    });
    /* yt-dlp, a Python program, may take 8 s to answer on a busy machine;
     * nothing waits for it, so the limit is only for one that hangs */
    QTimer::singleShot(30000, process, [process, done] {
        done(QString());
        killMediaHelper(process);
    });
    startMediaHelper(*process, tool, { id == QLatin1String("yt-dlp") ? QStringLiteral("--version")
                                                          : QStringLiteral("-version") });
    return {};
}

/* Puts new files in place of old ones, all or none: the old ones are moved
 * aside first and come back if anything fails. */
static bool replaceFiles(const QList<QPair<QString, QString>> &fromTo)
{
    QList<QPair<QString, QString>> aside; /* target, where it waits */
    QStringList placed;
    bool ok = true;
    for (const auto &pair : fromTo)
    {
        const QString &target = pair.second;
        if (!QFileInfo::exists(target))
            continue;
        QString old;
        for (int n = 0; n < 10 && old.isEmpty(); ++n)
        {
            /* a copy still running cannot be deleted, only renamed */
            const QString name = QStringLiteral("%1.old%2").arg(target).arg(n);
            if (!QFileInfo::exists(name) || QFile::remove(name))
                old = name;
        }
        if (old.isEmpty() || !QFile::rename(target, old))
        {
            ok = false;
            break;
        }
        aside.append({ target, old });
    }
    for (const auto &pair : fromTo)
    {
        if (!ok)
            break;
        if (QFile::rename(pair.first, pair.second))
            placed.append(pair.second);
        else
            ok = false;
    }
    if (!ok)
        for (const QString &target : placed)
            QFile::remove(target);
    for (const auto &pair : aside)
    {
        if (ok)
            QFile::remove(pair.second);
        else
            QFile::rename(pair.second, pair.first);
    }
    return ok;
}

void Components::install(const QString &id)
{
    const Spec *spec = specOf(id);
    if (!spec || m_busy.contains(id))
        return;
    m_errors.remove(id);
    m_removeErrors.remove(id);
    if (const QString block = downloadBlock(*spec); !block.isEmpty())
    {
        finish(id, block);
        return;
    }
    m_busy.insert(id, true);
    if (!*spec->asset)
    {
        finish(id, qtr("Install this component using your distribution's package manager."));
        return;
    }
    const QDir tools(toolsDir());
    if (!QDir().mkpath(tools.absolutePath()))
    {
        finish(id, qtr("The file could not be put in place."));
        return;
    }
    auto job = std::make_shared<InstallJob>(tools, id);
    job->lock.setStaleLockTime(0);
    if (!job->lock.tryLock(0))
    {
        finish(id, qtr("This component is being changed by another Terrikon instance."));
        return;
    }
    job->stage = std::make_unique<QTemporaryDir>(tools.filePath(QStringLiteral(".component-XXXXXX")));
    if (!job->stage->isValid())
    {
        finish(id, qtr("The file could not be put in place."));
        return;
    }
    m_installs.insert(id, job);
    const QString download = job->stage->filePath(QStringLiteral("download"));
    const QString checksum = job->stage->filePath(QStringLiteral("sha256"));
    const auto curlArgs = [](const QString &url, const QString &path, bool checksumFile) {
        QStringList args{ QStringLiteral("--location"), QStringLiteral("--fail"),
             QStringLiteral("--proto"), QStringLiteral("=https"),
             QStringLiteral("--proto-redir"), QStringLiteral("=https"),
             QStringLiteral("--retry"), QStringLiteral("2"),
             QStringLiteral("--connect-timeout"), QStringLiteral("30"),
             QStringLiteral("--speed-limit"), QStringLiteral("1000"),
             QStringLiteral("--speed-time"), QStringLiteral("60") };
        // A slow but live archive transfer may need more than five
        // minutes. Only bound the small checksum request by wall time.
        if (checksumFile)
            args << QStringLiteral("--max-time") << QStringLiteral("300");
        return args << QStringLiteral("--max-filesize")
                    << (checksumFile ? QStringLiteral("65536") : QStringLiteral("268435456"))
                    << QStringLiteral("-o") << path << url;
    };

    const auto watch = [this, job](QProcess *child) {
        job->process = child;
        // Also cover a cancellation received while the child is starting.
        connect(child, &QProcess::started, this, [job, child] {
            if (job->cancelled.load(std::memory_order_relaxed))
                killMediaHelper(child);
        });
    };
    auto curl = new GuiMediaProcess(this);
    watch(curl);
    curl->setProgram(systemTool("curl"));
    // The Windows system tools may interpret argv paths in the ANSI code
    // page. QProcess sets the working directory using the native wide path.
    curl->setWorkingDirectory(job->stage->path());
    curl->setArguments(QStringList{QStringLiteral("--disable"), QStringLiteral("--fail-early")}
                       + curlArgs(QString::fromLatin1(spec->checksumUrl), QStringLiteral("sha256"), true)
                       + QStringList{QStringLiteral("--next")}
                       + curlArgs(QString::fromLatin1(spec->url), QStringLiteral("download"), false));
    m_progress.insert(id, -1.);
    m_progressText.remove(id);
    /* curl's meter: "% Total % Received ...", rows rewritten after \r */
    connect(curl, &QProcess::readyReadStandardError, this, [this, id, curl, job] {
        if (job->cancelled.load(std::memory_order_relaxed))
            return;
        const QString text = QString::fromUtf8(curl->readAllStandardError());
        curl->setProperty("log", QVariant(QString(curl->property("log").toString() + text).right(8192)));
        const QStringList rows = text.split(QRegularExpression(QStringLiteral("[\\r\\n]")), Qt::SkipEmptyParts);
        for (auto it = rows.crbegin(); it != rows.crend(); ++it)
        {
            const QStringList f = it->simplified().split(QLatin1Char(' '));
            bool ok = false;
            const double percent = f.value(0).toDouble(&ok);
            if (!ok || f.size() < 4)
                continue;
            m_progress.insert(id, percent / 100.);
            /* "56.0M" of "98.1M" */
            m_progressText.insert(id, qtr("%1 of %2").arg(f.value(3).replace(QLatin1Char('M'), qtr(" MB")),
                                                          f.value(1).replace(QLatin1Char('M'), qtr(" MB"))));
            emit progressChanged(id);
            break;
        }
    });
    connect(curl, &QProcess::errorOccurred, this, [this, id, curl, job](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        curl->deleteLater();
#ifdef _WIN32
        completeInstall(id, job, qtr("curl, which comes with Windows, could not be started."));
#else
        completeInstall(id, job, qtr("curl could not be started; install the curl package."));
#endif
    });
    connect(curl, &QProcess::finished, this, [this, id, spec, curl, download, checksum, job, watch](int code, QProcess::ExitStatus status) {
        /* the message, not the meter */
        QString error;
        for (const QString &line : QString(curl->property("log").toString() + QString::fromUtf8(curl->readAllStandardError()))
                                       .split(QRegularExpression(QStringLiteral("[\\r\\n]")), Qt::SkipEmptyParts))
            if (line.startsWith(QLatin1String("curl:")))
                error = line.mid(5).trimmed();
        job->process.clear();
        curl->deleteLater();
        if (job->cancelled.load(std::memory_order_relaxed))
        {
            completeInstall(id, job);
            return;
        }
        if (status != QProcess::NormalExit || code != 0 || QFileInfo(download).size() <= 0)
        {
            QFile::remove(download);
            completeInstall(id, job, error.isEmpty() ? qtr("The download failed.") : error);
            return;
        }
        job->verification = InstallJob::Verification::Waiting;
        emit changed(id);
        const auto scope = id == QLatin1String("ffmpeg")
            ? MediaTaskScope::FFmpegVerification : MediaTaskScope::YtdlpVerification;
        offThreadLatest(this, scope, [download, checksum, spec, job] {
            return matchesComponentChecksum(download, checksum, QByteArray(spec->asset),
                                            spec->bareHash, &job->cancelled);
        }, [this, id, spec, download, job, watch](bool verified) {
            job->verification = InstallJob::Verification::None;
            if (job->cancelled.load(std::memory_order_relaxed))
            {
                completeInstall(id, job);
                return;
            }
            if (!verified)
            {
                completeInstall(id, job, qtr("The downloaded component did not match its SHA-256 checksum."));
                return;
            }
            if (!spec->zip)
            {
                /* replaced only once complete: a running copy keeps working */
                const QString target = QDir(toolsDir()).filePath(spec->exes.first());
                /* a program downloaded has no execute bit on Unix */
                QFile(download).setPermissions(QFile::permissions(download) | QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
                const bool placed = replaceFiles({ { download, target } });
                if (!placed)
                    QFile::remove(download);
                completeInstall(id, job, placed ? QString() : qtr("The file could not be put in place."));
                return;
            }
            /* a zip: unpacked aside, its programs taken from bin/ */
            const QString unpacked = job->stage->filePath(QStringLiteral("unpacked"));
            QDir().mkpath(unpacked);
            auto tar = new GuiMediaProcess(this);
            watch(tar);
            tar->setProgram(systemTool("tar"));
            tar->setWorkingDirectory(job->stage->path());
            tar->setArguments({ QStringLiteral("-xf"), QStringLiteral("download"),
                                QStringLiteral("-C"), QStringLiteral("unpacked") });
            connect(tar, &QProcess::errorOccurred, this, [this, id, tar, job](QProcess::ProcessError e) {
                /* no finished() after this one */
                if (e != QProcess::FailedToStart)
                    return;
                tar->deleteLater();
    #ifdef _WIN32
                completeInstall(id, job, qtr("tar, which comes with Windows, could not be started."));
    #else
                completeInstall(id, job, qtr("tar could not be started; install the tar and xz packages."));
    #endif
            });
            connect(tar, &QProcess::finished, this, [this, id, spec, tar, unpacked, job](int code, QProcess::ExitStatus status) {
                job->process.clear();
                tar->deleteLater();
                if (job->cancelled.load(std::memory_order_relaxed))
                {
                    completeInstall(id, job);
                    return;
                }
                QString error;
                if (code != 0 || status != QProcess::NormalExit)
                    error = qtr("The archive could not be unpacked.");
                QList<QPair<QString, QString>> fromTo;
                for (const QString &exe : spec->exes)
                {
                    if (!error.isEmpty())
                        break;
                    QDirIterator it(unpacked, { exe }, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
                    if (!it.hasNext())
                    {
                        error = qtr("%1 is not in the archive.").arg(exe);
                        break;
                    }
                    fromTo.append({ it.next(), QDir(toolsDir()).filePath(exe) });
                }
                /* all the programs or none: they are one release */
                if (error.isEmpty() && !replaceFiles(fromTo))
                    error = qtr("The file could not be put in place.");
                completeInstall(id, job, error);
            });
            startMediaHelper(*tar);
            emit changed(id);
        }, MediaTaskLane::User, [this, id, job] {
            return m_installs.value(id) == job;
        }, [this, id, job] {
            completeInstall(id, job, mediaTasksBusyText());
        }, [this, id, job] {
            job->verification = InstallJob::Verification::Running;
            emit changed(id);
        });
    });
    startMediaHelper(*curl);
    emit changed(id);
}

void Components::cancelInstall(const QString &id)
{
    if (const auto job = m_installs.value(id))
    {
        job->stop();
        if (job->verification == InstallJob::Verification::Waiting)
        {
            // No verification worker owns the stage. Invalidate the
            // queued request and release its component lock immediately.
            completeInstall(id, job);
            return;
        }
        emit changed(id);
    }
}

void Components::completeInstall(const QString &id, const std::shared_ptr<InstallJob> &job,
                                 const QString &error)
{
    job->stage.reset();
    job->lock.unlock();
    m_installs.remove(id);
    finish(id, job->cancelled.load(std::memory_order_relaxed) ? QString() : error);
}

void Components::finish(const QString &id, const QString &error)
{
    m_busy.remove(id);
    m_progress.remove(id);
    m_progressText.remove(id);
    m_versions.remove(id);
    if (!error.isEmpty())
    {
        m_errors.insert(id, error);
        msg_Warn(m_intf, "%s could not be installed: %s", qtu(id), qtu(error));
        emit failed(id, error);
    }
    emit changed(id);
}

void Components::offer(const QString &id, const QString &why)
{
    const Spec *spec = specOf(id);
    if (!spec || installed(id) || m_offerInProgress.contains(id))
        return;
    // A previous No suppresses the automatic question, not access to the
    // component manager when the user deliberately tries the feature again.
    if (m_busy.contains(id) || componentSettings().value(noOfferKey(id)).toBool()
        || !downloadBlock(*spec).isEmpty())
    {
        showDialog();
        return;
    }

    m_offerInProgress.insert(id);
    QPointer<Components> guard(this);
    QMessageBox box;
    box.setWindowTitle(QString::fromLatin1(spec->name));
    box.setIcon(QMessageBox::Question);
    box.setText(qtr("%1 needs %2, which is not installed.").arg(why, QString::fromLatin1(spec->name)));
    box.setInformativeText(qtr("Download it now? It is free software; it goes in the Terrikon folder of your user, and can be updated or removed from Tools > Components."));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::Yes);
    const auto answer = box.exec();
    if (!guard)
        return;
    m_offerInProgress.remove(id);
    if (answer == QMessageBox::Yes)
    {
        install(id);
        // Even an immediate failure must have a reachable explanation.
        if (guard)
            showDialog();
    }
    else if (answer == QMessageBox::No)
        componentSettings().setValue(noOfferKey(id), true);
}

bool Components::ownCopy(const QString &id) const
{
    const QString tool = findTool(id);
    return !tool.isEmpty() && QFileInfo(tool).absolutePath() == QFileInfo(toolsDir()).absoluteFilePath();
}

// Open every member for deletion before changing any of them. On Windows
// keep the exact handles, so a competing process cannot replace a pathname
// between the check and deletion. FileDispositionInfo is available on Win7.
static QString removeFiles(const QStringList &paths, bool &changed)
{
    const auto failure = [](const QString &path) {
        return qtr("Could not remove %1. Close programs using this component and try again.")
            .arg(QFileInfo(path).fileName());
    };
#ifdef _WIN32
    QList<QPair<QString, HANDLE>> handles;
    QString error;
    for (const QString &path : paths)
    {
        HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()),
                                  DELETE | FILE_READ_ATTRIBUTES,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            const DWORD code = GetLastError();
            if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND)
                continue;
            error = failure(path);
            break;
        }
        BY_HANDLE_FILE_INFORMATION info;
        if (!GetFileInformationByHandle(file, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
        {
            CloseHandle(file);
            error = failure(path);
            break;
        }
        handles.append({path, file});
    }

    qsizetype marked = 0;
    if (error.isEmpty())
    {
        FILE_DISPOSITION_INFO disposition{TRUE};
        for (const auto &item : handles)
        {
            if (!SetFileInformationByHandle(item.second, FileDispositionInfo,
                                            &disposition, sizeof(disposition)))
            {
                error = failure(item.first);
                break;
            }
            ++marked;
        }
    }
    if (!error.isEmpty())
    {
        // The handles are still open: undo pending deletions if a later
        // member could not be removed (for example a mapped executable).
        FILE_DISPOSITION_INFO disposition{FALSE};
        while (marked > 0)
        {
            const auto &item = handles[--marked];
            if (!SetFileInformationByHandle(item.second, FileDispositionInfo,
                                            &disposition, sizeof(disposition)))
            {
                changed = true;
                error = qtr("Could not restore every component file after a failed removal.");
            }
        }
    }
    else
        changed = !handles.isEmpty();
    for (const auto &item : handles)
        CloseHandle(item.second);
    return error;
#else
    QStringList present;
    for (const QString &path : paths)
    {
        const QFileInfo info(path);
        if (!info.exists() && !info.isSymLink())
            continue;
        if (!info.isFile() && !info.isSymLink())
            return failure(path);
        present.append(path);
    }
    for (const QString &path : present)
    {
        if (!QFile::remove(path))
            return failure(path);
        changed = true;
    }
    return {};
#endif
}

void Components::remove(const QString &id)
{
    const Spec *spec = specOf(id);
    if (!spec)
        return;
    const auto fail = [this, &id](const QString &error) {
        m_removeErrors.insert(id, error);
        msg_Warn(m_intf, "%s could not be removed: %s", qtu(id), qtu(error));
        emit failed(id, error);
        emit changed(id);
    };
    if (m_busy.contains(id))
    {
        fail(qtr("This component is being changed. Try again when it is ready."));
        return;
    }
    const QDir tools(toolsDir());
    QLockFile lock(tools.filePath(id + QStringLiteral(".lock")));
    lock.setStaleLockTime(0);
    if (!lock.tryLock(0))
    {
        fail(qtr("This component is being changed by another Terrikon instance."));
        return;
    }
    QStringList paths;
    for (const QString &exe : spec->exes)
        paths.append(tools.filePath(exe));
    bool changed = false;
    const QString error = removeFiles(paths, changed);
    if (changed || error.isEmpty())
        m_versions.remove(id);
    if (!error.isEmpty())
    {
        fail(error);
        return;
    }
    m_removeErrors.remove(id);
    m_errors.remove(id);
    emit this->changed(id);
}


bool Components::autoUpdate()
{
    return componentSettings().value(QStringLiteral("Components/yt-dlp-auto-update"), true).toBool();
}

void Components::setAutoUpdate(bool on)
{
    componentSettings().setValue(QStringLiteral("Components/yt-dlp-auto-update"), on);
}

void Components::updateYtdlpInBackground()
{
    if (!supportsAutomaticTools() || !autoUpdate())
        return;
    const QString ytdlp = QDir(toolsDir()).filePath(specOf(QStringLiteral("yt-dlp"))->exes.first());
    if (!QFileInfo::exists(ytdlp) || m_busy.contains(QStringLiteral("yt-dlp")))
        return;
    QSettings settings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("terrikon"), QStringLiteral("library"));
    const QDateTime last = settings.value(QStringLiteral("Components/yt-dlp-checked")).toDateTime();
    if (last.isValid() && last.secsTo(QDateTime::currentDateTime()) < 24 * 3600)
        return;
    auto lock = std::make_shared<QLockFile>(QDir(toolsDir()).filePath(QStringLiteral("yt-dlp.lock")));
    lock->setStaleLockTime(0);
    if (!lock->tryLock(0))
        return;
    const QString id = QStringLiteral("yt-dlp");
    m_busy.insert(id, true);
    emit changed(id);
    /* yt-dlp replaces its own file with the latest release */
    auto process = new GuiMediaProcess(this);
    connect(process, &QProcess::finished, this, [this, process, lock, id](int code, QProcess::ExitStatus status) {
        msg_Dbg(m_intf, "yt-dlp -U: %s", qtu(QString::fromUtf8(process->readAllStandardOutput()).trimmed()));
        if (status == QProcess::NormalExit && code == 0)
            componentSettings().setValue(QStringLiteral("Components/yt-dlp-checked"), QDateTime::currentDateTime());
        process->deleteLater();
        lock->unlock();
        finish(id, {});
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, lock, id](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        process->deleteLater();
        lock->unlock();
        finish(id, {});
    });
    /* a download that hangs must not keep the process for the whole session;
     * kill() ends in finished(), which deletes it */
    QTimer::singleShot(300000, process, [process] {
        if (process->state() != QProcess::NotRunning)
            killMediaHelper(process);
    });
    startMediaHelper(*process, ytdlp, { QStringLiteral("-U") });
}

void Components::showDialog()
{
    if (m_dialog)
    {
        m_dialog->raise();
        m_dialog->activateWindow();
        return;
    }
    auto dialog = new QDialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(qtr("Components"));
    dialog->setMinimumWidth(620);
    dialog->setStyleSheet(QStringLiteral(
        "QFrame#card { border: 1px solid palette(mid); border-radius: 8px; }"
        "QLabel#name { font-size: 15px; font-weight: 600; }"
        "QLabel#muted { color: palette(placeholder-text); }"
        "QProgressBar { border: none; border-radius: 3px; background: palette(mid); max-height: 6px; }"
        "QProgressBar::chunk { border-radius: 3px; background: palette(highlight); }"));

    auto column = new QVBoxLayout(dialog);
    column->setContentsMargins(18, 16, 18, 16);
    column->setSpacing(12);
    const bool supportedOS = supportsAutomaticTools();
    auto intro = new QLabel(supportedOS
        ? qtr("Programs Terrikon uses for some of its features. They are free software, downloaded from their authors.")
        : manualInstallNotice());
    intro->setWordWrap(true);
    column->addWidget(intro);

    for (const Spec &spec : specs())
    {
        const QString id = QString::fromLatin1(spec.id);
        const QString block = downloadBlock(spec);
        const QString helperNotice = supportedOS ? block : QString();
        auto card = new QFrame;
        card->setObjectName(QStringLiteral("card"));
        auto grid = new QGridLayout(card);
        grid->setContentsMargins(14, 12, 14, 12);
        grid->setHorizontalSpacing(12);
        grid->setVerticalSpacing(4);

        auto name = new QLabel(QString::fromLatin1(spec.name));
        name->setObjectName(QStringLiteral("name"));
        auto what = new QLabel(qtr(spec.what));
        what->setWordWrap(true);
        auto state = new QLabel;
        state->setObjectName(QStringLiteral("muted"));
        state->setWordWrap(true);
        state->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto bar = new QProgressBar;
        bar->setTextVisible(false);
        auto action = new QPushButton;
        auto removeButton = new QPushButton(qtr("Remove"));
        action->setMinimumWidth(110);
        action->setVisible(block.isEmpty());

        grid->addWidget(name, 0, 0);
        grid->addWidget(what, 1, 0);
        grid->addWidget(state, 2, 0);
        grid->addWidget(bar, 3, 0, 1, 3);
        grid->addWidget(action, 0, 1, 2, 1, Qt::AlignVCenter);
        grid->addWidget(removeButton, 0, 2, 2, 1, Qt::AlignVCenter);
        grid->setColumnStretch(0, 1);

        if (supportedOS && id == QLatin1String("yt-dlp"))
        {
            auto autoBox = new QCheckBox(qtr("Keep it up to date by itself (sites change, old versions stop working)"));
            autoBox->setChecked(autoUpdate());
            connect(autoBox, &QCheckBox::toggled, this, [](bool on) { setAutoUpdate(on); });
            grid->addWidget(autoBox, 4, 0, 1, 3);
        }

        auto refresh = [this, id, state, bar, action, removeButton, helperNotice] {
            const bool downloading = busy(id);
            const auto job = m_installs.value(id);
            const bool cancelling = job && job->cancelled.load(std::memory_order_relaxed);
            bar->setVisible(downloading);
            removeButton->setVisible(!downloading && ownCopy(id));
            action->setEnabled(!downloading || (job && !cancelling));
            if (downloading)
            {
                const double p = progress(id);
                bar->setRange(0, p < 0 ? 0 : 1000); /* busy indicator until the size is known */
                if (p >= 0)
                    bar->setValue(int(p * 1000));
                const QString text = progressText(id);
                state->setText(cancelling ? qtr("Cancelling download…")
                    : job && job->verification == InstallJob::Verification::Waiting ? qtr("Waiting to verify the download…")
                    : job && job->verification == InstallJob::Verification::Running ? qtr("Verifying download…")
                    : text.isEmpty() ? qtr("Downloading…") : qtr("Downloading… %1").arg(text));
                action->setText(job ? qtr("Cancel") : qtr("Downloading"));
                return;
            }
            const auto error = m_errors.value(id);
            const auto removeError = m_removeErrors.value(id);
            if (installed(id))
            {
                const QString where = ownCopy(id) ? qtr("downloaded by Terrikon")
                                                  : QDir::toNativeSeparators(QFileInfo(findTool(id)).absolutePath());
                const QString number = version(id);
                QString status = number.isEmpty() ? where : qtr("Version %1, %2").arg(number, where);
                if (!helperNotice.isEmpty())
                    status += QLatin1Char('\n') + helperNotice;
                if (!error.isEmpty())
                    status += QLatin1Char('\n') + qtr("Could not download: %1").arg(error);
                if (!removeError.isEmpty())
                    status += QLatin1Char('\n') + qtr("Could not remove: %1").arg(removeError);
                state->setText(status);
                action->setText(ownCopy(id) ? qtr("Update") : qtr("Download a copy"));
            }
            else
            {
                QString status = helperNotice.isEmpty() ? qtr("Not installed") : helperNotice;
                if (!error.isEmpty())
                    status += QLatin1Char('\n') + qtr("Could not download: %1").arg(error);
                if (!removeError.isEmpty())
                    status += QLatin1Char('\n') + qtr("Could not remove: %1").arg(removeError);
                state->setText(status);
                action->setText(qtr("Download"));
            }
        };
        refresh();
        connect(action, &QPushButton::clicked, this, [this, id] {
            if (busy(id))
                cancelInstall(id);
            else
                install(id);
        });
        connect(removeButton, &QPushButton::clicked, this, [this, id] { remove(id); });
        connect(this, &Components::changed, card, [id, refresh](const QString &changedId) {
            if (changedId == id)
                refresh();
        });
        connect(this, &Components::progressChanged, card, [id, refresh](const QString &changedId) {
            if (changedId == id)
                refresh();
        });
        column->addWidget(card);
    }

    auto buttons = new QHBoxLayout;
    auto openFolder = new QPushButton(qtr("Open the folder"));
    connect(openFolder, &QPushButton::clicked, this, [this] {
        QDir().mkpath(toolsDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(toolsDir()));
    });
    auto close = new QPushButton(qtr("Close"));
    connect(close, &QPushButton::clicked, dialog, &QDialog::close);
    buttons->addWidget(openFolder);
    buttons->addStretch();
    buttons->addWidget(close);
    column->addLayout(buttons);

    m_dialog = dialog;
    dialog->show();
}

}
