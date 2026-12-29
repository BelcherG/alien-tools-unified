#pragma once
#include "HardwareReader.h"

#include <atomic>
#include <functional>

// Runs a HardwareReader on its own thread, so slow firmware calls never block the window.
class Monitor {
public:
    static constexpr UINT kDefaultIntervalMs = 2000;
    static constexpr UINT kBackgroundIntervalMs = 10000; // While the window is hidden.
    static constexpr UINT kErrorIntervalMs = 30000; // After repeated failures, ask the firmware less often.
    static constexpr unsigned kFailuresBeforeSlowing = 3;

    Monitor() = default;
    ~Monitor() { Stop(); }
    Monitor(const Monitor&) = delete;
    Monitor& operator=(const Monitor&) = delete;

    // Posts message to window after every change. The reader is created and destroyed on the worker thread.
    bool Start(std::function<std::unique_ptr<HardwareReader>()> createReader, HWND window, UINT message,
        UINT intervalMs = kDefaultIntervalMs);
    void Stop(); // Waits a few seconds at most.
    HardwareSnapshot Latest() const;
    // power: also read the power use. background: read less often. Both are off at first.
    void SetNeeds(bool power, bool background);

private:
    struct Shared;
    static DWORD WINAPI Run(void* parameter);

    std::shared_ptr<Shared> shared_;
    HANDLE thread_ = nullptr;
    struct Needs {
        std::atomic<bool> power = false, background = false;
        HANDLE changed = CreateEventW(nullptr, FALSE, FALSE, nullptr); // Set when readings are needed sooner.
        ~Needs() {
            if (changed)
                CloseHandle(changed);
        }
    };
    std::shared_ptr<Needs> needs_ = std::make_shared<Needs>();
};
