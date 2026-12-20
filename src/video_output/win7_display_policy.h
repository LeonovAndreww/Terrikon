/*****************************************************************************
 * Copyright (C) 2026 VLC authors and VideoLAN
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 2.1 of the License, or
 * (at your option) any later version.
 *****************************************************************************/
#ifndef VLC_WIN7_DISPLAY_POLICY_H
#define VLC_WIN7_DISPLAY_POLICY_H

#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>

static inline bool vout_is_automatic(const char *module)
{
    return !module || !*module ||
        ((module[0] == 'a' || module[0] == 'A') &&
         (module[1] == 'n' || module[1] == 'N') &&
         (module[2] == 'y' || module[2] == 'Y') && !module[3]);
}

static inline bool vout_requests_gl(const char *list)
{
    while (list && *list)
    {
        const size_t size = strcspn(list, ",");
        if ((size == 3 && !strncasecmp(list, "any", 3)) ||
            (size == 2 && !strncasecmp(list, "gl", 2)) ||
            (size == 7 && !strncasecmp(list, "glwin32", 7)) ||
            (size == 6 && !strncasecmp(list, "opengl", 6)))
            return true;
        list += size;
        if (*list)
            ++list;
    }
    return false;
}

enum vout_icd_status { VOUT_ICD_UNKNOWN, VOUT_ICD_OTHER, VOUT_ICD_VBOXGL };

static inline bool vout_is_vbox_gl(const wchar_t *name, bool wow64)
{
    // Match only the ICD name (with or without the DLL suffix), not the
    // VirtualBox vendor ID, the display driver name, or a substring.
    const wchar_t *base = name;
    size_t length = 0;
    for (const wchar_t *p = name; *p; ++p)
    {
        if (*p == L'/' || *p == L'\\')
        {
            base = p + 1;
            length = 0;
        }
        else
            length++;
    }
    const wchar_t *expected = length == 6 ? L"vboxgl" : L"vboxgl.dll";
    if (wow64 && length == 10)
        expected = L"vboxgl-x86";
    else if (wow64 && length == 14)
        expected = L"vboxgl-x86.dll";

    if (length != wcslen(expected))
        return false;
    for (size_t i = 0; i < length; ++i)
    {
        wchar_t c = base[i];
        if (c >= L'A' && c <= L'Z')
            c += L'a' - L'A';
        if (c != expected[i])
            return false;
    }
    return true;
}

static inline enum vout_icd_status
vout_classify_registered_icd(const wchar_t *value, size_t length,
                             bool multi_string, bool wow64)
{
    size_t name_length = 0;
    while (name_length < length && value[name_length])
        name_length++;
    if (name_length == 0 || name_length == length)
        return VOUT_ICD_UNKNOWN;
    // Some driver INFs register the name as REG_MULTI_SZ. Ambiguous
    // lists are not evidence that VBoxGL backs this output.
    if (multi_string && (name_length + 1 >= length || value[name_length + 1]))
        return VOUT_ICD_UNKNOWN;
    return vout_is_vbox_gl(value, wow64) ? VOUT_ICD_VBOXGL : VOUT_ICD_OTHER;
}

#ifdef _WIN32
#include <windows.h>

#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
#include <vlc_common.h>

static inline LSTATUS vout_read_icd(HKEY root, const wchar_t *subkey,
                                   const wchar_t *name, wchar_t *value,
                                   DWORD *type, DWORD *bytes)
{
    *type = REG_NONE;
    // Combining RRF_RT_REG_EXPAND_SZ with other accepted types requires
    // RRF_NOEXPAND. Only the basename is matched, so expansion is unnecessary.
    return RegGetValueW(root, subkey, name, RRF_NOEXPAND | RRF_RT_REG_SZ |
                        RRF_RT_REG_EXPAND_SZ | RRF_RT_REG_MULTI_SZ,
                        type, value, bytes);
}

static inline HMONITOR vout_icd_monitor(HWND window, bool visible, bool *single_fallback)
{
    *single_fallback = false;
    HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONULL);
    // A hidden HWND can still have an on-screen rect. If it does not,
    // the only unambiguous fallback is a single-monitor desktop.
    if (!monitor && !visible && GetSystemMetrics(SM_CMONITORS) == 1)
    {
        monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
        *single_fallback = monitor != NULL;
    }
    return monitor;
}

static inline enum vout_icd_status vout_win7_icd(vlc_object_t *obj, HWND hwnd)
{
    OSVERSIONINFOEXW version = {
        .dwOSVersionInfoSize = sizeof(version),
        .dwMajorVersion = 6,
        .dwMinorVersion = 1,
        .wProductType = VER_NT_WORKSTATION,
    };
    DWORDLONG mask = VerSetConditionMask(0, VER_MAJORVERSION, VER_EQUAL);
    mask = VerSetConditionMask(mask, VER_MINORVERSION, VER_EQUAL);
    mask = VerSetConditionMask(mask, VER_PRODUCT_TYPE, VER_EQUAL);
    if (!VerifyVersionInfoW(&version,
                           VER_MAJORVERSION | VER_MINORVERSION | VER_PRODUCT_TYPE, mask))
    {
        const DWORD error = GetLastError();
        msg_Dbg(obj, "Win7 ICD: OS is not Windows 6.1 workstation or version query failed (status=%lu)", error);
        return VOUT_ICD_UNKNOWN;
    }

    // Read metadata for this output, not every installed adapter.
    HWND root = GetAncestor(hwnd, GA_ROOT);
    if (!root)
        root = hwnd;
    const bool visible = IsWindowVisible(root);
    bool single_fallback;
    HMONITOR monitor = vout_icd_monitor(root, visible, &single_fallback);
    msg_Dbg(obj, "Win7 ICD: Windows 6.1 workstation; HWND=%p root=%p visible=%d monitor=%p single-monitor fallback=%d",
            (void *)hwnd, (void *)root, visible, (void *)monitor, single_fallback);
    if (!monitor)
    {
        msg_Dbg(obj, "Win7 ICD: unknown (no monitor for this output window)");
        return VOUT_ICD_UNKNOWN;
    }

    MONITORINFOEXW info = { .cbSize = sizeof(info) };
    if (!GetMonitorInfoW(monitor, (MONITORINFO *)&info))
    {
        const DWORD error = GetLastError();
        msg_Dbg(obj, "Win7 ICD: unknown (GetMonitorInfoW status=%lu)", error);
        return VOUT_ICD_UNKNOWN;
    }

    for (DWORD i = 0; ; ++i)
    {
        DISPLAY_DEVICEW device = { .cb = sizeof(device) };
        if (!EnumDisplayDevicesW(NULL, i, &device, 0))
        {
            msg_Dbg(obj, "Win7 ICD: unknown (no active adapter named %ls)", info.szDevice);
            return VOUT_ICD_UNKNOWN;
        }
        if (!(device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) ||
            (device.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER) ||
            _wcsicmp(device.DeviceName, info.szDevice))
            continue;

        static const wchar_t machine[] = L"\\Registry\\Machine\\";
        msg_Dbg(obj, "Win7 ICD: adapter=%ls DeviceKey=%ls", device.DeviceName, device.DeviceKey);
        if (_wcsnicmp(device.DeviceKey, machine, ARRAY_SIZE(machine) - 1) ||
            !device.DeviceKey[ARRAY_SIZE(machine) - 1])
        {
            msg_Dbg(obj, "Win7 ICD: unknown (adapter has no usable machine registry key)");
            return VOUT_ICD_UNKNOWN;
        }

        BOOL wow64 = FALSE;
#ifndef _WIN64
        if (!IsWow64Process(GetCurrentProcess(), &wow64))
        {
            const DWORD error = GetLastError();
            msg_Dbg(obj, "Win7 ICD: unknown (IsWow64Process status=%lu)", error);
            return VOUT_ICD_UNKNOWN;
        }
#endif
        const wchar_t *value = wow64 ? L"OpenGLDriverNameWow" : L"OpenGLDriverName";
        wchar_t icd[MAX_PATH];
        DWORD size = sizeof(icd), type;
        const LSTATUS status = vout_read_icd(HKEY_LOCAL_MACHINE,
                                device.DeviceKey + ARRAY_SIZE(machine) - 1,
                                value, icd, &type, &size);
        msg_Dbg(obj, "Win7 ICD: RegGetValueW(%ls) status=%ld type=%lu bytes=%lu",
                value, status, type, size);
        if (status != ERROR_SUCCESS || size > sizeof(icd) || size % sizeof(*icd))
            return VOUT_ICD_UNKNOWN;

        return vout_classify_registered_icd(icd, size / sizeof(*icd),
                                            type == REG_MULTI_SZ, wow64);
    }
}
#endif
#endif
#endif
