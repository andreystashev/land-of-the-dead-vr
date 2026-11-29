#include "../src/ffvr_input.hpp"
#include "../src/lotd_menu_pointer.hpp"
#include <cstdio>
#include <cstdlib>
using namespace ffvr::input;
void Check(bool v, const char *s) {
    if (!v) {
        std::fprintf(stderr, "FAIL %s\n", s);
        std::exit(1);
    }
}
int main() {
    Settings settings;
    settings.snapRadians = 0;
    settings.smoothRadiansPerSecond = 1.570796327f;
    settings.menuPointer = true;
    Sample s{};
    s.focused = s.sessionActive = s.trackingValid = true;
    Mapper m;
    m.Update(s, settings, Context::Gameplay, 0);
    s.rightX = 1;
    float total = 0;
    for (unsigned t = 10; t <= 1000; t += 10) {
        auto d = m.Update(s, settings, Context::Gameplay, t);
        Check(d.turnRadians > 0 && d.turnRadians < .02f, "smooth per-frame turn");
        total += d.turnRadians;
    }
    Check(std::fabs(total - 1.570796327f) < .001f, "90 degrees per second");
    s.rightX = 0;
    s.buttons = RightThumb;
    auto d = m.Update(s, settings, Context::Gameplay, 1010);
    Check(d.recenter, "recenter on press");
    Check(!m.Update(s, settings, Context::Gameplay, 1020).recenter, "held stick does not repeat");
    s.buttons = 0;
    Check(!m.Update(s, settings, Context::Gameplay, 1030).recenter, "release does not recenter");
    s.rightTrigger = 1;
    d = m.Update(s, settings, Context::Menu, 1040);
    Check(!d.leftMouse, "held gameplay trigger blocked in menu");
    s.rightTrigger = 0;
    m.Update(s, settings, Context::Menu, 1050);
    s.rightTrigger = 1;
    Check(m.Update(s, settings, Context::Menu, 1060).leftMouse, "fresh menu click");
    m.Reset();
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    m.Update(s, settings, Context::Gameplay, 0);
    s.buttons = RightThumb | LeftThumb;
    d = m.Update(s, settings, Context::Gameplay, 10);
    Check(!d.recenter && !d.toggleContext, "simultaneous chord has no recenter");
    Check(m.Update(s, settings, Context::Gameplay, 720).toggleContext, "held chord fallback");
    ffvr::hands::Pose panel{}, aim{};
    panel.position.z = -2;
    float u = 0, v = 0;
    Check(lotd_menu::Hit(aim, panel, 2.4f, 1.35f, u, v) && std::fabs(u - .5f) < .001f &&
              std::fabs(v - .5f) < .001f,
          "menu center ray");
    aim.position.x = .6f;
    Check(lotd_menu::Hit(aim, panel, 2.4f, 1.35f, u, v) && std::fabs(u - .75f) < .001f,
          "menu off-center ray");
    aim.position.x = 2;
    Check(!lotd_menu::Hit(aim, panel, 2.4f, 1.35f, u, v), "outside menu rejected");
    panel.position.z = 2;
    Check(!lotd_menu::Hit(aim, panel, 2.4f, 1.35f, u, v), "behind controller rejected");
    settings.bindings = Bindings::WasdTemplate();
    settings.radialWeapons = true;
    settings.snapRadians = 1.570796327f;
    m.Reset();
    s = {};
    s.focused = s.sessionActive = s.trackingValid = s.movementYawValid = true;
    s.rightTracked = false;
    m.Update(s, settings, Context::Gameplay, 1000);
    s.leftY = 1;
    Check(m.Update(s, settings, Context::Gameplay, 1010).keys['W'],
          "tracked left stick works while the right controller is waking");
    s.rightTracked = true;
    m.Update(s, settings, Context::Gameplay, 1020);
    s.rightX = 1;
    d = m.Update(s, settings, Context::Gameplay, 1030);
    Check(d.keys['D'] && !d.keys['W'] && d.turnRadians > 1.5f,
          "movement uses the same yaw as the new rendered snap turn");
    std::puts("smooth turn, press recenter, transition guards and native menu pointer passed");
}
