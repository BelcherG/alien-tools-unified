// Replaces the Windows HID functions with fakes. Include after the Windows headers and before application code.
#pragma once
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>

#include "FakeHid.h"

namespace FakeHid {
inline const FakeHidDevice& Device(HANDLE h) { return g_hidDevices[reinterpret_cast<size_t>(h) - 1]; }
inline HDEVINFO GetClassDevs(const GUID*, PCSTR, HWND, DWORD) { return reinterpret_cast<HDEVINFO>(1); }
inline BOOL Enum(HDEVINFO, PSP_DEVINFO_DATA, const GUID*, DWORD index, PSP_DEVICE_INTERFACE_DATA data) {
    if (index >= g_hidDevices.size()) return FALSE;
    data->Flags = SPINT_ACTIVE;
    data->Reserved = index;
    return TRUE;
}
inline BOOL Detail(HDEVINFO, PSP_DEVICE_INTERFACE_DATA data, PSP_DEVICE_INTERFACE_DETAIL_DATA_A detail, DWORD size, PDWORD needed, PSP_DEVINFO_DATA) {
    const auto& path = g_hidDevices[data->Reserved].path;
    const DWORD total = static_cast<DWORD>(sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A) + path.size());
    if (needed) *needed = total;
    if (!detail || size < total) return FALSE;
    memcpy(detail->DevicePath, path.c_str(), path.size() + 1);
    return TRUE;
}
inline BOOL Destroy(HDEVINFO) { return TRUE; }
inline HANDLE Open(LPCSTR path, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) {
    g_hidOpened.push_back(path);
    g_hidAccess |= access;
    for (size_t i = 0; i < g_hidDevices.size(); ++i)
        if (g_hidDevices[i].path == path) {
            ++g_hidOpenHandles;
            return reinterpret_cast<HANDLE>(i + 1);
        }
    return INVALID_HANDLE_VALUE;
}
inline BOOL Close(HANDLE h) { if (h != INVALID_HANDLE_VALUE) --g_hidOpenHandles; return TRUE; }
inline BOOLEAN Attributes(HANDLE h, PHIDD_ATTRIBUTES a) { a->VendorID = Device(h).vendor; a->ProductID = Device(h).product; return TRUE; }
inline BOOLEAN Preparsed(HANDLE h, PHIDP_PREPARSED_DATA* data) { *data = reinterpret_cast<PHIDP_PREPARSED_DATA>(h); return TRUE; }
inline BOOLEAN FreePreparsed(PHIDP_PREPARSED_DATA) { return TRUE; }
inline NTSTATUS Caps(PHIDP_PREPARSED_DATA data, PHIDP_CAPS caps) {
    const auto& d = Device(data);
    *caps = {};
    caps->Usage = d.usage;
    caps->OutputReportByteLength = d.outputLength;
    caps->FeatureReportByteLength = d.featureLength;
    return HIDP_STATUS_SUCCESS;
}
inline BOOLEAN Text(HANDLE, PVOID buffer, ULONG) { wcscpy_s(static_cast<wchar_t*>(buffer), 5, L"Fake"); return TRUE; }
}

#define SetupDiGetClassDevsA FakeHid::GetClassDevs
#define SetupDiEnumDeviceInterfaces FakeHid::Enum
#define SetupDiGetDeviceInterfaceDetailA FakeHid::Detail
#define SetupDiDestroyDeviceInfoList FakeHid::Destroy
#define CreateFileA FakeHid::Open
#define CloseHandle FakeHid::Close
#define HidD_GetAttributes FakeHid::Attributes
#define HidD_GetPreparsedData FakeHid::Preparsed
#define HidD_FreePreparsedData FakeHid::FreePreparsed
#define HidP_GetCaps FakeHid::Caps
#define HidD_GetManufacturerString FakeHid::Text
#define HidD_GetProductString FakeHid::Text
