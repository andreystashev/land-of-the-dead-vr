#include "../src/lotd_weapon_math.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lotd_camera;
void Check(bool ok, const char *msg) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        std::exit(1);
    }
}
int main() {
    int a = 0, b = 0;
    Check(lotd_weapon_math::IsRecentLocal(&a, &a, 200, 100), "fresh local weapon");
    Check(!lotd_weapon_math::IsRecentLocal(&a, &b, 200, 100), "other weapon rejected");
    Check(!lotd_weapon_math::IsRecentLocal(&a, &a, 400, 100), "stale weapon rejected");
    Check(lotd_weapon_math::IsRecentLocal(&a, &a, 5, 0xfffffff0u), "tick wrap");
    Rot r{};
    Check(lotd_weapon_math::ShotRotation({0, 0, 0}, {0, 0, 0}, {0, 0, 0}, 50, r), "forward");
    Check(r.yaw == 0 && r.pitch == 0, "straight shot");
    Check(lotd_weapon_math::ShotRotation({0, 0, 0}, {0, 16384, 0}, {0, 0, 0}, 50, r), "right aim");
    Check(std::abs(r.yaw - 16384) < 3, "rotated aim");
    Check(lotd_weapon_math::ShotRotation({0, 10, 0}, {0, 0, 0}, {0, 0, 0}, 50, r), "hand offset");
    Check(r.yaw > 0 && r.yaw < 200, "parallax correction");
    Check(!lotd_weapon_math::ShotRotation({0, 0, 0}, {0, 0, 0}, {0, 0, 0}, 0, r), "invalid scale");
    std::puts("weapon aiming math passed");
}
