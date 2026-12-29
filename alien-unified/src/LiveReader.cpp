// Reads the real hardware through the upstream SDK. The SDK object stays private to this file.

#include "HardwareReader.h"

#include <algorithm>
#include <format>
#include <stdexcept>

#include "Log.h"
#include "FirmwareFilter.h"
#include "PowerReader.h"
#include "RgbDetection.h"
#include "SystemIdentity.h"

#pragma warning(push)
#pragma warning(disable : 4201) // Unnamed structs in the SDK header.
#include "alienfan-SDK.h" // Last: it defines "byte" and opens namespace std.
#pragma warning(pop)

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace {

constexpr int kCpuSensor = 0x01, kGpuSensor = 0x06;
constexpr BYTE kFirmwareSensor = 1; // SDK sensor type for AWCC firmware sensors.

std::wstring ReadRegistryText(const wchar_t* key, const wchar_t* value) {
    wchar_t text[256]{};
    DWORD size = sizeof(text);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, nullptr, text, &size) != ERROR_SUCCESS)
        return {};
    std::wstring result = text;
    while (!result.empty() && result.back() == L' ')
        result.pop_back();
    return result;
}

std::wstring GraphicsNames() {
    std::wstring names;
    DISPLAY_DEVICEW device{ sizeof(device) };
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &device, 0); ++i)
        if (names.find(device.DeviceString) == std::wstring::npos)
            names += (names.empty() ? L"" : L", ") + std::wstring(device.DeviceString);
    return names;
}

std::wstring SensorName(int id) {
    return id == kCpuSensor ? L"CPU" : id == kGpuSensor ? L"GPU" : std::format(L"Sensor 0x{:02X}", id);
}

std::wstring FanName(int id, int sensor) {
    if (sensor == kCpuSensor || sensor == kGpuSensor)
        return SensorName(sensor) + L" fan";
    if (id == 0x32) return L"CPU fan"; // Fan IDs as listed in the Linux driver.
    if (id == 0x33) return L"GPU fan";
    return std::format(L"Fan 0x{:02X}", id);
}

std::optional<int> Valid(int value, int lowest) {
    return value >= lowest ? std::optional<int>(value) : std::nullopt;
}

class LiveReader final : public HardwareReader {
public:
    ~LiveReader() override {
        control_.reset();
        if (comReady_)
            CoUninitialize();
    }

    void Connect(HardwareSnapshot& s) override {
        s.source = L"Hardware";
        // Names Windows already has; this does not contact the devices.
        const auto identity = ReadSystemIdentity();
        s.manufacturer = identity.manufacturer;
        s.model = identity.model;
        s.processor = ReadRegistryText(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString");
        s.graphics = GraphicsNames();

        s.rgb = DetectRgbControllers();
        if (s.rgb.empty())
            AddError(s, L"No supported lighting controller was found.");

        try {
            ConnectFirmware(s);
        } catch (const std::exception& error) {
            const std::string text = error.what();
            s.status = MonitorStatus::Failed;
            AddError(s, std::wstring(text.begin(), text.end()));
        }
        CopyStats(s);
    }

    bool Poll(HardwareSnapshot& s) override {
        if (!control_)
            return false;
        bool any = false, all = true;
        const auto note = [&](const std::optional<int>& value) {
            any |= value.has_value();
            all &= value.has_value();
        };
        for (size_t i = 0; i < s.temperatures.size(); ++i)
            note(s.temperatures[i].celsius = Valid(control_->GetTempValue(sensorIndex_[i]), 1));
        for (size_t i = 0; i < s.fans.size(); ++i)
            note(s.fans[i].rpm = Valid(control_->GetFanRPM(static_cast<int>(i)), 0));
        note(s.thermalMode = Valid(control_->GetPower(true), 0));
        if (!s.wantPower)
            power_.reset(); // Lets the graphics card sleep.
        else if (!power_)
            power_ = CreateLivePowerReader();
        else
            s.power = power_->Read();
        if (!all)
            AddError(s, guard_->LastError() != S_OK
                ? std::format(L"A reading failed (0x{:08X}).", static_cast<unsigned>(guard_->LastError()))
                : std::wstring(L"The firmware returned an error or an implausible value for a reading."));
        CopyStats(s);
        return any;
    }

private:
    void ConnectFirmware(HardwareSnapshot& s) {
        comReady_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        // Set normal COM security first. The SDK would turn authentication off for the whole process;
        // its request is ignored once security is set.
        CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE,
            nullptr, EOAC_NONE, nullptr);

        control_ = std::make_unique<AlienFan_SDK::Control>(); // Connects to WMI; calls no firmware method.
        if (!control_->m_WbemServices) {
            control_.reset();
            s.status = MonitorStatus::Failed;
            AddError(s, L"Could not connect to the firmware interface through WMI.");
            return;
        }
        guard_ = new FirmwareFilter(control_->m_WbemServices, IsReadOnlyFirmwareCall);
        control_->m_WbemServices = guard_; // The SDK releases it.

        // false: do not query disks.
        const bool supported = control_->Probe(false);
        if (supported)
            FillInventory(s);
        const bool nothingFound = s.temperatures.empty() && s.fans.empty();
        if (supported && !nothingFound) {
            s.status = MonitorStatus::Monitoring;
            return;
        }
        if (guard_->AccessDenied()) {
            s.status = MonitorStatus::NeedsAdministrator;
            AddError(s, L"Windows denied access to the firmware interface.");
        } else {
            s.status = MonitorStatus::Unsupported;
            AddError(s, supported ? L"The firmware interface lists no fans or sensors."
                                  : L"The Alienware firmware interface was not found.");
        }
    }

    void FillInventory(HardwareSnapshot& s) {
        for (size_t i = 0; i < control_->sensors.size(); ++i) {
            const auto& sensor = control_->sensors[i];
            const auto listed = [&](const TemperatureSensor& t) { return t.id == sensor.index; };
            if (sensor.type != kFirmwareSensor || std::any_of(s.temperatures.begin(), s.temperatures.end(), listed))
                continue; // The m16 R1 AMD lists each sensor twice.
            s.temperatures.push_back({ sensor.index, SensorName(sensor.index), {} });
            sensorIndex_.push_back(static_cast<int>(i));
        }
        for (const auto& fan : control_->fans) {
            // The m16 R1 AMD has two fans per sensor: number the later ones.
            const std::wstring base = FanName(fan.id, fan.type);
            std::wstring name = base;
            const auto taken = [&](const FanSensor& f) { return f.name == name; };
            for (int n = 2; std::any_of(s.fans.begin(), s.fans.end(), taken); ++n)
                name = std::format(L"{} {}", base, n);
            s.fans.push_back({ fan.id, fan.type, name, {}, {}, 0 });
        }
        for (size_t i = 0; i < s.fans.size(); ++i) {
            const int value = control_->GetMaxRPM(static_cast<int>(i));
            s.fans[i].maxRpm = Valid(value, 1);
            Log::Info(std::format(L"Stated maximum of {} (0x{:02X}): the firmware answers {}.", s.fans[i].name, s.fans[i].id, value));
        }
        for (const BYTE mode : control_->powers)
            s.thermalModes.push_back(mode);
    }

    void CopyStats(HardwareSnapshot& s) const {
        if (control_)
            s.firmware = guard_->Stats();
    }

    bool comReady_ = false;
    std::unique_ptr<PowerReader> power_;
    std::unique_ptr<AlienFan_SDK::Control> control_;
    FirmwareFilter* guard_ = nullptr; // Owned by control_.
    std::vector<int> sensorIndex_; // SDK index of each entry in temperatures.
};

} // namespace

std::unique_ptr<HardwareReader> CreateLiveReader() { return std::make_unique<LiveReader>(); }
