#pragma once
#include <string>
#include <string_view>

// Diagnostic log: %LOCALAPPDATA%\AlienToolsUnified\logs\alien-unified.log (UTF-8).
// Logging never stops the application: if the file is unavailable, lines still go to the debugger.
namespace Log {

enum class Level { Info, Warning, Error };

// Opens the log. Only the primary instance may rotate an oversized file.
bool Open(bool allowRotate);
void Close();

void Write(Level level, std::wstring_view text);
inline void Info(std::wstring_view text) { Write(Level::Info, text); }
inline void Warning(std::wstring_view text) { Write(Level::Warning, text); }
inline void Error(std::wstring_view text) { Write(Level::Error, text); }

bool IsOpen();
const std::wstring& Directory(); // Empty if it could not be resolved.

} // namespace Log
