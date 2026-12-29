#pragma once
// Fake WMI firmware interface that records every call. Nothing here reaches real hardware.
#include <windows.h>
#include <wbemcli.h>

#include <map>
#include <string>
#include <vector>

struct FakeFirmware {
    struct Call {
        std::wstring method;
        DWORD args;
        auto operator<=>(const Call&) const = default;
    };
    // Behavior
    bool classExists = true, methodExists = true, hasInstance = true, connects = true;
    bool endlessResources = false;
    HRESULT classResult = S_OK, enumResult = S_OK, callResult = S_OK;
    bool failReadings = false;        // Temperatures, fan speeds and mode return -1.
    int mode = 0xa0, gameShift = 0;   // gameShift: -1 as if the firmware does not know it.
    bool ignoreModes = false;         // Mode commands succeed but change nothing.
    int failModeReadsAfter = -1;      // Number of mode reads that still work.
    std::map<DWORD, int> overrides;   // Thermal_Information result by packed argument.
    // Observations
    std::vector<Call> calls;
    int liveObjects = 0;
    void Reset() { *this = {}; }
};
extern FakeFirmware g_firmware;

HRESULT CreateFakeLocator(REFIID iid, void** object);
IWbemServices* CreateFakeServices();
IWbemClassObject* CreateFakeArguments(DWORD args);
