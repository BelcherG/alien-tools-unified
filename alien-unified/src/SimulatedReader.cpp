#include "HardwareReader.h"

#include <algorithm>

#include "ThermalController.h"

std::atomic<int> g_simulatedThermalMode = 0xa0;

namespace {

class SimulatedReader final : public HardwareReader {
public:
    explicit SimulatedReader(Simulation scenario) : scenario_(scenario) {}

    void Connect(HardwareSnapshot& s) override {
        s.simulated = true;
        s.source = L"Simulated data";
        s.manufacturer = L"Alienware";
        s.model = L"Alienware m16 R1 AMD (simulated)";
        s.processor = L"AMD Ryzen 9 7845HX (simulated)";
        s.graphics = L"NVIDIA GeForce RTX 4080 Laptop GPU (simulated)";
        s.rgb = {
            { 0x187c, 0x0551, 4, L"Chassis lighting", L"Simulated controller" },
            { 0x0d62, 0xd2b0, 5, L"Keyboard lighting", L"Simulated controller" },
        };
        if (scenario_ == Simulation::AccessDenied) {
            s.status = MonitorStatus::NeedsAdministrator;
            AddError(s, L"Simulated: access to the firmware interface was denied.");
            return;
        }
        if (scenario_ == Simulation::Unsupported) {
            s.status = MonitorStatus::Unsupported;
            AddError(s, L"Simulated: the Alienware firmware interface was not found.");
            return;
        }
        s.temperatures = { { 1, L"CPU", {} }, { 6, L"GPU", {} } };
        s.fans = { { 0x32, 1, L"CPU fan", {}, 3800 }, { 0x33, 6, L"GPU fan", {}, 4030 },
            { 0x35, 1, L"CPU fan 2", {}, 4915 }, { 0x37, 6, L"GPU fan 2", {}, 4536 } }; // As listed by an m16 R1 AMD.
        s.thermalModes = { 0x00, 0xa0, 0xa1, 0xa2, 0xa3, 0xa4 };
        s.status = MonitorStatus::Monitoring;
    }

    bool Poll(HardwareSnapshot& s) override {
        const int step = static_cast<int>(tick_++ % 10);
        const bool fail = scenario_ == Simulation::AllFail;
        const bool partial = scenario_ == Simulation::PartialFailure;
        const auto value = [](bool failed, int v) { return failed ? std::nullopt : std::optional<int>(v); };
        s.temperatures[0].celsius = value(fail, 58 + step);
        s.temperatures[1].celsius = value(fail || partial, 49 + step / 2);
        s.fans[0].rpm = value(fail, 2100 + step * 20);
        s.fans[1].rpm = value(fail || partial, 1950 + step * 15);
        s.fans[2].rpm = value(fail, 0);
        s.fans[3].rpm = value(fail || partial, 0);
        s.thermalMode = value(fail || partial, g_simulatedThermalMode);
        if (s.wantPower && !fail) {
            const int mode = g_simulatedThermalMode; // Made-up limits, reached by the CPU.
            const int cpu = mode == 0xa3 ? 45 : mode == 0xa2 ? 65 : mode == 0xa0 ? 80 : mode == 0xa1 ? 100 : 120;
            const int limit = mode == 0xa3 ? 80 : mode == 0xa2 ? 115 : mode == 0xa0 ? 140 : mode == 0xa1 ? 150 : 175;
            s.power = PowerReading{ cpu, value(partial, limit - 5), value(partial, limit), true };
        }
        if (fail || partial)
            AddError(s, fail ? L"Simulated: every reading failed." : L"Simulated: some readings failed.");
        return !fail;
    }

private:
    Simulation scenario_;
    unsigned tick_ = 0;
};

class DisabledReader final : public HardwareReader {
public:
    void Connect(HardwareSnapshot& s) override {
        s.status = MonitorStatus::Disabled;
        s.source = L"None";
    }
    bool Poll(HardwareSnapshot&) override { return false; }
};

} // namespace

std::unique_ptr<HardwareReader> CreateSimulatedReader(Simulation scenario) {
    return std::make_unique<SimulatedReader>(scenario);
}

std::unique_ptr<HardwareReader> CreateDisabledReader() { return std::make_unique<DisabledReader>(); }

void AddError(HardwareSnapshot& snapshot, std::wstring text) {
    constexpr size_t kMaxErrors = 20;
    auto& errors = snapshot.errors;
    if (errors.size() < kMaxErrors && std::find(errors.begin(), errors.end(), text) == errors.end())
        errors.push_back(std::move(text));
}
