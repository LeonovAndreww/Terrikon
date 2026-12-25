# The Windows setup

## Command line

| Switch | Effect |
| --- | --- |
| `/S` | Install without any window. The exit code is 0, or 2 if nothing or not everything could be installed. |
| `/FFMPEG=0`, `/FFMPEG=1` | Do not download, or download, FFmpeg on the first start. |
| `/YTDLP=0`, `/YTDLP=1` | The same for yt-dlp. |
| `/CHECKUPDATES=0`, `/CHECKUPDATES=1` | Do not check, or check, for new versions of Terrikon automatically. |
| `/D=C:\Folder` | Folder of a first installation. Must be the last switch, without quotes. |

A switch that is not given leaves the choice of the previous installation, or
the default: everything that "Recommended" selects. The switches also
preselect the boxes when the setup is run with its pages. The player itself
starts the setup with `/update`; that switch is not meant for other uses.

FFmpeg and yt-dlp are not offered before Windows 10, because their current
versions do not run there. `/FFMPEG` and `/YTDLP` have no effect then.

Example: `Terrikon-4.0.0-terrikon.8-win64-normal-setup.exe /S /YTDLP=0`

## Values read by the player

In `HKEY_LOCAL_MACHINE\Software\Terrikon`, 64-bit view, all of type `REG_SZ`.
Only the copy in the folder `InstallDir` uses them.

| Value | Meaning |
| --- | --- |
| `InstallDir` | Folder of the installation |
| `Version`, `PackageVariant` | For the updater |
| `InstallComponents` | Tools to download on the first start of each user: `1` both, `0` none, `ffmpeg` or `yt-dlp` only that one. Setups up to terrikon.7 wrote only `1` and `0`. |
| `UpdateCheck` | `1` or `0`: the default for `qt-updates-notif`, "Activate updates notifier" in the preferences. Written only if the user was asked, by the page or by `/CHECKUPDATES`. If it is missing (silent installation, in-app update from an older version), the player has to ask or inform the user itself. |

The player copies `UpdateCheck` into the settings of each user once. After
that the setting in the preferences counts. A different choice in a later
setup is taken over only by users who have not changed the setting.
C++ code reads the values with `modules/gui/qt/terrikon/setup_choices.hpp`;
`terrikon::setupUpdateCheck()` is empty if the setup has not asked.
