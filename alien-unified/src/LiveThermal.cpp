// Changes the thermal mode through the upstream SDK. Every firmware call passes ThermalFilter.
// The SDK's SetGMode and GetGMode are not used: SetGMode sends the same toggle for "on" and "off",
// and GetGMode reports a failed read as "on".

#include "ThermalController.h"

#include <format>

#include "FirmwareFilter.h"
#include "ThermalFilter.h"

#pragma warning(push)
#pragma warning(disable : 4201) // Unnamed structs in the SDK header.
#include "alienfan-SDK.h" // Last: it defines "byte" and opens namespace std.
#pragma warning(pop)

namespace {

constexpr BYTE kReadGameShift = 8; // Command number in the SDK's alienfan-controls.h.

class LiveThermal final : public ThermalController {
public:
    ~LiveThermal() override {
        control_.reset();
        if (comReady_)
            CoUninitialize();
    }

    bool Open() override {
        comReady_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        // As in LiveReader: normal COM security before the SDK asks for none. Has no effect if it is already set.
        CoInitializeSecurity(nullptr, -1, nullptr, nullptr, RPC_C_AUTHN_LEVEL_DEFAULT, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE, nullptr);
        control_ = std::make_unique<AlienFan_SDK::Control>();
        if (!control_->m_WbemServices) {
            error_ = L"Could not connect to the firmware interface through WMI.";
            return false;
        }
        guard_ = new FirmwareFilter(control_->m_WbemServices,
            [this](std::wstring_view method, DWORD args) { return IsAllowedThermalCall(method, args, modes_); });
        control_->m_WbemServices = guard_; // The SDK releases it.
        const bool supported = control_->Probe(false); // The mode list is still empty, so nothing can be set yet.
        if (supported)
            for (const BYTE mode : control_->powers)
                if (IsAutomaticMode(mode))
                    modes_.push_back(mode);
        if (modes_.empty()) {
            error_ = guard_->AccessDenied() ? L"Windows denied access to the firmware interface."
                : supported ? L"The firmware lists no thermal modes." : L"The Alienware firmware interface was not found.";
            return false;
        }
        return true;
    }

    std::vector<int> Modes() const override { return modes_; }

    std::optional<int> Mode() override {
        const int mode = control_->GetPower(true);
        return mode >= 0 && mode <= 0xff ? std::optional<int>(mode) : std::nullopt;
    }
    std::optional<bool> GameShift() override {
        const int status = control_->CallWMIMethod(kReadGameShift);
        return status == 0 || status == 1 ? std::optional<bool>(status == 1) : std::nullopt;
    }
    bool SetMode(int mode) override { return Sent(control_->SetPower(static_cast<BYTE>(mode))); }
    std::wstring Error() const override { return error_; }

private:
    bool Sent(int result) {
        if (result >= 0)
            return true;
        error_ = guard_->LastError() != S_OK ? std::format(L"The command failed (0x{:08X}).", static_cast<unsigned>(guard_->LastError()))
                                             : std::wstring(L"The firmware refused the command.");
        return false;
    }

    bool comReady_ = false;
    std::unique_ptr<AlienFan_SDK::Control> control_;
    FirmwareFilter* guard_ = nullptr; // Owned by control_.
    std::vector<int> modes_;
    std::wstring error_;
};

} // namespace

std::unique_ptr<ThermalController> CreateLiveThermal() { return std::make_unique<LiveThermal>(); }
