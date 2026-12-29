#include "Startup.h"

#include <comdef.h>
#include <sddl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <taskschd.h>
#include <wtsapi32.h>
#include <wrl/client.h>

#include <format>
#include <vector>

#include "CommandLine.h"
#include "Log.h"

#pragma comment(lib, "taskschd.lib")
#pragma comment(lib, "comsuppw.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "wtsapi32.lib")

using Microsoft::WRL::ComPtr;

namespace Startup {
namespace {

constexpr wchar_t kTaskName[] = L"AlienTools Unified";
constexpr DWORD kHelperWaitMs = 30000;

struct ComScope {
    HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ~ComScope() {
        if (SUCCEEDED(result))
            CoUninitialize();
    }
};

HRESULT LastError() { return HRESULT_FROM_WIN32(GetLastError()); }

std::wstring ThisProgram() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}

std::wstring CopyPath() {
    const auto folder = CopyFolder();
    return folder.empty() ? folder : folder + L"\\alien-unified.exe";
}

bool Exists(const std::wstring& file) { return GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::optional<std::vector<char>> Contents(const std::wstring& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return std::nullopt;
    LARGE_INTEGER size{};
    std::optional<std::vector<char>> result;
    if (GetFileSizeEx(file, &size) && size.QuadPart < 64 * 1024 * 1024) {
        result.emplace(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        if (!ReadFile(file, result->data(), static_cast<DWORD>(result->size()), &read, nullptr) || read != result->size())
            result.reset();
    }
    CloseHandle(file);
    return result;
}

std::wstring UserSid() {
    std::wstring result;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return result;
    alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD size = 0;
    LPWSTR text = nullptr;
    if (GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size)
        && ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &text)) {
        result = text;
        LocalFree(text);
    }
    CloseHandle(token);
    return result;
}

// The user who is signed in. The installer can run as another administrator.
std::wstring SessionUserSid() {
    const auto query = [](WTS_INFO_CLASS what) {
        LPWSTR text = nullptr;
        DWORD bytes = 0;
        std::wstring result;
        if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, what, &text, &bytes)) {
            result = text;
            WTSFreeMemory(text);
        }
        return result;
    };
    const auto account = query(WTSDomainName) + L"\\" + query(WTSUserName);
    BYTE sid[SECURITY_MAX_SID_SIZE]{};
    DWORD sidSize = sizeof(sid), domainSize = 256;
    wchar_t domain[256]{};
    SID_NAME_USE type{};
    LPWSTR text = nullptr;
    if (!LookupAccountNameW(nullptr, account.c_str(), sid, &sidSize, domain, &domainSize, &type) || !ConvertSidToStringSidW(sid, &text))
        return UserSid();
    const std::wstring result = text;
    LocalFree(text);
    return result;
}

bool ValidSid(const std::wstring& text) {
    PSID sid = nullptr;
    if (!ConvertStringSidToSidW(text.c_str(), &sid))
        return false;
    LocalFree(sid);
    return text.starts_with(L"S-1-"); // Not an abbreviation, because the text also goes into the task's permissions.
}

HRESULT RootFolder(ComPtr<ITaskFolder>& folder) {
    ComPtr<ITaskService> service;
    HRESULT hr = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&service));
    if (SUCCEEDED(hr))
        hr = service->Connect(_variant_t(), _variant_t(), _variant_t(), _variant_t());
    return SUCCEEDED(hr) ? service->GetFolder(_bstr_t(L"\\"), &folder) : hr;
}

HRESULT CopyThisProgram() {
    const auto folder = CopyFolder(), target = CopyPath(), source = ThisProgram();
    if (folder.empty() || source.empty())
        return E_FAIL;
    if (!_wcsicmp(source.c_str(), target.c_str()))
        return S_OK;
    if (!CreateDirectoryW(folder.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) // Program Files gives it safe permissions.
        return LastError();
    const auto next = target + L".new";
    if (!CopyFileW(source.c_str(), next.c_str(), FALSE))
        return LastError();
    if (MoveFileExW(next.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return S_OK;
    const HRESULT hr = LastError();
    DeleteFileW(next.c_str());
    return hr;
}

HRESULT TurnOn(const std::wstring& userSid) {
    if (!ValidSid(userSid))
        return E_INVALIDARG;
    ComPtr<ITaskFolder> folder;
    HRESULT hr = RootFolder(folder);
    if (SUCCEEDED(hr))
        hr = CopyThisProgram();
    if (FAILED(hr))
        return hr;
    // Only administrators may change the task; the user may see it.
    const auto access = std::format(L"D:P(A;;FA;;;BA)(A;;FA;;;SY)(A;;FR;;;{})", userSid);
    ComPtr<IRegisteredTask> task;
    return folder->RegisterTask(_bstr_t(kTaskName), _bstr_t(TaskXml(userSid, CopyPath()).c_str()), TASK_CREATE_OR_UPDATE,
        _variant_t(), _variant_t(), TASK_LOGON_INTERACTIVE_TOKEN, _variant_t(access.c_str()), &task);
}

HRESULT TurnOff() {
    ComPtr<ITaskFolder> folder;
    HRESULT hr = RootFolder(folder);
    if (SUCCEEDED(hr))
        hr = folder->DeleteTask(_bstr_t(kTaskName), 0);
    if (FAILED(hr) && hr != HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND))
        return hr;
    if (Installed())
        return S_OK; // The installer's uninstaller removes the program.
    // Fails while the copy is running. The Settings page then says that it is still there.
    if (const auto copy = CopyPath(); !copy.empty() && DeleteFileW(copy.c_str()))
        RemoveDirectoryW(CopyFolder().c_str()); // Only if it is empty.
    return S_OK;
}

HRESULT Apply(bool on, const std::wstring& userSid) {
    const ComScope com;
    const HRESULT hr = on ? TurnOn(userSid) : TurnOff();
    const auto text = std::format(L"Start with Windows: turning {} {} (0x{:08X}).", on ? L"on" : L"off",
        SUCCEEDED(hr) ? L"succeeded" : L"failed", static_cast<unsigned>(hr));
    SUCCEEDED(hr) ? Log::Info(text) : Log::Error(text);
    return hr;
}

std::wstring Escape(const std::wstring& text) {
    std::wstring result;
    for (const wchar_t c : text)
        result += c == L'&' ? L"&amp;" : c == L'<' ? L"&lt;" : c == L'>' ? L"&gt;" : std::wstring(1, c);
    return result;
}

} // namespace

bool Installed() { return Exists(CopyFolder() + L"\\unins000.exe"); }

std::wstring CopyFolder() {
    std::wstring result;
    PWSTR base = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, KF_FLAG_DEFAULT, nullptr, &base)))
        result = std::wstring(base) + L"\\AlienTools Unified";
    CoTaskMemFree(base); // Required even on failure.
    return result;
}

// Without the settings below, the task would not start on battery, would end when the laptop is unplugged, and would
// end after three days. Task priority 7, the default, is below normal.
std::wstring TaskXml(const std::wstring& userSid, const std::wstring& program) {
    const auto user = Escape(userSid);
    return LR"(<?xml version="1.0" encoding="UTF-16"?>
<Task version="1.2" xmlns="http://schemas.microsoft.com/windows/2004/02/mit/task">
  <RegistrationInfo><Description>Starts AlienTools Unified in the notification area, with administrator rights.</Description></RegistrationInfo>
  <Triggers><LogonTrigger><Enabled>true</Enabled><UserId>)" + user + LR"(</UserId></LogonTrigger></Triggers>
  <Principals><Principal id="Author"><UserId>)" + user + LR"(</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>
  <Settings>
    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>
    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>
    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>
    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>
    <Priority>5</Priority>
  </Settings>
  <Actions Context="Author"><Exec><Command>)" + Escape(program) + LR"(</Command><Arguments>--tray</Arguments></Exec></Actions>
</Task>)";
}

State Read() {
    const ComScope com;
    State state;
    ComPtr<ITaskFolder> folder;
    ComPtr<IRegisteredTask> task;
    VARIANT_BOOL enabled = VARIANT_FALSE;
    state.on = SUCCEEDED(RootFolder(folder)) && SUCCEEDED(folder->GetTask(_bstr_t(kTaskName), &task))
        && SUCCEEDED(task->get_Enabled(&enabled)) && enabled == VARIANT_TRUE;
    const auto copy = CopyPath(), self = ThisProgram();
    state.copyExists = !copy.empty() && Exists(copy);
    state.installed = Installed();
    if (state.copyExists) {
        state.copyIsSame = !_wcsicmp(copy.c_str(), self.c_str());
        if (!state.copyIsSame) {
            const auto a = Contents(copy), b = Contents(self);
            state.copyIsSame = a && b && *a == *b;
        }
    }
    return state;
}

std::wstring Change(HWND owner, bool on) {
    HRESULT hr = S_OK;
    if (IsUserAnAdmin()) {
        hr = Apply(on, UserSid());
    } else {
        const auto program = ThisProgram(), arguments = std::format(L"--startup={} --user={}", on ? L"on" : L"off", UserSid());
        SHELLEXECUTEINFOW info{ sizeof(info) };
        info.fMask = SEE_MASK_NOCLOSEPROCESS;
        info.hwnd = owner;
        info.lpVerb = L"runas"; // Windows asks the user.
        info.lpFile = program.c_str();
        info.lpParameters = arguments.c_str();
        info.nShow = SW_HIDE;
        if (!ShellExecuteExW(&info)) {
            hr = LastError();
            Log::Warning(std::format(L"Start with Windows: not started as administrator (0x{:08X}).", static_cast<unsigned>(hr)));
            if (hr == HRESULT_FROM_WIN32(ERROR_CANCELLED))
                return L"Windows did not get permission, so nothing was changed.";
        } else if (info.hProcess) {
            DWORD code = static_cast<DWORD>(E_FAIL);
            if (WaitForSingleObject(info.hProcess, kHelperWaitMs) == WAIT_OBJECT_0)
                GetExitCodeProcess(info.hProcess, &code);
            else
                code = static_cast<DWORD>(HRESULT_FROM_WIN32(WAIT_TIMEOUT));
            CloseHandle(info.hProcess);
            hr = static_cast<HRESULT>(code);
        }
    }
    if (SUCCEEDED(hr))
        return {};
    if (hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) || hr == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED))
        return L"Windows refused access. If the copy in Program Files is running, close it, then try again.";
    return std::format(L"This could not be changed (error 0x{:08X}). The log has details.", static_cast<unsigned>(hr));
}

std::optional<int> RunHelper() {
    const auto action = CommandLine::Value(L"--startup=");
    if (!action)
        return std::nullopt;
    if (*action != L"on" && *action != L"off")
        return E_INVALIDARG;
    return Apply(*action == L"on", CommandLine::Value(L"--user=").value_or(SessionUserSid()));
}

} // namespace Startup
