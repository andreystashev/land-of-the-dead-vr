#include "../src/lotd_contact_math.hpp"
#include "../src/lotd_pose_blend.hpp"
#include "../src/lotd_presentation.hpp"
#include "../src/lotd_rig_math.hpp"
#include "../src/lotd_scale_policy.hpp"
#include <cstdio>
#include <cstdlib>
void Check(bool good, const char *why) {
    if (!good) {
        std::fprintf(stderr, "FAIL %s\n", why);
        std::exit(1);
    }
}
int main() {
    using namespace lotd_rig_math;
    float units = lotd::scale::WorldUnits(144, 180, 50);
    Check(std::fabs(units - 80) < .001f, "native character is 1.80 metres");
    Check(std::fabs(136.35f / units - 1.704375f) < .001f, "native eye height agrees with human scale");
    for (float u : {60.f, 80.f, 100.f}) {
        float mesh = lotd::scale::MeshScale(98.256f, 58, u, .35f);
        Check(std::fabs(98.256f * mesh / u - .58f) < .0001f,
              "arm physical length independent of world units");
        float tool = lotd::scale::MeshScale(116.935f, 125, u, .65f);
        Check(std::fabs(116.935f * tool / u - 1.25f) < .0001f,
              "tool physical length independent of world units");
        for (int roll = -32700; roll < 32700; roll += 500) {
            Basis wrist = FromRot({0, 0, roll});
            auto twist = DistributeTwist({}, {}, wrist, {});
            Check(std::fabs(twist.upperAngle) <= .6001f && std::fabs(twist.forearmAngle) <= 1.3501f,
                  "anatomical twist limits");
            Check(Length(Sub(twist.upper.x, {1, 0, 0})) < .0001f &&
                      Length(Sub(twist.forearm.x, {1, 0, 0})) < .0001f,
                  "pronation preserves elbow and wrist positions");
            Check(Dot(Cross(twist.forearm.x, twist.forearm.y), twist.forearm.z) > .9999f,
                  "twist basis has no shear or mirror");
        }
    }
    Check(lotd::scale::WorldUnits(0, 180, 50) == 50, "invalid capsule does not recalibrate world");
    for (int angle = -32000; angle < 32000; angle += 1000) {
        Basis basis = FromRot({angle / 3, angle, angle / 2});
        lotd_pose::BonePose wrist{{2, 3, 4}, basis.x, basis.y, basis.z};
        Vec palmLocal{.03f, .05f, .01f};
        Vec grip = Add(wrist.origin, Apply(wrist.Axes(), palmLocal));
        lotd_pose::ScaleAbout(wrist, grip, 1.25f);
        Check(Length(Sub(Add(wrist.origin, Apply(wrist.Axes(), palmLocal)), grip)) < .00001f,
              "larger hand preserves the physical weapon grip at every orientation");
        Check(std::fabs(Length(wrist.x) - 1.25f) < .00001f && Dot(Cross(wrist.x, wrist.y), wrist.z) > 1.95f,
              "hand enlargement is uniform without shear or reflection");
    }
    for (int yaw = -30000; yaw <= 30000; yaw += 1000) {
        Basis b = FromRot({2000, yaw, 0});
        Vec head{100, 200, 300};
        Vec start = Add(head, Apply(b, {.4f, .2f, -.2f})), point{};
        Check(lotd_contact::FixedDepth(start, b.x, head, b.x, 3, point), "fixed-depth reticle exists");
        Check(std::fabs(Dot(Sub(point, head), b.x) - 3) < .0001f,
              "reticle depth invariant under head movement");
        Check(Length(Cross(Sub(point, start), b.x)) < .0001f, "reticle stays on barrel ray");
    }
    Check(!lotd_media::CopyEyes(4, 4, false) && lotd_media::CopyEyes(5, 4, false) &&
              lotd_media::CopyEyes(4, 4, true),
          "swapchains copied only for new content or proxy hands");
    std::puts("physical world/arm/tool sizes and anatomical pronation checks passed");
}
