#include "Monitor.h"

#include <exception>
#include <format>
#include <mutex>

#include "Log.h"
#include "Report.h"

// Shared with the thread, so it stays valid even if a firmware call outlives Stop.
struct Monitor::Shared {
    std::function<std::unique_ptr<HardwareReader>()> createReader;
    HWND window = nullptr;
    UINT message = 0;
    UINT intervalMs = kDefaultIntervalMs;
    std::shared_ptr<Needs> needs;
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    std::mutex lock;
    HardwareSnapshot latest;

    ~Shared() {
        if (stop)
            CloseHandle(stop);
    }
    void Publish(const HardwareSnapshot& snapshot) {
        {
            const std::scoped_lock guard(lock);
            latest = snapshot;
        }
        if (window)
            PostMessageW(window, message, 0, 0);
    }
};

bool Monitor::Start(std::function<std::unique_ptr<HardwareReader>()> createReader, HWND window, UINT message, UINT intervalMs) {
    Stop();
    shared_ = std::make_shared<Shared>();
    shared_->createReader = std::move(createReader);
    shared_->window = window;
    shared_->message = message;
    shared_->intervalMs = intervalMs;
    shared_->needs = needs_;
    auto* parameter = new std::shared_ptr<Shared>(shared_);
    thread_ = shared_->stop && needs_->changed ? CreateThread(nullptr, 0, Run, parameter, 0, nullptr) : nullptr;
    if (!thread_) {
        delete parameter;
        Log::Error(L"The monitoring thread could not be started.");
        return false;
    }
    return true;
}

void Monitor::Stop() {
    if (!thread_)
        return;
    SetEvent(shared_->stop);
    if (WaitForSingleObject(thread_, 5000) != WAIT_OBJECT_0)
        Log::Warning(L"The monitoring thread is still waiting for Windows; closing without it.");
    CloseHandle(thread_);
    thread_ = nullptr;
}

void Monitor::SetNeeds(bool power, bool background) {
    needs_->power = power;
    if (needs_->background.exchange(background) && !background)
        SetEvent(needs_->changed);
}

HardwareSnapshot Monitor::Latest() const {
    if (!shared_)
        return {};
    const std::scoped_lock guard(shared_->lock);
    return shared_->latest;
}

DWORD WINAPI Monitor::Run(void* parameter) {
    const std::unique_ptr<std::shared_ptr<Shared>> holder(static_cast<std::shared_ptr<Shared>*>(parameter));
    Shared& shared = **holder;
    HardwareSnapshot snapshot;
    snapshot.polling.intervalMs = shared.intervalMs;
    size_t loggedErrors = 0;
    const auto logErrors = [&] {
        for (; loggedErrors < snapshot.errors.size(); ++loggedErrors)
            Log::Warning(L"Monitoring: " + snapshot.errors[loggedErrors]);
    };

    try {
        const auto reader = shared.createReader();
        reader->Connect(snapshot);
        logErrors();
        Log::Info(std::format(L"Monitoring status: {} Source: {}.", StatusText(snapshot.status), snapshot.source));
        if (snapshot.status == MonitorStatus::Monitoring) {
            snapshot.status = MonitorStatus::Connecting; // Until the first poll has values to show.
            shared.Publish(snapshot);
            DWORD wait = 0;
            const HANDLE events[] = { shared.stop, shared.needs->changed };
            while (WaitForMultipleObjects(2, events, FALSE, wait) != WAIT_OBJECT_0) {
                auto& polling = snapshot.polling;
                snapshot.wantPower = shared.needs->power;
                snapshot.power.reset();
                const bool ok = reader->Poll(snapshot);
                for (auto& fan : snapshot.fans)
                    fan.highestRpm = (std::max)(fan.highestRpm, fan.rpm.value_or(0));
                ++polling.polls;
                if (ok) {
                    SYSTEMTIME now{};
                    GetLocalTime(&now);
                    polling.lastSuccess = now;
                    polling.consecutiveFailures = 0;
                } else {
                    ++polling.failedPolls;
                    ++polling.consecutiveFailures;
                }
                const UINT interval = shared.needs->background ? (std::max)(shared.intervalMs, kBackgroundIntervalMs) : shared.intervalMs;
                polling.intervalMs = polling.consecutiveFailures >= kFailuresBeforeSlowing ? (std::max)(interval, kErrorIntervalMs) : interval;
                wait = polling.intervalMs;
                const auto status = ok ? MonitorStatus::Monitoring : MonitorStatus::ReadErrors;
                logErrors();
                if (status != snapshot.status)
                    Log::Info(L"Monitoring status: " + StatusText(status));
                snapshot.status = status;
                shared.Publish(snapshot);
            }
            for (const auto& fan : snapshot.fans)
                Log::Info(std::format(L"Highest measured speed of {}: {} RPM.", fan.name, fan.highestRpm));
            return 0;
        }
    } catch (const std::exception& error) {
        const std::string text = error.what();
        snapshot.status = MonitorStatus::Failed;
        AddError(snapshot, std::wstring(text.begin(), text.end()));
        logErrors();
    }
    shared.Publish(snapshot);
    return 0;
}
