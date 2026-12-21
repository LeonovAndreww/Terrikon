# Runtime compatibility

Interface preferences list the Terrikon compatibility choices relevant to
this platform. Automatic is the default. An unavailable driver does not
become available when a workaround is turned off. Preferences state the
risk and when the new choice takes effect; CLI options or environment
choices for the same backend take priority.

| Stable ID | Terrikon policy | When reported as applied |
| --- | --- | --- |
| win7-vboxgl-gdi | Skip OpenGL on Win7 for an active, exactly matching VBoxGL ICD. | GDI actually opens and its video conversion is ready. The count belongs to the libvlc instance; all matching outputs must close before this becomes inactive. |
| win7-no-dwm-qt-raster | Prefer Qt software scene graph for Win7 child video without desktop composition. | Qt initializes the software scene graph after making this automatic choice. |
| win7-native-video-child | Embed video in a native child window on Windows 7 when desktop composition is off. | The video host was attached to the interface. This does not imply a particular video output or scene graph backend. |
| mingw-qt-regexp-no-jit | Disable Qt's regex JIT before the Windows MinGW GUI starts. | Terrikon has set the effective Qt startup option; an explicit environment option is never replaced. |
| x11-qt-egl-overlay | Prefer EGL to avoid an opaque Qt overlay on X11 GLX. | An actual XCB Qt OpenGL scene graph initializes with an EGL context after the automatic preference. |
| wine-no-hang-dump | Skip watchdog hang dumps under Wine; DbgHelp could block or crash. | The installed watchdog is configured not to dump. Its log and crash handling are unchanged. |

An empty video output preference delegates the choice to Terrikon.
Explicit `--vout=any` opts out of this policy and requests VLC's usual
candidate search. `--vout=glwin32` likewise continues to request OpenGL.
If either could hit VBoxGL on Win7, the native log warns before opening it.
A manually selected GDI output is not an automatically applied workaround.

On Windows 7, open **Interface → Compatibility → Embedded video without
desktop composition** for the native child mode. The small video inside
the library and overlays over the picture are unavailable in this mode.
Controls stay outside the picture, and the compact player window remains
available. To use a separate video window instead, turn the workaround
off and restart, or start with `--no-qt-win7-child-video`. After turning
desktop composition on, restart to restore normal embedding if the
current interface was created without it.

## Scope of the audit

- `D3D11_CreateDevice` in VLC guards its unforced path on Win7/8 before
  device creation. It is an inherited platform gate, not Terrikon's
  detection of a broken adapter; a forced D3D11 output still goes through
  the driver and ordinary capability checks.
- The two DirectWrite contrib patches come from VLC and protect APIs or
  glyph paths unavailable on Windows 7/8. They are not an app preference.
  The extra Terrikon GDI font-metrics and MinGW native TLS patches fix
  invalid access/lifetime; there is no alternative safe setting to offer.
- Qt RHI probing, choosing WARP/software after capability failures,
  decoder and converter negotiation, and the text renderer's normal
  DirectWrite-to-GDI fallback are inherited capability selection.
  The release profile omits some incompatible plugins at build time;
  a runtime dialog cannot re-enable them.
- The Qt Windows 11 widget style check on earlier Windows is inherited
  UI style validation. Font availability, alpha surfaces and a candidate
  renderer are not proof that a safe backend is actually in use.
- Normal shutdown, crash capture, clipping/UI bug fixes, content-dependent
  FFmpeg retries and certificate verification paths are not optional
  graphics compatibility modes.

When adding a policy, assign a never-reused string ID and reusable config
key in `vlc_terrikon_compat.h`, add its catalogue row, and report actual
application to the existing state. Do not persist an active flag: only the
one-time notice history is persistent.
