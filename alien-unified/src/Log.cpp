#include "Log.h"

#include <windows.h>
#include <shlobj.h>

#include <format>

#include "CustomMutex.h" // Shared with upstream (Common/).

namespace Log {
namespace {

constexpr LONGLONG kMaxLogBytes = 1024 * 1024;

HANDLE g_file = INVALID_HANDLE_VALUE;
std::wstring g_directory;
CustomMutex g_lock;

std::wstring ResolveDirectory() {
    std::wstring result;
    PWSTR base = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &base)))
        result = std::wstring(base) + L"\\AlienToolsUnified\\logs";
    CoTaskMemFree(base); // Required even on failure.
    return result;
}

bool EnsureDirectory(const std::wstring& path) {
    const auto parent = path.substr(0, path.find_last_of(L'\\'));
    CreateDirectoryW(parent.c_str(), nullptr);
    return CreateDirectoryW(path.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}

void RotateIfLarge(const std::wstring& file) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data))
        return;
    const LARGE_INTEGER size{ { data.nFileSizeLow, static_cast<LONG>(data.nFileSizeHigh) } };
    if (size.QuadPart > kMaxLogBytes)
        MoveFileExW(file.c_str(), (file + L".1").c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::string ToUtf8(std::wstring_view text) {
    const int length = static_cast<int>(text.size());
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), length, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), length, result.data(), bytes, nullptr, nullptr);
    return result;
}

const wchar_t* LevelName(Level level) {
    switch (level) {
    case Level::Warning: return L"WARN ";
    case Level::Error: return L"ERROR";
    default: return L"INFO ";
    }
}

} // namespace

bool Open(bool allowRotate) {
    g_directory = ResolveDirectory();
    if (g_directory.empty() || !EnsureDirectory(g_directory))
        return false;
    const auto file = g_directory + L"\\alien-unified.log";
    if (allowRotate)
        RotateIfLarge(file);
    // Append-only access keeps lines whole if a second instance logs at the same time.
    g_file = CreateFileW(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return IsOpen();
}

void Close() {
    g_lock.lockWrite();
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
    g_lock.unlockWrite();
}

void Write(Level level, std::wstring_view text) {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    const auto line = std::format(L"{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} [{}:{}] {} {}\r\n",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
        GetCurrentProcessId(), GetCurrentThreadId(), LevelName(level), text);
    OutputDebugStringW(line.c_str());

    const auto utf8 = ToUtf8(line);
    g_lock.lockWrite();
    if (g_file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(g_file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    }
    g_lock.unlockWrite();
}

bool IsOpen() { return g_file != INVALID_HANDLE_VALUE; }

const std::wstring& Directory() { return g_directory; }

} // namespace Log
