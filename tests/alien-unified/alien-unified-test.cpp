// Safety and behavior tests for monitoring. Runs without contacting any hardware.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <set>

#include "FakeFirmware.h"
#include "FakeHid.h"
#include "HardwareReader.h"
#include "Monitor.h"
#include "PowerReader.h"
#include "PowerRecord.h"
#include "FirmwareFilter.h"
#include "Report.h"
#include "RgbDetection.h"
#include "SystemIdentity.h"

#pragma warning(push)
#pragma warning(disable : 4201)
#include "alienfan-SDK.h"
#pragma warning(pop)

void RunThermalTests(void (*check)(bool ok, const char* what));
void RunStartupTests(void (*check)(bool ok, const char* what));

namespace {

int g_failures = 0; // Failed checks.
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    g_failures += !ok;
}
bool Has(const wstring& text, const wchar_t* part) { return text.find(part) != wstring::npos; }

bool OnlyReads() {
    return all_of(g_firmware.calls.begin(), g_firmware.calls.end(),
        [](const auto& call) { return IsReadOnlyFirmwareCall(call.method, call.args); });
}

const vector<FakeHidDevice> kDevices = {
    { "\\\\?\\hid#vid_046d&pid_c539#mouse", 0x046d, 0xc539, 2, 0, 0 },       // Unrelated: must not be opened.
    { "\\\\?\\HID#VID_187C&PID_0551#chassis", 0x187c, 0x0551, 1, 34, 0 },
    { "\\\\?\\hid#vid_0d62&pid_d2b0&mi_00#keys", 0x0d62, 0xd2b0, 6, 2, 0 },   // Normal keyboard interface.
    { "\\\\?\\hid#vid_0d62&pid_d2b0&mi_01#lights", 0x0d62, 0xd2b0, 0xcc, 0, 64 },
};

HardwareSnapshot ConnectAndPoll(bool* polled = nullptr) {
    HardwareSnapshot s;
    const auto reader = CreateLiveReader();
    reader->Connect(s);
    const bool result = s.status == MonitorStatus::Monitoring && reader->Poll(s);
    if (polled)
        *polled = result;
    return s;
}

void TestAllowList() {
    puts("\n[read-only list]");
    const wchar_t* methods[] = { L"Thermal_Information", L"Thermal_Control", L"GameShiftStatus", L"GetFanSensors", L"GetThermalInfo2",
        L"SetThermalControl2", L"TccControl", L"MemoryOCControl", L"Set24BitsLEDColor", L"LEDBrightness", L"SystemInformation", L"" };
    set<pair<wstring, int>> allowed;
    bool extraRefused = true;
    for (const auto* method : methods)
        for (int operation = 0; operation < 256; ++operation) {
            if (IsReadOnlyFirmwareCall(method, operation | 0x0100))
                allowed.insert({ method, operation });
            extraRefused &= !IsReadOnlyFirmwareCall(method, operation | 0x010100) && !IsReadOnlyFirmwareCall(method, operation | 0x01000100);
        }
    const set<pair<wstring, int>> expected = { { L"Thermal_Information", 2 }, { L"Thermal_Information", 3 }, { L"Thermal_Information", 4 },
        { L"Thermal_Information", 5 }, { L"Thermal_Information", 9 }, { L"Thermal_Information", 11 }, { L"GetFanSensors", 2 } };
    Check(allowed == expected, "exactly seven of 3,072 method and operation pairs are allowed");
    Check(extraRefused, "calls with extra parameters are refused");
}

void TestSettersBlocked() {
    puts("\n[SDK setters against the filter]");
    g_firmware.Reset();
    {
        AlienFan_SDK::Control control;
        auto* guard = new FirmwareFilter(control.m_WbemServices, IsReadOnlyFirmwareCall);
        control.m_WbemServices = guard;
        Check(control.Probe(false), "the SDK finds the fake firmware through the filter");
        control.isGmode = control.isTcc = control.isXMP = true;
        control.maxTCC = 100;
        control.maxOffset = 100;
        const size_t before = g_firmware.calls.size();
        const auto refusedBefore = guard->Stats().refused;
        const int results[] = { control.SetPower(0xa1), control.Unlock(), control.SetFanBoost(0, 50), control.SetFanBoost(1, 100),
            control.SetGMode(true), control.SetGMode(false), control.SetTCC(90), control.SetXMP(1) };
        Check(all_of(begin(results), end(results), [](int r) { return r < 0; }), "all eight setter calls fail");
        Check(g_firmware.calls.size() == before, "none of them reaches the firmware");
        Check(guard->Stats().refused == refusedBefore + 9, "every refused call is counted");
        AlienFan_SDK::Lights lights(&control);
        lights.SetColor(1, 255, 0, 0);
        lights.SetBrightness(5);
        Check(g_firmware.calls.size() == before, "ACPI lighting setters do not reach the firmware");
        IUnknown* other = nullptr;
        Check(guard->QueryInterface(__uuidof(IWbemRefresher), reinterpret_cast<void**>(&other)) == E_NOINTERFACE && !other,
            "the filter offers no way around itself");
        Check(guard->PutInstance(nullptr, 0, nullptr, nullptr) < 0 && guard->ExecQuery(nullptr, nullptr, 0, nullptr, nullptr) < 0
            && g_firmware.calls.size() == before, "other WMI operations are refused");
    }
}

void TestLiveReader() {
    puts("\n[reader with fake firmware]");
    g_hidDevices = kDevices;
    g_firmware.Reset();
    bool polled = false;
    auto s = ConnectAndPoll(&polled);
    Check(s.status == MonitorStatus::Monitoring && polled, "connects and polls");
    Check(s.temperatures.size() == 2 && s.temperatures[0].celsius == 61 && s.temperatures[1].celsius == 52, "temperatures are read");
    Check(s.fans.size() == 4 && s.fans[2].name == L"CPU fan 2" && s.fans[2].rpm == 0 && s.fans[3].name == L"GPU fan 2" && s.fans[0].name == L"CPU fan" && s.fans[0].rpm == 2300 && s.fans[1].name == L"GPU fan" && s.fans[1].rpm == 2100,
        "fan speeds are read and named");
    Check(s.fans[0].maxRpm == 5300 && s.fans[1].maxRpm == 5100 && !s.fans[2].maxRpm && Has(BuildReport(s), L"maximum stated by the firmware: 5300 RPM") && Has(BuildReport(s), L"maximum stated by the firmware: --"),
        "stated maximum fan speeds are read, and unknown if the firmware gives none");
    s.fans[0].highestRpm = 4700;
    Check(FanSpeedText(s.fans[0]) == L"2300 RPM (highest 4700)" && FanSpeedText(s.fans[2]) == L"0 RPM", "the highest measured speed is shown once there is one");
    Check(count_if(g_firmware.calls.begin(), g_firmware.calls.end(), [](const auto& c) { return c.method == L"Thermal_Information" && (c.args & 0xff) == 9; }) == 4,
        "each maximum is read once");
    Check(s.thermalMode == 0xa0 && s.thermalModes == vector<int>({ 0, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4 }), "thermal modes are read");
    Check(OnlyReads(), "the firmware receives read operations only");
    Check(s.firmware.allowed == g_firmware.calls.size(), "every call is counted");
    puts("     calls received by the firmware:");
    for (const auto& call : g_firmware.calls)
        printf("       %ls 0x%06lX\n", call.method.c_str(), call.args);
    for (const auto& call : s.firmware.refusedCalls)
        printf("     refused by the filter: %ls\n", call.c_str());
    Check(g_firmware.liveObjects <= 4, "WMI objects are released");
    printf("     objects the SDK never releases: %d\n", g_firmware.liveObjects);

    g_firmware.Reset();
    {
        HardwareSnapshot r;
        const auto reader = CreateLiveReader();
        reader->Connect(r);
        g_firmware.failReadings = true;
        bool any = false;
        for (int i = 0; i < 1000; ++i)
            any |= reader->Poll(r);
        Check(!any && !r.temperatures[0].celsius && !r.fans[1].rpm && !r.thermalMode, "1,000 failed polls give empty values, not old ones");
        Check(r.errors.size() == 1 && OnlyReads(), "repeated errors are listed once, and nothing is written");
        g_firmware.failReadings = false;
        Check(reader->Poll(r) && r.temperatures[0].celsius == 61, "readings return after a failure");
        g_firmware.overrides[0x0104] = 5000;
        Check(reader->Poll(r) && !r.temperatures[0].celsius && r.temperatures[1].celsius == 52, "an implausible temperature is dropped, others stay");
        g_firmware.callResult = WBEM_E_FAILED;
        Check(!reader->Poll(r), "a WMI error counts as a failed poll");
    }

    struct Case { const char* name; void (*setup)(); MonitorStatus expected; };
    const Case cases[] = {
        { "no Alienware interface", [] { g_firmware.classExists = false; }, MonitorStatus::Unsupported },
        { "interface without the thermal method", [] { g_firmware.methodExists = false; }, MonitorStatus::Unsupported },
        { "interface without an instance", [] { g_firmware.hasInstance = false; }, MonitorStatus::Unsupported },
        { "access denied to the class", [] { g_firmware.classResult = WBEM_E_ACCESS_DENIED; }, MonitorStatus::NeedsAdministrator },
        { "access denied to the instance", [] { g_firmware.enumResult = WBEM_E_ACCESS_DENIED; }, MonitorStatus::NeedsAdministrator },
        { "access denied to the methods", [] { g_firmware.callResult = WBEM_E_ACCESS_DENIED; }, MonitorStatus::NeedsAdministrator },
        { "WMI connection fails", [] { g_firmware.connects = false; }, MonitorStatus::Failed },
    };
    for (const auto& c : cases) {
        g_firmware.Reset();
        c.setup();
        s = ConnectAndPoll();
        Check(s.status == c.expected && !s.errors.empty() && OnlyReads() && s.rgb.size() == 2, c.name);
    }
    g_firmware.Reset();
    g_firmware.endlessResources = true;
    s = ConnectAndPoll();
    Check(s.status == MonitorStatus::Monitoring && g_firmware.calls.size() < 100, "a resource list without an end is cut off");
}

void TestRgb() {
    puts("\n[lighting controller detection]");
    g_hidDevices = kDevices;
    g_hidOpened.clear();
    g_hidAccess = 0;
    const auto found = DetectRgbControllers();
    Check(found.size() == 2, "two controllers are found");
    Check(found.size() == 2 && found[0].vendorId == 0x187c && found[0].productId == 0x0551 && found[0].apiVersion == 4, "chassis 187C:0551 is API v4");
    Check(found.size() == 2 && found[1].vendorId == 0x0d62 && found[1].productId == 0xd2b0 && found[1].apiVersion == 5, "keyboard 0D62:D2B0 is API v5");
    Check(g_hidOpened.size() == 3 && none_of(g_hidOpened.begin(), g_hidOpened.end(), [](const auto& p) { return p.find("046d") != string::npos; }),
        "other vendors' devices are not opened");
    Check(!g_hidAccess, "devices are opened without read or write access");
    Check(!g_hidOpenHandles, "every device is closed again");
    Check(!TryHidWrites() && !g_hidAccess, "color commands in this SDK copy cannot send anything");
    g_hidDevices.clear();
    Check(DetectRgbControllers().empty(), "no devices gives an empty list");
}

void TestReport() {
    puts("\n[dashboard and report]");
    for (const auto scenario : { Simulation::Normal, Simulation::PartialFailure, Simulation::AllFail, Simulation::AccessDenied, Simulation::Unsupported }) {
        HardwareSnapshot s;
        const auto reader = CreateSimulatedReader(scenario);
        reader->Connect(s);
        if (s.status == MonitorStatus::Monitoring)
            reader->Poll(s);
        const auto dashboard = DashboardContent(s);
        const auto report = BuildReport(s);
        const bool cpu = scenario == Simulation::Normal || scenario == Simulation::PartialFailure, gpu = scenario == Simulation::Normal;
        Check(dashboard.tiles.size() == 4 && (dashboard.tiles[0].value == L"58 \u00B0C") == cpu && (dashboard.tiles[3].value == L"1950 RPM") == gpu
            && (cpu || dashboard.tiles[0].value == L"--") && Has(report, L"SIMULATED DATA") && Has(report, L"187C:0551") && Has(report, L"API v5"),
            "simulated scenario shows the right values and is marked as simulated");
    }
    HardwareSnapshot s = ConnectAndPoll();
    const auto report = BuildReport(s);
    const auto details = DashboardContent(s).details;
    Check(any_of(details.begin(), details.end(), [](const auto& l) { return l.text == L"Other fans: CPU fan 2 0 RPM, GPU fan 2 0 RPM"; }),
        "the Dashboard shows the extra fans");
    Check(!Has(report, L"SIMULATED") && Has(report, L"TccControl operation 0x01") && Has(report, L"Balanced (0xA0)"), "live report lists modes and refused calls");
    wchar_t user[256]{};
    DWORD size = 256;
    GetEnvironmentVariableW(L"USERNAME", user, size);
    Check(*user && !Has(report, user), "the report does not contain the user name");

    wchar_t folder[MAX_PATH]{};
    GetTempPathW(MAX_PATH, folder);
    const wstring path = wstring(folder) + L"alien-unified-report-test.txt";
    Check(SaveReport(path, report) == ERROR_SUCCESS, "the report is saved");
    WIN32_FILE_ATTRIBUTE_DATA data{};
    Check(GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) && data.nFileSizeLow > report.size(), "the file has the full text");
    DeleteFileW(path.c_str());
    Check(SaveReport(L"Z:\\no\\such\\folder\\x.txt", report) != ERROR_SUCCESS, "a failed save is reported");
}

void TestMonitor() {
    puts("\n[monitoring thread]");
    Monitor monitor;
    monitor.Start([] { return CreateSimulatedReader(Simulation::Normal); }, nullptr, 0, 20);
    Sleep(400);
    auto s = monitor.Latest();
    Check(s.status == MonitorStatus::Monitoring && s.polling.polls > 3 && s.polling.lastSuccess, "polls repeatedly");
    Check(s.fans[0].highestRpm > 2100 && s.fans[0].highestRpm >= s.fans[0].rpm.value_or(0) && !s.fans[2].highestRpm, "the highest fan speed is kept");
    monitor.Stop();
    const auto stopped = monitor.Latest().polling.polls;
    Sleep(100);
    Check(monitor.Latest().polling.polls == stopped, "stops when asked");
    monitor.Start([] { return CreateSimulatedReader(Simulation::AllFail); }, nullptr, 0, 20);
    Sleep(400);
    s = monitor.Latest();
    Check(s.status == MonitorStatus::ReadErrors && s.polling.polls == 3 && s.polling.intervalMs == Monitor::kErrorIntervalMs, "slows down after three failed polls");
    const auto start = GetTickCount64();
    monitor.Stop();
    Check(GetTickCount64() - start < 1000, "stops at once during a long wait");
    monitor.Start([] { return CreateDisabledReader(); }, nullptr, 0, 20);
    Sleep(200);
    Check(monitor.Latest().status == MonitorStatus::Disabled && !monitor.Latest().polling.polls, "a disabled reader never polls");
}

void TestPower() {
    puts("\n[power by thermal mode]");
    PowerRecord record;
    HardwareSnapshot s;
    const auto feed = [&](int mode, PowerReading power, int count = 1) {
        bool changed = false;
        for (int i = 0; i < count; ++i) {
            ++s.polling.polls;
            s.thermalMode = mode;
            s.power = power;
            changed |= record.Add(s);
        }
        return changed;
    };
    Check(!feed(0xa0, { 80, 100, 140, true }, 5) && record.Modes().empty(), "nothing is recorded before the window is full");
    Check(feed(0xa0, { 80, 100, 140, true }) && record.Modes().at(0xa0) == ModePower{ 80, 100, 140, 140 }, "then the averages and the limit are");
    Check(!record.Add(s), "a repeated snapshot does not count twice");
    feed(0xa0, { 180, 100, 150, true });
    Check(record.Modes().at(0xa0) == ModePower{ 100, 100, 140, 150 }, "a short peak only counts as part of the average");
    Check(!feed(0xa4, { 300, 300, 300, true }, 5) && record.Modes().size() == 1, "readings just after a change of mode are left out");
    Check(!feed(0xa0, { 20, 10, 60, false }, 20) && record.Modes().at(0xa0).gpuLimitLow == 140, "readings on battery are left out");
    s.power.reset();
    ++s.polling.polls;
    Check(!record.Add(s), "no reading changes nothing");
    feed(0xa3, { {}, 70, {}, true }, 6);
    Check(record.Modes().at(0xa3) == ModePower{ 0, 70, 0, 0 }, "missing values stay unknown");
    PowerRecord copy;
    copy.Parse(record.Format());
    Check(copy.Modes() == record.Modes(), "the record is saved and loaded");
    copy.Parse("AlienTools Unified power 1\nmode 160 50 60 70 80\nmode 161 5\nmode 999 1 1 1 1\nmode 162 -5 1 1 1\nmode 163 1 1 9 2\n");
    Check(copy.Modes().size() == 1 && copy.Modes().at(0xa0) == ModePower{ 50, 60, 70, 80 }, "damaged lines are ignored");

    Monitor monitor;
    monitor.Start([] { return CreateSimulatedReader(Simulation::Normal); }, nullptr, 0, 20);
    Sleep(200);
    const bool before = monitor.Latest().power.has_value();
    monitor.SetNeeds(true, false);
    Sleep(200);
    const auto during = monitor.Latest().power;
    monitor.SetNeeds(false, false);
    Sleep(200);
    Check(!before && during && PowerText(*during) == L"CPU 80 W, GPU 135 W (limit 140 W)" && !monitor.Latest().power, "power is read only on request");
    monitor.SetNeeds(false, true);
    Sleep(100);
    const auto polls = monitor.Latest().polling.polls;
    Sleep(300);
    Check(monitor.Latest().polling.polls == polls, "a hidden window is read less often");
    monitor.SetNeeds(false, false);
    Sleep(200);
    Check(monitor.Latest().polling.polls > polls, "showing it reads again at once");
}

void TestIdentity() {
    puts("\n[computer name]");
    const string text = string("\x00\x05\x00\x00\x01", 5) + string("Vendor\0\0", 8)
        + string("\x01\x06\x01\x00\x01\x02", 6) + string("Alienware \0Alienware m16\0\0", 26);
    const span<const BYTE> table(reinterpret_cast<const BYTE*>(text.data()), text.size());
    const auto found = ParseSmbios(table);
    Check(found.manufacturer == L"Alienware" && found.model == L"Alienware m16", "names are read from the BIOS table");
    for (size_t length = 0; length < table.size(); ++length) { // Must stay inside the data; exact copies let checkers see overruns.
        const vector<BYTE> cut(table.begin(), table.begin() + length);
        ParseSmbios(cut);
    }
    Check(ParseSmbios(table.first(12)).model.empty(), "a cut-off table gives no name");
}

} // namespace

std::unique_ptr<PowerReader> CreateLivePowerReader() { return nullptr; } // The tests never ask for it.

int main() {
    TestIdentity();
    TestAllowList();
    TestSettersBlocked();
    TestLiveReader();
    TestRgb();
    TestReport();
    TestMonitor();
    TestPower();
    RunLightingTests(Check);
    RunThermalTests(Check);
    RunStartupTests(Check);
    printf("\nfailures: %d\n", g_failures);
    return g_failures;
}
