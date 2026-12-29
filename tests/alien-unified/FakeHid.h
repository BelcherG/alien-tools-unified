#pragma once
#include <string>
#include <vector>

struct FakeHidDevice {
    std::string path;
    unsigned short vendor, product, usage, outputLength, featureLength;
};
extern std::vector<FakeHidDevice> g_hidDevices;
extern std::vector<std::string> g_hidOpened; // Paths opened.
extern unsigned long g_hidAccess;            // All access rights ever requested.
extern int g_hidOpenHandles;

// Asks the SDK copy inside the application to change colors. Returns true if any call claimed success.
bool TryHidWrites();
