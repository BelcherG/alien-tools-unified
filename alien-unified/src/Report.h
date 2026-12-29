#pragma once
#include "Canvas.h"
#include "HardwareReader.h"

// Turns a snapshot into text for the Dashboard and the diagnostic report.

std::wstring FanSpeedText(const FanSensor& fan); // With the highest measured speed.
std::wstring PowerText(const PowerReading& power);
std::wstring StatusText(MonitorStatus status);
std::wstring ThermalModeName(int code);
CanvasContent DashboardContent(const HardwareSnapshot& snapshot);
std::wstring BuildReport(const HardwareSnapshot& snapshot, bool lightingControl = false, bool coolingControl = false);

// Writes the report as UTF-8. Returns a Windows error code; ERROR_SUCCESS means it was saved.
DWORD SaveReport(const std::wstring& path, const std::wstring& report);
