#include "SystemIdentity.h"

#include <vector>

namespace {

// Strings follow the fixed part of a structure. They are numbered from 1; 0 means none.
std::wstring TableString(std::span<const BYTE> strings, BYTE number) {
    size_t at = 0;
    for (BYTE current = 1; number && at < strings.size() && strings[at]; ++current) {
        std::wstring text;
        for (; at < strings.size() && strings[at]; ++at)
            text += static_cast<wchar_t>(strings[at]);
        if (current == number) {
            while (!text.empty() && text.back() == L' ')
                text.pop_back();
            return text;
        }
        ++at;
    }
    return {};
}

} // namespace

SystemIdentity ParseSmbios(std::span<const BYTE> table) {
    while (table.size() >= 4) {
        const BYTE type = table[0], length = table[1];
        if (length < 4 || length > table.size())
            break;
        const auto strings = table.subspan(length);
        if (type == 1 && length >= 6) // System information
            return { TableString(strings, table[4]), TableString(strings, table[5]) };
        size_t end = 0; // Two zero bytes end the strings.
        while (end + 1 < strings.size() && (strings[end] || strings[end + 1]))
            ++end;
        if (end + 2 > strings.size())
            break;
        table = strings.subspan(end + 2);
    }
    return {};
}

SystemIdentity ReadSystemIdentity() {
    constexpr size_t kHeader = 8; // Version fields and length, before the table itself.
    const UINT size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
    std::vector<BYTE> data(size);
    if (size <= kHeader || GetSystemFirmwareTable('RSMB', 0, data.data(), size) != size)
        return {};
    return ParseSmbios(std::span<const BYTE>(data).subspan(kHeader));
}
