// AlienTools Unified. Read-only monitoring, and lighting and cooling control that the user turns on.
//
// It must not write to fan speeds, power settings or the registry, and must not change lighting or the thermal mode
// unless the user turned that on. Lighting control stays on across restarts and then applies the last lighting at
// startup; cooling control does not. Hardware is reached only through HardwareReader, LightingController and ThermalController. Do not add engine classes here without
// checking their constructors: MonHelper and EventHandler apply settings when created.
// See the safety audits in docs.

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

// --no-restore starts without applying the last lighting. The saved settings stay.
bool RestoreLighting() {
    bool restore = true;
    int count = 0;
    if (wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count; ++i)
            restore &= std::wstring_view(arguments[i]) != L"--no-restore";
        LocalFree(arguments);
    }
    return restore;
}

// "Restart as administrator" starts this copy with --wait-for=<process ID>, so the old copy can close first.
void WaitForPreviousCopy() {
    int count = 0;
    if (wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        constexpr std::wstring_view kOption = L"--wait-for=";
        for (int i = 1; i < count; ++i)
            if (std::wstring_view(arguments[i]).starts_with(kOption))
                if (const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, wcstoul(arguments[i] + kOption.size(), nullptr, 10))) {
                    WaitForSingleObject(process, 15000);
                    CloseHandle(process);
                }
        LocalFree(arguments);
    }
}

int Run(HINSTANCE instance, int showCommand) {
    const INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&controls);

    ShellWindow shell(SimulationFromCommandLine(), RestoreLighting());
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
    WaitForPreviousCopy();
    const SingleInstance guard;
    Log::Open(guard.IsPrimary());

    if (!guard.IsPrimary()) {
        const bool activated = SingleInstance::ActivateExisting(ShellWindow::kClassName);
        Log::Info(activated ? L"Already running; activated the existing window."
                            : L"Already running, but its window could not be activated.");
        Log::Close();
        return 0;
    }

    Log::Info(L"AlienTools Unified " ALIENUNIFIED_VERSION_TEXT L" started.");
    const int result = Run(instance, showCommand);
    Log::Info(std::format(L"Exiting with code {}.", result));
    Log::Close();
    return result;
}
