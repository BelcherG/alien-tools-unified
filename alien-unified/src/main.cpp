// AlienTools Unified. Read-only monitoring, and lighting and cooling control that the user turns on.
//
// It must not write to fan speeds, power settings or the registry, and must not change lighting or the thermal mode
// unless the user turned that on. Both kinds of control stay on across restarts: the last lighting is applied at startup,
// the thermal mode is not. Hardware is reached only through HardwareReader, LightingController and ThermalController.
// Starting with Windows (Startup.h) is set up only when the user asks.
// Do not add engine classes here without checking their constructors: MonHelper and EventHandler apply settings when created.
// See the safety audits in docs.

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <format>

#include "CommandLine.h"
#include "Log.h"
#include "ShellWindow.h"
#include "SingleInstance.h"
#include "Startup.h"
#include "version.h"

namespace {

// --simulate[=partial|fail|denied|unsupported] shows made-up readings, for testing without hardware.
std::optional<Simulation> SimulationFromCommandLine() {
    const auto scenario = CommandLine::Value(L"--simulate");
    if (!scenario)
        return std::nullopt;
    return scenario == L"=partial" ? Simulation::PartialFailure
        : scenario == L"=fail" ? Simulation::AllFail
        : scenario == L"=denied" ? Simulation::AccessDenied
        : scenario == L"=unsupported" ? Simulation::Unsupported
        : Simulation::Normal;
}

// "Restart as administrator" starts this copy with --wait-for=<process ID>, so the old copy can close first.
void WaitForPreviousCopy() {
    const auto id = CommandLine::Value(L"--wait-for=");
    if (!id)
        return;
    if (const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(id->c_str(), nullptr, 10))) {
        WaitForSingleObject(process, 15000);
        CloseHandle(process);
    }
}

// --no-restore starts without applying the last lighting; the saved settings stay. --tray starts without showing the window.
int Run(HINSTANCE instance, int showCommand, bool tray) {
    const INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&controls);

    ShellWindow shell(SimulationFromCommandLine(), !CommandLine::Has(L"--no-restore"), tray);
    if (!shell.Create(instance, showCommand)) {
        MessageBoxW(nullptr, L"AlienTools Unified could not start. See the diagnostic log for details.",
            L"AlienTools Unified", MB_OK | MB_ICONERROR);
        return 1;
    }

    MSG message{};
    BOOL received = FALSE;
    while ((received = GetMessageW(&message, nullptr, 0, 0)) != 0) {
        if (received == -1) {
            Log::Error(std::format(L"Message loop failed ({}).", GetLastError()));
            return 1;
        }
        if (!IsDialogMessageW(shell.Window(), &message)) { // Tab, arrow and Alt-key navigation.
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return static_cast<int>(message.wParam);
}

} // namespace

int APIENTRY wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int showCommand) {
    if (CommandLine::Value(L"--startup=")) { // Started by the Settings page, as administrator, only for this.
        Log::Open(false);
        const int result = Startup::RunHelper().value_or(1);
        Log::Close();
        return result;
    }
    WaitForPreviousCopy();
    const bool tray = CommandLine::Has(L"--tray");
    const SingleInstance guard;
    Log::Open(guard.IsPrimary());

    if (!guard.IsPrimary()) {
        const bool activated = !tray && SingleInstance::ActivateExisting(ShellWindow::kClassName);
        Log::Info(tray ? L"Already running; nothing to do." : activated ? L"Already running; activated the existing window."
                            : L"Already running, but its window could not be activated.");
        Log::Close();
        return 0;
    }

    Log::Info(L"AlienTools Unified " ALIENUNIFIED_VERSION_TEXT L" started.");
    const int result = Run(instance, showCommand, tray);
    Log::Info(std::format(L"Exiting with code {}.", result));
    Log::Close();
    return result;
}
