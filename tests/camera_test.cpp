#include "../src/lotd_camera_math.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lotd_camera;
void check(bool ok, const char *msg) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        std::exit(1);
    }
}
int main() {
    const Quat id{0, 0, 0, 1};
    Vec loc{};
    Rot angle{};
    const Vec zero{0, 0, 0};
    const Rot flat{0, 0, 0};
    check(Transform(zero, flat, id, zero, id, {-.032f, 0, 0}, 0, 50, loc, angle), "left camera");
    check(std::fabs(loc.y + 1.6f) < .001f && angle.yaw == 0, "left eye in native coordinates");
    check(Transform(zero, flat, id, zero, id, {.032f, 0, 0}, 0, 50, loc, angle), "right camera");
    check(std::fabs(loc.y - 1.6f) < .001f, "right eye in native coordinates");
    Quat turn{0, -std::sin(pi / 8), 0, std::cos(pi / 8)};
    check(Transform(zero, flat, id, zero, turn, {0, 0, 0}, 0, 50, loc, angle), "head yaw");
    check(std::abs(angle.yaw - 8192) < 2 && std::abs(angle.pitch) < 2 && std::abs(angle.roll) < 2,
          "right head rotation produces right game yaw");
    Quat pitch{std::sin(pi / 8), 0, 0, std::cos(pi / 8)};
    check(Transform(zero, flat, id, zero, pitch, zero, 0, 50, loc, angle), "head pitch");
    check(std::abs(angle.pitch - 8192) < 2, "up head rotation produces up game pitch");
    check(Transform(zero, {0, 16384, 0}, id, zero, id, {0, 0, -1}, 0, 50, loc, angle), "base heading");
    check(std::fabs(loc.y - 50) < .01f && std::fabs(loc.x) < .01f, "head translation follows native yaw");
    check(!Transform(zero, flat, id, zero, id, {3, 0, 0}, 0, 50, loc, angle), "reject out of range tracking");
    Quat vertical{std::sin(pi / 4), 0, 0, std::cos(pi / 4)};
    check(Transform(zero, flat, id, zero, vertical, zero, 0, 50, loc, angle),
          "vertical grip remains tracked");
    check(std::abs(angle.pitch - 16384) < 2, "vertical grip pitch");
    Quat yq{0, -std::sin(.2f), 0, std::cos(.2f)}, rq{0, 0, std::sin(.15f), std::cos(.15f)};
    check(Transform(zero, flat, id, zero, Mul(Mul(yq, vertical), rq), zero, 0, 50, loc, angle),
          "vertical grip with twist");
    check(std::abs(angle.yaw - Units(.7f)) < 3 && std::abs(angle.roll) < 2,
          "gimbal-equivalent wrist orientation");
    float zs = 0, zo = 0;
    check(RetuneNearPlane(10000.f / 9990.f, -100000.f / 9990.f, .5f, zs, zo), "weapon near plane");
    check(std::fabs((.5f * zs + zo) / .5f) < .0001f, "one centimetre reaches near depth");
    check(std::fabs((10000.f * zs + zo) / 10000.f - 1) < .0001f, "weapon far depth preserved");
    check(!RetuneNearPlane(0, 0, .5f, zs, zo), "orthographic projection rejected");
    for (float pitchAngle : {-.9f, 0.f, .9f, pi * .5f})
        for (float yawAngle : {-2.f, 0.f, 2.f}) {
            Quat yawQ{0, -std::sin(yawAngle * .5f), 0, std::cos(yawAngle * .5f)},
                pitchQ{std::sin(pitchAngle * .5f), 0, 0, std::cos(pitchAngle * .5f)};
            Quat q = Mul(yawQ, pitchQ), reference{};
            check(HeadingReference(q, reference), "heading recenter looking up/down");
            check(std::fabs(reference.x) < .0001f && std::fabs(reference.z) < .0001f,
                  "recenter excludes pitch and roll");
            check(Transform(zero, flat, reference, zero, q, zero, 0, 50, loc, angle),
                  "recentered tilted headset");
            check(std::abs(angle.pitch - Units(pitchAngle)) < 3, "looking up remains up after recenter");
            check(Transform(zero, flat, reference, zero, yawQ, {0, 1, 0}, 0, 50, loc, angle),
                  "level headset after recenter");
            check(std::fabs(loc.x) < .001f && std::fabs(loc.y) < .001f && std::fabs(loc.z - 50) < .001f,
                  "room up stays game world up");
        }
    for (float start : {-2.1f, .5f, 2.6f}) {
        const auto yaw = [](float a) { return Quat{0, -std::sin(a * .5f), 0, std::cos(a * .5f)}; };
        const Quat firstLevelPose = yaw(start);
        Quat reference{};
        float movement = 0;
        check(HeadingReference(firstLevelPose, reference) &&
                  RelativeViewYaw(reference, firstLevelPose, movement) && std::fabs(movement) < .0001f,
              "first gameplay heading is forward for movement regardless of the menu heading");
        const Quat laterView = Mul(yaw(start + .35f), pitch);
        const Vec origin{.4f, 1.5f, .2f};
        check(RelativeViewYaw(reference, laterView, movement) &&
                  Transform(zero, {0, 5000, 0}, reference, origin, laterView, origin, .6f, 80, loc, angle),
              "first delivered eye pair may follow the shared reference sample");
        check(std::abs(angle.yaw - 5000 - Units(movement + .6f)) < 2,
              "input and render use the same relative heading and stick turn");
    }
    std::puts("native camera and close-hand projection math passed");
}
