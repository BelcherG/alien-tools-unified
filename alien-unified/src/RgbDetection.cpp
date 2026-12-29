// Lighting controller detection with the upstream AlienRGB SDK, compiled by reference.
//
// The SDK has detection and color control in one class. Here every function that could send a report to a device
// or change the registry is replaced before the SDK is compiled, so this copy can only detect.

#undef UNICODE
#undef _UNICODE
#define NOACPILIGHTS // Leaves out ACPI lighting, which has setters only.
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>

#include <cctype>

#include "RgbDetection.h"

namespace ReadOnlyHid {
template <typename... Args> BOOLEAN Blocked(Args&&...) { return FALSE; }
template <typename... Args> LSTATUS RegistryBlocked(Args&&...) { return ERROR_ACCESS_DENIED; }

// The SDK asks for read and write access. Identification needs neither.
inline HANDLE Open(LPCSTR path, DWORD, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD disposition, DWORD flags, HANDLE file) {
    return CreateFileA(path, 0, share, security, disposition, flags, file);
}
}

#undef CreateFile
#undef RegCreateKeyEx
#undef RegCreateKey
#undef RegSetValueEx
#undef RegDeleteTree
#define CreateFile ReadOnlyHid::Open
#define WriteFile ReadOnlyHid::Blocked
#define ReadFile ReadOnlyHid::Blocked
#define DeviceIoControl ReadOnlyHid::Blocked
#define SetCommTimeouts ReadOnlyHid::Blocked
#define HidD_SetFeature ReadOnlyHid::Blocked
#define HidD_SetOutputReport ReadOnlyHid::Blocked
#define HidD_GetFeature ReadOnlyHid::Blocked
#define HidD_GetInputReport ReadOnlyHid::Blocked
#define RegCreateKeyEx ReadOnlyHid::RegistryBlocked
#define RegCreateKey ReadOnlyHid::RegistryBlocked
#define RegSetValueEx ReadOnlyHid::RegistryBlocked
#define RegDeleteTree ReadOnlyHid::RegistryBlocked

#define byte BYTE // As in the AlienFan SDK header; std::byte would clash under C++17 and later.
#pragma warning(push, 0)
#pragma warning(disable : 4996 4701 4702 4703 4706)
#include "../../AlienRGB-SDK/AlienRGB_SDK/AlienRGB_SDK.cpp"
#pragma warning(pop)

namespace {

// Only these vendors' devices are opened; the SDK's own scan opens every HID device.
struct Vendor {
    const char* pathPart;
    WORD id;
};
constexpr Vendor kVendors[] = { { "vid_187c", 0x187c }, { "vid_0d62", 0x0d62 } };

std::string InterfacePath(HDEVINFO devices, SP_DEVICE_INTERFACE_DATA& data) {
    DWORD size = 0;
    SetupDiGetDeviceInterfaceDetailA(devices, &data, nullptr, 0, &size, nullptr);
    if (size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A))
        return {};
    std::vector<BYTE> buffer(size);
    auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_A*>(buffer.data());
    detail->cbSize = sizeof(*detail);
    if (!SetupDiGetDeviceInterfaceDetailA(devices, &data, detail, size, nullptr, nullptr))
        return {};
    std::string path = detail->DevicePath;
    for (char& c : path)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return path;
}

const wchar_t* ControllerName(WORD vendor, WORD product) {
    if (vendor == 0x187c && product == 0x0551) return L"Chassis lighting";
    if (vendor == 0x0d62 && product == 0xd2b0) return L"Keyboard lighting";
    return L"Lighting controller";
}

} // namespace

std::vector<RgbController> DetectRgbControllers() {
    std::vector<RgbController> found;
    const HDEVINFO devices = SetupDiGetClassDevsA(&GUID_DEVINTERFACE_HID, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (devices == INVALID_HANDLE_VALUE)
        return found;
    SP_DEVICE_INTERFACE_DATA data{ sizeof(data) };
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(devices, nullptr, &GUID_DEVINTERFACE_HID, i, &data); ++i) {
        const std::string path = InterfacePath(devices, data);
        for (const auto& vendor : kVendors) {
            if (path.find(vendor.pathPart) == std::string::npos)
                continue;
            AlienRGB_SDK::Functions device; // Closes its handle when it goes out of scope.
            if (device.AlienFXProbeDevice(devices, &data, vendor.id))
                found.push_back({ device.vid, device.pid, device.version, ControllerName(device.vid, device.pid),
                    std::wstring(device.description.begin(), device.description.end()) });
        }
    }
    SetupDiDestroyDeviceInfoList(devices);
    return found;
}
