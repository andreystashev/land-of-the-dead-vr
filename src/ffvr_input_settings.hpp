#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "ffvr_input.hpp"
#include <cerrno>
#include <cwchar>
#include <cwctype>
#include <string>
#include <windows.h>

namespace ffvr::input {
struct Profile {
    Settings settings{};
    Context context = Context::Menu;
    bool enabled = true;
    float yawCountsPerRadian = 0, pitchCountsPerRadian = 0;
    bool unverifiedWasdTemplate = false;
};
inline std::wstring UpperTrim(std::wstring text) {
    const auto first = text.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos)
        return {};
    text = text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
    for (auto &ch : text)
        ch = static_cast<wchar_t>(std::towupper(ch));
    return text;
}
inline unsigned ParseKey(std::wstring text, unsigned fallback = 0) {
    text = UpperTrim(text);
    if (text.empty() || text == L"NONE" || text == L"OFF" || text == L"0")
        return 0;
    if (text.size() == 1 && ((text[0] >= L'A' && text[0] <= L'Z') || (text[0] >= L'1' && text[0] <= L'9')))
        return static_cast<unsigned>(text[0]);
    struct Name {
        const wchar_t *text;
        unsigned key;
    };
    constexpr Name names[] = {
        {L"SPACE", VK_SPACE},    {L"CTRL", VK_CONTROL},   {L"CONTROL", VK_CONTROL},  {L"SHIFT", VK_SHIFT},
        {L"ALT", VK_MENU},       {L"TAB", VK_TAB},        {L"ENTER", VK_RETURN},     {L"ESC", VK_ESCAPE},
        {L"ESCAPE", VK_ESCAPE},  {L"LEFT", VK_LEFT},      {L"RIGHT", VK_RIGHT},      {L"UP", VK_UP},
        {L"DOWN", VK_DOWN},      {L"BACKSPACE", VK_BACK}, {L"CAPSLOCK", VK_CAPITAL}, {L"LCTRL", VK_LCONTROL},
        {L"RCTRL", VK_RCONTROL}, {L"LSHIFT", VK_LSHIFT},  {L"RSHIFT", VK_RSHIFT},    {L"LALT", VK_LMENU},
        {L"RALT", VK_RMENU},     {L"HOME", VK_HOME},      {L"END", VK_END},          {L"PAGEUP", VK_PRIOR},
        {L"PAGEDOWN", VK_NEXT},  {L"INSERT", VK_INSERT},  {L"DELETE", VK_DELETE}};
    for (const auto &name : names)
        if (text == name.text)
            return name.key;
    if (text[0] == L'F' && text.size() <= 3) {
        wchar_t *tail = nullptr;
        const long number = std::wcstol(text.c_str() + 1, &tail, 10);
        if (*tail == 0 && number >= 1 && number <= 24)
            return VK_F1 + static_cast<unsigned>(number - 1);
    }
    wchar_t *tail = nullptr;
    errno = 0;
    const int base = text.size() > 2 && text[0] == L'0' && text[1] == L'X' ? 16 : 10;
    const long key = std::wcstol(text.c_str(), &tail, base);
    return errno == 0 && tail != text.c_str() && *tail == 0 && key >= 0 && key <= 255
               ? static_cast<unsigned>(key)
               : fallback;
}
inline std::wstring ReadInput(const wchar_t *path, const wchar_t *key, const wchar_t *fallback = L"") {
    wchar_t buffer[256]{};
    GetPrivateProfileStringW(L"Input", key, fallback, buffer,
                             static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])), path);
    return buffer;
}
inline float ReadInputNumber(const wchar_t *path, const wchar_t *key, float fallback, float minimum,
                             float maximum) {
    const auto text = UpperTrim(ReadInput(path, key));
    if (text.empty())
        return fallback;
    wchar_t *tail = nullptr;
    errno = 0;
    const float value = std::wcstof(text.c_str(), &tail);
    if (errno != 0 || tail == text.c_str() || *tail != 0 || !std::isfinite(value))
        return fallback;
    return std::clamp(value, minimum, maximum);
}
inline bool ReadInputBool(const wchar_t *path, const wchar_t *key, bool fallback) {
    const auto text = UpperTrim(ReadInput(path, key));
    if (text == L"1" || text == L"TRUE" || text == L"YES" || text == L"ON")
        return true;
    if (text == L"0" || text == L"FALSE" || text == L"NO" || text == L"OFF")
        return false;
    return fallback;
}
inline Profile LoadProfile(const wchar_t *path) {
    Profile out;
    out.enabled = ReadInputBool(path, L"Enabled", true);
    const auto context = UpperTrim(ReadInput(path, L"Context", L"Menu"));
    out.context = context == L"GAMEPLAY"    ? Context::Gameplay
                  : context == L"CINEMATIC" ? Context::Cinematic
                  : context == L"SUSPENDED" ? Context::Suspended
                                            : Context::Menu;
    out.unverifiedWasdTemplate = UpperTrim(ReadInput(path, L"BindingTemplate")) == L"UNVERIFIEDWASD";
    auto &settings = out.settings;
    if (out.unverifiedWasdTemplate)
        settings.bindings = Bindings::WasdTemplate();
    settings.deadzone = ReadInputNumber(path, L"Deadzone", 0.2f, 0.05f, 0.8f);
    settings.triggerPress = ReadInputNumber(path, L"TriggerPress", 0.55f, 0.1f, 1.f);
    settings.triggerRelease =
        ReadInputNumber(path, L"TriggerRelease", 0.35f, 0.f, settings.triggerPress - 0.01f);
    settings.snapRadians = UpperTrim(ReadInput(path, L"TurnMode", L"Smooth")) == L"SMOOTH"
                               ? 0.f
                               : ReadInputNumber(path, L"SnapDegrees", 30.f, 1.f, 90.f) * 0.01745329252f;
    settings.smoothRadiansPerSecond =
        ReadInputNumber(path, L"SmoothDegreesPerSecond", 90.f, 1.f, 360.f) * 0.01745329252f;
    settings.headRelativeMovement = ReadInputBool(path, L"HeadRelativeMovement", true);
    settings.runToggle = ReadInputBool(path, L"RunToggle", true);
    settings.radialWeapons = UpperTrim(ReadInput(path, L"WeaponSelection", L"Radial")) != L"BUTTONS";
    settings.wheelToggle = UpperTrim(ReadInput(path, L"WheelActivation", L"Hold")) == L"TOGGLE";
    settings.menuPointer = ReadInputBool(path, L"MenuPointer", false);
    settings.menuPixelsPerSecond = ReadInputNumber(path, L"MenuPixelsPerSecond", 700.f, 0.f, 3000.f);
    out.yawCountsPerRadian = ReadInputNumber(path, L"YawCountsPerRadian", 0.f, 0.f, 100000.f);
    out.pitchCountsPerRadian = ReadInputNumber(path, L"PitchCountsPerRadian", 0.f, 0.f, 100000.f);
    auto key = [&](const wchar_t *name, unsigned &destination) {
        const auto text = ReadInput(path, name);
        if (!text.empty())
            destination = ParseKey(text, destination);
    };
    auto &b = settings.bindings;
    key(L"ForwardKey", b.forward);
    key(L"BackwardKey", b.backward);
    key(L"LeftKey", b.left);
    key(L"RightKey", b.right);
    key(L"JumpKey", b.jump);
    key(L"CrouchKey", b.crouch);
    key(L"UseKey", b.use);
    key(L"ReloadKey", b.reload);
    key(L"WalkKey", b.walk);
    key(L"InventoryKey", b.inventory);
    key(L"MapKey", b.map);
    key(L"MeleeKey", b.melee);
    key(L"SquadAttackKey", b.squadAttack);
    key(L"SquadDefendKey", b.squadDefend);
    key(L"SquadFollowKey", b.squadFollow);
    b.fireMouse = ReadInputBool(path, L"FireMouse", true);
    b.precisionAimMouse = ReadInputBool(path, L"PrecisionAimMouse", true);
    b.inventoryMouse = ReadInputBool(path, L"InventoryMouse", true);
    return out;
}
} // namespace ffvr::input
