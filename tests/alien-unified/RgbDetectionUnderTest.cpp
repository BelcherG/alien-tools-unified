// The application's detection code, including the real SDK, with fake USB devices.
#undef UNICODE
#undef _UNICODE
#include <windows.h>
#include <hidsdi.h>
#include <setupapi.h>

#include "FakeHidApi.h"

std::vector<FakeHidDevice> g_hidDevices;
std::vector<std::string> g_hidOpened;
unsigned long g_hidAccess = 0;
int g_hidOpenHandles = 0;

#include "../../alien-unified/src/RgbDetection.cpp"

bool TryHidWrites() {
    bool claimed = false;
    for (WORD vendor : { WORD(0x187c), WORD(0x0d62) }) {
        AlienRGB_SDK::Functions device;
        if (!device.AlienFXInitialize(vendor, 0)) return true; // The fake devices must be found for this test to mean anything.
        claimed |= device.Reset();
        // The one function that sends. UpdateColors is not checked: it reports success when there is nothing to send.
        claimed |= device.PrepareAndSend(vendor == 0x187c ? AlienRGB_SDK::COMMV4_control : AlienRGB_SDK::COMMV5_update);
    }
    return claimed;
}
