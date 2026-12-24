/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSysInfo>
#include <limits>
#include <algorithm>

#ifdef Q_OS_WIN
# include <windows.h>
#elif defined(Q_OS_LINUX)
# include <signal.h>
# include <cerrno>
#endif

namespace terrikon {
namespace preview_stage_producer {

enum class State { Live, Gone, Unknown };
struct Process {
    State state = State::Unknown;
    QString birth;
};

inline QString machine()
{
    QByteArray id = QSysInfo::machineUniqueId();
#ifdef Q_OS_LINUX
    // Some Qt builds do not expose machineUniqueId even though the standard
    // machine-id file is available. Use its local hash, never log the ID.
    if (id.isEmpty())
    {
        QFile file(QStringLiteral("/etc/machine-id"));
        if (file.open(QIODevice::ReadOnly))
        {
            const QByteArray candidate = file.read(65).trimmed();
            if (candidate.size() == 32 && std::all_of(candidate.cbegin(), candidate.cend(),
                    [](char ch) { return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'); }))
                id = candidate;
        }
    }
#endif
    return id.isEmpty() ? QString() : QString::fromLatin1(
        QCryptographicHash::hash(QByteArray("Terrikon preview stage:" + id), QCryptographicHash::Sha256).toHex());
}

inline QString boot()
{
#ifdef Q_OS_LINUX
    return QString::fromLatin1(QSysInfo::bootUniqueId());
#else
    return {};
#endif
}

inline QString pidNamespace()
{
#ifdef Q_OS_LINUX
    return QFileInfo(QStringLiteral("/proc/self/ns/pid")).symLinkTarget();
#else
    return {};
#endif
}

inline Process identify(qint64 pid)
{
    if (pid <= 0)
        return {};
#ifdef Q_OS_WIN
    if (quint64(pid) > std::numeric_limits<DWORD>::max())
        return {};
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                                 FALSE, DWORD(pid));
    if (!process)
        return {GetLastError() == ERROR_INVALID_PARAMETER ? State::Gone : State::Unknown, {}};
    FILETIME creation{}, exit{}, kernel{}, user{};
    const DWORD wait = WaitForSingleObject(process, 0);
    const bool known = GetProcessTimes(process, &creation, &exit, &kernel, &user);
    CloseHandle(process);
    if (wait == WAIT_OBJECT_0)
        return {State::Gone, {}};
    if (wait != WAIT_TIMEOUT || !known)
        return {};
    const quint64 date = (quint64(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
    return {State::Live, QString::number(date)};
#elif defined(Q_OS_LINUX)
    if (pid > std::numeric_limits<pid_t>::max())
        return {};
    QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
    if (stat.open(QIODevice::ReadOnly))
    {
        const QByteArray data = stat.read(4096);
        const qsizetype tail = data.lastIndexOf(')');
        if (tail >= 0)
        {
            // Fields after the last ')' begin with process state (field 3).
            const auto fields = data.mid(tail + 1).trimmed().split(' ');
            if (fields.size() > 19)
            {
                bool ok = false;
                const quint64 birth = fields.at(19).toULongLong(&ok);
                if (ok)
                    return {fields.first() == "Z" ? State::Gone : State::Live,
                            QString::number(birth)};
            }
        }
    }
    if (::kill(pid_t(pid), 0) < 0 && errno == ESRCH)
        return {State::Gone, {}};
#endif
    return {};
}

inline QString marker(const QString &stage)
{
    return QDir(stage).filePath(QStringLiteral("producer.json"));
}

inline bool write(const QString &stage, QJsonObject fields)
{
    const QString path = marker(stage);
    const QFileInfo info(path);
    if (info.isSymLink() || info.isJunction())
        return false;
    fields.insert(QStringLiteral("version"), 1);
    const QByteArray bytes = QJsonDocument(fields).toJson(QJsonDocument::Compact);
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

// Persist an indeterminate state BEFORE every launch, including quick
// batches. A crash before recording the new PID can never reuse a prior
// finished producer's identity.
inline bool starting(const QString &stage)
{
    return write(stage, {{QStringLiteral("state"), QStringLiteral("starting")}});
}

inline bool started(const QString &stage, qint64 pid)
{
    const auto process = identify(pid);
    const QString host = machine();
    if (host.isEmpty() || process.state != State::Live || process.birth.isEmpty())
        return false; // Leave the durable starting marker conservative.
#ifdef Q_OS_LINUX
    if (boot().isEmpty() || pidNamespace().isEmpty())
        return false;
#endif
    return write(stage, {{QStringLiteral("state"), QStringLiteral("running")},
                         {QStringLiteral("pid"), QString::number(pid)},
                         {QStringLiteral("birth"), process.birth},
                         {QStringLiteral("machine"), host},
                         {QStringLiteral("boot"), boot()},
                         {QStringLiteral("namespace"), pidNamespace()}});
}

inline bool finished(const QString &stage)
{
    return write(stage, {{QStringLiteral("state"), QStringLiteral("finished")}});
}

enum class StageStatus { Inactive, Active, Unknown };

inline StageStatus status(const QString &stage)
{
    const QFileInfo path(marker(stage));
    if (!path.isFile() || path.isSymLink() || path.isJunction())
        return StageStatus::Unknown;
    QFile file(path.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4096)
        return StageStatus::Unknown;
    const auto doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return StageStatus::Unknown;
    const auto fields = doc.object();
    if (fields.value(QStringLiteral("version")).toInt() != 1)
        return StageStatus::Unknown;
    const QString state = fields.value(QStringLiteral("state")).toString();
    if (state == QStringLiteral("finished"))
        return StageStatus::Inactive;
    if (state != QStringLiteral("running"))
        return StageStatus::Unknown;
    const QString host = fields.value(QStringLiteral("machine")).toString();
    const QString birth = fields.value(QStringLiteral("birth")).toString();
    bool ok = false;
    const qint64 pid = fields.value(QStringLiteral("pid")).toString().toLongLong(&ok);
    if (host.isEmpty() || host != machine() || birth.isEmpty() || !ok || pid <= 0)
        return StageStatus::Unknown;
#ifdef Q_OS_LINUX
    const QString oldBoot = fields.value(QStringLiteral("boot")).toString();
    const QString oldNS = fields.value(QStringLiteral("namespace")).toString();
    if (oldBoot.isEmpty() || boot().isEmpty() || oldNS.isEmpty() || pidNamespace().isEmpty())
        return StageStatus::Unknown;
    if (oldBoot != boot())
        return StageStatus::Inactive; // Same machine, previous boot.
    if (oldNS != pidNamespace())
        return StageStatus::Unknown;
#endif
    const auto process = identify(pid);
    if (process.state == State::Gone ||
        (process.state == State::Live && !process.birth.isEmpty() && process.birth != birth))
        return StageStatus::Inactive;
    if (process.state == State::Live && process.birth == birth)
        return StageStatus::Active;
    return StageStatus::Unknown;
}

inline bool inactive(const QString &stage)
{
    return status(stage) == StageStatus::Inactive;
}

inline bool pendingIn(const QDir &entry)
{
    for (const auto &stage : entry.entryInfoList({QStringLiteral("staging-*")},
                    QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
        if (stage.isSymLink() || stage.isJunction() || !stage.isDir() || !inactive(stage.absoluteFilePath()))
            return true;
    return false;
}
}
}
