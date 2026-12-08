#pragma once
#include <windows.h>
#include <string>

inline std::wstring moduleDirectory(HMODULE module = nullptr) {
    std::wstring filename(MAX_PATH, L'\0');
    while (filename.size() <= 32768) {
        const DWORD length = GetModuleFileNameW(module, filename.data(), static_cast<DWORD>(filename.size()));
        if (!length) return {};
        if (length < filename.size()) {
            filename.resize(length);
            const auto slash = filename.find_last_of(L"\\/");
            return slash == std::wstring::npos ? L"" : filename.substr(0, slash + 1);
        }
        if (filename.size() == 32768) return {};
        filename.resize(filename.size() < 16384 ? filename.size() * 2 : 32768);
    }
    return {};
}
