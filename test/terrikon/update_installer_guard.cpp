/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/update_installer_guard.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <cassert>

using Guard = terrikon::UpdateInstallerGuard;

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir directory;
    assert(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("fixture.bin"));
    const QByteArray contents(300000, 'm');
    QFile output(path);
    assert(output.open(QIODevice::WriteOnly | QIODevice::NewOnly));
    assert(output.write(contents) == contents.size());
    output.close();
    const auto sum = QCryptographicHash::hash(contents, QCryptographicHash::Sha256).toHex();
    std::atomic<bool> cancel{false};
    {
        Guard verified(path);
        assert(verified.verify(contents.size(), sum, cancel) == Guard::Result::Verified);
        assert(verified.verified() && verified.path() == path);
#ifdef _WIN32
        // Ordinary sharing semantics on a dummy file, never an installer.
        const auto native = QDir::toNativeSeparators(path).toStdWString();
        HANDLE reader = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ,
                                    nullptr, OPEN_EXISTING, 0, nullptr);
        assert(reader != INVALID_HANDLE_VALUE);
        CloseHandle(reader);
        HANDLE writer = CreateFileW(native.c_str(), GENERIC_WRITE,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        assert(writer == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION);
#endif
    }
    for (const auto &pair : {qMakePair(contents.size() - 1, sum),
                            qMakePair(contents.size() + 1, sum),
                            qMakePair(contents.size(), QByteArray(64, '0'))})
    {
        Guard bad(path);
        assert(bad.verify(pair.first, pair.second, cancel) == Guard::Result::Damaged);
        assert(!bad.verified());
    }
    Guard missing(directory.filePath("missing.bin"));
    assert(missing.verify(contents.size(), sum, cancel) == Guard::Result::Unavailable);
    cancel = true;
    Guard stopped(path);
    assert(stopped.verify(contents.size(), sum, cancel) == Guard::Result::Cancelled);
    assert(!stopped.verified());
}
