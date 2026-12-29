#include "PowerReader.h"

#include <pdh.h>
#include <pdhmsg.h>

#include "Log.h"

#pragma comment(lib, "pdh.lib")

namespace {

// From NVIDIA's public NVML documentation. The library comes with the driver.
using NvmlDevice = void*;
constexpr int kNvmlSuccess = 0;

std::optional<int> Watts(double milliwatts) {
    return milliwatts >= 0 && milliwatts < 1'000'000 ? std::optional<int>(static_cast<int>(milliwatts / 1000 + 0.5)) : std::nullopt;
}

class LivePowerReader final : public PowerReader {
public:
    LivePowerReader() {
        // The processor's own energy counter, which Windows makes available without a driver or administrator rights.
        if (PdhOpenQueryW(nullptr, 0, &query_) == ERROR_SUCCESS
            && PdhAddEnglishCounterW(query_, L"\\Energy Meter(RAPL_Package0_PKG)\\Power", 0, &cpu_) == ERROR_SUCCESS)
            PdhCollectQueryData(query_); // The next one gives the average since this one.
        else
            Log::Warning(L"Windows does not report the processor's power use.");
        OpenGraphics();
    }

    ~LivePowerReader() override {
        if (query_)
            PdhCloseQuery(query_);
        if (nvml_) {
            if (gpu_)
                shutdown_();
            FreeLibrary(nvml_);
        }
    }

    PowerReading Read() override {
        PowerReading reading;
        PDH_FMT_COUNTERVALUE value{};
        if (cpu_ && PdhCollectQueryData(query_) == ERROR_SUCCESS
            && PdhGetFormattedCounterValue(cpu_, PDH_FMT_DOUBLE, nullptr, &value) == ERROR_SUCCESS
            && (value.CStatus == PDH_CSTATUS_VALID_DATA || value.CStatus == PDH_CSTATUS_NEW_DATA))
            reading.cpu = Watts(value.doubleValue);
        unsigned milliwatts = 0;
        if (gpu_ && usage_(gpu_, &milliwatts) == kNvmlSuccess)
            reading.gpu = Watts(milliwatts);
        if (gpu_ && limit_(gpu_, &milliwatts) == kNvmlSuccess)
            reading.gpuLimit = Watts(milliwatts);
        SYSTEM_POWER_STATUS supply{};
        reading.pluggedIn = GetSystemPowerStatus(&supply) && supply.ACLineStatus == 1;
        return reading;
    }

private:
    void OpenGraphics() {
        nvml_ = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!nvml_)
            return;
        const auto find = [&](auto& function, const char* name) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(reinterpret_cast<void*>(GetProcAddress(nvml_, name)));
            return function != nullptr;
        };
        int (*start)() = nullptr;
        int (*device)(unsigned, NvmlDevice*) = nullptr;
        if (!find(start, "nvmlInit_v2") || !find(device, "nvmlDeviceGetHandleByIndex_v2") || !find(shutdown_, "nvmlShutdown")
            || !find(usage_, "nvmlDeviceGetPowerUsage") || !find(limit_, "nvmlDeviceGetEnforcedPowerLimit") || start() != kNvmlSuccess) {
            Log::Warning(L"The NVIDIA driver does not report power.");
            return;
        }
        if (device(0, &gpu_) != kNvmlSuccess) {
            gpu_ = nullptr;
            shutdown_();
        }
    }

    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER cpu_ = nullptr;
    HMODULE nvml_ = nullptr;
    NvmlDevice gpu_ = nullptr;
    int (*shutdown_)() = nullptr;
    int (*usage_)(NvmlDevice, unsigned*) = nullptr;
    int (*limit_)(NvmlDevice, unsigned*) = nullptr;
};

} // namespace

std::unique_ptr<PowerReader> CreateLivePowerReader() { return std::make_unique<LivePowerReader>(); }
