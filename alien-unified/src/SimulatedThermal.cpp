#include <windows.h>

#include "Log.h"
#include "ThermalController.h"

namespace {

class SimulatedThermal final : public ThermalController {
public:
    explicit SimulatedThermal(ThermalSimulation scenario) : scenario_(scenario) {}

    bool Open() override {
        Log::Info(L"Cooling: the firmware is simulated. Nothing is sent to hardware.");
        Sleep(200); // Long enough to see the "working" state.
        if (scenario_ == ThermalSimulation::AccessDenied)
            error_ = L"Windows denied access to the firmware interface.";
        else if (scenario_ == ThermalSimulation::Unsupported)
            error_ = L"The Alienware firmware interface was not found.";
        return error_.empty();
    }
    std::vector<int> Modes() const override { return { 0xa0, 0xa1, 0xa2, 0xa3, 0xa4 }; }
    std::optional<int> Mode() override { return g_simulatedThermalMode; }
    std::optional<bool> GameShift() override { return scenario_ == ThermalSimulation::GModeOn; }
    bool SetMode(int mode) override {
        if (scenario_ != ThermalSimulation::CommandsIgnored)
            g_simulatedThermalMode = mode;
        return true;
    }
    std::wstring Error() const override { return error_; }

private:
    ThermalSimulation scenario_;
    std::wstring error_;
};

} // namespace

std::unique_ptr<ThermalController> CreateSimulatedThermal(ThermalSimulation scenario) { return std::make_unique<SimulatedThermal>(scenario); }
