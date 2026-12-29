#include "SingleInstance.h"

SingleInstance::SingleInstance() {
    mutex_ = CreateMutexW(nullptr, FALSE, L"Local\\AlienToolsUnified.SingleInstance");
    // Without a handle (for example, access denied because an elevated copy owns the mutex),
    // assume another instance is running rather than risk two.
    primary_ = mutex_ && GetLastError() != ERROR_ALREADY_EXISTS;
}

SingleInstance::~SingleInstance() {
    if (mutex_)
        CloseHandle(mutex_);
}

bool SingleInstance::ActivateExisting(const wchar_t* windowClass) {
    // The first instance may still be creating its window.
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (const HWND window = FindWindowW(windowClass, nullptr)) {
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            AllowSetForegroundWindow(process);
            return PostMessageW(window, ActivateMessage(), 0, 0) != FALSE;
        }
        Sleep(100);
    }
    return false;
}

UINT SingleInstance::ActivateMessage() {
    static const UINT message = RegisterWindowMessageW(L"AlienToolsUnified.Activate");
    return message;
}
