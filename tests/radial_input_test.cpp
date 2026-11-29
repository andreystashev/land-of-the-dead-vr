#include "../src/ffvr_input.hpp"
#include <cstdio>
#include <cstdlib>
using namespace ffvr::input;
void Check(bool ok, const char *message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}
int main() {
    Settings settings;
    settings.radialWeapons = true;
    settings.snapRadians = 0;
    settings.bindings = Bindings::PcManualDefaults();
    Sample s{};
    s.focused = s.sessionActive = s.trackingValid = true;
    Mapper mapper;
    mapper.Update(s, settings, Context::Gameplay, 0);
    s.rightGrip = 1;
    auto d = mapper.Update(s, settings, Context::Gameplay, 10);
    Check(lotd::wheel::Open(d.weaponWheel) && lotd::wheel::Selected(d.weaponWheel) == -1,
          "grip opens centered wheel");
    s.rightX = 1;
    s.rightTrigger = 1;
    s.leftY = 1;
    s.buttons = RightThumb;
    d = mapper.Update(s, settings, Context::Gameplay, 20);
    Check(lotd::wheel::Open(d.weaponWheel) && lotd::wheel::Selected(d.weaponWheel) == 2 && !d.turnRadians &&
              !d.leftMouse && d.keys['W'] && !d.recenter,
          "hold wheel preserves walking while consuming selecting stick, fire "
          "and recenter");
    s.rightGrip = 0;
    d = mapper.Update(s, settings, Context::Gameplay, 30);
    Check(!lotd::wheel::Open(d.weaponWheel) && lotd::wheel::Selected(d.weaponWheel) == 2,
          "release commits selected sector");
    d = mapper.Update(s, settings, Context::Gameplay, 40);
    Check(d.weaponWheel == lotd::wheel::Encode(false, 2, 0) && !d.leftMouse && !d.turnRadians,
          "release command persists until game samples it; held trigger and "
          "stick blocked");
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    mapper.Update(s, settings, Context::Gameplay, 50);
    s.rightGrip = 1;
    mapper.Update(s, settings, Context::Gameplay, 60);
    s.rightY = 1;
    mapper.Update(s, settings, Context::Gameplay, 70);
    s.rightTracked = false;
    d = mapper.Update(s, settings, Context::Gameplay, 80);
    Check(!lotd::wheel::Valid(d.weaponWheel), "tracking loss cancels without equip");
    mapper.Reset();
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    mapper.Update(s, settings, Context::Gameplay, 100);
    s.rightX = 1;
    s.rightGrip = 1;
    d = mapper.Update(s, settings, Context::Gameplay, 110);
    Check(lotd::wheel::Selected(d.weaponWheel) == -1, "turning stick cannot become selection on open");
    s.rightX = 0;
    mapper.Update(s, settings, Context::Gameplay, 120);
    s.rightY = 1;
    d = mapper.Update(s, settings, Context::Gameplay, 130);
    Check(lotd::wheel::Selected(d.weaponWheel) == 0, "neutral then deflect selects top");
    s.buttons = A;
    d = mapper.Update(s, settings, Context::Gameplay, 140);
    Check(lotd::wheel::Page(d.weaponWheel) == 1 && !d.keys[32], "page button cannot jump");
    s.buttons = B;
    d = mapper.Update(s, settings, Context::Gameplay, 150);
    Check(!lotd::wheel::Open(d.weaponWheel) && lotd::wheel::Selected(d.weaponWheel) == -1,
          "B cancels selection");
    Check(lotd::wheel::Select(.7f, .7f) == 1 && lotd::wheel::Select(0, -1) == 4 &&
              lotd::wheel::Select(-1, 0) == 6,
          "radial sector geometry");
    settings.wheelToggle = true;
    mapper.Reset();
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    mapper.Update(s, settings, Context::Gameplay, 200);
    s.rightGrip = 1;
    Check(lotd::wheel::Open(mapper.Update(s, settings, Context::Gameplay, 210).weaponWheel),
          "toggle press opens");
    s.rightGrip = 0;
    Check(lotd::wheel::Open(mapper.Update(s, settings, Context::Gameplay, 220).weaponWheel),
          "release does not need a held grip");
    s.rightX = 1;
    mapper.Update(s, settings, Context::Gameplay, 230);
    s.rightX = 0;
    d = mapper.Update(s, settings, Context::Gameplay, 240);
    Check(lotd::wheel::Selected(d.weaponWheel) == 2, "returning stick retains last highlighted sector");
    s.rightTrigger = 1;
    d = mapper.Update(s, settings, Context::Gameplay, 250);
    Check(!lotd::wheel::Open(d.weaponWheel) && lotd::wheel::Selected(d.weaponWheel) == 2 && !d.leftMouse,
          "trigger confirms without firing");
    Check(!mapper.Update(s, settings, Context::Gameplay, 260).leftMouse,
          "held confirm cannot leak into a shot");
    s.rightTrigger = 0;
    mapper.Update(s, settings, Context::Gameplay, 270);
    s.rightGrip = 1;
    mapper.Update(s, settings, Context::Gameplay, 280);
    s.rightGrip = 0;
    mapper.Update(s, settings, Context::Gameplay, 290);
    s.buttons = B;
    d = mapper.Update(s, settings, Context::Gameplay, 300);
    Check(!lotd::wheel::Open(d.weaponWheel) && lotd::wheel::Selected(d.weaponWheel) == -1,
          "toggle B cancels without equip");
    std::puts("hold/toggle radial selection, sticky sector, trigger "
              "confirmation, pages and input isolation "
              "passed");
}
