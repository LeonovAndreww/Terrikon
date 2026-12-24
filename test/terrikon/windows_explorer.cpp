/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "terrikon/windows_explorer.hpp"

#include <cassert>
#include <iterator>

int main()
{
    using namespace terrikon;
    const auto open = explorerCommand(QStringLiteral("D:/Windows Directory"),
        QStringLiteral("E:/Мои видео/My Folder"), ExplorerMode::Open);
    assert(open.program == QStringLiteral("D:\\Windows Directory\\explorer.exe"));
    assert(open.arguments == QStringList{QStringLiteral("E:\\Мои видео\\My Folder")});
    assert(open.nativeArguments.isEmpty());

    const auto reveal = explorerCommand(QStringLiteral("D:\\WinROOT\\"),
        QStringLiteral("//server/share/A file.mp4"), ExplorerMode::Reveal);
    assert(reveal.program == QStringLiteral("D:\\WinROOT\\explorer.exe"));
    assert(reveal.arguments.isEmpty());
    assert(reveal.nativeArguments == QStringLiteral("/select,\"\\\\server\\share\\A file.mp4\""));

    assert(explorerCommand({}, QStringLiteral("C:/test"), ExplorerMode::Open).program.isEmpty());
    assert(explorerCommand(QStringLiteral("relative"), QStringLiteral("C:/test"),
                           ExplorerMode::Reveal).program.isEmpty());
    assert(explorerCommand(QStringLiteral("C:/Windows"), {}, ExplorerMode::Reveal).program.isEmpty());
    assert(explorerCommand(QStringLiteral("C:/Windows"), QStringLiteral("C:/a\"b"),
                           ExplorerMode::Reveal).program.isEmpty());
#ifdef _WIN32
    // Actual Windows directory resolution, but no Explorer is launched.
    wchar_t directory[32768];
    const UINT count = GetWindowsDirectoryW(directory, UINT(std::size(directory)));
    assert(count && count < std::size(directory));
    const auto native = windowsExplorerCommand(QStringLiteral("C:/My Folder"),
                                              ExplorerMode::Open);
    QString expected = QString::fromWCharArray(directory, count);
    if (!expected.endsWith(u'\\'))
        expected += u'\\';
    expected += QStringLiteral("explorer.exe");
    assert(native.program.compare(expected, Qt::CaseInsensitive) == 0);
    assert(native.arguments == QStringList{QStringLiteral("C:\\My Folder")});
#endif
}
