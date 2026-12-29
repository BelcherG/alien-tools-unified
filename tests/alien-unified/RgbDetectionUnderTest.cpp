// The application's detection code, including the real SDK, with fake USB devices.
#undef UNICODE
#undef _UNICODE
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>

#include "FakeHid.h"

std::vector<FakeHidDevice> g_hidDevices;
std::vector<std::string> g_hidOpened;
unsigned long g_hidAccess = 0;
int g_hidOpenHandles = 0;

namespace FakeHid {
const FakeHidDevice& Device(HANDLE h) { return g_hidDevices[reinterpret_cast<size_t>(h) - 1]; }
HDEVINFO GetClassDevs(const GUID*, PCSTR, HWND, DWORD) { return reinterpret_cast<HDEVINFO>(1); }
BOOL Enum(HDEVINFO, PSP_DEVINFO_DATA, const GUID*, DWORD index, PSP_DEVICE_INTERFACE_DATA data) {
    if (index >= g_hidDevices.size()) return FALSE;
    data->Flags = SPINT_ACTIVE;
    data->Reserved = index;
    return TRUE;
}
BOOL Detail(HDEVINFO, PSP_DEVICE_INTERFACE_DATA data, PSP_DEVICE_INTERFACE_DETAIL_DATA_A detail, DWORD size, PDWORD needed, PSP_DEVINFO_DATA) {
    const auto& path = g_hidDevices[data->Reserved].path;
    const DWORD total = static_cast<DWORD>(sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A) + path.size());
    if (needed) *needed = total;
    if (!detail || size < total) return FALSE;
    memcpy(detail->DevicePath, path.c_str(), path.size() + 1);
    return TRUE;
}
BOOL Destroy(HDEVINFO) { return TRUE; }
HANDLE Open(LPCSTR path, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE) {
    g_hidOpened.push_back(path);
    g_hidAccess |= access;
    for (size_t i = 0; i < g_hidDevices.size(); ++i)
        if (g_hidDevices[i].path == path) {
            ++g_hidOpenHandles;
            return reinterpret_cast<HANDLE>(i + 1);
        }
    return INVALID_HANDLE_VALUE;
}
BOOL Close(HANDLE) { --g_hidOpenHandles; return TRUE; }
BOOLEAN Attributes(HANDLE h, PHIDD_ATTRIBUTES a) { a->VendorID = Device(h).vendor; a->ProductID = Device(h).product; return TRUE; }
BOOLEAN Preparsed(HANDLE h, PHIDP_PREPARSED_DATA* data) { *data = reinterpret_cast<PHIDP_PREPARSED_DATA>(h); return TRUE; }
BOOLEAN FreePreparsed(PHIDP_PREPARSED_DATA) { return TRUE; }
NTSTATUS Caps(PHIDP_PREPARSED_DATA data, PHIDP_CAPS caps) {
    const auto& d = Device(data);
    *caps = {};
    caps->Usage = d.usage;
    caps->OutputReportByteLength = d.outputLength;
    caps->FeatureReportByteLength = d.featureLength;
    return HIDP_STATUS_SUCCESS;
}
BOOLEAN Text(HANDLE, PVOID buffer, ULONG) { wcscpy_s(static_cast<wchar_t*>(buffer), 5, L"Fake"); return TRUE; }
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
#include "../../alien-unified/src/RgbDetection.cpp"

bool TryHidWrites() {
    bool claimed = false;
    for (WORD vendor : { WORD(0x187c), WORD(0x0d62) }) {
        AlienRGB_SDK::Functions device;
        if (!device.AlienFXInitialize(vendor, 0)) return true; // The fake devices must be found for this test to mean anything.
        claimed |= device.Reset();
        // The one function that sends. UpdateColors is not checked: it reports success when there is nothing to send.
        claimed |= device.PrepareAndSend(vendor == 0x187c ? AlienRGB_SDK::COMMV4_control : AlienRGB_SDK::COMMV5_update);
    }
    return claimed;
}
