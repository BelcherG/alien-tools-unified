#pragma once
#include <windows.h>

#include <span>
#include <string_view>

// The only firmware calls cooling control may make: the monitoring reads, setting an automatic mode that this
// computer lists, and reading the G-Mode status. Switching G-Mode, Manual mode, fan speed, CPU temperature limit, memory profile and everything unknown are refused.
bool IsAllowedThermalCall(std::wstring_view method, DWORD args, std::span<const int> listedModes);
