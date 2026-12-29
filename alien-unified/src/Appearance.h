#pragma once
#include <windows.h>

#include <string>

// How the window looks. Kept in a small INI file.
struct Appearance {
    bool dark = true;
    bool aurora = true; // In dark mode, while the application is in focus.

    void Load(const std::wstring& file) {
        dark = GetPrivateProfileIntW(L"Appearance", L"Dark", dark, file.c_str()) != 0;
        aurora = GetPrivateProfileIntW(L"Appearance", L"Aurora", aurora, file.c_str()) != 0;
    }
    bool Save(const std::wstring& file) const {
        return WritePrivateProfileStringW(L"Appearance", L"Dark", dark ? L"1" : L"0", file.c_str())
            && WritePrivateProfileStringW(L"Appearance", L"Aurora", aurora ? L"1" : L"0", file.c_str());
    }
};
