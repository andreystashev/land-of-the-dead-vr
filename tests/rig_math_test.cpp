#include "../src/lotd_rig_math.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lotd_rig_math;
void Check(bool ok, const char *msg) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", msg);
        std::exit(1);
    }
}
int main() {
    for (int p = -14000; p <= 14000; p += 2800)
        for (int y = -30000; y <= 30000; y += 3000)
            for (int r = -30000; r <= 30000; r += 6000) {
                auto a = FromRot({p, y, r}), b = FromRot(ToRot(a));
                Check(Length(Sub(a.x, b.x)) < .001f && Length(Sub(a.y, b.y)) < .001f,
                      "Unreal basis roundtrip");
            }
    ArmSolution s{};
    for (float x = 1; x < 90; x += 3)
        for (float y = -30; y <= 30; y += 6) {
            Check(SolveArm({0, 0, 0}, {x, y, 10}, {0, 1, -1}, 49, 49, {0, 1, 0}, {0, 1, 0}, s), "IK solve");
            Check(std::fabs(Length(s.elbow) - 49) < .01f, "upper length");
            Check(std::fabs(Length(Sub(s.wrist, s.elbow)) - 49) < .01f, "lower length");
            Check(s.targetError < .01f, "reachable wrist");
            Check(Dot(s.upper.x, Unit(s.elbow)) > .9999f, "upper direction");
        }
    Check(SolveArm({0, 0, 0}, {200, 0, 0}, {0, 1, -1}, 49, 49, {0, 1, 0}, {0, 1, 0}, s) &&
              s.targetError > 100,
          "unreachable clamped");
    float fov[4] = {-.8f, .8f, .8f, -.8f}, x = 0, y = 0;
    Check(Project({100, 0, 0}, {0, 0, 0}, {}, fov, 1000, 1000, x, y) && std::fabs(x - 500) < .01f &&
              std::fabs(y - 500) < .01f,
          "reticle straight center");
    float lx = 0, rx = 0;
    Check(Project({150, 0, 0}, {0, -1.6f, 0}, {}, fov, 1000, 1000, lx, y) &&
              Project({150, 0, 0}, {0, 1.6f, 0}, {}, fov, 1000, 1000, rx, y) && lx > rx,
          "reticle stereo convergence");
    Check(!Project({-100, 0, 0}, {0, 0, 0}, {}, fov, 1000, 1000, x, y), "behind camera rejected");
    std::puts("native bone IK and stereo reticle math passed");
}
