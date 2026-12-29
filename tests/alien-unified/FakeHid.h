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

// Reports sent by the lighting code. Time is simulated.
struct FakeHidWrites {
    struct Report {
        unsigned short vendor;
        bool feature;
        unsigned long long time;
        std::vector<unsigned char> bytes;
    };
    std::vector<Report> sent;
    int status = -1;           // Of the chassis controller: 34 busy, -1 repeats the last command, or zeros before the first.
    bool silent = false;       // Always reports zeros.
    int busyReads = 0;         // Report "busy" this many times first.
    bool statusFails = false;
    int failAfter = -1;        // Number of reports accepted before sending fails.
    unsigned long long clock = 1000;
};
extern FakeHidWrites g_hidWrites;

// SDK functions that save to the device or change the power button, and effects outside the allowed values. Returns true if any reported success.
bool TryForbiddenLighting();
void RunLightingTests(void (*check)(bool ok, const char* what));
