#include "ThermalSession.h"

#include <algorithm>
#include <exception>
#include <format>
#include <mutex>

#include "Log.h"
#include "Report.h"

// Shared with the thread, so it stays valid even if a firmware call outlives Stop.
struct ThermalSession::Shared {
    std::function<std::unique_ptr<ThermalController>()> create;
    HWND window = nullptr;
    UINT message = 0;
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE work = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    mutable std::mutex lock;
    ThermalState state;
    std::optional<int> command;
    bool keep = false;
    std::wstring outcome;

    ~Shared() {
        if (stop)
            CloseHandle(stop);
        if (work)
            CloseHandle(work);
    }
    void Publish(const ThermalState& next) {
        {
            const std::scoped_lock guard(lock);
            state = next;
        }
        if (window)
            PostMessageW(window, message, 0, 0);
    }
    // Leaves the status alone: a command may have been accepted since the readings were taken.
    void PublishReadings(const ThermalState& next) {
        {
            const std::scoped_lock guard(lock);
            state.mode = next.mode;
        }
        if (window)
            PostMessageW(window, message, 0, 0);
    }
};

namespace {

using Status = ThermalState::Status;
constexpr DWORD kSettleMs = 200; // Between reads after a command.
constexpr int kSettleReads = 5;
constexpr DWORD kRereadMs = 2000; // Another program can change the mode at any time.

std::wstring Name(std::optional<int> mode) { return mode ? ThermalModeName(*mode) : L"unknown"; }

// The rules for changing modes. A failed read means "unknown", and then nothing is sent. No command is repeated.
class Changer {
public:
    explicit Changer(ThermalController& controller) : controller_(controller) {}

    bool Begin() {
        original_ = controller_.Mode();
        return original_ || Fail(L"The current mode could not be read, so it cannot be changed.");
    }

    bool SetMode(int target) {
        const auto now = controller_.Mode();
        if (!now)
            return Fail(L"The current mode could not be read. Nothing was sent.");
        if (now == target)
            return Done(std::format(L"{} is already active.", Name(target)));
        return Activate(target) && Done(std::format(L"{} is active.", Name(target)));
    }

    // Returns whether anything had to be done; Message says what happened.
    bool Restore() {
        if (!changed_)
            return false;
        const auto now = controller_.Mode();
        const int target = RestoreTarget();
        if (now && last_ && now != last_) // By another program, or by the firmware.
            Done(std::format(L"The mode was changed outside this application, so {} was kept.", Name(now)));
        else if (SetMode(target))
            Done(std::format(L"Returned to {}.", Name(target)));
        else
            Fail(L"Could not return to the earlier mode. " + message_);
        return true;
    }

    const std::wstring& Message() const { return message_; }

    void Fill(ThermalState& state) { state.mode = controller_.Mode(); }

private:
    // Manual mode is never set by this application, so a computer that was in it goes to Balanced.
    int RestoreTarget() const {
        const auto modes = controller_.Modes();
        if (std::find(modes.begin(), modes.end(), *original_) != modes.end())
            return *original_;
        const auto balanced = std::find_if(modes.begin(), modes.end(), IsBalancedMode);
        return balanced != modes.end() ? *balanced : modes.front();
    }

    bool Activate(int target) {
        changed_ = true;
        last_.reset();
        const bool sent = controller_.SetMode(target);
        Log::Info(std::format(L"Cooling: set mode {} (0x{:02X}): {}.", Name(target), target, sent ? L"sent" : L"failed"));
        for (int i = 0; i < kSettleReads && (!last_ || *last_ != target); ++i) {
            Sleep(kSettleMs);
            last_ = controller_.Mode();
            if (!sent)
                break; // One read, to know where things stand.
        }
        if (!sent)
            return Fail(controller_.Error());
        if (last_ == target)
            return true;
        return Fail(last_ ? std::format(L"The computer did not switch to {}. It reports {}.", Name(target), Name(last_))
                          : std::format(L"{} was requested, but the result could not be read.", Name(target)));
    }

    bool Done(std::wstring text) { message_ = std::move(text); return true; }
    bool Fail(std::wstring text) { message_ = std::move(text); return false; }

    ThermalController& controller_;
    std::optional<int> original_; // Before this session.
    std::optional<int> last_;     // What the firmware reported after this session's last mode command.
    bool changed_ = false;
    std::wstring message_;
};

} // namespace

bool ThermalSession::Start(std::function<std::unique_ptr<ThermalController>()> create, HWND window, UINT message) {
    Stop(false);
    beforePerformance_.reset();
    beforeBattery_.reset();
    onBattery_ = false;
    shared_ = std::make_shared<Shared>();
    shared_->create = std::move(create);
    shared_->window = window;
    shared_->message = message;
    shared_->state.status = Status::Working;
    shared_->state.message = L"Reading the current mode...";
    auto* parameter = new std::shared_ptr<Shared>(shared_);
    thread_ = shared_->stop && shared_->work ? CreateThread(nullptr, 0, Run, parameter, 0, nullptr) : nullptr;
    if (!thread_) {
        delete parameter;
        shared_.reset();
        Log::Error(L"The cooling thread could not be started.");
        return false;
    }
    return true;
}

std::wstring ThermalSession::Stop(bool keep, DWORD timeoutMs) {
    if (!thread_)
        return {};
    {
        const std::scoped_lock guard(shared_->lock);
        shared_->keep = keep;
    }
    SetEvent(shared_->stop);
    std::wstring outcome;
    if (WaitForSingleObject(thread_, timeoutMs) == WAIT_OBJECT_0) {
        const std::scoped_lock guard(shared_->lock);
        outcome = shared_->outcome;
    } else {
        outcome = L"The firmware did not answer in time, so the mode may not have been restored.";
        Log::Warning(L"Cooling: " + outcome);
    }
    CloseHandle(thread_);
    thread_ = nullptr;
    shared_.reset();
    return outcome;
}

bool ThermalSession::SetMode(int mode) {
    if (!shared_)
        return false;
    {
        const std::scoped_lock guard(shared_->lock);
        const auto& state = shared_->state;
        if (state.status != Status::Ready || std::find(state.modes.begin(), state.modes.end(), mode) == state.modes.end())
            return false;
        shared_->state.status = Status::Working;
        shared_->state.message = L"Changing...";
        shared_->command = mode;
    }
    SetEvent(shared_->work);
    return true;
}

bool ThermalSession::TogglePerformance() {
    const auto state = State();
    if (state.status != Status::Ready || !state.mode)
        return false;
    const auto find = [&](auto test) {
        const auto it = std::find_if(state.modes.begin(), state.modes.end(), test);
        return it != state.modes.end() ? std::optional<int>(*it) : std::nullopt;
    };
    if (IsPerformanceMode(*state.mode)) {
        const auto target = beforePerformance_ ? beforePerformance_ : find(IsBalancedMode);
        return target && SetMode(*target);
    }
    const auto performance = find(IsPerformanceMode);
    if (!performance || !SetMode(*performance))
        return false;
    beforePerformance_ = find([&](int mode) { return mode == *state.mode; }); // Empty if it was Manual: then Balanced.
    return true;
}

void ThermalSession::FollowPower(bool onBattery) {
    const auto state = State();
    if (onBattery == onBattery_ || state.status != Status::Ready || !state.mode)
        return;
    onBattery_ = onBattery;
    if (onBattery) {
        beforeBattery_.reset();
        if (state.mode == kCoolMode || std::find(state.modes.begin(), state.modes.end(), kCoolMode) == state.modes.end())
            return;
        // A mode that is not offered, such as Manual, cannot be set again: Balanced instead.
        const bool offered = std::find(state.modes.begin(), state.modes.end(), *state.mode) != state.modes.end();
        const auto balanced = std::find_if(state.modes.begin(), state.modes.end(), IsBalancedMode);
        beforeBattery_ = offered ? state.mode : balanced != state.modes.end() ? std::optional<int>(*balanced) : std::nullopt;
        Log::Info(L"Cooling: on battery, changing to Cool.");
        SetMode(kCoolMode);
    } else if (beforeBattery_) {
        if (state.mode == kCoolMode) {
            Log::Info(L"Cooling: plugged in, returning to the mode from before.");
            SetMode(*beforeBattery_);
        } else if (beforePerformance_ == kCoolMode) {
            beforePerformance_ = beforeBattery_; // Turned on with the key on battery: it should not lead back to Cool.
        }
        beforeBattery_.reset();
    }
}

bool ThermalSession::Settled(bool onBattery) const {
    const auto status = State().status;
    return status == Status::Ready ? onBattery == onBattery_ : status != Status::Working;
}

ThermalState ThermalSession::State() const {
    if (!shared_)
        return {};
    const std::scoped_lock guard(shared_->lock);
    return shared_->state;
}

DWORD WINAPI ThermalSession::Run(void* parameter) {
    const std::unique_ptr<std::shared_ptr<Shared>> holder(static_cast<std::shared_ptr<Shared>*>(parameter));
    Shared& shared = **holder;
    ThermalState state;
    try {
        const auto controller = shared.create();
        Changer changer(*controller);
        const bool open = controller->Open();
        const bool ready = open && changer.Begin();
        state.status = ready ? Status::Ready : Status::Failed;
        if (ready) {
            state.modes = controller->Modes();
            changer.Fill(state);
        }
        state.message = ready ? L"Ready. Nothing has been changed." : open ? changer.Message() : controller->Error();
        Log::Info(L"Cooling: " + state.message);
        shared.Publish(state);

        const HANDLE events[] = { shared.stop, shared.work };
        for (;;) {
            const DWORD event = WaitForMultipleObjects(2, events, FALSE, ready ? kRereadMs : INFINITE);
            if (event == WAIT_TIMEOUT) { // Only reads.
                const auto mode = state.mode;
                changer.Fill(state);
                if (state.mode != mode)
                    shared.PublishReadings(state);
                continue;
            }
            if (event != WAIT_OBJECT_0 + 1)
                break;
            std::optional<int> command;
            {
                const std::scoped_lock guard(shared.lock);
                command.swap(shared.command);
            }
            if (!command)
                continue;
            const bool ok = changer.SetMode(*command);
            state.message = changer.Message();
            (ok ? Log::Info : Log::Warning)(L"Cooling: " + state.message);
            changer.Fill(state);
            shared.Publish(state);
        }
        bool keep = false;
        {
            const std::scoped_lock guard(shared.lock);
            keep = shared.keep;
        }
        if (ready && !keep && changer.Restore()) {
            Log::Info(L"Cooling: " + changer.Message());
            const std::scoped_lock guard(shared.lock);
            shared.outcome = changer.Message();
        }
    } catch (const std::exception& error) {
        const std::string text = error.what();
        state.status = Status::Failed;
        state.message.assign(text.begin(), text.end());
        Log::Error(L"Cooling: " + state.message);
        shared.Publish(state);
    }
    return 0;
}
