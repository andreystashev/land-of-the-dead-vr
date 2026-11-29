#include "../src/ffvr_input_settings.hpp"
#include <cstdio>
#include <cstdlib>
using namespace ffvr::input;
void check(bool ok, const char *message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}
int main(int argc, char **argv) {
    check(argc == 2, "ini argument");
    wchar_t path[32768]{};
    check(MultiByteToWideChar(CP_ACP, 0, argv[1], -1, path, 32768) > 0, "path");
    auto p = LoadProfile(path);
    check(p.enabled && p.settings.menuPointer, "enabled pointer");
    check(p.settings.bindings.forward == 'W' && p.settings.bindings.backward == 'S' &&
              p.settings.bindings.left == 'A' && p.settings.bindings.right == 'D',
          "game movement keys");
    check(p.settings.bindings.use == 'E' && p.settings.bindings.reload == 'R' &&
              p.settings.bindings.jump == VK_SPACE && p.settings.bindings.crouch == VK_LCONTROL,
          "game action keys");
    check(GetPrivateProfileIntW(L"VR", L"Hands", 1, path) == 0,
          "extra controller models disabled in first INI section");
    check(p.settings.snapRadians == 0 && std::fabs(p.settings.smoothRadiansPerSecond - 1.570796327f) < .001f,
          "installed smooth-turn profile");
    Sample s{};
    s.focused = s.sessionActive = s.trackingValid = true;
    Mapper m;
    m.Update(s, p.settings, Context::Gameplay, 0);
    s.leftY = 1;
    s.rightTrigger = 1;
    s.leftGrip = 1;
    auto d = m.Update(s, p.settings, Context::Gameplay, 20);
    check(d.keys['W'] && d.leftMouse, "move and fire with grip held");
    s.focused = false;
    d = m.Update(s, p.settings, Context::Gameplay, 30);
    check(!d.keys['W'] && !d.leftMouse, "focus loss release");
    m.Reset();
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    m.Update(s, p.settings, Context::Gameplay, 0);
    s.leftY = 1;
    s.movementYawValid = true;
    s.movementYaw = 1.57079632679f;
    d = m.Update(s, p.settings, Context::Gameplay, 20);
    check(d.keys[68] && !d.keys[87], "movement follows head yaw");
    m.Reset();
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    m.Update(s, p.settings, Context::Menu, 0);
    s.rightX = 1;
    s.rightTrigger = 1;
    d = m.Update(s, p.settings, Context::Menu, 20);
    check(d.mouseX > 0 && d.leftMouse, "menu pointer and click");
    m.Reset();
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    m.Update(s, p.settings, Context::Gameplay, 0);
    s.buttons = X;
    d = m.Update(s, p.settings, Context::Gameplay, 20);
    check(d.keys['E'], "X dispatches stock Action key E");
    s.buttons = 0;
    d = m.Update(s, p.settings, Context::Gameplay, 40);
    check(!d.keys['E'], "Action releases after X");
    std::puts("LOTD input fixture passed");
}
