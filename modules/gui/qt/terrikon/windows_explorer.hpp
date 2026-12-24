/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_WINDOWS_EXPLORER_HPP
#define TERRIKON_WINDOWS_EXPLORER_HPP

#include <QString>
#include <QStringList>
#ifdef _WIN32
# include <QProcess>
# include <windows.h>
# include <vector>
#endif

namespace terrikon {

enum class ExplorerMode { Open, Reveal };

struct ExplorerCommand
{
    QString program;
    QStringList arguments;
    QString nativeArguments;
};

// Explorer's /select syntax requires quoting the path after the comma.
// Construct the command separately so it can be tested without launching it.
inline ExplorerCommand explorerCommand(QString windowsDirectory, QString path,
                                       ExplorerMode mode)
{
    windowsDirectory.replace(u'/', u'\\');
    path.replace(u'/', u'\\');
    if (windowsDirectory.size() < 3 || windowsDirectory[1] != u':' ||
        windowsDirectory[2] != u'\\' || path.isEmpty() ||
        path.contains(u'"') || path.contains(QChar::Null))
        return {};
    if (!windowsDirectory.endsWith(u'\\'))
        windowsDirectory += u'\\';
    ExplorerCommand command;
    command.program = windowsDirectory + QStringLiteral("explorer.exe");
    if (mode == ExplorerMode::Reveal)
        command.nativeArguments = QStringLiteral("/select,\"%1\"").arg(path);
    else
        command.arguments = { path };
    return command;
}

#ifdef _WIN32
inline ExplorerCommand windowsExplorerCommand(const QString &path, ExplorerMode mode)
{
    std::vector<wchar_t> directory(MAX_PATH);
    UINT length = GetWindowsDirectoryW(directory.data(), UINT(directory.size()));
    if (length >= directory.size())
    {
        directory.resize(size_t(length) + 1);
        length = GetWindowsDirectoryW(directory.data(), UINT(directory.size()));
    }
    if (length == 0 || length >= directory.size())
        return {};
    return explorerCommand(QString::fromWCharArray(directory.data(), length), path, mode);
}

inline bool startWindowsExplorer(const QString &path, ExplorerMode mode)
{
    const auto command = windowsExplorerCommand(path, mode);
    if (command.program.isEmpty())
        return false;
    QProcess explorer;
    explorer.setProgram(command.program);
    explorer.setArguments(command.arguments);
    explorer.setNativeArguments(command.nativeArguments);
    return explorer.startDetached();
}
#endif
}

#endif
