# The Windows setup

## Command line

| Switch | Effect |
| --- | --- |
| `/S` | Install without any window. The exit code is 0, or 2 if nothing or not everything could be installed. |
| `/FFMPEG=0`, `/FFMPEG=1` | Do not download, or download, FFmpeg on the first start. |
| `/YTDLP=0`, `/YTDLP=1` | The same for yt-dlp. |
| `/D=C:\Folder` | Folder of a first installation. Must be the last switch, without quotes. |

A switch that is not given leaves the choice of the previous installation, or
the default: everything that "Recommended" selects. The switches also
preselect the boxes when the setup is run with its pages. The player itself
starts the setup with `/update`; that switch is not meant for other uses.

Example: `Terrikon-4.0.0-terrikon.8-win64-normal-setup.exe /S /YTDLP=0`

## Values read by the player

In `HKEY_LOCAL_MACHINE\Software\Terrikon`, 64-bit view, all of type `REG_SZ`.
Only the copy in the folder `InstallDir` uses them.

| Value | Meaning |
| --- | --- |
| `InstallDir` | Folder of the installation |
| `Version`, `PackageVariant` | For the updater |
| `InstallComponents` | Tools to download on the first start of each user: `1` both, `0` none, `ffmpeg` or `yt-dlp` only that one. Setups up to terrikon.7 wrote only `1` and `0`. |
