#include "../src/lotd_fist_motion.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lotd_rig_math;
void Check(bool v, const char *s) {
    if (!v) {
        std::fprintf(stderr, "FAIL %s\n", s);
        std::exit(1);
    }
}
int main() {
    lotd_melee::Motion m;
    auto unarmed = [](Vec p) { return lotd_melee::SwingSample{p, p}; };
    Vec old{};
    float speed = 0;
    unsigned id = 1, t = 100;
    Vec p{};
    Check(!m.Update(unarmed(p), t, 1, id++, old, speed), "first sample cannot punch");
    t += 120;
    m.Update(unarmed(p), t, 1, id++, old, speed);
    t += 50;
    p.x = .1f;
    Check(m.Update(unarmed(p), t, 1, id++, old, speed) && m.began, "calm-to-fast gesture starts once");
    m.Commit(t);
    for (unsigned i = 0; i < 40; ++i) {
        t += 50;
        p.x += .1f;
        Check(!m.Update(unarmed(p), t, 1, id++, old, speed) && !m.began,
              "continuous sweep cannot retrigger animation or damage");
    }
    for (unsigned i = 0; i < 4; ++i) {
        t += 50;
        m.Update(unarmed(p), t, 1, id++, old, speed);
    }
    t += 50;
    p.x += .1f;
    Check(m.Update(unarmed(p), t, 1, id++, old, speed) && m.began, "quiet hand rearms next stroke");
    Check(!m.Update(unarmed(p), t, 1, id - 1, old, speed) && !m.began, "second eye never repeats gesture");
    t += 50;
    Check(!m.Update(unarmed(p), t, 2, id++, old, speed), "recenter resets history");
    t += 50;
    p.x += 2;
    Check(!m.Update(unarmed(p), t, 2, id++, old, speed), "tracking jump rejected");
    t += 500;
    Check(!m.Update(unarmed(p), t, 2, id++, old, speed), "tracking gap rejected");
    lotd_melee::Motion air;
    id = 1;
    t = 100;
    p = {};
    air.Update(unarmed(p), t, 1, id++, old, speed);
    t += 120;
    air.Update(unarmed(p), t, 1, id++, old, speed);
    unsigned starts = 0;
    for (unsigned i = 0; i < 100; ++i) {
        t += 50;
        p.x += .08f;
        air.Update(unarmed(p), t, 1, id++, old, speed);
        starts += air.began ? 1 : 0;
    }
    Check(starts == 1, "continuous missed swing also starts only one audio/animation cycle");
    lotd_melee::Motion tool;
    auto club = [](float angle) {
        return lotd_melee::SwingSample{{std::cos(angle), std::sin(angle), 0}, {}};
    };
    t = 100;
    id = 1;
    tool.Update(club(0), t, 1, id++, old, speed);
    for (unsigned i = 0; i < 20; ++i) {
        t += 35;
        Check(!tool.Update(club(i % 2 ? .055f : -.055f), t, 1, id++, old, speed) && !tool.began,
              "fast small club oscillations stay silent");
    }
    t += 35;
    Check(tool.Update(club(.37f), t, 1, id++, old, speed) && tool.began,
          "deliberate wrist-driven swing can start without translating the hand");
    Vec local{.2f, .3f, -.2f};
    for (auto r : {Rot{}, Rot{0, 16000, 0}, Rot{0, -30000, 0}}) {
        Vec head{1000, 2000, 3000};
        Basis body = FromRot(r);
        Vec world = Add(head, Apply(body, Scale(local, 50)));
        Vec recovered = Scale(Unapply(body, Sub(world, head)), .02f);
        Check(Length(Sub(local, recovered)) < .0001f, "walking/virtual turn removed from motion");
    }
    Basis bind = FromRot({0, 0, 800});
    for (int roll = -30000; roll <= 30000; roll += 1500) {
        Basis hand = Multiply(FromRot({0, 0, roll}), bind);
        Basis fore = ForearmTwist({}, hand, bind);
        Check(Dot(fore.x, {1, 0, 0}) > .999f, "twist retains forearm direction");
        Basis actual = Multiply(fore, bind);
        Check(Dot(actual.y, hand.y) > .999f, "forearm carries wrist roll");
    }
    for (Vec axis : {Vec{1, 0, 0}, Vec{0, 1, 0}, Vec{0, 0, 1}}) {
        lotd_melee::Motion stroke;
        Vec at{}, prior{};
        float v = 0;
        unsigned now = 100, n = 1;
        stroke.Update(unarmed(at), now, 1, n++, prior, v);
        now += 80;
        stroke.Update(unarmed(at), now, 1, n++, prior, v);
        for (unsigned k = 0; k < 4; ++k) {
            now += 50;
            at = Add(at, Scale(axis, .10f));
            stroke.Update(unarmed(at), now, 1, n++, prior, v);
        }
        stroke.Commit(now);
        unsigned reversed = 0;
        for (unsigned k = 0; k < 5; ++k) {
            now += 50;
            at = Sub(at, Scale(axis, .10f));
            stroke.Update(unarmed(at), now, 1, n++, prior, v);
            reversed += stroke.began;
        }
        Check(reversed == 1 && !stroke.hit, "vertical or horizontal reversal rearms without pause");
    }
    std::puts("physical fist guards, locomotion isolation and forearm pronation "
              "passed");
}
