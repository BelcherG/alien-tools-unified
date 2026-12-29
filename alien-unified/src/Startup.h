#pragma once
#include <windows.h>

#include <optional>
#include <string>

// "Start with Windows as administrator": a scheduled task that runs when the user signs in.
//
// The task starts a copy in Program Files, because a program that runs as administrator without asking must not be in a
// folder where other programs can replace it. Reading the state changes nothing; the rest happens only when the user asks.
namespace Startup {

struct State {
    bool on = false;            // The task exists and is enabled.
    bool copyExists = false;    // In Program Files.
    bool copyIsSame = false;    // Same file contents as this program, or this program is the copy.
    bool installed = false;     // By the installer, which then owns the copy.
    bool operator==(const State&) const = default;
};
State Read();
bool Installed();
std::wstring CopyFolder(); // Empty if Windows does not say where Program Files is.

// Turns it on or off, or updates the copy if it is already on. Windows asks for permission if this program does not run
// as administrator. Returns why it failed, or an empty string.
std::wstring Change(HWND owner, bool on);

// Change starts this program as administrator with --startup=on or off. The installer does too, without --user.
// Returns the exit code if this is that program.
std::optional<int> RunHelper();

std::wstring TaskXml(const std::wstring& userSid, const std::wstring& program);

} // namespace Startup
