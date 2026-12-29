#pragma once
#include <windows.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

// Everything the Dashboard and Diagnostics know about the hardware. Plain data: nothing here can change a device.
// An empty optional means the value could not be read.

enum class MonitorStatus {
    Disabled,           // Live hardware access is not enabled in this build.
    Connecting,
    Monitoring,
    ReadErrors,         // Connected, but the last poll returned nothing usable.
    NeedsAdministrator, // Windows refused access to the firmware interface.
    Unsupported,        // No supported Alienware firmware interface.
    Failed,
};

struct TemperatureSensor {
    int id = 0;
    std::wstring name;
    std::optional<int> celsius;
};

struct FanSensor {
    int id = 0;
    int temperatureSensorId = 0; // Sensor the firmware pairs with this fan.
    std::wstring name;
    std::optional<int> rpm;
    std::optional<int> maxRpm; // As the firmware states it; read once. The m16 R1 AMD runs its fans well above it.
    int highestRpm = 0;        // Measured since monitoring started.
};

struct PowerReading { // In watts.
    std::optional<int> cpu; // The whole processor package.
    std::optional<int> gpu;
    std::optional<int> gpuLimit; // What the driver allows at this moment.
    bool pluggedIn = false;
};

struct RgbController {
    WORD vendorId = 0;
    WORD productId = 0;
    int apiVersion = 0;
    std::wstring name;
    std::wstring description; // Manufacturer and product strings from the device.
};

struct PollingStats {
    unsigned polls = 0;
    unsigned failedPolls = 0; // Nothing usable was read.
    unsigned consecutiveFailures = 0;
    unsigned intervalMs = 0;
    std::optional<SYSTEMTIME> lastSuccess;
};

struct FirmwareCallStats {
    unsigned allowed = 0;
    unsigned refused = 0; // Stopped by the read-only filter; never reached the firmware.
    std::vector<std::wstring> refusedCalls;
};

struct HardwareSnapshot {
    MonitorStatus status = MonitorStatus::Connecting;
    bool simulated = false;
    std::wstring source;

    std::wstring manufacturer, model, processor, graphics;
    std::vector<TemperatureSensor> temperatures;
    std::vector<FanSensor> fans;
    std::vector<int> thermalModes; // Codes the firmware lists as supported.
    std::optional<int> thermalMode;
    bool wantPower = false; // Set by Monitor: read power in the next poll.
    std::optional<PowerReading> power;
    std::vector<RgbController> rgb;

    PollingStats polling;
    FirmwareCallStats firmware;
    std::vector<std::wstring> errors;
};

// Read-only view of the hardware. It deliberately has no way to set anything:
// setters will live in a separate component that only a user action creates.
// Used from one worker thread; calls may block.
class HardwareReader {
public:
    virtual ~HardwareReader() = default;

    // Finds devices and fills the inventory. Sets status to Monitoring if polling makes sense.
    virtual void Connect(HardwareSnapshot& snapshot) = 0;

    // Refreshes the readings. Returns false if nothing could be read.
    virtual bool Poll(HardwareSnapshot& snapshot) = 0;
};

enum class Simulation { Normal, PartialFailure, AllFail, AccessDenied, Unsupported };

std::unique_ptr<HardwareReader> CreateSimulatedReader(Simulation scenario);
std::unique_ptr<HardwareReader> CreateDisabledReader(); // Touches nothing.
std::unique_ptr<HardwareReader> CreateLiveReader();     // Contacts the hardware when Connect is called.

void AddError(HardwareSnapshot& snapshot, std::wstring text); // Skips repeats and limits the list.
