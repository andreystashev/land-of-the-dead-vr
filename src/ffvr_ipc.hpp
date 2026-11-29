#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cwchar>

namespace ffvr {
constexpr std::uint32_t kMagic = 0x52564646; // FFVR
constexpr std::uint32_t kVersion = 3;
constexpr std::uint32_t kMaxWidth = 1920;
constexpr std::uint32_t kMaxHeight = 1920;
constexpr std::uint32_t kPixelBytes = kMaxWidth * kMaxHeight * 4;
// Fixed-width ABI shared by the x86 game and x64 host. Producer brackets all
// frame metadata/pixels with odd/even InterlockedIncrement(sequence).
// Host-owned status fields are independent of this frame seqlock.
struct alignas(8) FrameHeader {
    std::uint32_t magic;
    std::uint32_t version;
    std::uint32_t headerBytes;
    std::uint32_t mappingBytes;
    volatile LONG sequence;
    std::uint32_t gamePid;
    std::uint64_t frameId;
    std::uint32_t frameTick;
    std::uint32_t width;
    std::uint32_t height;
    std::uint32_t stride;
    volatile LONG hostReady;
    volatile LONG hostHeartbeat;
    volatile LONG hostError;
    std::uint32_t eyeIndex; // kEyeMono unless native eye request was applied.
    std::uint64_t pairId;
    std::uint64_t requestId;
    std::uint64_t sampleId;
    std::uint32_t requestTick;
    std::uint32_t captureFlags;
    volatile LONG nativeContext; // 0 unknown, 1 menu, 2 gameplay; producer owned.
    volatile LONG nativeContextTick;
    float menuX, menuY, menuWidth, menuHeight;
    volatile LONG videoActive, videoTick;
};
struct alignas(8) SharedFrame {
    FrameHeader header;
    std::uint8_t pixels[kPixelBytes]; // Top-down, opaque BGRA8.
};
static_assert(sizeof(LONG) == 4);
static_assert(sizeof(FrameHeader) == 128);
static_assert(offsetof(FrameHeader, frameId) == 24);
static_assert(offsetof(SharedFrame, pixels) == 128);
constexpr std::uint32_t kMappingBytes = sizeof(SharedFrame);
inline void MappingName(wchar_t *name, std::size_t count, DWORD gamePid) {
    std::swprintf(name, count, L"Local\\LandOfTheDeadVR-%lu", gamePid);
}
inline bool ValidHeader(const FrameHeader &h, DWORD gamePid) {
    return h.magic == kMagic && h.version == kVersion && h.headerBytes == sizeof(FrameHeader) &&
           h.mappingBytes == kMappingBytes && h.gamePid == gamePid;
}
inline bool ValidDimensions(std::uint32_t w, std::uint32_t h, std::uint32_t stride) {
    return w > 0 && h > 0 && w <= kMaxWidth && h <= kMaxHeight && stride == w * 4 &&
           static_cast<std::uint64_t>(stride) * h <= kPixelBytes;
}
constexpr std::uint32_t kTrackingMagic = 0x54564646; // FFVT
constexpr std::uint32_t kOrientationValid = 1;
constexpr std::uint32_t kPositionValid = 2;
constexpr std::uint32_t kSessionFocused = 4;
constexpr std::uint32_t kGameplay = 8; // Explicit host context, never inferred from a native pointer.
constexpr std::uint32_t kOrientationTracked = 16;
constexpr std::uint32_t kPositionTracked = 32;
constexpr std::uint32_t kReferenceValid = 64;
constexpr std::uint32_t kEyeLeft = 0, kEyeRight = 1, kEyeMono = 2;
constexpr std::uint32_t kRenderStereo = 1;
constexpr std::uint32_t kRenderRequestValid = 2;
constexpr std::uint32_t kCaptureCameraApplied = 1;
constexpr std::uint32_t kCaptureProjectionApplied = 2;
constexpr std::uint32_t kCaptureVideo = 4;
struct WirePose {
    float orientation[4]; // x,y,z,w quaternion, OpenXR LOCAL, right handed.
    float position[3];    // Metres, OpenXR LOCAL.
};
struct TrackedHand {
    std::uint32_t gripFlags;
    std::uint32_t aimFlags;
    WirePose grip;
    WirePose aim;
    float trigger;
    float squeeze;
};
struct EyeView {
    WirePose pose;
    float fov[4]; // angleLeft, angleRight, angleUp, angleDown, radians.
};
static_assert(sizeof(WirePose) == 28);
static_assert(sizeof(TrackedHand) == 72);
static_assert(sizeof(EyeView) == 44);
struct alignas(8) TrackingPose {
    std::uint32_t flags;
    std::uint32_t tick;
    std::uint32_t recenterId;
    float orientation[4];  // OpenXR x,y,z,w, LOCAL space, right handed, -Z forward.
    float position[3];     // Metres in LOCAL space.
    float turnYaw;         // Accumulated stick turn, radians. Increasing is turn right.
    std::uint32_t hostPid; // Distinguishes a restarted host; rebase turnYaw then.
    std::uint32_t menuPointerValid;
    float menuPointerX, menuPointerY; // Normalized menu-panel coordinates.
    std::uint32_t reserved;           // Optional tagged lotd::wheel command; zero keeps legacy behavior.
    TrackedHand hands[2];             // Frozen with HMD and eyes during an active stereo request.
    EyeView eyes[2];                  // Frozen request pair, sampled at renderPredictedDisplayTime.
    std::int64_t predictedDisplayTime;
    std::uint64_t sampleId;
    std::int64_t renderPredictedDisplayTime;
    std::uint64_t renderSampleId;
    std::uint64_t pairId;
    std::uint64_t requestId;
    std::uint32_t requestedEye;
    std::uint32_t renderFlags;
    std::uint32_t requestTick;
    std::uint32_t renderWidth;
    std::uint32_t renderHeight;
    float renderTurnYaw; // Frozen with the eye pair, unlike live turnYaw.
    WirePose reference;  // The same horizontal reference and origin used by movement input.
};
struct alignas(8) SharedTracking {
    std::uint32_t magic;
    std::uint32_t version;
    std::uint32_t bytes;
    std::uint32_t gamePid;
    volatile LONG sequence;
    std::uint32_t reserved;
    TrackingPose pose;
};
static_assert(sizeof(TrackingPose) == 400);
static_assert(sizeof(SharedTracking) == 424);
static_assert(offsetof(TrackingPose, hands) == 64);
static_assert(offsetof(TrackingPose, predictedDisplayTime) == 296);
inline void TrackingName(wchar_t *name, std::size_t count, DWORD gamePid) {
    std::swprintf(name, count, L"Local\\LandOfTheDeadVR-Tracking-%lu", gamePid);
}
inline bool ValidTracking(const SharedTracking &shared, DWORD pid) {
    return shared.magic == kTrackingMagic && shared.version == kVersion &&
           shared.bytes == sizeof(SharedTracking) && shared.gamePid == pid;
}
inline void WriteTracking(SharedTracking &shared, const TrackingPose &pose) {
    InterlockedIncrement(&shared.sequence);
    MemoryBarrier();
    shared.pose = pose;
    MemoryBarrier();
    InterlockedIncrement(&shared.sequence);
}
inline bool ReadTracking(SharedTracking &shared, TrackingPose &pose) {
    for (int i = 0; i < 3; ++i) {
        const LONG before = InterlockedCompareExchange(&shared.sequence, 0, 0);
        if (before & 1)
            continue;
        pose = shared.pose;
        MemoryBarrier();
        if (before == InterlockedCompareExchange(&shared.sequence, 0, 0))
            return true;
    }
    return false;
}
} // namespace ffvr
