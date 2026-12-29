#include "LightMap.h"

#include <algorithm>
#include <charconv>

#include "resource.h"

namespace {

constexpr std::string_view kSection = "Alienware m16R1";
constexpr int kPowerButtonFlag = 1; // ALIENRGB_FLAG_POWER in the SDK.
constexpr int kChassisLights = 3;   // 0, 1 and 2. Light 4 is the power button.

// Names as seen on the laptop in the live test. The upstream file has 0 and 1 the other way round (Tron Bottom, Tron Top).
constexpr const wchar_t* kChassisNames[kChassisLights] = { L"Rear Stadium Top", L"Rear Stadium Bottom", L"Rear Alienhead" };

// Fields look like 'a','b'. A name can itself be a quote or a comma, so split only on the full separator.
std::vector<std::string_view> Fields(std::string_view line) {
    std::vector<std::string_view> fields;
    if (line.size() < 2 || line.front() != '\'' || line.back() != '\'')
        return fields;
    line = line.substr(1, line.size() - 2);
    for (;;) {
        const size_t end = line.find("','");
        fields.push_back(line.substr(0, end));
        if (end == std::string_view::npos)
            return fields;
        line.remove_prefix(end + 3);
    }
}

int Number(std::string_view text) {
    int value = -1;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc() && result.ptr == text.data() + text.size() ? value : -1;
}

} // namespace

const wchar_t* DeviceName(LightDevice device) { return device == LightDevice::Keyboard ? L"Keyboard" : L"Chassis"; }

LightMap ParseLightMap(std::string_view csv) {
    LightMap map;
    struct Loose {
        BYTE id;
        std::wstring name;
    };
    std::vector<Loose> loose;
    std::vector<int> chassis;
    bool inSection = false;
    int device = -1; // LightDevice, or -1 for a device this application does not use.

    while (!csv.empty()) {
        const size_t end = csv.find('\n');
        std::string_view line = csv.substr(0, end);
        csv.remove_prefix(end == std::string_view::npos ? csv.size() : end + 1);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        const auto f = Fields(line);
        if (f.size() < 2)
            continue;
        const int kind = Number(f[0]);
        if (kind == 3) { // Computer model.
            if (inSection)
                break;
            inSection = f[1] == kSection;
        } else if (!inSection) {
            continue;
        } else if (kind == 2 && f.size() >= 4 && Number(f[1]) == 0) { // Main grid.
            map.columns = Number(f[2]);
            map.rows = Number(f[3]);
            if (map.columns < 1 || map.columns > 64 || map.rows < 1 || map.rows > 64)
                return {};
        } else if (kind == 0 && f.size() >= 3) { // Device.
            device = -1;
            for (const auto candidate : { LightDevice::Keyboard, LightDevice::Chassis })
                if (Number(f[1]) == DeviceId(candidate).vendor && Number(f[2]) == DeviceId(candidate).product)
                    device = static_cast<int>(candidate);
        } else if (kind == 1 && f.size() >= 4 && device >= 0) { // Light.
            const int id = Number(f[1]), data = Number(f[2]);
            if (id < 0 || id > 254 || data < 0)
                return {};
            if (data & kPowerButtonFlag)
                continue;
            if (static_cast<LightDevice>(device) == LightDevice::Chassis) {
                if (id < kChassisLights)
                    chassis.push_back(id);
                continue;
            }
            LightZone zone;
            zone.name.assign(f[3].begin(), f[3].end());
            zone.lights.push_back(static_cast<BYTE>(id));
            int first = -1, last = -1;
            for (size_t i = 4; i + 1 < f.size(); i += 2) {
                const int cell = Number(f[i + 1]);
                if (Number(f[i]) != 0 || cell < 0 || cell >= map.columns * map.rows)
                    continue;
                first = first < 0 ? cell : (std::min)(first, cell);
                last = (std::max)(last, cell);
            }
            if (first < 0 || first / map.columns != last / map.columns) {
                loose.push_back({ static_cast<BYTE>(id), zone.name });
                continue;
            }
            zone.column = first % map.columns;
            zone.row = first / map.columns;
            zone.width = last - first + 1;
            map.zones.push_back(std::move(zone));
        }
    }
    if (map.zones.empty() || chassis.size() != kChassisLights)
        return {};

    // A second light of a wide key has the same name but no position.
    for (const auto& light : loose) {
        const auto zone = std::find_if(map.zones.begin(), map.zones.end(), [&](const auto& z) { return z.name == light.name; });
        if (zone == map.zones.end())
            map.unplacedKeys.push_back(light.id);
        else
            zone->lights.push_back(light.id);
    }

    // The first grid row holds only the power button. Reading order suits keyboard navigation.
    const int top = std::min_element(map.zones.begin(), map.zones.end(), [](const auto& a, const auto& b) { return a.row < b.row; })->row;
    map.rows -= top;
    for (auto& zone : map.zones)
        zone.row -= top;
    std::sort(map.zones.begin(), map.zones.end(), [](const auto& a, const auto& b) { return a.row != b.row ? a.row < b.row : a.column < b.column; });

    // Chassis zones are drawn in their own row below the keyboard.
    std::sort(chassis.begin(), chassis.end());
    for (const int id : chassis)
        map.zones.push_back({ LightDevice::Chassis, kChassisNames[id], { static_cast<BYTE>(id) }, id, map.rows, 1 });
    return map;
}

LightMap LoadLightMap(HINSTANCE instance) {
    const HRSRC resource = FindResourceW(instance, MAKEINTRESOURCEW(IDR_DEVICES), MAKEINTRESOURCEW(10)); // RT_RCDATA
    const HGLOBAL data = resource ? LoadResource(instance, resource) : nullptr;
    const char* text = data ? static_cast<const char*>(LockResource(data)) : nullptr;
    return text ? ParseLightMap({ text, SizeofResource(instance, resource) }) : LightMap{};
}
