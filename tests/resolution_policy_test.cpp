#include "../src/lotd_config.hpp"
#include <cstdio>
#include <cstdlib>
void Check(bool ok, const char *message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}
int main() {
    using namespace lotd::resolution;
    Limits quest{{2112, 2304}, {16384, 16384}};
    Settings settings;
    auto out = Output(settings, quest, {1600, 1200});
    Check(out.width == 2112 && out.height == 2304, "runtime recommendation used unchanged");
    Limits highEnd{{4128, 4672}, {8192, 8192}};
    out = Output(settings, highEnd, {1600, 1200});
    Check(out.width == 4128 && out.height == 4672, "no fixed 2560 ceiling");
    settings.percent = 75;
    out = Output(settings, quest, {1600, 1200});
    Check(out.width == 1584 && out.height == 1728, "user scale follows headset recommendation");
    settings.mode = Mode::Original;
    settings.overrideSize = {3000, 3000};
    out = Output(settings, quest, {1600, 1200});
    Check(out.width == 1600 && out.height == 1200, "original ignores upscale size and percentage");
    settings.mode = Mode::FSR1;
    settings.overrideSize = {6000, 4000};
    Limits small{{1800, 2000}, {3000, 3000}};
    out = Output(settings, small, {1600, 1200});
    Check(out.width == 3000 && out.height == 2000, "runtime clamp preserves aspect ratio");
    wchar_t temp[MAX_PATH]{}, file[MAX_PATH]{};
    Check(GetTempPathW(MAX_PATH, temp) && GetTempFileNameW(temp, L"lot", 0, file), "temporary INI");
    WritePrivateProfileStringW(L"VR", L"EyeWidth", L"-1", file);
    WritePrivateProfileStringW(L"VR", L"EyeHeight", L"9999999999999999999999", file);
    WritePrivateProfileStringW(L"VR", L"Upscale", L"Original", file);
    auto config = lotd::config::Resolution(file);
    Check(config.mode == Mode::Original && config.overrideSize.width == 0 && config.overrideSize.height == 0,
          "malformed dimensions cannot become huge unsigned allocations");
    const std::wstring longPath = L"C:\\" + std::wstring(400, L'x') + L"\\runtime.json";
    WritePrivateProfileStringW(L"VR", L"RuntimeJson", longPath.c_str(), file);
    Check(lotd::config::Text(file, L"VR", L"RuntimeJson", L"") == longPath,
          "runtime JSON path is not silently truncated");
    DeleteFileW(file);
    std::puts("runtime eye sizing, original pixels, user scale and malformed INI guards passed");
}
