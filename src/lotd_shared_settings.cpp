#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lotd_runtime.hpp"
#include "vr_mod_shared/ini.hpp"
#include "vr_mod_shared/window.hpp"
#include <bcrypt.h>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <memory>
#include <windows.h>
namespace {
using namespace VrModLauncher;
std::wstring folder, ini;
bool Exists(const std::wstring &path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
std::wstring DiscoverGame() {
    wchar_t drives[256]{};
    if (!GetLogicalDriveStringsW(256, drives))
        return {};
    for (auto drive = drives; *drive; drive += std::wcslen(drive) + 1) {
        if (GetDriveTypeW(drive) != DRIVE_FIXED)
            continue;
        auto path = std::wstring(drive) + L"Land Of The Dead\\System\\LOTD.exe";
        if (Exists(path))
            return path;
    }
    return {};
}
std::wstring Hash(const std::wstring &path) {
    HANDLE file =
        CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return {};
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    unsigned char digest[32]{}, bytes[65536]{};
    DWORD count = 0;
    bool good = false;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0) {
        if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
            good = true;
            for (;;) {
                if (!ReadFile(file, bytes, sizeof(bytes), &count, nullptr)) {
                    good = false;
                    break;
                }
                if (!count)
                    break;
                if (BCryptHashData(hash, bytes, count, 0) < 0) {
                    good = false;
                    break;
                }
            }
            if (good)
                good = BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0;
            BCryptDestroyHash(hash);
        }
        BCryptCloseAlgorithmProvider(algorithm, 0);
    }
    CloseHandle(file);
    std::wstring result;
    if (good)
        for (auto byte : digest) {
            wchar_t part[3]{};
            std::swprintf(part, 3, L"%02x", byte);
            result += part;
        }
    return result;
}
struct Setting {
    const wchar_t *id, *section, *key;
    double low, high;
    bool number;
};
const Setting schema[] = {{L"game", L"VR", L"GameExecutable", 0, 0, false},
                          {L"Backend", L"VR", L"Backend", 0, 0, false},
                          {L"runtime", L"VR", L"RuntimeJson", 0, 0, false},
                          {L"Upscale", L"VR", L"Upscale", 0, 0, false},
                          {L"ResolutionScalePercent", L"VR", L"ResolutionScalePercent", 50, 150, true},
                          {L"SharpenPercent", L"VR", L"SharpenPercent", 0, 100, true},
                          {L"EyeWidth", L"VR", L"EyeWidth", 0, 16384, true},
                          {L"EyeHeight", L"VR", L"EyeHeight", 0, 16384, true},
                          {L"TurnMode", L"Input", L"TurnMode", 0, 0, false},
                          {L"SmoothDegreesPerSecond", L"Input", L"SmoothDegreesPerSecond", 10, 360, true},
                          {L"SnapDegrees", L"Input", L"SnapDegrees", 10, 90, true},
                          {L"Deadzone", L"Input", L"Deadzone", .05, .8, true},
                          {L"RunToggle", L"Input", L"RunToggle", 0, 0, false},
                          {L"WeaponSelection", L"Input", L"WeaponSelection", 0, 0, false},
                          {L"MenuPointer", L"Input", L"MenuPointer", 0, 0, false},
                          {L"MeleeMode", L"Weapon", L"MeleeMode", 0, 0, false},
                          {L"MeleeMeshScalePct", L"Weapon", L"MeleeMeshScalePct", 35, 100, true},
                          {L"MeleeAssistRadiusCm", L"Weapon", L"MeleeAssistRadiusCm", 0, 25, true},
                          {L"ReticleScalePercent", L"Weapon", L"ReticleScalePercent", 10, 100, true},
                          {L"ReticleDistanceCm", L"Weapon", L"ReticleDistanceCm", 100, 1000, true},
                          {L"ReticleMode", L"Weapon", L"ReticleMode", 0, 0, false},
                          {L"ReloadDistanceCm", L"Weapon", L"ReloadDistanceCm", 20, 60, true},
                          {L"WorldScaleMode", L"Camera", L"WorldScaleMode", 0, 0, false},
                          {L"PlayerHeightCm", L"Camera", L"PlayerHeightCm", 140, 210, true},
                          {L"UnitsPerMeter", L"Camera", L"UnitsPerMeter", 10, 200, true},
                          {L"ModelScaleMode", L"Weapon", L"ModelScaleMode", 0, 0, false},
                          {L"ArmLengthCm", L"Weapon", L"ArmLengthCm", 45, 75, true},
                          {L"HandScalePercent", L"Weapon", L"HandScalePercent", 80, 160, true},
                          {L"MeleeLengthCm", L"Weapon", L"MeleeLengthCm", 70, 160, true},
                          {L"WheelActivation", L"Input", L"WheelActivation", 0, 0, false}};
void Changed(Model &m) {
    m.Get(L"UnitsPerMeter").enabled = m.Get(L"WorldScaleMode").value == L"Manual";
    m.Get(L"PlayerHeightCm").enabled = m.Get(L"WorldScaleMode").value == L"Auto";
    bool physical = m.Get(L"ModelScaleMode").value == L"Physical";
    m.Get(L"ArmLengthCm").enabled = m.Get(L"MeleeLengthCm").enabled = physical;
    m.Get(L"MeleeMeshScalePct").enabled = !physical;
    bool resized = m.Get(L"Upscale").value != L"Original";
    for (auto id : {L"ResolutionScalePercent", L"EyeWidth", L"EyeHeight"})
        m.Get(id).enabled = resized;
    m.Get(L"SharpenPercent").enabled = m.Get(L"Upscale").value == L"FSR1";
    m.Get(L"SmoothDegreesPerSecond").enabled = m.Get(L"TurnMode").value == L"Smooth";
    m.Get(L"SnapDegrees").enabled = m.Get(L"TurnMode").value == L"Snap";
}
bool Validate(Model &m, std::wstring &error) {
    if (!ValidateModel(m, error))
        return false;
    for (const auto &s : schema) {
        const auto &f = m.Get(s.id);
        if (!VrModIni::Scalar(f.value)) {
            error = L"Enter a single line for " + f.label;
            return false;
        }
        if (!s.number)
            continue;
        wchar_t *end = nullptr;
        double value = std::wcstod(f.value.c_str(), &end);
        if (f.value.empty() || end == f.value.c_str() || *end || !std::isfinite(value) || value < s.low ||
            value > s.high || (f.id != L"Deadzone" && std::floor(value) != value)) {
            error = L"Enter a valid number for " + f.label;
            return false;
        }
    }
    for (auto id : {L"game", L"runtime"})
        if (m.Get(id).value.find(L'"') != std::wstring::npos) {
            error = L"Remove quotation marks from the path.";
            return false;
        }
    return true;
}
bool Inspect(const Model &m, std::wstring &report) {
    const auto game = m.Get(L"game").value;
    const auto system = game.substr(0, game.find_last_of(L"\\/"));
    const std::pair<const wchar_t *, const wchar_t *> known[] = {
        {L"LOTD.exe", L"fd44b1ca8565519f3b368c59dc5dcbc7d88ed90c0385d0b9eee7d6adc8a88718"},
        {L"Core.dll", L"6e8f6fd5490b1d4142ccfa44efe419d123bad64e346c90dfa6cde750505c2a28"},
        {L"Engine.dll", L"7ae4f5c0281e801d21bc8f4564713b24f84ccee39e892b96b67109bc66bc9386"},
        {L"D3DDrv.dll", L"f1ac386cc303a6dad4f9d0527df9a5fe6fe54939823f3fa423c53e3652191013"}};
    bool okay = true;
    report = L"Land of the Dead VR setup check\r\n";
    for (const auto &f : known) {
        auto path = std::wstring(f.first) == L"LOTD.exe" ? game : system + L"\\" + f.first;
        bool match = !_wcsicmp(Hash(path).c_str(), f.second);
        report += std::wstring(f.first) +
                  (match ? L": supported version\r\n" : L": missing file or unsupported version\r\n");
        okay &= match;
    }
    for (auto f : {L"LOTDVRLauncher.exe", L"LOTDVRProbe.dll", L"LOTDVRHost.exe", L"openxr_loader.dll",
                   L"Start-VR.ps1", L"shaders\\upscale.hlsl"})
        if (!Exists(folder + L"\\" + f)) {
            report += L"Missing: " + std::wstring(f) + L"\r\n";
            okay = false;
        }
    std::wstring error;
    auto runtime = lotd::runtime::Resolve(m.Get(L"Backend").value, m.Get(L"runtime").value, error);
    report += L"OpenXR: " + (runtime.empty() ? error : runtime) +
              L"\r\nThis check verifies local files and the runtime manifest.\r\n";
    return okay && !runtime.empty();
}
bool Launch(const Model &m, std::wstring &report, std::function<void(const std::wstring &)> progress) {
    if (!Inspect(m, report))
        return false;
    auto script = folder + L"\\Start-VR.ps1";
    if (script.find(L'"') != std::wstring::npos) {
        report = L"Invalid mod directory.";
        return false;
    }
    wchar_t system[32768]{};
    if (!GetSystemDirectoryW(system, 32768))
        return false;
    auto exe = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring command = L"\"" + exe + L"\" -NoProfile -ExecutionPolicy Bypass -File \"" + script + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESHOWWINDOW;
    startup.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                        folder.c_str(), &startup, &process)) {
        report = L"Launch failed with Windows error " + std::to_wstring(GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    progress(L"Game running. Turn with the right stick or click it to recenter. "
             L"Open the weapon wheel with the right grip.");
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    report = code ? L"Launch failed. Check the host and adapter logs."
                  : L"Session ended. Logs are in the mod directory.";
    return code == 0;
}
Field F(const wchar_t *id, const wchar_t *label, Kind kind, const wchar_t *value, const wchar_t *help = L"",
        std::vector<std::wstring> choices = {}) {
    return {id, label, help, value, kind, std::move(choices), true};
}
App Application() {
    App app;
    app.id = L"LandOfTheDeadVR";
    app.title = L"Land of the Dead VR Settings";
    app.heading = L"Land of the Dead VR";
    app.description = L"Experimental stereo and motion controls";
    app.model.pages = {
        {L"connection",
         L"Game and headset",
         {F(L"game", L"LOTD.exe", Kind::File, L"", L"Select System\\LOTD.exe from your game installation."),
          F(L"Backend", L"Headset connection", Kind::Choice, L"Auto",
            L"Auto uses system OpenXR. Meta uses Link or Air Link. VDXR uses Virtual Desktop.",
            {L"Auto", L"Meta", L"VDXR", L"SteamVR", L"OpenXR"}),
          F(L"runtime", L"Custom OpenXR JSON", Kind::File, L"",
            L"Optional 64-bit runtime manifest for this mod."),
          F(L"limits", L"Settings", Kind::Note, L"Changes apply the next time you launch the game.")}},
        {L"image",
         L"Image",
         {F(L"WorldScaleMode", L"World scale", Kind::Choice, L"Auto",
            L"Auto uses player height. Manual uses the game units per meter below.", {L"Auto", L"Manual"}),
          F(L"PlayerHeightCm", L"Player height, cm (140-210)", Kind::Text, L"180",
            L"Sets the apparent world scale and converts eye separation to game units."),
          F(L"UnitsPerMeter", L"Game units per meter (Manual)", Kind::Text, L"50"),
          F(L"Upscale", L"Upscaling", Kind::Choice, L"FSR1",
            L"Original keeps source pixels. FSR1 scales and sharpens. Bilinear uses linear filtering.",
            {L"Original", L"FSR1", L"Bilinear"}),
          F(L"ResolutionScalePercent", L"Headset resolution, % (50-150)", Kind::Text, L"100",
            L"Percentage of the OpenXR runtime's recommended per-eye size."),
          F(L"SharpenPercent", L"FSR1 sharpening, % (0-100)", Kind::Text, L"35"),
          F(L"EyeWidth", L"Per-eye width override (0 = auto)", Kind::Text, L"0"),
          F(L"EyeHeight", L"Per-eye height override (0 = auto)", Kind::Text, L"0"),
          F(L"source", L"Capture size", Kind::Note, L"The capture limit is 1920 x 1920 pixels per eye.")}},
        {L"controls",
         L"Controls",
         {F(L"TurnMode", L"Turning", Kind::Choice, L"Smooth",
            L"Choose continuous or snap turning. Click the right stick to recenter.", {L"Smooth", L"Snap"}),
          F(L"SmoothDegreesPerSecond", L"Turn speed, degrees/sec (10-360)", Kind::Text, L"90"),
          F(L"SnapDegrees", L"Snap angle, degrees (10-90)", Kind::Text, L"30"),
          F(L"Deadzone", L"Stick dead zone (0.05-0.8)", Kind::Text, L"0.2"),
          F(L"RunToggle", L"Toggle run with left stick click", Kind::Boolean, L"1"),
          F(L"WeaponSelection", L"Weapon selection", Kind::Choice, L"Radial",
            L"Radial uses the stick to select, B to cancel, and A to change page. "
            L"Buttons uses grip + A/B.",
            {L"Radial", L"Buttons"}),
          F(L"WheelActivation", L"Weapon wheel activation", Kind::Choice, L"Hold",
            L"Toggle opens or closes with a grip press and equips with the trigger. "
            L"Hold opens while gripping and equips on release.",
            {L"Toggle", L"Hold"}),
          F(L"MenuPointer", L"Controller pointer in menus", Kind::Boolean, L"1")}},
        {L"weapons",
         L"Weapons",
         {F(L"ModelScaleMode", L"Arm and weapon scale", Kind::Choice, L"Physical",
            L"Physical uses sizes in centimeters. Legacy uses model scale percentages.",
            {L"Physical", L"Legacy"}),
          F(L"ArmLengthCm", L"Shoulder to wrist, cm (45-75)", Kind::Text, L"58"),
          F(L"HandScalePercent", L"Hand size, % (80-160)", Kind::Text, L"125",
            L"Scales hands and fingers around the grip point."),
          F(L"MeleeLengthCm", L"Shovel length, cm (70-160)", Kind::Text, L"125",
            L"Other tools scale in proportion to the shovel."),
          F(L"MeleeMode", L"Melee input", Kind::Choice, L"Hybrid",
            L"Hybrid uses motion and trigger attacks. Buttons uses trigger attacks. "
            L"Swing is a legacy name for Hybrid.",
            {L"Hybrid", L"Buttons", L"Swing"}),
          F(L"ReticleScalePercent", L"Muzzle marker size, % (10-100)", Kind::Text, L"50"),
          F(L"ReticleMode", L"Reticle", Kind::Choice, L"Stock",
            L"Stock uses the game reticle. RightEye and LeftEye show the muzzle marker in one eye. "
            L"Stereo places the marker on the hit surface. Fixed uses the depth below.",
            {L"Stock", L"RightEye", L"LeftEye", L"Stereo", L"Fixed"}),
          F(L"ReticleDistanceCm", L"Fixed reticle depth, cm (100-1000)", Kind::Text, L"300"),
          F(L"ReloadDistanceCm", L"Reload distance, cm (20-60)", Kind::Text, L"32"),
          F(L"MeleeMeshScalePct", L"Melee weapon scale, % (35-100)", Kind::Text, L"65",
            L"Tool scale in Legacy mode."),
          F(L"MeleeAssistRadiusCm", L"Melee contact assist, cm (0-25)", Kind::Text, L"12",
            L"Set to 0 to disable contact assist."),
          F(L"attacks", L"Attack animations", Kind::Note,
            L"Trigger attacks play the game animation before returning to controller tracking.")}},
        {L"support",
         L"Diagnostics",
         {F(L"logs", L"Log files", Kind::Note,
            L"Find the host log, adapter trace and melee CSV diagnostics in the mod directory.")}}};
    auto snapshots = std::make_shared<std::vector<VrModIni::File>>(1);
    std::wstring error;
    if (!VrModIni::Load(ini, snapshots->front(), error))
        throw std::runtime_error("Cannot read lotdvr.ini");
    for (const auto &s : schema) {
        auto &f = app.model.Get(s.id);
        f.value = VrModIni::Read(snapshots->front(), s.section, s.key, f.value);
    }
    if (app.model.Get(L"game").value.empty())
        app.model.Get(L"game").value = DiscoverGame();
    Changed(app.model);
    app.changed = Changed;
    app.validate = Validate;
    app.inspect = Inspect;
    app.launch = Launch;
    app.discover = DiscoverGame;
    app.save = [snapshots](Model &m, std::wstring &error) {
        if (!Validate(m, error))
            return false;
        auto updated = *snapshots;
        for (const auto &s : schema)
            VrModIni::Patch(updated.front(), s.section, s.key, m.Get(s.id).value);
        return VrModIni::Save(*snapshots, std::move(updated), error);
    };
    return app;
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    folder = VrModLauncher::PackageFolder();
    ini = folder + L"\\lotdvr.ini";
    int count = 0;
    auto args = CommandLineToArgvW(GetCommandLineW(), &count);
    bool selfTest = count == 3 && !std::wcscmp(args[1], L"--self-test"),
         check = count == 2 && !std::wcscmp(args[1], L"--check");
    bool privatePreview = count == 2 && !std::wcscmp(args[1], L"--ui-private-preview");
    if (count == 3 && (selfTest || !std::wcscmp(args[1], L"--config")))
        ini = args[2];
    if (args)
        LocalFree(args);
    try {
        auto app = Application();
        std::wstring error;
        if (privatePreview) {
            wchar_t desktop[128]{};
            DWORD bytes = 0;
            BOOL job = FALSE;
            if (!IsProcessInJob(GetCurrentProcess(), nullptr, &job) || !job ||
                !GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desktop,
                                           sizeof(desktop), &bytes) ||
                std::wcsncmp(desktop, L"LOTD-UI-", 8))
                return 6;
            app.id += L"-preview-" + std::to_wstring(GetCurrentProcessId());
        }
        if (selfTest) {
            app.model.Get(L"Upscale").value = L"Original";
            app.model.Get(L"ResolutionScalePercent").value = L"75";
            Changed(app.model);
            if (app.model.Get(L"EyeWidth").enabled || !app.save(app.model, error))
                return 2;
            VrModIni::File read;
            if (!VrModIni::Load(ini, read, error))
                return 3;
            if (VrModIni::Read(read, L"VR", L"Upscale", L"") != L"Original" ||
                VrModIni::Read(read, L"Keep", L"CustomValue", L"") != L"untouched")
                return 4;
            app.model.Get(L"Deadzone").value = L"nan";
            if (app.validate(app.model, error))
                return 5;
            return 0;
        }
        if (check) {
            bool okay = Inspect(app.model, error);
            FILE *f = _wfopen((folder + L"\\settings-check.txt").c_str(), L"wb");
            if (f) {
                int n = WideCharToMultiByte(CP_UTF8, 0, error.data(), int(error.size()), nullptr, 0, nullptr,
                                            nullptr);
                std::string text(n, 0);
                WideCharToMultiByte(CP_UTF8, 0, error.data(), int(error.size()), text.data(), n, nullptr,
                                    nullptr);
                std::fwrite(text.data(), 1, text.size(), f);
                std::fclose(f);
            }
            return okay ? 0 : 1;
        }
        return VrModLauncher::Run(instance, std::move(app), VrModLauncher::SmokeRequested());
    } catch (const std::exception &) {
        if (!selfTest && !check)
            MessageBoxW(nullptr, L"Could not read the settings file or open the settings window.",
                        L"Land of the Dead VR", MB_ICONERROR);
        return 2;
    }
}
