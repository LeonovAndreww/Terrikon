/* Run on Windows (or Wine) to test the production reader with real WinAPI.
 * From the source root, with MinGW:
 *   gcc -D_WIN32_WINNT=0x0601 -Iinclude -Isrc \
 *       test/terrikon/win7_vout_registry.c -ladvapi32 -luser32 -o icd-test.exe
 * The test uses an isolated, volatile HKCU key and removes it on exit.
 */
#include <stdio.h>

#include "video_output/win7_display_policy.h"

static unsigned failures;

static void check(bool result, const char *label)
{
    if (!result)
    {
        fprintf(stderr, "FAIL: %s\n", label);
        ++failures;
    }
}

static void test_registry(HKEY key)
{
    const wchar_t name[] = L"OpenGLDriverName";
    const wchar_t multi[] = L"VBoxGL\0";
    LSTATUS status = RegSetValueExW(key, name, 0, REG_MULTI_SZ,
                                    (const BYTE *)multi, sizeof(multi));
    check(status == ERROR_SUCCESS, "write exact one-entry REG_MULTI_SZ");

    wchar_t data[MAX_PATH];
    DWORD type = REG_NONE, bytes = sizeof(data);
    const LSTATUS old_status = RegGetValueW(key, NULL, name,
        RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_RT_REG_MULTI_SZ,
        &type, data, &bytes);
    printf("Previous flags: status=%ld type=%lu bytes=%lu\n",
           old_status, type, bytes);

    bytes = sizeof(data);
    status = vout_read_icd(key, NULL, name, data, &type, &bytes);
    printf("Fixed flags: status=%ld type=%lu bytes=%lu\n", status, type, bytes);
    check(status == ERROR_SUCCESS && type == REG_MULTI_SZ && bytes == 16 &&
          vout_classify_registered_icd(data, bytes / sizeof(*data), true, false)
              == VOUT_ICD_VBOXGL, "read exact VBoxGL REG_MULTI_SZ (16 bytes)");

    const wchar_t expandable[] = L"%SystemRoot%\\System32\\VBOXGL.dll";
    check(RegSetValueExW(key, name, 0, REG_EXPAND_SZ, (const BYTE *)expandable,
                         sizeof(expandable)) == ERROR_SUCCESS, "write REG_EXPAND_SZ");
    bytes = sizeof(data);
    status = vout_read_icd(key, NULL, name, data, &type, &bytes);
    check(status == ERROR_SUCCESS && type == REG_EXPAND_SZ &&
          bytes == sizeof(expandable) && !wcscmp(data, expandable) &&
          vout_classify_registered_icd(data, bytes / sizeof(*data), false, false)
              == VOUT_ICD_VBOXGL, "read literal expandable path without expansion");

    const wchar_t ambiguous[] = L"VBoxGL\0Other\0";
    check(RegSetValueExW(key, name, 0, REG_MULTI_SZ, (const BYTE *)ambiguous,
                         sizeof(ambiguous)) == ERROR_SUCCESS, "write two ICD names");
    bytes = sizeof(data);
    status = vout_read_icd(key, NULL, name, data, &type, &bytes);
    check(status == ERROR_SUCCESS && type == REG_MULTI_SZ &&
          vout_classify_registered_icd(data, bytes / sizeof(*data), true, false)
              == VOUT_ICD_UNKNOWN, "ambiguous list is unknown");
    bytes = sizeof(data);
    status = vout_read_icd(key, NULL, L"Absent", data, &type, &bytes);
    check(status == ERROR_FILE_NOT_FOUND, "missing value is not a match");
}

static void test_hidden_window(void)
{
    const POINT origin = { 0, 0 };
    const HMONITOR primary = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO info = { .cbSize = sizeof(info) };
    if (!primary || !GetMonitorInfoW(primary, &info))
    {
        puts("SKIP: no desktop monitor for hidden window test");
        return;
    }
    const HWND window = CreateWindowExW(0, L"STATIC", L"Terrikon ICD fixture",
        WS_POPUP, info.rcMonitor.left + 4, info.rcMonitor.top + 4, 48, 48,
        NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!window)
    {
        printf("SKIP: CreateWindowExW failed: %lu\n", GetLastError());
        return;
    }

    check(!IsWindowVisible(window), "test window remains hidden");
    bool fallback;
    check(vout_icd_monitor(window, false, &fallback) == primary && !fallback,
          "a hidden on-screen HWND has a monitor before ShowWindow");
    const int x = GetSystemMetrics(SM_XVIRTUALSCREEN) - 100;
    const int y = GetSystemMetrics(SM_YVIRTUALSCREEN) - 100;
    check(SetWindowPos(window, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER |
                                                  SWP_NOACTIVATE),
          "move the hidden window outside the virtual desktop");
    check(!MonitorFromWindow(window, MONITOR_DEFAULTTONULL),
          "an off-screen HWND has no intersecting monitor");
    const int count = GetSystemMetrics(SM_CMONITORS);
    const HMONITOR result = vout_icd_monitor(window, false, &fallback);
    check(count == 1 ? (result == primary && fallback) : (!result && !fallback),
          "off-screen hidden HWND falls back only on a single-monitor desktop");
    DestroyWindow(window);
    printf("Hidden window test: %d monitor(s)\n", count);
}

int main(int argc, char **argv)
{
    wchar_t path[96];
    if (swprintf(path, ARRAY_SIZE(path), L"Software\\TerrikonICDTest-%lu-%lu",
                 GetCurrentProcessId(), GetTickCount()) < 0)
        return 1;

    HKEY key;
    DWORD disposition;
    const LSTATUS status = RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, NULL,
        REG_OPTION_VOLATILE, KEY_QUERY_VALUE | KEY_SET_VALUE, NULL, &key, &disposition);
    if (status != ERROR_SUCCESS)
    {
        fprintf(stderr, "RegCreateKeyExW: %ld\n", status);
        return 1;
    }
    if (disposition != REG_CREATED_NEW_KEY)
    {
        RegCloseKey(key);
        fputs("Refusing to touch an existing test key\n", stderr);
        return 1;
    }

    test_registry(key);
    RegCloseKey(key);
    check(RegDeleteKeyW(HKEY_CURRENT_USER, path) == ERROR_SUCCESS, "remove volatile fixture key");
    if (argc <= 1 || strcmp(argv[1], "--registry-only"))
        test_hidden_window();

    if (!failures)
        puts("Real WinAPI registry fixture passed");
    return failures ? 1 : 0;
}
