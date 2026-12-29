// AlienTools Unified. Phase 1: application shell only.
//
// This executable must not write to hardware, power settings or the registry.
// It does not link the lighting or fan SDKs. Do not add engine classes here without
// checking their constructors: MonHelper and EventHandler apply settings when created.

#include <windows.h>
#include <commctrl.h>

#include <format>

#include "Log.h"
#include "ShellWindow.h"
#include "SingleInstance.h"

namespace {

int Run(HINSTANCE instance, int showCommand) {
    const INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&controls);

    ShellWindow shell;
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

    Log::Info(L"AlienTools Unified 0.1.0 started in Monitor Only mode.");
    const int result = Run(instance, showCommand);
    Log::Info(std::format(L"Exiting with code {}.", result));
    Log::Close();
    return result;
}
