#include "LightingSettings.h"

#include <algorithm>
#include <format>
#include <sstream>

namespace {

constexpr char kHeader[] = "AlienTools Unified lighting 1";

std::string Hex(LightColor c) { return std::format("{:02X}{:02X}{:02X}", c.r, c.g, c.b); }

bool ReadColor(std::istream& in, LightColor& color) {
    std::string text;
    if (!(in >> text) || text.size() != 6 || text.find_first_not_of("0123456789ABCDEFabcdef") != std::string::npos)
        return false;
    const auto value = std::stoul(text, nullptr, 16);
    color = { static_cast<BYTE>(value >> 16), static_cast<BYTE>(value >> 8), static_cast<BYTE>(value) };
    return true;
}

bool ReadEffect(std::istream& in, LightDevice device, LightEffect& effect) {
    int type = 0;
    if (!(in >> type >> effect.speed) || type <= 0 || type >= kLightEffectCount || effect.speed < 1 || effect.speed > 10)
        return false;
    effect.type = static_cast<LightEffectType>(type);
    return EffectSupported(effect.type, device) && ReadColor(in, effect.first) && ReadColor(in, effect.second);
}

bool OnMap(const LightMap& map, LightDevice device, int light) {
    return (device == LightDevice::Keyboard && std::find(map.unplacedKeys.begin(), map.unplacedKeys.end(), light) != map.unplacedKeys.end())
        || std::any_of(map.zones.begin(), map.zones.end(), [&](const LightZone& zone) {
               return zone.device == device && std::find(zone.lights.begin(), zone.lights.end(), light) != zone.lights.end();
           });
}

} // namespace

std::string FormatLighting(const LightingSettings& settings) {
    std::string text = std::format("{}\ncontrol {:d}\ncooling {:d}\nmodelights {:d}\n", kHeader, settings.control, settings.cooling, settings.modeLights);
    if (settings.brightness)
        text += std::format("brightness {}\n", *settings.brightness);
    const auto effect = [](const LightEffect& e) { return std::format("{} {} {} {}\n", static_cast<int>(e.type), e.speed, Hex(e.first), Hex(e.second)); };
    if (settings.keyboardEffect)
        text += "keyboard-effect " + effect(*settings.keyboardEffect);
    for (const auto& [zone, e] : settings.zoneEffects)
        text += std::format("zone-effect {} ", zone) + effect(e);
    for (const auto& [light, color] : settings.colors)
        text += std::format("{} {} {}\n", light.first == LightDevice::Keyboard ? "key" : "zone", light.second, Hex(color));
    return text;
}

LightingSettings ParseLighting(std::string_view text, const LightMap& map) {
    LightingSettings settings;
    std::istringstream lines{ std::string(text) };
    std::string line;
    if (!std::getline(lines, line) || line != kHeader)
        return settings;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string name;
        int number = 0;
        in >> name;
        if (name == "keyboard-effect") {
            if (LightEffect effect; ReadEffect(in, LightDevice::Keyboard, effect))
                settings.keyboardEffect = effect;
            continue;
        }
        if (!(in >> number))
            continue;
        if (name == "control") {
            settings.control = number == 1;
        } else if (name == "cooling") {
            settings.cooling = number == 1;
        } else if (name == "modelights") {
            settings.modeLights = number == 1;
        } else if (name == "brightness") {
            if (number >= 0 && number <= 100)
                settings.brightness = number;
        } else if (name == "zone-effect") {
            if (LightEffect effect; OnMap(map, LightDevice::Chassis, number) && ReadEffect(in, LightDevice::Chassis, effect))
                settings.zoneEffects[static_cast<BYTE>(number)] = effect;
        } else if (name == "key" || name == "zone") {
            const auto device = name == "key" ? LightDevice::Keyboard : LightDevice::Chassis;
            if (LightColor color; OnMap(map, device, number) && ReadColor(in, color))
                settings.colors[{ device, static_cast<BYTE>(number) }] = color;
        }
    }
    // A light has either a color or an effect.
    std::erase_if(settings.colors, [&](const auto& entry) {
        const auto& [device, light] = entry.first;
        return device == LightDevice::Keyboard ? settings.keyboardEffect.has_value() : settings.zoneEffects.contains(light);
    });
    return settings;
}

void UpdateLighting(LightingSettings& settings, const LightingState& state, std::set<BYTE>* hidden) {
    const LightingSettings before = settings;
    for (const auto device : { LightDevice::Keyboard, LightDevice::Chassis }) {
        if (!state.available[static_cast<int>(device)])
            continue;
        std::erase_if(settings.colors, [&](const auto& entry) { return entry.first.first == device; });
        for (const auto& [light, color] : state.colors)
            if (light.first == device && light != LightKey{ LightDevice::Chassis, kPowerButtonLight })
                settings.colors[light] = color;
        if (device == LightDevice::Keyboard)
            settings.keyboardEffect = state.keyboardEffect;
        else
            settings.zoneEffects = state.zoneEffects;
    }
    if (state.brightness)
        settings.brightness = state.brightness;
    if (!hidden || !state.available[static_cast<int>(LightDevice::Chassis)])
        return;
    for (auto it = hidden->begin(); it != hidden->end();) {
        const LightKey light{ LightDevice::Chassis, *it };
        const auto now = state.colors.find(light);
        if (now == state.colors.end() || now->second != LightColor{}) {
            it = hidden->erase(it);
            continue;
        }
        settings.colors.erase(light);
        if (const auto color = before.colors.find(light); color != before.colors.end())
            settings.colors.insert(*color);
        if (const auto effect = before.zoneEffects.find(*it); effect != before.zoneEffects.end())
            settings.zoneEffects.insert(*effect);
        ++it;
    }
}

std::vector<LightingCommand> RearCommands(const LightingSettings& settings) {
    LightingSettings rear;
    rear.zoneEffects = settings.zoneEffects;
    for (const auto& entry : settings.colors)
        if (entry.first.first == LightDevice::Chassis)
            rear.colors.insert(entry);
    return RestoreCommands(rear);
}

LightingCommand RearOffCommand() {
    LightingCommand command;
    for (const BYTE light : kRearLights)
        command.lights.push_back({ LightDevice::Chassis, light });
    command.color = LightColor{};
    return command;
}

std::vector<LightingCommand> RestoreCommands(const LightingSettings& settings) {
    std::vector<LightingCommand> commands;
    if (settings.brightness) // First, so that nothing lights up too brightly.
        commands.push_back({ {}, {}, settings.brightness, {} });
    if (settings.keyboardEffect)
        commands.push_back({ { { LightDevice::Keyboard, BYTE(0) } }, {}, {}, settings.keyboardEffect });
    // Lights with the same setting go together, which is faster.
    std::vector<std::pair<LightEffect, std::vector<LightKey>>> effects;
    for (const auto& [zone, effect] : settings.zoneEffects) {
        auto it = std::find_if(effects.begin(), effects.end(), [&](const auto& e) { return e.first == effect; });
        if (it == effects.end())
            it = effects.insert(it, { effect, {} });
        it->second.push_back({ LightDevice::Chassis, zone });
    }
    for (const auto& [effect, lights] : effects)
        commands.push_back({ lights, {}, {}, effect });
    std::vector<std::pair<LightColor, std::vector<LightKey>>> colors;
    for (const auto& [light, color] : settings.colors) {
        auto it = std::find_if(colors.begin(), colors.end(), [&](const auto& c) { return c.first == color; });
        if (it == colors.end())
            it = colors.insert(it, { color, {} });
        it->second.push_back(light);
    }
    for (const auto& [color, lights] : colors)
        commands.push_back({ lights, color, {}, {} });
    return commands;
}

LightingSettings LoadLighting(const std::wstring& file, const LightMap& map) {
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return {};
    std::string text(64 * 1024, '\0'); // Far more than all lights need.
    DWORD size = 0;
    const bool ok = ReadFile(handle, text.data(), static_cast<DWORD>(text.size()), &size, nullptr);
    CloseHandle(handle);
    return ok ? ParseLighting(std::string_view(text).substr(0, size), map) : LightingSettings{};
}

bool SaveLighting(const std::wstring& file, const LightingSettings& settings) {
    if (file.empty())
        return false;
    const std::wstring temporary = file + L".new"; // The old file stays until the new one is complete.
    const HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    const std::string text = FormatLighting(settings);
    DWORD written = 0;
    const bool ok = WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    CloseHandle(handle);
    return ok && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING);
}
