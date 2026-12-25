/*****************************************************************************
 * setup_choices.hpp: what the user chose in the Windows setup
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
#ifndef TERRIKON_SETUP_CHOICES_HPP
#define TERRIKON_SETUP_CHOICES_HPP

#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QStringList>
#include <QVariant>

#include <optional>

/* The values are described in doc/terrikon-setup.md */
namespace terrikon {

#ifdef _WIN32
inline QSettings setupRegistry()
{
    return QSettings(QStringLiteral("HKEY_LOCAL_MACHINE\\Software\\Terrikon"),
                     sizeof(void *) == 8 ? QSettings::Registry64Format : QSettings::Registry32Format);
}
#endif

/* A choice of the setup that installed this copy; invalid if there is none.
 * A test or portable copy must not use the choices of the installed one. */
inline QVariant setupChoice(const QString &name)
{
#ifdef _WIN32
    const QSettings machine = setupRegistry();
    const QString folder = machine.value(QStringLiteral("InstallDir")).toString();
    const QString registered = folder.isEmpty() ? QString() : QDir(folder).canonicalPath();
    if (!registered.isEmpty()
     && registered.compare(QDir(QCoreApplication::applicationDirPath()).canonicalPath(),
                           Qt::CaseInsensitive) == 0)
        return machine.value(name);
#else
    (void)name;
#endif
    return {};
}

/* InstallComponents: the setups up to terrikon.7 had one box for both tools
 * and wrote 1 or 0. One tool alone is written as its name. */
inline QStringList requestedTools(const QVariant &choice)
{
    const QStringList both{ QStringLiteral("ffmpeg"), QStringLiteral("yt-dlp") };
    const QString value = choice.toString();
    if (both.contains(value))
        return { value };
    return value.toInt() != 0 ? both : QStringList();
}

/* UpdateCheck: whether the user wants automatic update checks. Without a
 * value the setup has not asked, and the player has to. */
inline std::optional<bool> setupUpdateCheck()
{
    const QVariant choice = setupChoice(QStringLiteral("UpdateCheck"));
    if (!choice.isValid())
        return std::nullopt;
    return choice.toString().toInt() != 0;
}

/* The choice of the setup is only a default: it replaces the previous
 * default, never a value that the user has set in the player. */
constexpr bool takesSetupDefault(bool current, bool previousDefault, bool newDefault)
{
    return current == previousDefault && newDefault != previousDefault;
}

}

#endif
