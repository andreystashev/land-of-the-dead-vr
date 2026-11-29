#pragma once
#include "ffvr_ipc.hpp"
#include "ffvr_native_camera.hpp"

namespace ffvr::capture {
constexpr std::uint32_t kMaximumEyeAgeMs = 150;
// Only a native camera AND its matching projection can acknowledge an eye.
// Unsigned subtraction deliberately handles GetTickCount wrap and rejects
// future timestamps. A stale/partial request must never relabel a mono frame.
inline bool CanPublishEye(const FFVRNativeCamera::RenderMetadata &metadata, std::uint32_t tick,
                          std::uint64_t previousRequest) {
    constexpr auto required = kCaptureCameraApplied | kCaptureProjectionApplied;
    return metadata.eyeIndex < kEyeMono && (metadata.flags & required) == required && metadata.pairId &&
           metadata.requestId && metadata.sampleId && metadata.requestId != previousRequest &&
           std::uint32_t(tick - metadata.requestTick) <= kMaximumEyeAgeMs && metadata.width > 0 &&
           metadata.width <= kMaxWidth && metadata.height > 0 && metadata.height <= kMaxHeight;
}
} // namespace ffvr::capture
