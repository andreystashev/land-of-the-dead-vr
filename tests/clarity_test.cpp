#include "../src/ffvr_stereo.hpp"
#include "../src/ffvr_pixels.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
void Check(bool b, const char *s) {
    if (!b) {
        std::fprintf(stderr, "FAIL %s\n", s);
        std::exit(1);
    }
}
int main() {
    using namespace ffvr;
    std::vector<unsigned char> input(1600 * 1200 * 4, 42), output(input.size());
    Check(ResizeBgra(input.data(), 1600, 1200, 6400, PixelFormat::Bgra32, output.data(), 1600, 1200),
          "native 1200-line copy");
    for (size_t i = 0; i < output.size(); i += 4)
        Check(output[i] == 42 && output[i + 1] == 42 && output[i + 2] == 42 && output[i + 3] == 255,
              "all native pixels retained with opaque alpha");
    Check(ValidDimensions(1920, 1920, 7680) && !ValidDimensions(1920, 1921, 7680),
          "capture bounds match enlarged ABI");
    std::array<EyeView, 2> eyes{};
    for (auto &eye : eyes) {
        eye.pose.orientation[3] = 1;
        eye.fov[0] = -.8f;
        eye.fov[1] = .8f;
        eye.fov[2] = .8f;
        eye.fov[3] = -.8f;
    }
    eyes[0].pose.position[0] = -.032f;
    eyes[1].pose.position[0] = .032f;
    StereoRequests requests;
    Check(requests.Begin(eyes, 1000, 1, 100), "request started");
    FrameHeader f{};
    f.width = 1600;
    f.height = 1200;
    f.stride = 6400;
    f.frameId = 1;
    f.frameTick = 110;
    f.eyeIndex = 0;
    f.pairId = requests.pairId;
    f.requestId = requests.requestId;
    f.sampleId = requests.sampleId;
    f.requestTick = requests.requestTick;
    f.captureFlags = kCaptureCameraApplied | kCaptureProjectionApplied;
    Check(requests.Accept(f, 115) == StereoRequests::Result::LeftAccepted,
          "actual native capture resolution accepted");
    f.eyeIndex = 1;
    f.requestId = requests.requestId;
    f.requestTick = requests.requestTick;
    f.frameId = 2;
    f.frameTick = 120;
    f.width = 1280;
    f.height = 720;
    f.stride = 5120;
    Check(requests.Accept(f, 125) == StereoRequests::Result::Rejected, "unequal eye resolutions rejected");
    f.width = 1600;
    f.height = 1200;
    f.stride = 6400;
    Check(requests.Accept(f, 125) == StereoRequests::Result::PairCompleted,
          "native-resolution stereo pair complete");
    std::puts("native resolution retention, opaque copy and stereo size validation passed");
}
