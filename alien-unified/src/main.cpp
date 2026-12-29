// AlienTools Unified. Phase 3: read-only monitoring, and lighting control that the user turns on.
//
// It must not write to fans, power settings or the registry, and must not change lighting without a user action.
// Monitoring reaches hardware only through HardwareReader, lighting only through LightingController. Do not add engine classes here without
// checking their constructors: MonHelper and EventHandler apply settings when created.
// See docs/hardware-safety-audit.md and docs/lighting-safety-audit.md.

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <format>

#include "Log.h"
#include "ShellWindow.h"
#include "SingleInstance.h"
#include "version.h"

namespace {

// --simulate[=partial|fail|denied|unsupported] shows made-up readings, for testing without hardware.
std::optional<Simulation> SimulationFromCommandLine() {
    std::optional<Simulation> result;
    int count = 0;
    if (wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i) {
            const std::wstring_view argument = arguments[i];
            if (!argument.starts_with(L"--simulate"))
                continue;
            result = argument.ends_with(L"=partial") ? Simulation::PartialFailure
                : argument.ends_with(L"=fail") ? Simulation::AllFail
                : argument.ends_with(L"=denied") ? Simulation::AccessDenied
                : argument.ends_with(L"=unsupported") ? Simulation::Unsupported
                : Simulation::Normal;
        }
        LocalFree(arguments);
    }
    return result;
}

int Run(HINSTANCE instance, int showCommand) {
    const INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);

    ShellWindow shell(SimulationFromCommandLine());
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
    const SingleInstance guard;
    Log::Open(guard.IsPrimary());

    if (!guard.IsPrimary()) {
        const bool activated = SingleInstance::ActivateExisting(ShellWindow::kClassName);
        Log::Info(activated ? L"Already running; activated the existing window."
                            : L"Already running, but its window could not be activated.");
        Log::Close();
        return 0;
    }

    Log::Info(L"AlienTools Unified " ALIENUNIFIED_VERSION_TEXT L" started in Monitor Only mode.");
    const int result = Run(instance, showCommand);
    Log::Info(std::format(L"Exiting with code {}.", result));
    Log::Close();
    return result;
}
