// Changes lighting through the upstream AlienRGB SDK, compiled by reference.
//
// This is the second copy of the SDK in the application; RgbDetection.cpp has one that cannot send. Here the SDK's
// send functions go through LightingFilter, and every other way to write to a device or the registry is removed.
// See docs/lighting-safety-audit.md.

#undef UNICODE
#undef _UNICODE
#define NOACPILIGHTS
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <optional>

#include "LightingController.h"
#include "LightingFilter.h"
#include "Log.h"

namespace FilteredHid {

constexpr ULONGLONG kBusyLimitMs = 2000;
// OpenRGB waits 60 ms after each chassis command, and a second after showing a change. The clock used here moves in
// steps of up to 16 ms, so one step is added: the pause is never shorter than that.
constexpr ULONGLONG kClockStepMs = 16, kChassisGapMs = 60 + kClockStepMs, kChassisShowGapMs = 1000 + kClockStepMs;

// State of the one device being used. Nothing can be sent while no gate is active.
struct Gate {
    LightDevice device;
    std::wstring failure;         // Once set, the device gets no more reports.
    ULONGLONG notBefore = 0;      // Earliest time for the next report.
    ULONGLONG busySince = 0;
    unsigned sent = 0;
    std::wstring lastStatus;      // For the log.
};
thread_local Gate* g_gate = nullptr;

void Fail(const wchar_t* reason) {
    if (g_gate->failure.empty())
        g_gate->failure = reason;
}

std::wstring Hex(std::span<const BYTE> bytes) { // Without the zeros at the end.
    size_t size = bytes.size();
    while (size > 1 && !bytes[size - 1])
        --size;
    std::wstring text;
    for (const BYTE b : bytes.first(size))
        text += std::format(L"{}{:02X}", text.empty() ? L"" : L" ", b);
    return text;
}

BOOLEAN Send(HANDLE file, void* report, ULONG size, LightDevice kind, BOOLEAN(__stdcall* send)(HANDLE, PVOID, ULONG)) {
    if (!g_gate || !g_gate->failure.empty())
        return FALSE;
    const std::span<const BYTE> bytes(static_cast<const BYTE*>(report), size);
    if (g_gate->device != kind || !IsAllowedLightingReport(kind, bytes)) {
        Fail(L"a command was refused by the safety filter.");
        return FALSE;
    }
    for (ULONGLONG now = GetTickCount64(); now < g_gate->notBefore; now = GetTickCount64()) // Sleep can end early.
        Sleep(static_cast<DWORD>(g_gate->notBefore - now));
    const BOOLEAN sent = send(file, report, size);
    Log::Info(std::format(L"{} report{}: {}", DeviceName(kind), sent ? L"" : L" not accepted", Hex(bytes)));
    if (!sent) {
        Fail(L"the controller did not accept a command.");
        return FALSE;
    }
    ++g_gate->sent;
    g_gate->busySince = 0;
    if (kind == LightDevice::Chassis)
        g_gate->notBefore = GetTickCount64() + (bytes[2] == 0x21 && bytes[4] == 3 ? kChassisShowGapMs : kChassisGapMs);
    return TRUE;
}

BOOLEAN SetOutput(HANDLE file, void* report, ULONG size) {
    return Send(file, report, size, LightDevice::Chassis, HidD_SetOutputReport);
}
BOOLEAN SetFeature(HANDLE file, void* report, ULONG size) {
    return Send(file, report, size, LightDevice::Keyboard, HidD_SetFeature);
}

// The SDK passes an uninitialized buffer to both status functions; its first byte must be the report ID.
// It also waits without a limit while the chassis controller is busy. Returning FALSE ends that wait.
BOOLEAN GetInput(HANDLE file, void* report, ULONG size) {
    if (!g_gate || !g_gate->failure.empty() || size < 3)
        return FALSE;
    auto* bytes = static_cast<BYTE*>(report);
    memset(bytes, 0, size);
    if (!HidD_GetInputReport(file, report, size)) {
        Fail(L"the controller did not report its status.");
        return FALSE;
    }
    if (const auto status = Hex({ bytes, size }); status != g_gate->lastStatus) {
        g_gate->lastStatus = status;
        Log::Info(std::format(L"{} status: {}", DeviceName(g_gate->device), status));
    }
    // The reply repeats the last command: 03, then the command byte. Before the first command it can be all zeros;
    // the SDK also continues then. After a command, OpenRGB takes a zero in place of the 03 as a crashed controller.
    constexpr BYTE kBusy = 34; // ALIENRGB_V4_BUSY
    if (g_gate->sent && !bytes[1]) {
        Fail(L"the controller is not responding properly.");
        return FALSE;
    }
    if (bytes[2] != kBusy) {
        g_gate->busySince = 0;
        return TRUE;
    }
    const ULONGLONG now = GetTickCount64();
    if (!g_gate->busySince)
        g_gate->busySince = now;
    if (now - g_gate->busySince < kBusyLimitMs)
        return TRUE;
    Fail(L"the controller stayed busy.");
    return FALSE;
}
BOOLEAN GetFeature(HANDLE file, void* report, ULONG size) {
    if (!g_gate || !g_gate->failure.empty() || !size)
        return FALSE;
    memset(report, 0, size);
    *static_cast<BYTE*>(report) = 0xcc;
    return HidD_GetFeature(file, report, size);
}

// The SDK tries every HID device. Only the two supported ones may be opened.
HANDLE Open(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD disposition, DWORD flags, HANDLE file) {
    std::string lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const auto device : { LightDevice::Keyboard, LightDevice::Chassis })
        if (lower.find(std::format("vid_{:04x}&pid_{:04x}", DeviceId(device).vendor, DeviceId(device).product)) != std::string::npos)
            return CreateFileA(path, access, share, security, disposition, flags, file);
    return INVALID_HANDLE_VALUE;
}

template <typename... Args> BOOLEAN Blocked(Args&&...) { return FALSE; }
template <typename... Args> LSTATUS RegistryBlocked(Args&&...) { return ERROR_ACCESS_DENIED; }

} // namespace FilteredHid

#undef CreateFile
#undef RegCreateKeyEx
#undef RegCreateKey
#undef RegSetValueEx
#undef RegDeleteTree
#undef HidD_SetFeature // Tests define these.
#undef HidD_SetOutputReport
#undef HidD_GetFeature
#undef HidD_GetInputReport
#define CreateFile FilteredHid::Open
#define HidD_SetFeature FilteredHid::SetFeature
#define HidD_SetOutputReport FilteredHid::SetOutput
#define HidD_GetFeature FilteredHid::GetFeature
#define HidD_GetInputReport FilteredHid::GetInput
#define WriteFile FilteredHid::Blocked
#define ReadFile FilteredHid::Blocked
#define DeviceIoControl FilteredHid::Blocked
#define SetCommTimeouts FilteredHid::Blocked
#define RegCreateKeyEx FilteredHid::RegistryBlocked
#define RegCreateKey FilteredHid::RegistryBlocked
#define RegSetValueEx FilteredHid::RegistryBlocked
#define RegDeleteTree FilteredHid::RegistryBlocked

#define AlienRGB_SDK AlienRGB_SDK_Filtered // Keeps this copy apart from the one in RgbDetection.cpp.
#define byte BYTE
#pragma warning(push, 0)
#pragma warning(disable : 4996 4701 4702 4703 4706)
#include "../../AlienRGB-SDK/AlienRGB_SDK/AlienRGB_SDK.cpp"
#pragma warning(pop)

namespace {

class LiveLighting final : public LightingController {
public:
    bool Open() override {
        for (const auto kind : { LightDevice::Keyboard, LightDevice::Chassis }) {
            auto& device = devices_[static_cast<int>(kind)];
            device.emplace();
            device->gate.device = kind;
            const auto id = DeviceId(kind);
            const int version = kind == LightDevice::Keyboard ? AlienRGB_SDK::API_V5 : AlienRGB_SDK::API_V4;
            if (!device->sdk.AlienFXInitialize(id.vendor, id.product) || device->sdk.version != version)
                device.reset();
        }
        if (devices_[0] || devices_[1])
            return true;
        error_ = L"No supported lighting controller could be opened.";
        return false;
    }

    bool Available(LightDevice device) const override {
        const auto& d = devices_[static_cast<int>(device)];
        return d && d->gate.failure.empty();
    }

    bool SetColor(LightDevice device, std::span<const BYTE> lights, LightColor color, std::optional<LightColor> powerButton) override {
        return Use(device, [&](AlienRGB_SDK::Functions& sdk) {
            std::vector<BYTE> ids(lights.begin(), lights.end());
            if (ids.empty())
                return false;
            if (device == LightDevice::Chassis) {
                for (const BYTE id : ids)
                    zoneEffects_.erase(id);
                if (!sdk.Reset() || !SendZoneEffects(sdk))
                    return false;
            } else if (keyboardEffect_) {
                keyboardEffect_ = false;
                if (!sdk.SetGlobalEffects(0, 1, 1, 0, { 0 }, { 0 }))
                    return false;
            }
            return sdk.SetMultiColor(&ids, { AlienRGB_SDK::AlienFX_A_Color, 0, 0, color.r, color.g, color.b })
                && (device != LightDevice::Chassis || SendPowerButton(sdk, powerButton)) && sdk.UpdateColors();
        });
    }

    bool SetEffect(LightDevice device, std::span<const BYTE> lights, const LightEffect& effect, std::optional<LightColor> powerButton) override {
        return Use(device, [&](AlienRGB_SDK::Functions& sdk) {
            if (effect.type == LightEffectType::Solid || !EffectSupported(effect.type, device))
                return false;
            if (device == LightDevice::Chassis) {
                for (const BYTE id : lights)
                    zoneEffects_[id] = effect;
                return !lights.empty() && sdk.Reset() && SendZoneEffects(sdk) && SendPowerButton(sdk, powerButton) && sdk.UpdateColors();
            }
            keyboardEffect_ = true;
            // The upstream application calls this value a delay, so a higher speed is a lower number.
            const BYTE delay = static_cast<BYTE>(11 - std::clamp(effect.speed, 1, 10));
            const BYTE number = KeyboardEffectNumber(effect.type);
            const int colors = EffectColors(effect.type);
            if (!colors) { // The bytes Alienware Command Center sends. SetGlobalEffects cannot set the last one.
                std::vector<AlienRGB_SDK::Afx_icommand> command{ { 2, { number, delay } },
                    { 9, { 1, 0, 0, 0, 0, 0, 0, static_cast<BYTE>(effect.type == LightEffectType::Rainbow ? 5 : 1) } } };
                return sdk.Reset() && sdk.PrepareAndSend(AlienRGB_SDK::COMMV5_setEffect, &command) && sdk.UpdateColors();
            }
            return sdk.SetGlobalEffects(number, 1, static_cast<BYTE>(colors), delay,
                { effect.first.b, effect.first.g, effect.first.r }, { effect.second.b, effect.second.g, effect.second.r });
        });
    }

    bool SetBrightness(LightDevice device, int percent) override {
        return Use(device, [&](AlienRGB_SDK::Functions& sdk) {
            std::vector<AlienRGB_SDK::Afx_light> lights(device == LightDevice::Chassis ? 3 : 0);
            for (size_t i = 0; i < lights.size(); ++i) {
                lights[i].lightid = static_cast<BYTE>(i);
                lights[i].data = 0;
            }
            // Rounded up above, because the SDK rounds down. Its return value only says whether colors must be sent again; failures are recorded by the gate.
            sdk.SetBrightness(static_cast<BYTE>((std::clamp(percent, 0, 100) * 255 + 99) / 100), 255, &lights, false);
            return sdk.UpdateColors();
        });
    }

    std::wstring Error() const override { return error_; }

private:
    struct Device {
        AlienRGB_SDK::Functions sdk; // Closes its handle when destroyed; sends nothing then.
        FilteredHid::Gate gate{};
    };

    static BYTE KeyboardEffectNumber(LightEffectType type) { // From the upstream ProfilesDialog.cpp.
        switch (type) {
        case LightEffectType::Breathing: return 2;
        case LightEffectType::SideWave: return 3;
        case LightEffectType::Pulse: return 8;
        case LightEffectType::Morph: return 9;
        case LightEffectType::Bounce: return 10;
        case LightEffectType::Rainbow: return 3; // Side Wave with the controller's own colors.
        case LightEffectType::Spectrum: return 14;
        default: return 0xff; // Refused by the filter.
        }
    }

    // Starting a change clears the running animation, so the effects of all zones are sent every time.
    // Uses the SDK's sending function directly: its SetAction cuts off the color of every fourth step.
    bool SendZoneEffects(AlienRGB_SDK::Functions& sdk) const {
        for (const auto& [id, effect] : zoneEffects_) {
            std::vector<AlienRGB_SDK::Afx_icommand> zone{ { 6, { id } } };
            if (!sdk.PrepareAndSend(AlienRGB_SDK::COMMV4_colorSel, &zone))
                return false;
            const auto steps = ZoneSteps(id, effect);
            const int duration = 5500 - 500 * std::clamp(effect.speed, 1, 10); // 5 seconds to half a second per step.
            const auto action = static_cast<BYTE>(effect.type == LightEffectType::Pulse ? AlienRGB_SDK::AlienFX_A_Pulse : AlienRGB_SDK::AlienFX_A_Morph);
            const BYTE tempo = effect.type == LightEffectType::Pulse ? 0xfa : 0x0f; // Fades were choppy at 250. OpenRGB uses 15 for its fastest fades.
            for (size_t first = 0; first < steps.size(); first += 3) {
                std::vector<AlienRGB_SDK::Afx_icommand> report;
                for (size_t i = first; i < (std::min)(first + 3, steps.size()); ++i)
                    report.push_back({ static_cast<int>(3 + 8 * (i - first)), { action, static_cast<BYTE>(duration >> 8), static_cast<BYTE>(duration), 0, tempo,
                        steps[i].r, steps[i].g, steps[i].b } });
                if (!sdk.PrepareAndSend(AlienRGB_SDK::COMMV4_colorSet, &report))
                    return false;
            }
        }
        return true;
    }

    static bool SendPowerButton(AlienRGB_SDK::Functions& sdk, const std::optional<LightColor>& color) {
        std::vector<BYTE> ids{ kPowerButtonLight };
        return !color || sdk.SetMultiColor(&ids, { AlienRGB_SDK::AlienFX_A_Color, 0, 0, color->r, color->g, color->b });
    }

    static std::vector<LightColor> ZoneSteps(BYTE id, const LightEffect& effect) {
        switch (effect.type) {
        case LightEffectType::Pulse: return { effect.first };
        case LightEffectType::Breathing: return { effect.first, {} };
        case LightEffectType::Morph: return { effect.first, effect.second };
        default: break;
        }
        std::vector<LightColor> colors{ { 255, 0, 0 }, { 255, 255, 0 }, { 0, 255, 0 }, { 0, 255, 255 }, { 0, 0, 255 }, { 255, 0, 255 } };
        if (effect.type == LightEffectType::Rainbow) // As Spectrum, but each zone starts at another color.
            std::rotate(colors.begin(), colors.begin() + id * 2 % colors.size(), colors.end());
        return colors;
    }

    template <typename Action> bool Use(LightDevice kind, Action action) {
        auto& device = devices_[static_cast<int>(kind)];
        if (!device) {
            error_ = std::format(L"{} lighting: the controller is not available.", DeviceName(kind));
            return false;
        }
        FilteredHid::g_gate = &device->gate;
        const unsigned before = device->gate.sent;
        const bool ok = action(device->sdk) && device->gate.failure.empty() && device->gate.sent > before;
        FilteredHid::g_gate = nullptr;
        if (!ok) {
            if (device->gate.failure.empty())
                device->gate.failure = L"a command failed.";
            error_ = std::format(L"{} lighting: {}", DeviceName(kind), device->gate.failure);
        }
        return ok;
    }

    std::optional<Device> devices_[kLightDeviceCount];
    std::map<BYTE, LightEffect> zoneEffects_; // Running on the chassis, as far as this session knows.
    bool keyboardEffect_ = false;
    std::wstring error_;
};

} // namespace

std::unique_ptr<LightingController> CreateLiveLighting() { return std::make_unique<LiveLighting>(); }
