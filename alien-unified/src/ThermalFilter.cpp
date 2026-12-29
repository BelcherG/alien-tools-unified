#include "ThermalFilter.h"

#include <algorithm>

#include "FirmwareFilter.h"
#include "ThermalController.h"

bool IsAllowedThermalCall(std::wstring_view method, DWORD args, std::span<const int> listedModes) {
    if (IsReadOnlyFirmwareCall(method, args))
        return true;
    if (method == L"GameShiftStatus") // 2 reads the status. 1 toggles G-Mode.
        return args == 0x02;
    if (method != L"Thermal_Control" || LOBYTE(LOWORD(args)) != 0x01 || HIWORD(args))
        return false;
    const int mode = HIBYTE(LOWORD(args));
    return IsAutomaticMode(mode) && std::find(listedModes.begin(), listedModes.end(), mode) != listedModes.end();
}
