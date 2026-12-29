// Lighting tests: map, safety filter, the real SDK with fake USB devices, and the session thread.
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <set>

#include "FakeHid.h"
#include "LightingFilter.h"
#include "LightingSettings.h"

namespace {

void (*Check)(bool ok, const char* what);
using Bytes = std::vector<BYTE>;

const std::vector<FakeHidDevice> kDevices = {
    { "\\\\?\\hid#vid_046d&pid_c539#mouse", 0x046d, 0xc539, 2, 0, 0 },
    { "\\\\?\\hid#vid_187c&pid_0550#other", 0x187c, 0x0550, 1, 34, 0 }, // Same maker, other model: must not be opened.
    { "\\\\?\\HID#VID_187C&PID_0551#chassis", 0x187c, 0x0551, 1, 34, 0 },
    { "\\\\?\\hid#vid_0d62&pid_d2b0&mi_00#keys", 0x0d62, 0xd2b0, 6, 2, 0 },
    { "\\\\?\\hid#vid_0d62&pid_d2b0&mi_01#lights", 0x0d62, 0xd2b0, 0xcc, 0, 64 },
};
constexpr BYTE kChassisIds[] = { 0, 1, 2 };

Bytes Report(LightDevice device, std::initializer_list<BYTE> start) {
    Bytes report(start);
    report.resize(device == LightDevice::Keyboard ? 64 : 34);
    return report;
}
bool AllowedK(std::initializer_list<BYTE> start) { return IsAllowedLightingReport(LightDevice::Keyboard, Report(LightDevice::Keyboard, start)); }
bool AllowedC(std::initializer_list<BYTE> start) { return IsAllowedLightingReport(LightDevice::Chassis, Report(LightDevice::Chassis, start)); }
void Reset() {
    g_hidDevices = kDevices;
    g_hidOpened.clear();
    g_hidWrites = {};
}
bool OnlyAllowed() {
    return std::all_of(g_hidWrites.sent.begin(), g_hidWrites.sent.end(), [](const auto& r) {
        const bool keyboard = r.vendor == 0x0d62;
        return r.feature == keyboard && IsAllowedLightingReport(keyboard ? LightDevice::Keyboard : LightDevice::Chassis, r.bytes);
    });
}
void Print(const char* title) {
    printf("     %s\n", title);
    for (const auto& r : g_hidWrites.sent) {
        printf("       %04X:", r.vendor);
        size_t end = r.bytes.size();
        while (end > 1 && !r.bytes[end - 1]) --end;
        for (size_t i = 0; i < end; ++i) printf(" %02X", r.bytes[i]);
        puts("");
    }
}

std::set<int> MapKeys(const LightMap& map) {
    std::set<int> ids(map.unplacedKeys.begin(), map.unplacedKeys.end());
    for (const auto& zone : map.zones)
        if (zone.device == LightDevice::Keyboard) ids.insert(zone.lights.begin(), zone.lights.end());
    return ids;
}

void TestMap(const LightMap& map) {
    puts("\n[light map]");
    const auto find = [&](const wchar_t* name) {
        const auto it = std::find_if(map.zones.begin(), map.zones.end(), [&](const auto& z) { return z.name == name; });
        return it == map.zones.end() ? LightZone{} : *it;
    };
    Check(map.columns == 16 && map.rows == 6, "the keyboard is 16 by 6");
    Check(find(L"Esc").lights == Bytes{ 0 } && find(L"Esc").row == 0 && find(L"Esc").column == 0, "Esc is the first key");
    Check(find(L"Space").width == 5 && find(L"Backspace").lights == Bytes{ 34, 35 }, "wide keys have their width and all their lights");
    Check(find(L"'").lights == Bytes{ 72 } && find(L",").lights == Bytes{ 90 } && find(L"\\").width == 2, "quote and comma keys are read correctly");
    std::set<int> chassis;
    for (const auto& zone : map.zones)
        if (zone.device == LightDevice::Chassis) chassis.insert(zone.lights.begin(), zone.lights.end());
    Check(chassis == std::set<int>{ 0, 1, 2 } && find(L"Rear Alienhead").lights == Bytes{ 2 } && find(L"Power Button").lights.empty(),
        "chassis zones are 0, 1 and 2, without the power button");
    Check(find(L"Rear Stadium Top").lights == Bytes{ 0 } && find(L"Rear Stadium Bottom").lights == Bytes{ 1 }, "stadium zones match the laptop: 0 is the top, 1 the bottom");
    bool overlap = false;
    std::set<std::pair<int, int>> cells;
    for (const auto& zone : map.zones)
        for (int i = 0; i < zone.width; ++i) overlap |= !cells.insert({ zone.row, zone.column + i }).second;
    Check(!overlap, "no two zones overlap");
    printf("     %zu keyboard lights, %zu without a position\n", MapKeys(map).size(), map.unplacedKeys.size());
    Check(ParseLightMap("").Empty() && ParseLightMap("'3','Alienware m16R1'\n'2','0','16','7','Main'\n").Empty()
        && ParseLightMap("'3','Alienware m16R1'\n'2','0','999999','7','Main'\n").Empty() && ParseLightMap("'\n'3'\n','\n").Empty(), "damaged data gives an empty map");
}

void TestFilter(const LightMap& map) {
    puts("\n[lighting filter]");
    std::set<int> keys, first, second, animation;
    for (int i = 0; i < 256; ++i) {
        if (i < 255 && AllowedK({ 0xcc, 0x8c, 0x02, 0, static_cast<BYTE>(i + 1), 1, 2, 3 })) keys.insert(i);
    }
    Check(keys == MapKeys(map), "the allowed keys are exactly those on the map");

    // Every command byte with every following byte, and typical data after them.
    for (int command = 0; command < 256; ++command)
        for (int next = 0; next < 256; ++next) {
            const BYTE c = static_cast<BYTE>(command), n = static_cast<BYTE>(next);
            const std::initializer_list<BYTE> chassisData[] = { { 0, 3, c, n }, { 0, 3, c, n, 0, 1, 0 }, { 0, 3, c, 0, n, 0xff, 0xff }, { 0, 3, c, 9, 9, 9, 0, 1, n }, { 0, 3, c, 0, n, 0, 0x61 },
                { 0, 3, c, 1, 0, 1, n }, { 0, 3, c, n, 7, 0xd0, 0, 0xfa, 1, 2, 3 } };
            for (const auto& data : chassisData) if (AllowedC(data)) first.insert(command);
            const std::initializer_list<BYTE> keyboardData[] = { { 0xcc, c, n }, { 0xcc, c, n, 0xff }, { 0xcc, c, n, 0, 1, 9, 9, 9 }, { 0xcc, c, n, 0x9c, 50 },
                { 0xcc, c, n, 5, 0, 0, 1, 1, 1, 0, 1, 2, 3 } };
            for (const auto& data : keyboardData) if (AllowedK(data)) second.insert(command);
            if (command == 0x21 && AllowedC({ 0, 3, 0x21, 0, n, 0xff, 0xff })) animation.insert(next);
        }
    Check(first == std::set<int>{ 0x21, 0x23, 0x24, 0x26, 0x27 }, "chassis: only five commands of 256");
    Check(animation == std::set<int>{ 1, 3, 4 }, "chassis: only start, play and clear; save, default and startup are refused");
    Check(second == std::set<int>{ 0x80, 0x83, 0x8b, 0x8c, 0x93, 0x94 }, "keyboard: only six commands of 256");
    std::set<int> effects;
    for (int i = 0; i < 256; ++i)
        for (int mode = 0; mode < 256; ++mode)
            for (int last = 0; last < 256; ++last)
                if (AllowedK({ 0xcc, 0x80, static_cast<BYTE>(i), 5, 0, 0, 1, 1, 1, static_cast<BYTE>(mode), 0, 0, 0, 0, 0, 0, static_cast<BYTE>(last) })) effects.insert(i << 16 | mode << 8 | last);
    Check(effects == std::set<int>{ 0x20000, 0x30000, 0x30105, 0x80000, 0x90100, 0xa0000, 0xe0101 } && AllowedK({ 0xcc, 0x80, 1, 0xfe, 0, 0, 1, 1, 1 }), "keyboard: only the seven tested or recorded effects, and off");
    Check(!AllowedK({ 0xcc, 0x80, 2, 0, 0, 0, 1, 1, 1 }) && !AllowedK({ 0xcc, 0x80, 2, 11, 0, 0, 1, 1, 1 }) && !AllowedK({ 0xcc, 0x80, 2, 5, 1, 0, 1, 1, 1 })
        && !AllowedK({ 0xcc, 0x80, 2, 5, 0, 0, 1, 1, 1, 3 }), "keyboard: effect speed, color mode and fixed bytes are checked");
    Check(AllowedC({ 0, 3, 0x23, 1, 0, 1, 2 }) && !AllowedC({ 0, 3, 0x23, 1, 0, 1, 4 }) && !AllowedC({ 0, 3, 0x23, 1, 0, 2, 0, 1 }), "chassis: effects cannot select the power button");
    Check(!AllowedC({ 0, 3, 0x24, 3, 7, 0xd0, 0, 0xfa }) && !AllowedC({ 0, 3, 0x24, 2, 0, 50, 0, 0x0f }) && !AllowedC({ 0, 3, 0x24, 2, 0xff, 0xff, 0, 0x0f })
        && !AllowedC({ 0, 3, 0x24, 2, 7, 0xd0, 0, 5 }) && !AllowedC({ 0, 3, 0x24, 2, 7, 0xd0, 0, 0xfa }) && AllowedC({ 0, 3, 0x24, 2, 7, 0xd0, 0, 0x0f }), "chassis: effect type, duration and tempo are checked");
    bool saved = false;
    for (int slot = 0; slot < 0xffff; ++slot)
        for (BYTE action = 0; action < 9; ++action)
            saved |= AllowedC({ 0, 3, 0x21, 0, action, static_cast<BYTE>(slot >> 8), static_cast<BYTE>(slot) });
    Check(!saved, "chassis: all 65,535 saved slots are refused");
    Check(AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 3, 0, 1, 2 }) && AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 1, 4 }) && !AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 1, 4, 1 })
        && !AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 2, 0, 4 }) && !AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 1, 3 }) && !AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 1, 5 })
        && !AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 2, 1, 1 }) && !AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 0 }) && !AllowedC({ 0, 3, 0x27, 1, 2, 3, 0, 200 }),
        "chassis: a color for the power button only alone; other lights, repeated lights and wrong counts are refused");
    Check(AllowedC({ 0, 3, 0x26, 100, 0, 1, 2 }) && !AllowedC({ 0, 3, 0x26, 101, 0, 1, 2 }) && !AllowedC({ 0, 3, 0x26, 50, 0, 1, 4 }), "chassis: brightness limits");
    Check(!AllowedC({ 1, 3, 0x27, 1, 2, 3, 0, 1, 0 }) && !IsAllowedLightingReport(LightDevice::Chassis, Bytes{ 0, 3, 0x21 }) && !IsAllowedLightingReport(LightDevice::Keyboard, Bytes{}),
        "a wrong report ID or length is refused");
    Check(!AllowedK({ 0xcc, 0x8c, 0x02, 0, 1, 1, 1, 1, 0, 5 }) && !AllowedK({ 0xcc, 0x8c, 0x02 }), "keyboard: stray data and empty color lists are refused");
}

bool Sent(size_t at, std::initializer_list<BYTE> start) {
    return at < g_hidWrites.sent.size() && g_hidWrites.sent[at].bytes == Report(g_hidWrites.sent[at].feature ? LightDevice::Keyboard : LightDevice::Chassis, start);
}

void TestEffects() {
    puts("\n[effects with fake devices]");
    const LightColor red{ 255, 0, 0 }, blue{ 0, 0, 255 };
    const auto zone = [](int id) { return std::span(kChassisIds).subspan(id, 1); };
    Reset();
    const auto live = CreateLiveLighting();
    live->Open();
    g_hidWrites.status = 33; // Fixed, because the tests below clear the list of sent reports.
    Check(live->SetEffect(LightDevice::Chassis, zone(2), { LightEffectType::Breathing, red, blue, 7 }) && g_hidWrites.sent.size() == 5
        && Sent(2, { 0, 3, 0x23, 1, 0, 1, 2 }) && Sent(3, { 0, 3, 0x24, 2, 0x07, 0xd0, 0, 0x0f, 255, 0, 0, 2, 0x07, 0xd0, 0, 0x0f }), "breathing: color, then black, 2 seconds each");
    Print("Rear Alienhead breathing red:");
    g_hidWrites.sent.clear();
    Check(live->SetEffect(LightDevice::Chassis, zone(0), { LightEffectType::Spectrum, red, blue, 10 }) && g_hidWrites.sent.size() == 8
        && g_hidWrites.sent[2].bytes[6] == 0 && Sent(4, { 0, 3, 0x24, 2, 1, 0xf4, 0, 0x0f, 0, 255, 255, 2, 1, 0xf4, 0, 0x0f, 0, 0, 255, 2, 1, 0xf4, 0, 0x0f, 255, 0, 255 })
        && g_hidWrites.sent[5].bytes[6] == 2, "a second effect sends the first one again; six colors are complete");
    Print("then Rear Stadium Top spectrum:");
    g_hidWrites.sent.clear();
    Check(live->SetColor(LightDevice::Chassis, zone(1), blue) && g_hidWrites.sent.size() == 9 && Sent(7, { 0, 3, 0x27, 0, 0, 255, 0, 1, 1 }), "a color on another zone keeps both effects");
    g_hidWrites.sent.clear();
    Check(live->SetColor(LightDevice::Chassis, kChassisIds, blue) && g_hidWrites.sent.size() == 4, "a color ends the effects of its zones");
    for (const auto type : { LightEffectType::Pulse, LightEffectType::Morph, LightEffectType::Rainbow })
        for (int speed = 1; speed <= 10; ++speed)
            if (!live->SetEffect(LightDevice::Chassis, kChassisIds, { type, red, blue, speed })) Check(false, "a chassis effect was refused");

    g_hidWrites.sent.clear();
    const BYTE key[] = { 0 };
    Check(live->SetEffect(LightDevice::Keyboard, key, { LightEffectType::Morph, { 1, 2, 3 }, { 4, 5, 6 }, 8 }) && g_hidWrites.sent.size() == 4
        && Sent(2, { 0xcc, 0x80, 9, 3, 0, 0, 1, 1, 1, 1, 1, 2, 3, 4, 5, 6 }), "a keyboard effect sends its number, speed and two colors");
    Print("keyboard morph:");
    g_hidWrites.sent.clear();
    Check(live->SetEffect(LightDevice::Keyboard, key, { LightEffectType::Spectrum, red, blue, 5 }) && g_hidWrites.sent.size() == 4
        && Sent(2, { 0xcc, 0x80, 14, 6, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1 }), "keyboard spectrum: the bytes recorded from Alienware Command Center");
    g_hidWrites.sent.clear();
    Check(live->SetEffect(LightDevice::Keyboard, key, { LightEffectType::Rainbow, red, blue, 6 }) && g_hidWrites.sent.size() == 4
        && Sent(2, { 0xcc, 0x80, 3, 5, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 5 }), "keyboard rainbow: the bytes recorded from Alienware Command Center");
    g_hidWrites.sent.clear();
    Check(live->SetColor(LightDevice::Keyboard, key, red) && g_hidWrites.sent.size() == 9 && Sent(2, { 0xcc, 0x80, 1, 0xfe, 0, 0, 1, 1, 1 }), "a key color first turns the keyboard effect off");
    Print("then Esc to red:");
    g_hidWrites.sent.clear();
    Check(live->SetColor(LightDevice::Keyboard, key, red) && g_hidWrites.sent.size() == 5, "and only once");
    for (int i = 1; i < kLightEffectCount; ++i)
        for (int speed = 1; speed <= 10; ++speed)
            if (const auto type = static_cast<LightEffectType>(i); EffectSupported(type, LightDevice::Keyboard) && !live->SetEffect(LightDevice::Keyboard, key, { type, red, blue, speed }))
                Check(false, "a keyboard effect was refused");
    Check(OnlyAllowed() && live->Available(LightDevice::Keyboard) && live->Available(LightDevice::Chassis), "all effects at all speeds pass the filter");
    const BYTE powerButton[] = { 4 };
    g_hidWrites.sent.clear();
    Check(!live->SetEffect(LightDevice::Chassis, powerButton, { LightEffectType::Pulse, red, blue, 5 }) && OnlyAllowed(), "no effect on the power button");
}

void TestOneUpdate() {
    puts("\n[Rear lights and power button in one update]");
    Reset();
    const LightColor cyan{ 0, 255, 255 };
    const Bytes button = Report(LightDevice::Chassis, { 0, 3, 0x27, 0, 255, 255, 0, 1, 4 }), play = Report(LightDevice::Chassis, { 0, 3, 0x21, 0, 3, 0xff, 0xff });
    const auto plays = [&] { return std::count_if(g_hidWrites.sent.begin(), g_hidWrites.sent.end(), [&](const auto& r) { return r.bytes == play; }); };
    const auto endsWithButton = [&] {
        const auto& sent = g_hidWrites.sent;
        return sent.size() > 2 && sent[sent.size() - 2].bytes == button && sent.back().bytes == play && plays() == 1 && OnlyAllowed();
    };
    const auto live = CreateLiveLighting();
    live->Open();
    g_hidWrites.status = 1; // Clearing the list below would otherwise look like a controller that was reset.
    Check(live->SetColor(LightDevice::Chassis, kChassisIds, {}, cyan) && endsWithButton() && g_hidWrites.sent.size() == 5
        && Sent(2, { 0, 3, 0x27, 0, 0, 0, 0, 3, 0, 1, 2 }), "rear lights off and the power button color are shown together");
    Print("off and power button:");
    g_hidWrites.sent.clear();
    Check(live->SetEffect(LightDevice::Chassis, kChassisIds, { LightEffectType::Rainbow, {}, {}, 5 }, cyan) && endsWithButton(), "an effect and the power button color are shown together");
    Print("effect and power button:");
    g_hidWrites.sent.clear();
    const BYTE key[] = { 1 };
    Check(live->SetColor(LightDevice::Keyboard, key, cyan, cyan) && OnlyAllowed()
        && std::none_of(g_hidWrites.sent.begin(), g_hidWrites.sent.end(), [&](const auto& r) { return r.bytes == button; }), "the keyboard ignores it");
}

void TestLive(const LightMap& map) {
    puts("\n[SDK with fake devices]");
    Reset();
    {
        const auto live = CreateLiveLighting();
        Check(live->Open() && live->Available(LightDevice::Keyboard) && live->Available(LightDevice::Chassis), "both controllers open");
        Check(g_hidWrites.sent.empty(), "opening sends nothing");
        Check(std::all_of(g_hidOpened.begin(), g_hidOpened.end(), [](const auto& p) { return p.find("0551") != std::string::npos || p.find("d2b0") != std::string::npos; }),
            "no other device is opened");

        Check(live->SetColor(LightDevice::Chassis, std::span(kChassisIds, 1), { 10, 20, 30 }), "one chassis zone is set");
        const auto& sent = g_hidWrites.sent;
        Check(sent.size() == 4 && sent[2].bytes == Report(LightDevice::Chassis, { 0, 3, 0x27, 10, 20, 30, 0, 1, 0 })
            && sent[3].bytes == Report(LightDevice::Chassis, { 0, 3, 0x21, 0, 3, 0xff, 0xff }), "clear, start, color, play");
        Print("chassis color:");
        Check(sent.size() == 4 && sent[1].time - sent[0].time >= 60 && sent[3].time - sent[2].time >= 60, "commands are at least 60 ms apart");
        const auto last = sent.back().time;
        Check(live->SetColor(LightDevice::Chassis, kChassisIds, { 1, 2, 3 }) && g_hidWrites.sent[4].time - last >= 1000 && OnlyAllowed(), "the next change waits one second");

        g_hidWrites.sent.clear();
        Check(live->SetBrightness(LightDevice::Chassis, 100) && live->SetBrightness(LightDevice::Chassis, 0) && g_hidWrites.sent.size() == 2
            && g_hidWrites.sent[0].bytes == Report(LightDevice::Chassis, { 0, 3, 0x26, 0, 0, 3, 0, 1, 2 }) && g_hidWrites.sent[1].bytes[3] == 100, "chassis brightness leaves out the power button");
        Print("chassis brightness 100%, 0%:");

        g_hidWrites.sent.clear();
        const auto ids = MapKeys(map);
        Bytes keys;
        for (const int id : ids) keys.push_back(static_cast<BYTE>(id));
        Check(live->SetColor(LightDevice::Keyboard, std::span(keys).first(1), { 255, 0, 128 }) && OnlyAllowed(), "one key is set");
        Print("one key:");
        g_hidWrites.sent.clear();
        Check(live->SetColor(LightDevice::Keyboard, keys, { 255, 255, 255 }) && OnlyAllowed(), "all keys are set");
        std::set<int> seen;
        for (const auto& r : g_hidWrites.sent)
            if (r.bytes[1] == 0x8c && r.bytes[2] == 2)
                for (size_t i = 4; i < 64 && r.bytes[i]; i += 4) seen.insert(r.bytes[i] - 1);
        Check(seen == ids, "every key is sent once");
        g_hidWrites.sent.clear();
        Check(live->SetBrightness(LightDevice::Keyboard, 50) && OnlyAllowed(), "keyboard brightness is set");
        Print("keyboard brightness 50%:");
        bool exact = true;
        for (int percent = 0; percent <= 100; ++percent) {
            g_hidWrites.sent.clear();
            exact &= live->SetBrightness(LightDevice::Chassis, percent) && g_hidWrites.sent[0].bytes[3] == 100 - percent;
        }
        Check(exact, "every chassis brightness is exact");
    }
    Reset();
    {
        const auto live = CreateLiveLighting();
        live->Open();
        const BYTE powerButton[] = { 4 };
        Check(live->SetColor(LightDevice::Chassis, powerButton, { 1, 2, 3 }) && OnlyAllowed() && g_hidWrites.sent.size() == 4
            && Sent(0, { 0, 3, 0x21, 0, 4, 0xff, 0xff }) && Sent(1, { 0, 3, 0x21, 0, 1, 0xff, 0xff }) && Sent(2, { 0, 3, 0x27, 1, 2, 3, 0, 1, 4 }) && Sent(3, { 0, 3, 0x21, 0, 3, 0xff, 0xff }),
            "the power button gets a color only through the slot that is not saved");
        Print("power button:");
        const BYTE mixed[] = { 0, 4 };
        Check(!live->SetColor(LightDevice::Chassis, mixed, { 1, 1, 1 }) && live->Error().find(L"safety filter") != std::wstring::npos, "the power button is refused together with other lights");
        const auto count = g_hidWrites.sent.size();
        Check(!live->SetColor(LightDevice::Chassis, kChassisIds, { 1, 1, 1 }) && g_hidWrites.sent.size() == count && !live->Available(LightDevice::Chassis)
            && live->Available(LightDevice::Keyboard), "after a failure that device gets nothing more");
    }
    Check(g_hidOpenHandles == 0 && OnlyAllowed(), "devices are closed, and closing sends nothing");

    const auto fails = [](auto setup) {
        Reset();
        const auto live = CreateLiveLighting();
        if (!live->Open()) return false;
        setup();
        const auto start = g_hidWrites.clock;
        const bool ok = live->SetColor(LightDevice::Chassis, kChassisIds, { 1, 1, 1 });
        printf("     %ls (%llu ms simulated)\n", live->Error().c_str(), g_hidWrites.clock - start);
        return !ok && !live->Error().empty() && g_hidWrites.clock - start < 5000 && OnlyAllowed();
    };
    Check(fails([] { g_hidWrites.status = 34; }) && g_hidWrites.sent.empty(), "a controller that stays busy gives an error, not a hang");
    Reset();
    {
        const auto live = CreateLiveLighting();
        g_hidWrites.silent = true;
        Check(live->Open() && live->SetColor(LightDevice::Chassis, kChassisIds, { 1, 1, 1 }) && OnlyAllowed(), "a status of all zeros before the first command is accepted");
        const auto count = g_hidWrites.sent.size();
        Check(!live->SetColor(LightDevice::Chassis, kChassisIds, { 1, 1, 1 }) && g_hidWrites.sent.size() == count, "a status of all zeros after a command stops the next change");
    }
    Check(fails([] { g_hidWrites.statusFails = true; }) && g_hidWrites.sent.empty(), "a failed status query stops the change");
    Check(fails([] { g_hidWrites.failAfter = 2; }) && g_hidWrites.sent.size() == 2, "an unplugged controller stops the change");
    Reset();
    {
        const auto live = CreateLiveLighting();
        g_hidWrites.busyReads = 20;
        Check(live->Open() && live->SetColor(LightDevice::Chassis, kChassisIds, { 1, 1, 1 }), "a controller that is busy for a moment still works");
    }
    Reset();
    Check(!TryForbiddenLighting() && OnlyAllowed(), "saving, the power button, effects and unknown lights are stopped inside the SDK");
    Print("reached the device during those attempts:");
    Reset();
    g_hidDevices = { kDevices[0], kDevices[1], kDevices[3] };
    Check(!CreateLiveLighting()->Open(), "other devices do not count as controllers");
}

LightingState WaitFor(LightingSession& session, LightingState::Status status) {
    for (int i = 0; i < 200 && session.State().status != status; ++i) Sleep(10);
    return session.State();
}

void TestSession() {
    puts("\n[lighting session]");
    using Status = LightingState::Status;
    const LightKey key{ LightDevice::Keyboard, BYTE(0) }, zone{ LightDevice::Chassis, BYTE(1) };
    const LightColor red{ 255, 0, 0 };
    {
        Reset();
        LightingSession session;
        Check(session.State().status == Status::Off && !session.Send({ { key }, red, {}, {} }) && g_hidOpened.empty(), "off until started, and then commands are ignored");
        session.Start([] { return CreateLiveLighting(); }, nullptr, 0);
        auto state = WaitFor(session, Status::Ready);
        Check(state.status == Status::Ready && state.colors.empty() && g_hidWrites.sent.empty(), "starting sends nothing and knows no colors");
        Check(session.Send({ { key, zone }, red, {}, {} }), "a command is accepted");
        state = WaitFor(session, Status::Ready);
        Check(state.colors.size() == 2 && state.colors.at(zone) == red && OnlyAllowed(), "applied colors are remembered");
        session.Send({ { key, zone }, {}, {}, LightEffect{ LightEffectType::Pulse, red, red, 5 } });
        state = WaitFor(session, Status::Ready);
        Check(state.colors.empty() && state.keyboardEffect && state.keyboardEffect->type == LightEffectType::Pulse && state.zoneEffects.size() == 1, "effects replace the known colors");
        session.Send({ { key, zone }, red, {}, {} });
        state = WaitFor(session, Status::Ready);
        Check(state.colors.size() == 2 && !state.keyboardEffect && state.zoneEffects.empty(), "colors replace the effects");
        g_hidWrites.failAfter = 0;
        session.Send({ { zone }, red, {}, {} });
        state = WaitFor(session, Status::Ready);
        Check(state.colors.size() == 1 && !state.available[1] && state.available[0] && !state.message.empty(), "after a failure the device's colors are unknown again");
        session.Send({ {}, {}, 50, {} });
        state = WaitFor(session, Status::Failed);
        Check(state.status == Status::Failed && !session.Send({ { key }, red, {}, {} }), "with no device left, the session has failed");
        const auto count = g_hidWrites.sent.size();
        session.Stop();
        Check(!session.Active() && session.State().status == Status::Off && g_hidWrites.sent.size() == count, "stopping sends nothing");
    }
    for (const auto& [scenario, expected] : { std::pair{ LightingSimulation::Normal, Status::Ready }, { LightingSimulation::NoChassis, Status::Ready },
             { LightingSimulation::DeviceFails, Status::Ready }, { LightingSimulation::NoDevices, Status::Failed } }) {
        LightingSession session;
        session.Start([scenario] { return CreateSimulatedLighting(scenario); }, nullptr, 0);
        const auto state = WaitFor(session, expected);
        Check(state.status == expected && state.available[1] == (expected == Status::Ready && scenario != LightingSimulation::NoChassis), "simulated scenario starts as expected");
    }
}

void TestSettings(const LightMap& map) {
    puts("\n[last lighting]");
    using Status = LightingState::Status;
    const auto key = [](int id) { return LightKey{ LightDevice::Keyboard, static_cast<BYTE>(id) }; };
    const auto zone = [](int id) { return LightKey{ LightDevice::Chassis, static_cast<BYTE>(id) }; };
    LightingSettings saved;
    saved.control = saved.cooling = saved.modeLights = true;
    saved.brightness = 40;
    for (const int id : MapKeys(map)) saved.colors[key(id)] = { 0, 0, 255 };
    saved.colors[key(1)] = { 1, 171, 254 };
    saved.colors[zone(2)] = { 255, 0, 0 };
    saved.zoneEffects[0] = saved.zoneEffects[1] = { LightEffectType::Morph, { 1, 2, 3 }, { 4, 5, 6 }, 7 };
    const std::string text = FormatLighting(saved);
    Check(ParseLighting(text, map) == saved, "settings survive saving and loading");
    LightingSettings effect = saved;
    std::erase_if(effect.colors, [](const auto& c) { return c.first.first == LightDevice::Keyboard; });
    effect.keyboardEffect = LightEffect{ LightEffectType::Rainbow, {}, {}, 3 };
    Check(ParseLighting(FormatLighting(effect), map) == effect, "so does a keyboard effect");
    const std::string head = "AlienTools Unified lighting 1\n";
    Check(ParseLighting("", map) == LightingSettings{} && ParseLighting("something else\ncontrol 1\n", map) == LightingSettings{}
        && ParseLighting(head + "control 2\nbrightness 101\nbrightness -1\nkey 200 FF0000\nkey 0 FF00\nkey 0 -F0000\nzone 4 FF0000\nzone 256 FF0000\nzone-effect 4 1 5 000000 000000\n"
               "zone-effect 0 7 5 000000 000000\nzone-effect 0 1 11 000000 000000\nkeyboard-effect 99 5 0 0\nkeyboard-effect 0 5 000000 000000\n\n\xff\xfe", map) == LightingSettings{},
        "damaged or unknown entries are ignored, including the power button");

    Reset();
    {
        LightingSession session;
        session.Start([] { return CreateLiveLighting(); }, nullptr, 0, RestoreCommands(saved));
        const auto state = WaitFor(session, Status::Ready);
        LightingSettings after;
        after.control = after.cooling = after.modeLights = true;
        UpdateLighting(after, state);
        Check(state.applied && after == saved && OnlyAllowed(), "the last lighting is applied at the start, with allowed commands only");
        Check(!g_hidWrites.sent.empty() && (g_hidWrites.sent[0].bytes[1] == 0x83 || g_hidWrites.sent[0].bytes[2] == 0x26 || g_hidWrites.sent[2].bytes[1] == 0x83), "brightness comes first");
        Print("last lighting:");
        session.Send({ { zone(4) }, LightColor{ 0, 255, 0 }, {}, {} });
        LightingSettings again = after;
        UpdateLighting(again, WaitFor(session, Status::Ready));
        Check(again == saved, "the power button's color is not remembered");
    }
    Reset();
    {
        LightingSession session;
        session.Start([] { return CreateLiveLighting(); }, nullptr, 0, RestoreCommands(effect));
        const auto state = WaitFor(session, Status::Ready);
        Check(state.applied && state.keyboardEffect == effect.keyboardEffect && state.zoneEffects == effect.zoneEffects && OnlyAllowed(), "effects are applied too");
    }
    Reset();
    {
        LightingSession session;
        session.Start([] { return CreateLiveLighting(); }, nullptr, 0, RestoreCommands(saved));
        WaitFor(session, Status::Ready);
        std::set<BYTE> hidden(std::begin(kRearLights), std::end(kRearLights));
        session.Send(RearOffCommand());
        auto state = WaitFor(session, Status::Ready);
        LightingSettings after = saved;
        UpdateLighting(after, state, &hidden);
        Check(state.applied && state.zoneEffects.empty() && state.colors[zone(0)] == LightColor{} && state.colors[zone(2)] == LightColor{} && state.colors[key(1)] == LightColor{ 1, 171, 254 } && OnlyAllowed(),
            "on battery only the rear lights go off");
        Check(after == saved && hidden.size() == 3, "and what they showed before is still saved");
        for (auto& command : RearCommands(after)) {
            session.Send(command);
            state = WaitFor(session, Status::Ready);
            UpdateLighting(after, state, &hidden);
            Check(after == saved, "while they come back, nothing is lost");
        }
        Check(state.applied && hidden.empty() && state.zoneEffects == saved.zoneEffects && state.colors[zone(2)] == saved.colors[zone(2)] && OnlyAllowed(), "plugged in, the rear lights return");
        session.Send(RearOffCommand());
        state = WaitFor(session, Status::Ready);
        UpdateLighting(after, state);
        Check(after.zoneEffects.empty() && after.colors[zone(0)] == LightColor{}, "black chosen by the user is remembered");
    }
    Reset();
    g_hidWrites.failAfter = 3;
    {
        LightingSession session;
        session.Start([] { return CreateLiveLighting(); }, nullptr, 0, RestoreCommands(saved));
        const auto state = WaitFor(session, Status::Failed);
        Check(!state.applied && OnlyAllowed(), "a failure while applying is reported, so the settings are kept");
    }
    Reset();
    g_hidDevices = { kDevices[3], kDevices[4] };
    {
        LightingSession session;
        session.Start([] { return CreateLiveLighting(); }, nullptr, 0, RestoreCommands(saved));
        LightingSettings after = saved;
        const auto state = WaitFor(session, Status::Ready);
        UpdateLighting(after, state);
        Check(state.applied && after == saved, "a missing device keeps its saved settings");
    }
    Check(RestoreCommands({}).empty(), "without saved lighting nothing is sent");

    wchar_t folder[MAX_PATH]{};
    GetTempPathW(MAX_PATH, folder);
    const std::wstring file = std::wstring(folder) + L"alien-unified-test-lighting.txt";
    Check(LoadLighting(file + L".missing", map) == LightingSettings{} && SaveLighting(file, effect) && SaveLighting(file, saved) && LoadLighting(file, map) == saved
        && !SaveLighting(L"", saved), "the file is replaced and read back");
    DeleteFileW(file.c_str());
}

} // namespace

void RunLightingTests(void (*check)(bool ok, const char* what)) {
    Check = check;
    const LightMap map = LoadLightMap(GetModuleHandleW(nullptr));
    TestMap(map);
    TestFilter(map);
    TestOneUpdate();
    TestLive(map);
    TestEffects();
    TestSession();
    TestSettings(map);
}
