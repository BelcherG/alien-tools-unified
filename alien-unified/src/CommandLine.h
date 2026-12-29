#pragma once
#include <windows.h>
#include <shellapi.h>

#include <optional>
#include <string>
#include <string_view>

namespace CommandLine {

// What follows prefix in the first argument that starts with it: Value(L"--wait-for=").
inline std::optional<std::wstring> Value(std::wstring_view prefix) {
    std::optional<std::wstring> result;
    int count = 0;
    if (wchar_t** arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        for (int i = 1; i < count && !result; ++i)
            if (const std::wstring_view argument = arguments[i]; argument.starts_with(prefix))
                result = argument.substr(prefix.size());
        LocalFree(arguments);
    }
    return result;
}

inline bool Has(std::wstring_view option) {
    const auto rest = Value(option);
    return rest && rest->empty();
}

} // namespace CommandLine
