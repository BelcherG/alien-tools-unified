#include "PowerRecord.h"

#include <algorithm>
#include <format>
#include <sstream>

namespace {
constexpr char kHeader[] = "AlienTools Unified power 1";
}

bool PowerRecord::Add(const HardwareSnapshot& s) {
    if (s.polling.polls == lastPoll_)
        return false;
    const bool next = s.polling.polls == lastPoll_ + 1;
    lastPoll_ = s.polling.polls;
    if (!s.power || !s.power->pluggedIn || !s.thermalMode || s.thermalMode != mode_ || !next) {
        // The mode may have changed at any time since the last reading, so this one is not used.
        window_.clear();
        mode_ = s.power && s.power->pluggedIn ? s.thermalMode : std::nullopt;
        return false;
    }
    window_.push_back(*s.power);
    if (window_.size() > kWindow)
        window_.erase(window_.begin());
    if (window_.size() < kWindow)
        return false;

    const auto average = [&](std::optional<int> PowerReading::*value) {
        int sum = 0;
        for (const auto& reading : window_) {
            if (!(reading.*value))
                return 0;
            sum += *(reading.*value);
        }
        return sum / kWindow;
    };
    ModePower mode = modes_[*mode_];
    mode.cpu = (std::max)(mode.cpu, average(&PowerReading::cpu));
    mode.gpu = (std::max)(mode.gpu, average(&PowerReading::gpu));
    if (const int limit = s.power->gpuLimit.value_or(0); limit > 0) {
        mode.gpuLimitLow = mode.gpuLimitLow ? (std::min)(mode.gpuLimitLow, limit) : limit;
        mode.gpuLimitHigh = (std::max)(mode.gpuLimitHigh, limit);
    }
    if (mode == modes_[*mode_])
        return false;
    modes_[*mode_] = mode;
    return true;
}

std::string PowerRecord::Format() const {
    std::string text = std::string(kHeader) + "\n";
    for (const auto& [code, m] : modes_)
        text += std::format("mode {} {} {} {} {}\n", code, m.cpu, m.gpu, m.gpuLimitLow, m.gpuLimitHigh);
    return text;
}

void PowerRecord::Parse(std::string_view text) {
    modes_.clear();
    std::istringstream lines{ std::string(text) };
    std::string line;
    if (!std::getline(lines, line) || line != kHeader)
        return;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        std::string name;
        int code = 0;
        ModePower m;
        const auto valid = [](int watts) { return watts >= 0 && watts < 1000; };
        if (in >> name >> code >> m.cpu >> m.gpu >> m.gpuLimitLow >> m.gpuLimitHigh && name == "mode" && code >= 0 && code <= 0xff
            && valid(m.cpu) && valid(m.gpu) && valid(m.gpuLimitLow) && valid(m.gpuLimitHigh) && m.gpuLimitLow <= m.gpuLimitHigh)
            modes_[code] = m;
    }
}

void PowerRecord::Load(const std::wstring& file) {
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return;
    std::string text(8 * 1024, '\0'); // Far more than all modes need.
    DWORD size = 0;
    if (ReadFile(handle, text.data(), static_cast<DWORD>(text.size()), &size, nullptr))
        Parse(std::string_view(text).substr(0, size));
    CloseHandle(handle);
}

bool PowerRecord::Save(const std::wstring& file) const {
    const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    const std::string text = Format();
    DWORD written = 0;
    const bool ok = WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) && written == text.size();
    CloseHandle(handle);
    return ok;
}
