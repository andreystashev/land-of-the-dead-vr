#include "../src/ffvr_input.hpp"
#include "../src/lotd_presentation.hpp"
#include "../src/lotd_rig_math.hpp"
#include <cstdio>
#include <cstdlib>
using namespace ffvr::input;
void Check(bool ok, const char *s) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", s);
        std::exit(1);
    }
}
int main() {
    Settings c;
    c.bindings = Bindings::PcManualDefaults();
    Sample s{};
    s.focused = s.sessionActive = s.trackingValid = true;
    Mapper m;
    m.Update(s, c, Context::Gameplay, 0);
    s.rightY = 1;
    Check(m.Update(s, c, Context::Gameplay, 20).wheel == 0, "up stick never changes weapon");
    s.rightY = -1;
    Check(m.Update(s, c, Context::Gameplay, 40).wheel == 0, "down stick never changes weapon");
    s.rightY = 0;
    s.rightGrip = 1;
    s.buttons = A;
    auto d = m.Update(s, c, Context::Gameplay, 60);
    Check(d.wheel == 1 && !d.keys[32], "grip+A selects next without jump");
    Check(!m.Update(s, c, Context::Gameplay, 80).wheel, "held weapon button cannot repeat");
    s.buttons = B;
    d = m.Update(s, c, Context::Gameplay, 100);
    Check(d.wheel == -1 && !d.keys[162], "grip+B selects previous without crouch");
    s.rightGrip = 0;
    Check(!m.Update(s, c, Context::Gameplay, 120).keys[162], "modifier release requires face-button neutral");
    s = {};
    s.focused = s.sessionActive = s.trackingValid = true;
    m.Reset();
    m.Update(s, c, Context::Gameplay, 0);
    s.leftY = 1;
    Check(m.Update(s, c, Context::Gameplay, 20).keys[160], "default is slow walk");
    s.buttons = LeftThumb;
    Check(!m.Update(s, c, Context::Gameplay, 40).keys[160], "one press enables run");
    s.buttons = 0;
    Check(!m.Update(s, c, Context::Gameplay, 60).keys[160], "run persists on release");
    s.buttons = LeftThumb;
    Check(m.Update(s, c, Context::Gameplay, 80).keys[160], "second press returns walk");
    s.focused = false;
    Check(!m.Update(s, c, Context::Gameplay, 100).keys[160], "focus loss releases walking key");
    using namespace lotd_media;
    Check(ProjectionFresh(true, true, 300), "brief frame delay keeps previous projection");
    Check(!ProjectionFresh(true, true, 1501), "projection hold is bounded");
    Check(!ProjectionFresh(false, true, 10), "focus/tracking loss stops held projection");
    Check(Choose(false, true, 0, false, true) == Presentation::None,
          "stereo stall cannot flash desktop panel during gameplay");
    Check(Choose(true, true, 0, false, true) == Presentation::Stereo, "held projection remains immersive");
    Check(Choose(false, true, 0, true, true) == Presentation::Panel, "movie still shows during gameplay");
    Check(Choose(true, true, 10, false) == Presentation::Stereo, "gameplay stereo");
    Check(Choose(false, true, 10, false) == Presentation::Panel, "camera-less cinematic has mono fallback");
    Check(Choose(true, true, 10, true) == Presentation::Panel, "decoded video overrides old stereo");
    Check(Choose(false, true, 1500, false) == Presentation::None, "stale menu never replaces missing scene");
    {
        using namespace lotd_rig_math;
        for (int yaw = -32000; yaw <= 32000; yaw += 4000)
            for (int roll = -30000; roll <= 30000; roll += 6000) {
                Basis wrist = FromRot({5000, yaw, roll});
                Basis limited = LimitWristBend({}, wrist);
                Check(Dot(limited.x, {1, 0, 0}) >= std::cos(1.3962634f) - .0001f,
                      "wrist bend stays anatomical");
                Check(std::fabs(Dot(limited.x, limited.y)) < .0001f &&
                          Dot(Cross(limited.x, limited.y), limited.z) > .999f,
                      "wrist basis remains orthonormal");
            }
        Vec pole = ElbowPole({0, 0, 0}, {1, 0, 0}, {0, 0, -1}, {0, 1, -1.5f});
        Check(pole.z < 0, "controller pitch cannot flip elbow above arm");
    }
    std::puts("deliberate weapon selection, toggle running and cinematic "
              "presentation passed");
}
