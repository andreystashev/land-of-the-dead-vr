#include "../src/ffvr_stereo.hpp"
#include "../src/lotd_pair_anchor.hpp"
#include "../src/lotd_rig_math.hpp"
#include <cstdio>
#include <cstdlib>
using namespace lotd_rig_math;
void Check(bool ok, const char *message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", message);
        std::exit(1);
    }
}
int main() {
    std::array<ffvr::EyeView, 2> eyes{};
    for (unsigned i = 0; i < 2; ++i) {
        eyes[i].pose.orientation[3] = 1;
        eyes[i].pose.position[0] = i ? .032f : -.032f;
        eyes[i].fov[0] = -.8f;
        eyes[i].fov[1] = .8f;
        eyes[i].fov[2] = .8f;
        eyes[i].fov[3] = -.8f;
    }
    std::array<ffvr::TrackedHand, 2> hands{};
    hands[0].grip.position[0] = -.2f;
    hands[1].grip.position[0] = .2f;
    ffvr::WirePose head{};
    head.orientation[3] = 1;
    head.position[1] = 1.6f;
    ffvr::StereoRequests request;
    Check(request.Begin(eyes, 1000, 1, 100, .5f, &hands, &head), "start frozen render sample");
    hands[0].grip.position[0] = -1;
    hands[1].grip.position[0] = 1;
    head.position[1] = 2;
    eyes[0].pose.orientation[1] = .5f;
    Check(request.hands[0].grip.position[0] == -.2f && request.hands[1].grip.position[0] == .2f &&
              request.head.position[1] == 1.6f && request.views[0].pose.orientation[1] == 0,
          "live tracking does not mutate render sample");
    ffvr::FrameHeader f{};
    f.width = 1280;
    f.height = 720;
    f.stride = 5120;
    f.frameId = 1;
    f.frameTick = 110;
    f.eyeIndex = 0;
    f.pairId = request.pairId;
    f.requestId = request.requestId;
    f.sampleId = request.sampleId;
    f.requestTick = request.requestTick;
    f.captureFlags = ffvr::kCaptureCameraApplied | ffvr::kCaptureProjectionApplied;
    Check(request.Accept(f, 115) == ffvr::StereoRequests::Result::LeftAccepted, "left eye accepted");
    Check(request.eye == 1 && request.hands[0].grip.position[0] == -.2f && request.head.position[1] == 1.6f &&
              request.turnYaw == .5f,
          "right eye retains head hands and stick turn");
    Basis right{}, left{};
    Vec palm{};
    Check(GripFrame({0, 0, 0}, {10, -3, 0}, {10, 3, 0}, right, palm), "right anatomical grip");
    Check(Length(Sub(right.x, {0, -1, 0})) < .001f && Length(Sub(right.y, {0, 0, 1})) < .001f,
          "right palm normal follows grip convention");
    Check(GripFrame({0, 0, 0}, {10, 3, 0}, {10, -3, 0}, left, palm), "left anatomical grip");
    Check(Length(Sub(left.x, {0, 1, 0})) < .001f && Length(Sub(left.y, {0, 0, -1})) < .001f,
          "left palm normal is mirrored");
    Basis wrist = FromRot({2200, 5000, 3000});
    Vec palmLocal{2.8f, 0, 0};
    for (auto rot : {Rot{0, 0, 0}, Rot{8000, 16000, -12000}, Rot{-7000, -16000, 10000}}) {
        Basis world = FromRot(rot);
        Basis wristWorld = Multiply(world, Relative(right, wrist));
        Vec offset = Unapply(right, Apply(wrist, palmLocal)), controller{15, 20, 30};
        Vec goal = Sub(controller, Apply(world, offset));
        Check(Length(Sub(Add(goal, Apply(wristWorld, palmLocal)), controller)) < .001f,
              "palm remains on grip during wrist rotation");
    }

    lotd_camera::PairAnchor anchor;
    Vec position{};
    Rot rotation{};
    anchor.Resolve(1, {10, 20, 30}, {0, 1000, 0}, position, rotation);
    anchor.Resolve(1, {40, 50, 60}, {0, 9000, 0}, position, rotation);
    Check(Length(Sub(position, {10, 20, 30})) < .001f && rotation.yaw == 1000,
          "native walking and yaw cannot shear the second eye");
    anchor.Resolve(2, {40, 50, 60}, {0, 9000, 0}, position, rotation);
    Check(Length(Sub(position, {40, 50, 60})) < .001f && rotation.yaw == 9000,
          "new pair follows native locomotion");
    anchor.Reset();
    anchor.Resolve(2, {70, 80, 90}, {0, 12000, 0}, position, rotation);
    Check(position.x == 70 && rotation.yaw == 12000, "recenter invalidates native pair anchor");
    std::puts("frozen head/hands/turn and anatomical grip tests passed");
}
