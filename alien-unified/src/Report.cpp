#include "Report.h"

#include <algorithm>
#include <format>

#include "version.h"

namespace {

std::wstring Value(const std::optional<int>& value, const wchar_t* unit) {
    return value ? std::format(L"{}{}", *value, unit) : L"--";
}

std::wstring OrUnknown(const std::wstring& text) { return text.empty() ? L"Unknown" : text; }

std::wstring ModeText(const std::optional<int>& mode) {
    return mode ? std::format(L"{} (0x{:02X})", ThermalModeName(*mode), *mode) : L"Not available";
}

std::wstring DeviceId(const RgbController& c) { return std::format(L"{:04X}:{:04X}", c.vendorId, c.productId); }

std::wstring Time(const SYSTEMTIME& t) {
    return std::format(L"{:04}-{:02}-{:02} {:02}:{:02}:{:02}", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

Tile TemperatureTile(const HardwareSnapshot& s, const wchar_t* name) {
    const auto it = std::find_if(s.temperatures.begin(), s.temperatures.end(), [&](const auto& t) { return t.name == name; });
    return { std::wstring(name) + L" temperature", Value(it != s.temperatures.end() ? it->celsius : std::nullopt, L" \u00B0C") };
}

Tile FanTile(const HardwareSnapshot& s, const wchar_t* name) {
    const auto it = std::find_if(s.fans.begin(), s.fans.end(), [&](const auto& f) { return f.name == name; });
    return { name, Value(it != s.fans.end() ? it->rpm : std::nullopt, L" RPM") };
}

} // namespace

std::wstring FanSpeedText(const FanSensor& fan) {
    return Value(fan.rpm, L" RPM") + (fan.highestRpm ? std::format(L" (highest {})", fan.highestRpm) : std::wstring());
}

std::wstring PowerText(const PowerReading& power) {
    return L"CPU " + Value(power.cpu, L" W") + L", GPU " + Value(power.gpu, L" W") + (power.gpuLimit ? std::format(L" (limit {} W)", *power.gpuLimit) : std::wstring());
}

std::wstring StatusText(MonitorStatus status) {
    switch (status) {
    case MonitorStatus::Disabled: return L"Off. Hardware access is not enabled in this build.";
    case MonitorStatus::Connecting: return L"Connecting...";
    case MonitorStatus::Monitoring: return L"Monitoring.";
    case MonitorStatus::ReadErrors: return L"Not receiving readings. Trying again automatically.";
    case MonitorStatus::NeedsAdministrator: return L"Temperatures and fans need administrator rights. Close this app, then run it as administrator.";
    case MonitorStatus::Unsupported: return L"This computer has no supported Alienware sensor interface.";
    default: return L"Monitoring could not start. See Diagnostics on the Settings page.";
    }
}

// Codes and names from the Linux kernel's alienware-wmi documentation.
std::wstring ThermalModeName(int code) {
    switch (code) {
    case 0x00: return L"Manual";
    case 0x96: case 0xa3: return L"Quiet";
    case 0x97: case 0xa0: return L"Balanced";
    case 0x98: case 0xa1: return L"Balanced Performance";
    case 0x99: case 0xa4: return L"Performance";
    case 0xa2: return L"Cool";
    case 0xa5: return L"Low Power";
    case 0xab: return L"G-Mode";
    default: return L"Unknown mode";
    }
}

CanvasContent DashboardContent(const HardwareSnapshot& s) {
    CanvasContent content;
    const bool missing = !s.thermalMode
        || std::any_of(s.temperatures.begin(), s.temperatures.end(), [](const auto& t) { return !t.celsius; })
        || std::any_of(s.fans.begin(), s.fans.end(), [](const auto& f) { return !f.rpm; });
    content.lines = { { L"Dashboard", 24.0f, true }, { L"Status: " + StatusText(s.status)
        + (missing && s.status == MonitorStatus::Monitoring ? L" Some readings are not available." : L"") } };
    content.tiles = { TemperatureTile(s, L"CPU"), TemperatureTile(s, L"GPU"), FanTile(s, L"CPU fan"), FanTile(s, L"GPU fan") };

    auto& details = content.details;
    details.push_back({ L"Thermal mode: " + ModeText(s.thermalMode) });
    std::wstring others;
    for (const auto& fan : s.fans)
        if (fan.name != L"CPU fan" && fan.name != L"GPU fan")
            others += (others.empty() ? L"" : L", ") + fan.name + L" " + Value(fan.rpm, L" RPM");
    if (!others.empty())
        details.push_back({ L"Other fans: " + others });
    std::wstring lights;
    for (const auto& c : s.rgb)
        lights += (lights.empty() ? L"" : L", ") + c.name + L" (" + DeviceId(c) + L")";
    details.push_back({ L"RGB controllers: " + (lights.empty() ? std::wstring(L"None detected") : lights) });
    details.push_back({ L"Device: " + OrUnknown(s.model) });
    details.push_back({ L"Processor: " + OrUnknown(s.processor) });
    details.push_back({ L"Graphics: " + OrUnknown(s.graphics) });
    return content;
}

std::wstring BuildReport(const HardwareSnapshot& s, bool lightingControl, bool coolingControl) {
    std::wstring r;
    const auto line = [&](const std::wstring& text) { r += text + L"\r\n"; };
    const auto section = [&](const wchar_t* title) { line(L""); line(title); };

    line(L"AlienTools Unified " ALIENUNIFIED_VERSION_TEXT L" diagnostic report");
    if (s.simulated)
        line(L"SIMULATED DATA. These values do not come from this computer.");
    line(L"Status: " + StatusText(s.status));
    line(L"Data source: " + OrUnknown(s.source));
    line(lightingControl && coolingControl ? L"Mode: Lighting and cooling control on"
        : lightingControl ? L"Mode: Lighting control on (fans and power are not controlled)"
        : coolingControl ? L"Mode: Cooling control on (lighting is not controlled)" : L"Mode: Monitor Only (no hardware changes)");

    section(L"COMPUTER");
    line(L"  Manufacturer: " + OrUnknown(s.manufacturer));
    line(L"  Model: " + OrUnknown(s.model));
    line(L"  Processor: " + OrUnknown(s.processor));
    line(L"  Graphics: " + OrUnknown(s.graphics));

    section(L"RGB CONTROLLERS (USB VID:PID)");
    for (const auto& c : s.rgb)
        line(std::format(L"  {}  {}  API v{}  {}", DeviceId(c), c.name, c.apiVersion, c.description));
    if (s.rgb.empty())
        line(L"  None detected");

    section(L"TEMPERATURE SENSORS (WMI)");
    for (const auto& t : s.temperatures)
        line(std::format(L"  0x{:02X}  {}  {}", t.id, t.name, Value(t.celsius, L" \u00B0C")));
    if (s.temperatures.empty())
        line(L"  None available");

    section(L"FAN SENSORS (WMI)");
    for (const auto& f : s.fans)
        line(std::format(L"  0x{:02X}  {}  {}  maximum stated by the firmware: {}  paired sensor 0x{:02X}", f.id, f.name, FanSpeedText(f), Value(f.maxRpm, L" RPM"), f.temperatureSensorId));
    if (s.fans.empty())
        line(L"  None available");

    section(L"THERMAL MODES");
    line(L"  Current: " + ModeText(s.thermalMode));
    for (const int mode : s.thermalModes)
        line(L"  Supported: " + ModeText(mode));

    section(L"POLLING");
    line(std::format(L"  Interval: {} ms", s.polling.intervalMs));
    line(std::format(L"  Polls: {}, failed: {}, failed in a row: {}", s.polling.polls, s.polling.failedPolls, s.polling.consecutiveFailures));
    line(L"  Last reading: " + (s.polling.lastSuccess ? Time(*s.polling.lastSuccess) : std::wstring(L"None")));

    section(L"FIRMWARE CALLS");
    line(std::format(L"  Read calls sent: {}", s.firmware.allowed));
    line(std::format(L"  Calls stopped by the read-only filter: {}", s.firmware.refused));
    for (const auto& call : s.firmware.refusedCalls)
        line(L"    " + call);

    section(L"ERRORS");
    for (const auto& error : s.errors)
        line(L"  " + error);
    if (s.errors.empty())
        line(L"  None");
    return r;
}

DWORD SaveReport(const std::wstring& path, const std::wstring& report) {
    const int length = static_cast<int>(report.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, report.c_str(), length, nullptr, 0, nullptr, nullptr);
    std::string text = "\xEF\xBB\xBF"; // Marks the file as UTF-8 for older editors.
    text.resize(3 + static_cast<size_t>(bytes));
    WideCharToMultiByte(CP_UTF8, 0, report.c_str(), length, text.data() + 3, bytes, nullptr, nullptr);

    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError();
    DWORD written = 0, error = ERROR_SUCCESS;
    if (!WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr))
        error = GetLastError();
    else if (written != text.size())
        error = ERROR_DISK_FULL;
    CloseHandle(file);
    return error;
}
