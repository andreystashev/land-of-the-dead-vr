#pragma once
#include "ffvr_ipc.hpp"
#include <array>
#include <cmath>

namespace ffvr {
// One outstanding native render request prevents asynchronous game frames from
// being mistaken for the other eye. Both requests use one frozen XR view pair.
class StereoRequests {
  public:
    enum class Result { Rejected, LeftAccepted, PairCompleted };
    bool active = false;
    std::uint64_t pairId = 0, requestId = 0, sampleId = 0;
    std::int64_t predictedTime = 0;
    std::uint32_t eye = kEyeLeft, requestTick = 0, startTick = 0;
    std::array<EyeView, 2> views{};
    std::array<TrackedHand, 2> hands{};
    WirePose head{};
    float turnYaw = 0;
    std::uint32_t maxAgeMs = 150, maxEyeDeltaMs = 100;
    std::uint32_t width = 1280, height = 720;
    static bool ValidView(const EyeView &view) {
        float norm = 0, position = 0;
        for (float q : view.pose.orientation) {
            if (!std::isfinite(q))
                return false;
            norm += q * q;
        }
        for (float p : view.pose.position) {
            if (!std::isfinite(p))
                return false;
            position += p * p;
        }
        for (float angle : view.fov)
            if (!std::isfinite(angle) || std::abs(angle) > 1.55f)
                return false;
        return norm > .25f && norm < 4.f && position < 1000000.f && view.fov[1] - view.fov[0] > .05f &&
               view.fov[2] - view.fov[3] > .05f;
    }
    bool Begin(const std::array<EyeView, 2> &source, std::int64_t time, std::uint64_t sample,
               std::uint32_t now, float sourceTurnYaw = 0,
               const std::array<TrackedHand, 2> *sourceHands = nullptr,
               const WirePose *sourceHead = nullptr) {
        float separation = 0;
        for (unsigned i = 0; i < 3; ++i) {
            const float d = source[0].pose.position[i] - source[1].pose.position[i];
            separation += d * d;
        }
        if (!ValidView(source[0]) || !ValidView(source[1]) || !std::isfinite(sourceTurnYaw) ||
            separation < .00000001f || separation > .25f || time <= 0 || !sample) {
            Cancel();
            return false;
        }
        hands = sourceHands ? *sourceHands : std::array<TrackedHand, 2>{};
        head = sourceHead ? *sourceHead : WirePose{};
        views = source;
        predictedTime = time;
        sampleId = sample;
        startTick = requestTick = now;
        ++pairId;
        ++requestId;
        eye = kEyeLeft;
        active = true;
        leftFrame = 0;
        turnYaw = sourceTurnYaw;
        return true;
    }
    void Cancel() {
        active = false;
        leftFrame = 0;
    }
    bool Expired(std::uint32_t now) const { return active && now - startTick > maxAgeMs; }
    Result Accept(const FrameHeader &h, std::uint32_t now) {
        const auto required = kCaptureCameraApplied | kCaptureProjectionApplied;
        if (!active || Expired(now) || h.eyeIndex != eye || h.pairId != pairId || h.requestId != requestId ||
            h.sampleId != sampleId || h.requestTick != requestTick ||
            (h.captureFlags & required) != required || !h.frameId ||
            !ValidDimensions(h.width, h.height, h.stride) || h.frameTick - requestTick > maxAgeMs ||
            now - h.frameTick > maxAgeMs)
            return Result::Rejected;
        if (eye == kEyeLeft) {
            leftFrame = h.frameId;
            leftTick = h.frameTick;
            leftWidth = h.width;
            leftHeight = h.height;
            eye = kEyeRight;
            requestTick = now;
            ++requestId;
            return Result::LeftAccepted;
        }
        if (h.frameId <= leftFrame || h.frameTick - leftTick > maxEyeDeltaMs || h.width != leftWidth ||
            h.height != leftHeight)
            return Result::Rejected;
        lastEyeDeltaMs = h.frameTick - leftTick;
        lastPairAgeMs = now - startTick;
        active = false;
        return Result::PairCompleted;
    }
    std::uint32_t lastEyeDeltaMs = 0, lastPairAgeMs = 0;

  private:
    std::uint64_t leftFrame = 0;
    std::uint32_t leftTick = 0, leftWidth = 0, leftHeight = 0;
};
} // namespace ffvr
