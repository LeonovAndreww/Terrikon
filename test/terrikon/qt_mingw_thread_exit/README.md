# Windows Qt thread exit check

Build this directory with GCC MinGW in POSIX thread mode and a static Qt
6.12.1 Windows SDK built for that toolchain. `build.sh QT_PREFIX BUILD_DIR`
accepts extra CMake configure options. For cross-compilation, pass the Windows
toolchain file used to build the SDK.

Run the three executables from the build directory in PowerShell. Keep
`qt_thread_exit_probe.dll` next to `qt_thread_exit_dll.exe`.

```powershell
# Use descending with winpthreads from MinGW-w64 13 or newer.
.\qt_thread_key_order.exe ascending
$env:TERRIKON_TLS_PROBE_ITERATIONS = '1000'
.\qt_thread_exit_exe.exe
.\qt_thread_exit_dll.exe
```

Check the exit code after each command. Each Qt probe requires exactly one
`finished` signal, `destroyed` signal and thread-storage destructor per adopted
thread. The `finished` handler also checks a C++ `thread_local` marker for
premature cleanup of emulated TLS. The default is one iteration.

For an A/B check on an ascending-order runtime, configure a separate build
with `-DPROBE_TERRIKON_TLS_ORDER=OFF`. On a descending-order runtime, the
default build should pass. To exercise the legacy workaround there, build
with `-DCMAKE_CXX_FLAGS=-DTERRIKON_MINGW_TLS_KEY_ORDER_WORKAROUND=1` in a separate
directory. Use matching headers and libraries for each winpthreads version.
