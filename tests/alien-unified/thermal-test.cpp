// Cooling control against fake firmware. Runs without contacting any hardware.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <set>

#include "FakeFirmware.h"
#include "FirmwareFilter.h"
#include "ThermalFilter.h"
#include "ThermalSession.h"

namespace {

void (*Check)(bool ok, const char* what);
using Status = ThermalState::Status;
constexpr int kListed[] = { 0xa0, 0xa1, 0xa2, 0xa3, 0xa4 }; // By the firmware.
constexpr int kOffered[] = { 0xa0, 0xa2, 0xa4 };

// Commands received by the firmware that are not reads, as mode codes. Anything unexpected becomes -1.
std::vector<int> Changes() {
    std::vector<int> changes;
    for (const auto& call : g_firmware.calls) {
        if (IsReadOnlyFirmwareCall(call.method, call.args))
            continue;
        changes.push_back(call.method == L"Thermal_Control" && (call.args & 0xffff00ff) == 1 ? HIBYTE(LOWORD(call.args)) : -1);
    }
    return changes;
}
using Codes = std::vector<int>;

ThermalState Wait(const ThermalSession& session) {
    ThermalState state;
    for (int i = 0; i < 500; ++i) {
        state = session.State();
        if (state.status != Status::Working)
            break;
        Sleep(10);
    }
    return state;
}
ThermalState Start(ThermalSession& session) {
    session.Start([] { return CreateLiveThermal(); }, nullptr, 0);
    return Wait(session);
}
ThermalState Set(ThermalSession& session, int mode) {
    session.SetMode(mode);
    return Wait(session);
}
bool Has(const std::wstring& text, const wchar_t* part) { return text.find(part) != std::wstring::npos; }

void TestFilter() {
    puts("\n[cooling filter]");
    std::set<std::pair<std::wstring, DWORD>> allowed;
    for (const auto* method : { L"Thermal_Information", L"Thermal_Control", L"GameShiftStatus", L"GetFanSensors", L"GetThermalInfo2",
             L"SetThermalControl2", L"TccControl", L"MemoryOCControl", L"Set24BitsLEDColor", L"LEDBrightness", L"AmdRyzenPlatformOCControl", L"BIOSOCControl", L"" })
        for (DWORD args = 0; args < 0x40000; ++args) // Every operation with every first parameter, and small second ones.
            if (IsAllowedThermalCall(method, args, kListed) && !IsReadOnlyFirmwareCall(method, args))
                allowed.insert({ method, args });
    const std::set<std::pair<std::wstring, DWORD>> expected = { { L"Thermal_Control", 0xa001 },
        { L"Thermal_Control", 0xa201 }, { L"Thermal_Control", 0xa401 } };
    Check(allowed == expected, "beyond the monitoring reads, only Cool, Balanced and Performance pass");
    const int odd[] = { 0x00, 0xab, 0xff, 0x50 };
    Check(!IsAllowedThermalCall(L"Thermal_Control", 0x0001, odd) && !IsAllowedThermalCall(L"Thermal_Control", 0xab01, odd)
        && !IsAllowedThermalCall(L"Thermal_Control", 0x5001, odd) && !IsAllowedThermalCall(L"Thermal_Control", 0xa001, {}),
        "Manual, G-Mode and unknown modes are refused even if the firmware lists them");
    Check(!IsAllowedThermalCall(L"Thermal_Control", 0x323202, kListed) && !IsAllowedThermalCall(L"GameShiftStatus", 0x01, kListed)
        && !IsAllowedThermalCall(L"GameShiftStatus", 0x02, kListed), "fan speed and G-Mode are refused");
}

void TestSession() {
    puts("\n[cooling session with fake firmware]");
    g_firmware.Reset();
    {
        ThermalSession session;
        Check(!session.SetMode(0xa2) && session.State().status == Status::Off && g_firmware.calls.empty(), "off until started, and then commands are ignored");
        auto state = Start(session);
        Check(state.status == Status::Ready && state.modes == Codes(std::begin(kOffered), std::end(kOffered)) && state.mode == 0xa0 && Changes().empty(),
            "starting reads the modes and changes nothing");
        Check(!session.SetMode(0x00) && !session.SetMode(0xab) && !session.SetMode(0xa1) && !session.SetMode(0xa3) && Changes().empty(), "modes that are not offered are not accepted");
        state = Set(session, 0xa0);
        Check(Has(state.message, L"already") && Changes().empty(), "the active mode is not sent again");
        state = Set(session, 0xa2);
        Check(state.status == Status::Ready && state.mode == 0xa2 && Has(state.message, L"Cool is active") && Changes() == Codes{ 0xa2 }, "a mode is sent once and read back");
        Check(Has(session.Stop(false), L"Returned to Balanced") && g_firmware.mode == 0xa0 && Changes() == Codes({ 0xa2, 0xa0 }), "stopping returns to the earlier mode");
        Check(!session.Active() && session.State().status == Status::Off, "and control is off");
    }
    g_firmware.Reset();
    {
        ThermalSession session;
        Start(session);
        Check(session.Stop(false).empty() && Changes().empty(), "stopping without a change sends nothing");
        Start(session);
        Set(session, 0xa4);
        Check(session.Stop(true).empty() && g_firmware.mode == 0xa4 && Changes() == Codes{ 0xa4 }, "keep: the new mode stays");
        Start(session);
        Set(session, 0xa2);
        g_firmware.mode = 0xab; // Another program turned G-Mode on.
        Check(Has(session.Stop(false), L"G-Mode was kept") && g_firmware.mode == 0xab, "a mode chosen elsewhere is not undone");
    }
    g_firmware.Reset();
    {
        ThermalSession session;
        Start(session);
        Set(session, 0xa2);
    }
    Check(g_firmware.mode == 0xa0, "destroying the session also returns to the earlier mode");

    g_firmware.Reset();
    g_firmware.mode = 0;
    {
        ThermalSession session;
        Start(session);
        Set(session, 0xa4);
        Check(Has(session.Stop(false), L"Balanced") && Changes() == Codes({ 0xa4, 0xa0 }), "a computer that was in Manual mode goes to Balanced, not back to Manual");
    }
    g_firmware.Reset();
    g_firmware.mode = 0xa3;
    {
        ThermalSession session;
        Check(Start(session).mode == 0xa3 && Changes().empty(), "a mode that is not offered is still shown");
        Set(session, 0xa4);
        Check(Has(session.Stop(false), L"Balanced") && Changes() == Codes({ 0xa4, 0xa0 }), "and stopping goes to Balanced instead of it");
    }
    g_firmware.Reset();
    {
        ThermalSession session;
        Start(session);
        auto state = Set(session, 0xa4);
        Check(g_firmware.gameShift == 1 && state.mode == 0xa4, "Performance also sets the game shift status, as on the laptop");
        state = Set(session, 0xa2);
        Check(state.mode == 0xa2 && Changes() == Codes({ 0xa4, 0xa2 }), "and another mode can follow it");
        Set(session, 0xa4);
        Check(Has(session.Stop(false), L"Returned to Balanced") && g_firmware.mode == 0xa0, "and stopping in Performance returns to Balanced");
    }
    g_firmware.Reset();
    {
        ThermalSession session;
        Start(session);
        g_firmware.mode = 0xa1; // Another program changes the mode.
        bool seen = false;
        for (int i = 0; i < 60 && !seen; ++i, Sleep(50))
            seen = session.State().mode == 0xa1;
        Check(seen && session.State().status == Status::Ready && Changes().empty(), "a change from outside is noticed without sending anything");
    }

    puts("\n[performance key]");
    g_firmware.Reset();
    {
        ThermalSession session;
        Check(!session.TogglePerformance() && g_firmware.calls.empty(), "without cooling control the key does nothing");
        Start(session);
        Set(session, 0xa2);
        session.TogglePerformance();
        Check(Wait(session).mode == 0xa4, "the key turns Performance on");
        session.TogglePerformance();
        Check(Wait(session).mode == 0xa2, "and returns to the mode from before");
        session.TogglePerformance();
        Check(!session.TogglePerformance() && Wait(session).mode == 0xa4 && Changes() == Codes({ 0xa2, 0xa4, 0xa2, 0xa4 }), "a press during a change is ignored");
        Check(Has(session.Stop(false), L"Returned to Balanced"), "stopping returns to the mode from before control");
    }
    for (const int start : { 0xa4, 0x00 }) {
        g_firmware.Reset();
        g_firmware.mode = start;
        ThermalSession session;
        Start(session);
        if (start != 0xa4) { session.TogglePerformance(); Wait(session); }
        session.TogglePerformance();
        Check(Wait(session).mode == 0xa0, "if Performance was on from the start, or Manual before it, the key goes to Balanced");
        session.Stop(true);
    }

    puts("\n[battery]");
    for (const int start : { 0xa0, 0xa4, 0x00 }) {
        g_firmware.Reset();
        g_firmware.mode = start;
        ThermalSession session;
        session.FollowPower(true);
        Check(g_firmware.calls.empty(), "without cooling control, unplugging does nothing");
        Start(session);
        session.FollowPower(false);
        Check(Wait(session).mode == start && Changes().empty(), "plugged in from the start: nothing is sent");
        session.FollowPower(true);
        Check(Wait(session).mode == 0xa2, "unplugged: Cool");
        session.FollowPower(true);
        session.FollowPower(false);
        const int back = start ? start : 0xa0;
        Check(Wait(session).mode == back && Changes() == Codes({ 0xa2, back }), "plugged in: the earlier mode again, each sent once");
        session.Stop(true);
    }
    g_firmware.Reset();
    {
        ThermalSession session;
        Start(session);
        session.FollowPower(true);
        Wait(session);
        session.TogglePerformance();
        Wait(session);
        session.FollowPower(false);
        Check(Wait(session).mode == 0xa4 && Changes() == Codes({ 0xa2, 0xa4 }), "a mode chosen on battery is kept");
        session.TogglePerformance();
        Check(Wait(session).mode == 0xa0, "and the key then returns to the mode from before unplugging");
        Set(session, 0xa2);
        session.FollowPower(true);
        session.FollowPower(false);
        Check(Wait(session).mode == 0xa2 && Changes() == Codes({ 0xa2, 0xa4, 0xa0, 0xa2 }), "Cool stays Cool if it was chosen before unplugging");
        session.FollowPower(true);
        session.Stop(false);
        Check(g_firmware.mode == 0xa0, "stopping on battery returns to the mode from before control");
    }

    puts("\n[cooling failures]");
    g_firmware.Reset();
    g_firmware.ignoreModes = true;
    {
        ThermalSession session;
        Start(session);
        const auto state = Set(session, 0xa2);
        Check(state.mode == 0xa0 && Has(state.message, L"did not switch to Cool. It reports Balanced") && Changes() == Codes{ 0xa2 }, "an ignored command is reported and not repeated");
        session.Stop(false);
        Check(Changes() == Codes{ 0xa2 }, "nothing to undo after it");
    }
    g_firmware.Reset();
    {
        ThermalSession session;
        Start(session);
        g_firmware.failModeReadsAfter = 0;
        auto state = Set(session, 0xa2);
        Check(Has(state.message, L"Nothing was sent") && Changes().empty() && !state.mode, "if the mode cannot be read, nothing is sent");
        g_firmware.failModeReadsAfter = 1; // Works before the command, fails after it.
        state = Set(session, 0xa2);
        Check(Has(state.message, L"could not be read") && Changes() == Codes{ 0xa2 }, "an unreadable result is reported");
        Check(Has(session.Stop(false), L"Could not return") && Changes() == Codes{ 0xa2 }, "a failed return is reported");
    }
    g_firmware.Reset();
    g_firmware.failModeReadsAfter = 0;
    {
        ThermalSession session;
        Check(Start(session).status == Status::Failed && !session.SetMode(0xa2) && Changes().empty(), "without a readable mode, control does not start");
    }
    g_firmware.Reset();
    {
        ThermalSession session;
        Start(session);
        g_firmware.callResult = WBEM_E_FAILED;
        Set(session, 0xa2);
        Check(Changes().empty(), "a WMI failure sends no change");
    }
    for (const auto setup : { +[] { g_firmware.callResult = WBEM_E_ACCESS_DENIED; }, +[] { g_firmware.classExists = false; }, +[] { g_firmware.connects = false; } }) {
        g_firmware.Reset();
        setup();
        ThermalSession session;
        const auto state = Start(session);
        Check(state.status == Status::Failed && !state.message.empty() && Changes().empty(), "no access or no interface: control does not start");
    }
    g_firmware.Reset();

    puts("\n[simulated cooling]");
    for (const auto& [scenario, start, mode] : { std::tuple{ ThermalSimulation::Normal, Status::Ready, 0xa4 }, { ThermalSimulation::CommandsIgnored, Status::Ready, 0xa0 }, { ThermalSimulation::AccessDenied, Status::Failed, 0xa0 }, { ThermalSimulation::Unsupported, Status::Failed, 0xa0 } }) {
        ThermalSession session;
        session.Start([scenario] { return CreateSimulatedThermal(scenario); }, nullptr, 0);
        const bool started = Wait(session).status == start;
        Set(session, 0xa4);
        Check(started && g_simulatedThermalMode == mode && g_firmware.calls.empty(), "simulated scenario behaves as expected");
        session.Stop(false);
        Check(g_simulatedThermalMode == 0xa0, "and is restored");
    }
}

} // namespace

void RunThermalTests(void (*check)(bool ok, const char* what)) {
    Check = check;
    TestFilter();
    TestSession();
}
