/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef TERRIKON_WINDOWS_LANGUAGE_HPP
#define TERRIKON_WINDOWS_LANGUAGE_HPP

#include <terrikon_language_win32.h>
#include <QSaveFile>
#include <QString>
#include <string>

namespace terrikon {

inline bool saveWindowsLanguage(const QString &locale)
{
    struct terrikon_language_location location;
    terrikon_locate_language(&location);
    const std::wstring wide = locale.toStdWString();
    const wchar_t *language = wide.c_str();
    if (!terrikon_valid_language(language))
        return false;
    if (location.installed)
        return terrikon_write_win_language(&location, language, false);
    if (!location.file[0])
        return false;
    // A standalone copy writes only its sidecar, never a registry value.
    QSaveFile file(QString::fromWCharArray(location.file));
    const auto data = locale.toLatin1();
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}

}
#endif
