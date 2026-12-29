#include "LightingSession.h"

#include <algorithm>
#include <exception>
#include <format>
#include <mutex>

#include "Log.h"

// Shared with the thread, so it stays valid even if a device call outlives Stop.
struct LightingSession::Shared {
    std::function<std::unique_ptr<LightingController>()> create;
    HWND window = nullptr;
    UINT message = 0;
    std::vector<LightingCommand> first;
    HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE work = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    mutable std::mutex lock;
    LightingState state;
    std::optional<LightingCommand> command;

    ~Shared() {
        if (stop)
            CloseHandle(stop);
        if (work)
            CloseHandle(work);
    }
    void Publish(const LightingState& next) {
        {
            const std::scoped_lock guard(lock);
            state = next;
        }
        if (window)
            PostMessageW(window, message, 0, 0);
    }
};

namespace {

using Status = LightingState::Status;

void UpdateAvailability(LightingState& state, const LightingController& controller) {
    bool any = false;
    for (int i = 0; i < kLightDeviceCount; ++i)
        any |= state.available[i] = controller.Available(static_cast<LightDevice>(i));
    if (!any)
        state.status = Status::Failed;
}

// Removes what is known about a device, or about some of its lights.
void Forget(LightingState& state, LightDevice device) {
    std::erase_if(state.colors, [&](const auto& entry) { return entry.first.first == device; });
    if (device == LightDevice::Keyboard)
        state.keyboardEffect.reset();
    else
        state.zoneEffects.clear();
}
void ForgetLights(LightingState& state, LightDevice device, const std::vector<BYTE>& ids) {
    if (device == LightDevice::Keyboard) {
        Forget(state, device);
        return;
    }
    for (const BYTE id : ids) {
        state.colors.erase({ device, id });
        state.zoneEffects.erase(id);
    }
}

void Execute(const LightingCommand& command, LightingController& controller, LightingState& state) {
    std::wstring errors;
    int changed = 0;
    const auto note = [&](LightDevice device, bool ok) {
        if (ok) {
            ++changed;
            return;
        }
        errors += (errors.empty() ? L"" : L" ") + controller.Error();
        Forget(state, device); // It may show anything now.
    };
    for (const auto device : { LightDevice::Keyboard, LightDevice::Chassis }) {
        std::vector<BYTE> ids;
        for (const auto& [owner, id] : command.lights)
            if (owner == device)
                ids.push_back(id);
        if (command.effect && !ids.empty()) {
            const bool ok = controller.SetEffect(device, ids, *command.effect);
            Log::Info(std::format(L"Lighting: effect {} (speed {}) for {}: {}.", EffectName(command.effect->type), command.effect->speed,
                DeviceName(device), ok ? L"sent" : L"failed"));
            if (ok) {
                ForgetLights(state, device, ids);
                if (device == LightDevice::Keyboard)
                    state.keyboardEffect = command.effect;
                else
                    for (const BYTE id : ids)
                        state.zoneEffects[id] = *command.effect;
            }
            note(device, ok);
            if (device == LightDevice::Keyboard)
                ++state.keyboardChanges;
        }
        if (command.color && command.overEffect) {
            if (device == LightDevice::Keyboard && !ids.empty()) {
                const bool ok = controller.SetKeysOverEffect(ids, *command.color);
                Log::Info(std::format(L"Lighting: color #{:02X}{:02X}{:02X} for {} Keyboard lights over the effect: {}.", command.color->r,
                    command.color->g, command.color->b, ids.size(), ok ? L"sent" : L"failed"));
                note(device, ok);
            }
        } else if (command.color) {
            if (!ids.empty()) {
                const bool ok = controller.SetColor(device, ids, *command.color);
                Log::Info(std::format(L"Lighting: color #{:02X}{:02X}{:02X} for {} {} lights: {}.", command.color->r, command.color->g,
                    command.color->b, ids.size(), DeviceName(device), ok ? L"sent" : L"failed"));
                if (ok && (device == LightDevice::Chassis || state.keyboardEffect)) // Turning a keyboard effect off affects all keys.
                    ForgetLights(state, device, ids);
                if (ok)
                    for (const BYTE id : ids)
                        state.colors[{ device, id }] = *command.color;
                note(device, ok);
                if (device == LightDevice::Keyboard)
                    ++state.keyboardChanges;
            }
        }
        if (command.brightness && controller.Available(device)) {
            const bool ok = controller.SetBrightness(device, *command.brightness);
            Log::Info(std::format(L"Lighting: brightness {}% for {}: {}.", *command.brightness, DeviceName(device), ok ? L"sent" : L"failed"));
            if (ok)
                state.brightness = command.brightness;
            note(device, ok);
        }
    }
    state.applied = errors.empty();
    state.status = Status::Ready;
    state.message = !errors.empty() ? errors : changed ? L"Applied." : L"Nothing to change.";
    if (!errors.empty())
        Log::Warning(L"Lighting: " + errors);
    UpdateAvailability(state, controller);
}

} // namespace

bool LightingSession::Start(std::function<std::unique_ptr<LightingController>()> create, HWND window, UINT message, std::vector<LightingCommand> first) {
    Stop();
    shared_ = std::make_shared<Shared>();
    shared_->create = std::move(create);
    shared_->window = window;
    shared_->message = message;
    shared_->first = std::move(first);
    shared_->state.status = Status::Working;
    shared_->state.message = L"Looking for lighting controllers...";
    auto* parameter = new std::shared_ptr<Shared>(shared_);
    thread_ = shared_->stop && shared_->work ? CreateThread(nullptr, 0, Run, parameter, 0, nullptr) : nullptr;
    if (!thread_) {
        delete parameter;
        shared_.reset();
        Log::Error(L"The lighting thread could not be started.");
        return false;
    }
    return true;
}

void LightingSession::Stop() {
    if (!thread_)
        return;
    SetEvent(shared_->stop);
    if (WaitForSingleObject(thread_, 5000) != WAIT_OBJECT_0)
        Log::Warning(L"The lighting thread is still waiting for a device; continuing without it.");
    CloseHandle(thread_);
    thread_ = nullptr;
    shared_.reset();
}

bool LightingSession::Send(LightingCommand command) {
    if (!shared_)
        return false;
    {
        const std::scoped_lock guard(shared_->lock);
        if (shared_->state.status != Status::Ready)
            return false;
        shared_->state.status = Status::Working;
        shared_->state.message = L"Sending...";
        shared_->command = std::move(command);
    }
    SetEvent(shared_->work);
    return true;
}

LightingState LightingSession::State() const {
    if (!shared_)
        return {};
    const std::scoped_lock guard(shared_->lock);
    return shared_->state;
}

DWORD WINAPI LightingSession::Run(void* parameter) {
    const std::unique_ptr<std::shared_ptr<Shared>> holder(static_cast<std::shared_ptr<Shared>*>(parameter));
    Shared& shared = **holder;
    LightingState state;
    try {
        const auto controller = shared.create();
        const bool open = controller->Open();
        state.status = open ? Status::Ready : Status::Failed;
        UpdateAvailability(state, *controller);
        state.message = !open ? controller->Error()
            : !state.available[static_cast<int>(LightDevice::Keyboard)] ? L"Ready. The keyboard controller was not found."
            : !state.available[static_cast<int>(LightDevice::Chassis)] ? L"Ready. The chassis controller was not found."
            : L"Ready. No light has been changed.";
        Log::Info(L"Lighting: " + state.message);
        if (state.status == Status::Ready && !shared.first.empty()) {
            state.status = Status::Working;
            state.message = L"Applying your last lighting...";
            shared.Publish(state);
            std::wstring errors;
            for (auto& command : shared.first) {
                if (WaitForSingleObject(shared.stop, 0) == WAIT_OBJECT_0)
                    return 0;
                std::erase_if(command.lights, [&](const auto& light) { return !state.available[static_cast<int>(light.first)]; });
                if (command.lights.empty() && !command.brightness)
                    continue; // Only for a device that is missing.
                Execute(command, *controller, state);
                if (!state.applied && errors.empty())
                    errors = state.message;
            }
            state.applied = errors.empty();
            state.message = errors.empty() ? L"Your last lighting was applied." : errors;
        }
        shared.Publish(state);

        const HANDLE events[] = { shared.stop, shared.work };
        while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            std::optional<LightingCommand> command;
            {
                const std::scoped_lock guard(shared.lock);
                command.swap(shared.command);
            }
            if (!command)
                continue;
            Execute(*command, *controller, state);
            shared.Publish(state);
        }
    } catch (const std::exception& error) {
        const std::string text = error.what();
        state.status = Status::Failed;
        state.message.assign(text.begin(), text.end());
        Log::Error(L"Lighting: " + state.message);
        shared.Publish(state);
    }
    return 0;
}
