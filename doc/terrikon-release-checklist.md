# Terrikon merge and package gates

Record per run: exact Git SHA, OS edition/build and updates, architecture,
Qt/runtime versions, GPU driver and rendering path, package SHA-256,
install/upgrade result, scenario results, and logs. Do not promote a build
between test and release if the source or bundled dependencies changed.

| Target | Required evidence before claiming support |
| --- | --- |
| Windows 7 SP1 x64 | Check Home Basic or Classic without DWM, plus an Aero-capable system. Verify embedded video, controls, resize, seek and fullscreen. Switch Aero off/on during playback; PiP is intentionally unavailable in child mode and should work again with DWM. Test clean installation and upgrade, in a VM and on a physical GPU. |
| Windows 8.1 x64 | Native clean install and upgrade, embedded video/resize/PiP, explicit manual-tools behavior. Do not infer a pass from Windows 7 or 10. |
| Windows 10 x64 | Record edition and build (including oldest version advertised), clean setup and portable launch, upgrade then restart, uninstall, supported FFmpeg and yt-dlp download/smoke. Confirm whole-file signatures/checksums per distribution policy. |
| Windows 11 x64 | Repeat Windows 10 gates on the advertised versions; include maximized/fullscreen PiP and mixed-DPI monitor move; run standard-user setup/update. |
| RED OS 8 x86_64 | Updated system, distro-specific RPM, install/upgrade/remove via DNF, X11 and Wayland where enabled, regular user. Record enabled vendor repos and installed runtime ABI. |
| ALT p11 x86_64 | Independent ALT RPM build on p11, install/upgrade/remove through APT-RPM, test graphics sessions actually supported. Do not reuse the RED OS RPM. |
| Astra Linux 1.8 x86_64, Extended | Exact release/update level and security profile, target-built DEB, APT install/upgrade/remove, launch as regular user in Fly session; do not assume Debian 13 ABI compatibility. |

## Common smoke before merge

- Install fresh and upgrade from previous public package without overwriting
  preferences/library or colliding with VLC; remove package and verify what remains.
- Open local H.264/AAC and MKV with two audio tracks and subtitles; seek repeatedly,
  change playback speed to 2x and back, reach EOF/restart, and reopen a second file.
- Check waveform/thumbnail seek, select audio/subtitles, volume, and hotkeys.
  Enter/exit fullscreen and, where available, PiP starting normal and maximized;
  check geometry and focus.
- Export a clip from a fixture with two audio tracks. For success, cancel, and
  intentional output conflict, verify source and existing destination survive
  unless overwrite of that destination was explicitly approved. Check ETA/progress.
  Include styled ASS/SSA subtitles in an MKV fallback case; check appearance,
  not just that a subtitle track is present.
- Add a test SMB share, rescan with it online, then disconnect it; UI stays responsive,
  existing library entries are not accidentally removed, reconnect rescans.
- Supported Windows updater: check normal update with a controlled fixture and
  failed download/verification/cancel, starting the previous binary after failure.
  Legacy Windows: no automatic tools offer; compatible manual installation works.
- Native packages: verify dependency resolution on a clean VM, package ownership and
  split paths, desktop launcher/file association, translations, audio/video,
  Qt QML plugins, coexistence, upgrades and removal. Package manager owns updates.
  No native test means unverified, not supported. Wine is supplemental only.

## Windows compatibility checks

- Create the legacy desktop package with `extras/package/win32/build.sh -7`
  in a fresh application build and package staging directory. The profile
  omits rav1e (AV1 encoding), Vulkan and libplacebo, even with a prebuilt SDK.
  AV1 playback via dav1d remains a release test. The normal profile keeps
  these optional modules.
- For normal packages omit `-7`; for legacy packages pass `-7`.
  Custom builds set `--with-terrikon-package-variant=normal|legacy`
  (Autotools) or `-Dterrikon-package-variant=normal|legacy` (Meson).
  Use separate build/staging directories. Keep the profile in the
  generated setup; do not relabel a finished package.
- Set `TERRIKON_PACKAGE_VERSION` before packaging (or
  `-Dterrikon-package-version` with a direct Meson build) to name the
  setup and ZIP together. This does not change the updater's compiled
  release number (`TERRIKON_RELEASE`); `build.sh` stops when the two
  differ. With direct Autotools or Meson builds compare them yourself, or
  the new version offers itself as an update. The ZIP root is `Terrikon-<version>/`, with an empty
  `portable/` marker;
  it never packages a profile from the staging directory. x64 release
  builds require a working target `vlc-cache-gen.exe` via Wine or a
  compatible `VLC_EXE_WRAPPER`. Set `TERRIKON_PORTABLE_CACHE=auto` only
  if a package without a prebuilt cache is acceptable. Extract the ZIP with
  Explorer in another time zone than the build's: the first start gives the
  plugins their packaged times again, so it must be as fast as the later
  ones and must not report "stale plugins cache". Only if the times cannot
  be restored may the first start be slow, to rebuild the cache once.
- Publish x64 setup assets as `Terrikon-<version>-win64-normal-setup.exe`
  and `Terrikon-<version>-win64-legacy-setup.exe`. List exact names in
  `SHA256SUMS.txt` and sign the installers as usual. Name the portable
  ZIPs `Terrikon-<version>-win64-normal-portable.zip` and
  `Terrikon-<version>-win64-legacy-portable.zip`.
- With every release, also publish the unsuffixed
  `Terrikon-<version>-win64-setup.exe` as a byte-for-byte copy of the
  **signed normal** setup and put the same digest under both exact names in
  `SHA256SUMS.txt`. The .1–.7 x64 clients ask only for this name in the
  latest release, so without it they cannot update themselves, however
  many releases they missed. It works on Windows 10 or newer. Old clients
  on Windows 7/8/8.1 may still offer this alias, but it rejects those
  systems before updating; they must open the legacy setup manually.
  Always verify silent updates of either stamped profile reject the other.
- On the clean legacy VM test startup without an installed Vulkan loader
  or D3DCompiler; with a supported compiler installed, test D3D11 again.
- Before Windows 10 the installer does not offer the optional tools and
  the player does not download or update them. On newer Windows the
  two installer options require system curl and tar; within the app,
  curl alone is enough for the yt-dlp download. Verify that manually
  installed, compatible binaries remain discoverable.

### Audit finished Windows artifacts

Run the offline PE inventory against the unpacked contents of **each**
portable ZIP and setup (use a clean test installation for the latter).
Supply a local `System32` snapshot from the oldest supported version of
that profile and the target architecture. For the NSIS launcher itself,
add `--installer /path/to/setup.exe --wow64-dir /path/to/SysWOW64`.

```sh
python3 -m pip install pefile
python3 extras/package/win32/audit-package.py ./unpacked-normal --profile normal \
  --system-dir ./win10/System32 --json normal-pe.json
python3 extras/package/win32/audit-package.py ./unpacked-legacy --profile legacy \
  --system-dir ./win7/System32 --json legacy-pe.json
```

Missing regular imports and unexpected architectures fail the audit.
Review delay imports, API-set mappings, ambiguous providers and entries
without a target snapshot separately. The reports inventory PE thread-local
storage, not HTTPS or destructor behavior. Runtime loads, the installer
payload, system DLL search order and actual launch are not proven by
the outer executable or a clean static report.

On GL76 for normal, and on Win7 for legacy, use a compatible local
Python 3.8+ and OpenSSL (1.1.1 or 3.x) to run against each finished package:

```powershell
python extras/package/win32/check-package-tls.py --exe C:\package\terrikon.exe --logs tls-logs
```

Only a temporary loopback CA is supplied to the test process; system
trust is unchanged. A trusted certificate must get a media GET.
An incorrect name, unknown issuer and expired certificate must fail
before HTTP. This tests the packaged GnuTLS access module, not Qt
Schannel, Windows root acquisition or the updater workflow. Also verify
system trust on a clean legacy test profile, component downloads on
supported Windows, and the adopted-thread probe below. Use separate log
directories per package; do not include these reports with distributions.

### Qt 6.12.1 adopted-thread probe

Use the same GCC MinGW POSIX toolchain and static Qt SDK as the package.
For a cross build, the probe builds both a direct EXE and a DLL with static
Qt, loaded by an EXE without Qt:

```sh
test/terrikon/qt_mingw_thread_exit/build.sh /absolute/qt-sdk /absolute/probe-build \
  -DCMAKE_TOOLCHAIN_FILE=/absolute/toolchain.cmake
```

Copy the two standalone executables and their probe DLL together. Run
`qt_thread_exit_exe.exe` and `qt_thread_exit_dll.exe` separately on Windows,
with a process watchdog. Record the exit status and output. Both should
exit 0 and report `adopted=1 finished=1 destroyed=1 TLS destructor=1`.
No crash alone is not a pass: a null guard can leak the adopted thread.
Use `-DPROBE_STATIC_MINGW_RUNTIME=OFF` only when comparing with a package
that links the compiler and winpthreads runtimes dynamically.

### Win7 VirtualBox 3D: isolate WGL from video output

If WER reports `VBoxGL.dll` 7.1.8.18469, `0xc0000005` at `0x2b1f0`,
do not use an OpenGL context to identify the driver. In an x64 guest,
record the active adapter's display driver and registered ICD without
loading it. Use 64-bit PowerShell:

```powershell
Get-WmiObject Win32_VideoController |
    Format-Table Name, DriverVersion, Status -AutoSize
Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0*' |
    Select-Object DriverDesc, MatchingDeviceId, OpenGLDriverName,
        OpenGLDriverNameWow, UserModeDriverName
Get-Item "$env:windir\System32\VBoxGL.dll" -ErrorAction SilentlyContinue |
    ForEach-Object { $_.VersionInfo.FileVersion }
```

Read-only metadata is not evidence that a listed ICD was actually used.
On the failing VM snapshot, compare a **single launch** with CPU Qt Quick
and strict GDI video output against the original launch. Use a clean test
profile and close other player instances first. In a disposable CMD window:

```bat
set "QT_QUICK_BACKEND=software"
set "QSG_RHI_BACKEND="
set "QSG_RHI_PREFER_SOFTWARE_RENDERER="
terrikon.exe --intf=qt --no-one-instance --no-qt-updates-notif --qt-verbose --qt-compositor=win7 --no-hw-dec --vout=wingdi,none -vvv --file-logging "--logfile=%TEMP%\terrikon-win7-gdi.log" "C:\test\sample.mp4"
```

This bypasses Terrikon's Qt RHI probe/cache, not just the selected vout.
`none` ends VLC's display-module search after `wingdi`: failure to load
GDI must not silently select OpenGL. Check for `wingdi`, a first picture,
visible panels, a clean exit, and no new Application Error 1000. With the
native child, the Qt backend log should be `1` (Software). Absence of a WGL
log alone is not proof that the ICD never loaded.

On a separate debugger run of each case, use `sxe ld:VBoxGL.dll`, then
`g`. If it breaks on load, collect `kb` and `lmvm VBoxGL`. The first load
stack should distinguish the Qt Windows OpenGL path from VLC's `wgl`
module or another caller. If the safe run fails to show video, record
the failure instead of removing `,none`. Record the 3D-off and 3D-on
results independently. Share only relevant log lines and module/function
names; redact user paths and do not post raw dumps.

To check the registry reader independently, cross-build and run
`test/terrikon/win7_vout_registry.c` using the MinGW command in its header.
It creates and removes a temporary, volatile HKCU key with the same
16-byte `REG_MULTI_SZ` as the reported adapter. On Win7 record the
old and fixed `RegGetValueW` status and whether the hidden HWND tests
pass. This test neither changes the machine adapter nor loads its ICD.

Do not persist a graphics override from an ordinary abnormal exit. That
would also catch forced shutdown and unrelated faults, and survive a
driver update without evidence that this particular ICD is still in use.

## Linux package preparation

Pin one source commit and use each distribution's isolated native build root.
Inventory Qt >= 6.8, medialibrary 0.15.x when enabled, and other
dependency versions before attempting native builds. If the default repos
cannot support the branch's minimum ABI, record the exact blockers rather than
repackaging an incompatible host binary.
Build and test upstream sources in each root; use staged DESTDIR install and split
package metadata per distro. Use a distinct Terrikon package/application identity;
inspect executable, desktop file, icon, MIME and cache paths and plugin paths.
Preserve vendor system components. Run package inspection and install/upgrade
from a clean VM snapshot; archive build logs and checksums.

The existing VideoLAN Flatpak and Snap recipes are starting points, not native
packages, and cannot establish RED OS, ALT or Astra support. Port branding and
desktop/application IDs explicitly before producing any distributable universal
package. Do not replace the user's VLC or publish to Flathub/Snap Store.
