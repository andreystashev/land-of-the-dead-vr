#pragma once
#include <windows.h>
#include <algorithm>
#include <cerrno>
#include <cwchar>
#include <string>
#include "lotd_resolution.hpp"

namespace lotd::config {
inline std::wstring Text(const wchar_t *path, const wchar_t *section, const wchar_t *key,
                         const wchar_t *fallback) {
    // Runtime manifests and game paths can exceed a short scalar buffer.
    for (DWORD capacity = 256; capacity <= 32768; capacity *= 2) {
        std::wstring value(capacity, L'\0');
        DWORD count = GetPrivateProfileStringW(section, key, fallback, value.data(), capacity, path);
        if (count < capacity - 1) {
            value.resize(count);
            return value;
        }
    }
    return fallback;
}
inline unsigned Number(const wchar_t *path, const wchar_t *section, const wchar_t *key, unsigned fallback,
                       unsigned low, unsigned high) {
    const auto value = Text(path, section, key, L"");
    if (value.empty())
        return fallback;
    wchar_t *end = nullptr;
    errno = 0;
    long n = std::wcstol(value.c_str(), &end, 10);
    return !errno && end != value.c_str() && !*end && n >= 0 ? std::clamp<unsigned>(unsigned(n), low, high)
                                                             : fallback;
}
inline resolution::Settings Resolution(const wchar_t *path) {
    resolution::Settings out;
    auto mode = Text(path, L"VR", L"Upscale", L"FSR1");
    if (!_wcsicmp(mode.c_str(), L"Original") || !_wcsicmp(mode.c_str(), L"Off"))
        out.mode = resolution::Mode::Original;
    else if (!_wcsicmp(mode.c_str(), L"Bilinear"))
        out.mode = resolution::Mode::Bilinear;
    out.percent = Number(path, L"VR", L"ResolutionScalePercent", 100, 50, 150);
    out.overrideSize = {Number(path, L"VR", L"EyeWidth", 0, 0, 16384),
                        Number(path, L"VR", L"EyeHeight", 0, 0, 16384)};
    return out;
}
inline const char *ModeName(resolution::Mode mode) {
    return mode == resolution::Mode::Original ? "Original (1:1 captured pixels)"
           : mode == resolution::Mode::FSR1   ? "FSR 1 EASU + RCAS"
                                              : "Bilinear";
}
} // namespace lotd::config
