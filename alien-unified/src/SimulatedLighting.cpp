#include "LightingController.h"

#include <format>

#include "Log.h"

namespace {

class SimulatedLighting final : public LightingController {
public:
    explicit SimulatedLighting(LightingSimulation scenario) : scenario_(scenario) {}

    bool Open() override {
        Log::Info(L"Lighting: devices are simulated. Nothing is sent to hardware.");
        Sleep(200); // Long enough to see the "working" state.
        opened_ = scenario_ != LightingSimulation::NoDevices;
        if (!opened_)
            error_ = L"No supported lighting controller was found.";
        return opened_;
    }
    bool Available(LightDevice device) const override {
        return opened_ && !(device == LightDevice::Chassis && scenario_ == LightingSimulation::NoChassis);
    }
    bool SetColor(LightDevice device, std::span<const BYTE>, LightColor) override { return Send(device); }
    bool SetEffect(LightDevice device, std::span<const BYTE>, const LightEffect& effect) override {
        return EffectSupported(effect.type, device) && Send(device);
    }
    bool SetKeysOverEffect(std::span<const BYTE>, LightColor) override { return Send(LightDevice::Keyboard); }
    bool SetBrightness(LightDevice device, int) override { return Send(device); }
    std::wstring Error() const override { return error_; }

private:
    bool Send(LightDevice device) {
        Sleep(200);
        if (Available(device) && scenario_ != LightingSimulation::DeviceFails)
            return true;
        error_ = std::format(L"{} lighting: the controller stayed busy.", DeviceName(device));
        return false;
    }

    LightingSimulation scenario_;
    bool opened_ = false;
    std::wstring error_;
};

} // namespace

std::unique_ptr<LightingController> CreateSimulatedLighting(LightingSimulation scenario) {
    return std::make_unique<SimulatedLighting>(scenario);
}
