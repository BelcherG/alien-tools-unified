// The application's lighting code, including the real SDK, with fake USB devices and simulated time.
#undef UNICODE
#undef _UNICODE
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>

#include "FakeHidApi.h"

FakeHidWrites g_hidWrites;

namespace FakeHid {
BOOLEAN Write(HANDLE h, void* data, ULONG size, bool feature) {
    if (g_hidWrites.failAfter >= 0 && static_cast<int>(g_hidWrites.sent.size()) >= g_hidWrites.failAfter) return FALSE;
    const auto* bytes = static_cast<const BYTE*>(data);
    g_hidWrites.sent.push_back({ Device(h).vendor, feature, g_hidWrites.clock, { bytes, bytes + size } });
    return TRUE;
}
BOOLEAN __stdcall SetOutput(HANDLE h, PVOID data, ULONG size) { return Write(h, data, size, false); }
BOOLEAN __stdcall SetFeature(HANDLE h, PVOID data, ULONG size) { return Write(h, data, size, true); }
BOOLEAN GetInput(HANDLE, PVOID data, ULONG) {
    auto* bytes = static_cast<BYTE*>(data);
    if (g_hidWrites.statusFails || bytes[0]) return FALSE; // As Windows does for an unknown report ID.
    if (g_hidWrites.silent) return TRUE;
    const bool busy = g_hidWrites.busyReads > 0;
    if (busy) --g_hidWrites.busyReads;
    if (busy || g_hidWrites.status >= 0) {
        bytes[1] = 3;
        bytes[2] = busy ? BYTE(34) : static_cast<BYTE>(g_hidWrites.status);
    } else {
        for (const auto& report : g_hidWrites.sent)
            if (!report.feature) { bytes[1] = report.bytes[1]; bytes[2] = report.bytes[2]; }
    }
    return TRUE;
}
BOOLEAN GetFeature(HANDLE, PVOID data, ULONG) { return static_cast<BYTE*>(data)[0] == 0xcc; }
void Wait(DWORD ms) { g_hidWrites.clock += ms; }
ULONGLONG Clock() { return g_hidWrites.clock; }
}

#define HidD_SetOutputReport FakeHid::SetOutput
#define HidD_SetFeature FakeHid::SetFeature
#define HidD_GetInputReport FakeHid::GetInput
#define HidD_GetFeature FakeHid::GetFeature
#define Sleep FakeHid::Wait
#define GetTickCount64 FakeHid::Clock
#include "../../alien-unified/src/LiveLighting.cpp"

bool TryForbiddenLighting() {
    using namespace AlienRGB_SDK;
    bool claimed = false;
    const Afx_action red{ AlienFX_A_Color, 0, 0, 255, 0, 0 }, power{ AlienFX_A_Power, 3, 0x64, 255, 0, 0 }, pulse{ AlienFX_A_Pulse, 5, 5, 0, 255, 0 };
    const auto run = [&](LightDevice kind, auto action) {
        Functions sdk;
        if (!sdk.AlienFXInitialize(DeviceId(kind).vendor, DeviceId(kind).product)) { claimed = true; return; }
        FilteredHid::Gate gate{ kind };
        FilteredHid::g_gate = &gate;
        action(sdk);
        FilteredHid::g_gate = nullptr;
        claimed |= gate.failure.empty(); // Each of these must be stopped.
    };
    run(LightDevice::Chassis, [&](Functions& sdk) { std::vector<Afx_lightblock> lights{ { 0, { red } }, { 1, { red } } }; sdk.SaveLightsState(&lights); });
    run(LightDevice::Chassis, [&](Functions& sdk) { std::vector<Afx_lightblock> lights{ { 0, { red } } }; sdk.SetMultiAction(&lights, true); });
    run(LightDevice::Chassis, [&](Functions& sdk) { Afx_lightblock light{ 4, { power, power } }; sdk.SetPowerAction(&light); });
    run(LightDevice::Chassis, [&](Functions& sdk) { Afx_lightblock light{ 4, { power, power } }; sdk.SetAction(&light); });
    run(LightDevice::Chassis, [&](Functions& sdk) { sdk.SetColor(5, red); });
    run(LightDevice::Chassis, [&](Functions& sdk) { Afx_lightblock light{ 0, { pulse, red } }; sdk.SetAction(&light); });
    run(LightDevice::Keyboard, [&](Functions& sdk) { sdk.SetGlobalEffects(5, 1, 1, 5, 0xff0000, 0xff00); });
    run(LightDevice::Keyboard, [&](Functions& sdk) { sdk.SetGlobalEffects(3, 1, 1, 200, 0, 0); });
    run(LightDevice::Keyboard, [&](Functions& sdk) { sdk.SetColor(200, red); });
    // Without an active gate nothing is sent at all.
    Functions sdk;
    claimed |= !sdk.AlienFXInitialize(0x187c, 0x0551) || sdk.PrepareAndSend(COMMV4_control);
    return claimed;
}
