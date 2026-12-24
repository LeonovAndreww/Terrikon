/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_UPDATE_INSTALLER_GUARD_HPP
#define TERRIKON_UPDATE_INSTALLER_GUARD_HPP

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QString>
#include <atomic>
#include <cstdio>
#include <utility>
#include <vector>
#ifdef _WIN32
# include <windows.h>
#endif

namespace terrikon {

// The same open file is checked and kept open until the synchronous shell
// handoff returns. Windows sharing permits reading/executing, not writing
// or deleting. This class is not a QObject: its owner crosses threads.
class UpdateInstallerGuard
{
public:
    enum class Result { Verified, Unavailable, Damaged, Cancelled };

    explicit UpdateInstallerGuard(QString path) : m_path(std::move(path))
    {
#ifdef _WIN32
        const auto native = QDir::toNativeSeparators(m_path).toStdWString();
        m_handle = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ,
                               nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
#else
        m_file = std::fopen(QFile::encodeName(m_path).constData(), "rb");
#endif
    }

    ~UpdateInstallerGuard()
    {
#ifdef _WIN32
        if (m_handle != INVALID_HANDLE_VALUE)
            CloseHandle(m_handle);
#else
        if (m_file)
            std::fclose(m_file);
#endif
    }

    Q_DISABLE_COPY_MOVE(UpdateInstallerGuard)

    Result verify(qint64 expected, const QByteArray &sum, const std::atomic<bool> &cancel)
    {
        m_verified = false;
        if (!isOpen())
            return Result::Unavailable;
        if (expected <= 0 || sum.size() != 64)
            return Result::Damaged;
        QCryptographicHash hash(QCryptographicHash::Sha256);
        std::vector<char> buffer(256 * 1024);
        qint64 got = 0;
        for (;;)
        {
            if (cancel)
                return Result::Cancelled;
#ifdef _WIN32
            DWORD n = 0;
            if (!ReadFile(m_handle, buffer.data(), DWORD(buffer.size()), &n, nullptr))
                return Result::Unavailable;
#else
            const size_t n = std::fread(buffer.data(), 1, buffer.size(), m_file);
            if (std::ferror(m_file))
                return Result::Unavailable;
#endif
            if (!n)
                break;
            if (qint64(n) > expected - got)
                return Result::Damaged;
            hash.addData(QByteArrayView(buffer.data(), qsizetype(n)));
            got += qint64(n);
        }
        if (cancel)
            return Result::Cancelled;
        if (got != expected || hash.result().toHex() != sum)
            return Result::Damaged;
        m_verified = true;
        return Result::Verified;
    }

    const QString &path() const { return m_path; }
    bool verified() const { return m_verified; }

private:
    bool isOpen() const
    {
#ifdef _WIN32
        return m_handle != INVALID_HANDLE_VALUE && GetFileType(m_handle) == FILE_TYPE_DISK;
#else
        return m_file != nullptr;
#endif
    }

    const QString m_path;
    bool m_verified = false;
#ifdef _WIN32
    HANDLE m_handle = INVALID_HANDLE_VALUE;
#else
    std::FILE *m_file = nullptr;
#endif
};

}
#endif
