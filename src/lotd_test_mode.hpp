#pragma once
#include <windows.h>
#include <string>
namespace lotd_test {
inline bool Enabled(const wchar_t *ini) {
    if (!ini || GetPrivateProfileIntW(L"Diagnostics", L"AutomatedTest", 0, ini) != 1)
        return false;
    auto active = reinterpret_cast<int (*)()>(
        GetProcAddress(GetModuleHandleW(L"LOTDBackground.dll"), "LOTD_BackgroundActive"));
    if (active && active() == 1)
        return true; // The import shim verifies exact private EXE, desktop and owned job.
    wchar_t exe[32768]{}, own[32768]{};
    HMODULE module = GetModuleHandleW(L"LOTDVRProbe.dll");
    if (!module || !GetModuleFileNameW(nullptr, exe, 32768) || !GetModuleFileNameW(module, own, 32768))
        return false;
    std::wstring root = own;
    for (int i = 0; i < 2; ++i) {
        auto slash = root.find_last_of(L"\\/");
        if (slash == std::wstring::npos)
            return false;
        root.resize(slash);
    }
    root += L"\\prototype\\test-install\\System\\LOTD.exe";
    return _wcsicmp(exe, root.c_str()) == 0;
}
} // namespace lotd_test
