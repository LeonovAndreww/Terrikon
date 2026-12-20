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
#include <wchar.h>

static inline bool vout_is_automatic(const char *module)
{
    return !module || !*module ||
        ((module[0] == 'a' || module[0] == 'A') &&
         (module[1] == 'n' || module[1] == 'N') &&
         (module[2] == 'y' || module[2] == 'Y') && !module[3]);
}

static inline bool vout_is_vbox_gl(const wchar_t *name)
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

static inline bool vout_registered_icd_is_vbox(const wchar_t *value, size_t length,
                                              bool multi_string)
{
    size_t name_length = 0;
    while (name_length < length && value[name_length])
        name_length++;
    if (name_length == length)
        return false;
    // Win7 uses a single ICD. Some driver INFs register it as REG_MULTI_SZ.
    // Ambiguous lists are not evidence that VBoxGL backs this output.
    if (multi_string && (name_length + 1 >= length || value[name_length + 1]))
        return false;
    return vout_is_vbox_gl(value);
}

#ifdef _WIN32
#include <windows.h>

#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
static inline bool vout_win7_uses_vbox_gl(HWND hwnd)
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
    if (!hwnd || !VerifyVersionInfoW(&version,
                    VER_MAJORVERSION | VER_MINORVERSION | VER_PRODUCT_TYPE, mask))
        return false;

    // Identify the adapter backing this output window, never an unrelated
    // installed adapter. This is metadata only: no DC, WGL or D3D probes.
    HWND root = GetAncestor(hwnd, GA_ROOT);
    HMONITOR monitor = MonitorFromWindow(root ? root : hwnd, MONITOR_DEFAULTTONULL);
    MONITORINFOEXW info = { .cbSize = sizeof(info) };
    if (!monitor || !GetMonitorInfoW(monitor, (MONITORINFO *)&info))
        return false;

    for (DWORD i = 0; ; ++i)
    {
        DISPLAY_DEVICEW device = { .cb = sizeof(device) };
        if (!EnumDisplayDevicesW(NULL, i, &device, 0))
            return false;
        if (!(device.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) ||
            (device.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER) ||
            wcscmp(device.DeviceName, info.szDevice))
            continue;

        // DeviceKey can be absent. Only query the matching active adapter's
        // machine key; a missing key or unsupported value changes nothing.
        static const wchar_t machine[] = L"\\Registry\\Machine\\";
        if (_wcsnicmp(device.DeviceKey, machine, ARRAY_SIZE(machine) - 1))
            return false;

        const wchar_t *value = L"OpenGLDriverName";
#ifndef _WIN64
        BOOL wow64;
        if (!IsWow64Process(GetCurrentProcess(), &wow64))
            return false;
        if (wow64)
            value = L"OpenGLDriverNameWow";
#endif
        wchar_t icd[MAX_PATH];
        DWORD size = sizeof(icd);
        DWORD type;
        return RegGetValueW(HKEY_LOCAL_MACHINE, device.DeviceKey + ARRAY_SIZE(machine) - 1,
                            value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_RT_REG_MULTI_SZ,
                            &type, icd, &size) == ERROR_SUCCESS
            && vout_registered_icd_is_vbox(icd, size / sizeof(*icd), type == REG_MULTI_SZ);
    }
}
#endif
#endif
#endif
