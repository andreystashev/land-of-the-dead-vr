#include "../src/lotd_pose_blend.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lotd_pose;
void Check(bool okay, const char *why) {
    if (!okay) {
        std::fprintf(stderr, "FAIL %s\n", why);
        std::exit(1);
    }
}
int main() {
    for (int yaw = -32000; yaw <= 32000; yaw += 4000)
        for (int roll = -28000; roll <= 28000; roll += 7000) {
            Basis a = FromRot({3500, yaw, roll}), b = FromRot({-9000, -yaw, -roll});
            BonePose from{{12, 45, -8}, Scale(a.x, 1.857f), Scale(a.y, 1.857f), Scale(a.z, 1.857f)};
            BonePose to{{-22, 3, 17}, Scale(b.x, 1.857f), Scale(b.y, 1.857f), Scale(b.z, 1.857f)};
            Check(Length(Sub(Blend(from, to, 0).origin, from.origin)) < .0001f,
                  "first frame retains displayed pose");
            Check(Length(Sub(Blend(from, to, 1).origin, to.origin)) < .0001f, "last frame reaches tracking");
            for (int ms = 0; ms <= 240; ms += 5) {
                auto p = Blend(from, to, Progress(ms, 0, 240));
                Check(std::fabs(Length(p.x) - 1.857f) < .0001f && std::fabs(Length(p.y) - 1.857f) < .0001f &&
                          std::fabs(Length(p.z) - 1.857f) < .0001f,
                      "blend preserves tool size");
                Check(std::fabs(Dot(p.x, p.y)) < .0001f &&
                          Dot(Cross(Unit(p.x), Unit(p.y)), Unit(p.z)) > .999f,
                      "no collapsed/mirrored bone basis");
            }
            auto round = Axes(Orientation(a));
            Check(Length(Sub(a.x, round.x)) < .0001f && Length(Sub(a.y, round.y)) < .0001f,
                  "orientation roundtrip");
        }
    std::puts("full-pose handoff: displayed endpoints, quaternion rotations and invariant size passed");
}
