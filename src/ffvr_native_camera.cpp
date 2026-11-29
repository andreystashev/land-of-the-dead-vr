#include "ffvr_native_camera.hpp"
#include "ffvr_ipc.hpp"
#include "lotd_camera_math.hpp"
#include "MinHook.h"
#include "lotd_weapon.hpp"
#include "lotd_video.hpp"
#include "lotd_rig_math.hpp"
#include "lotd_inventory.hpp"
#include "lotd_reflection.hpp"
#include "lotd_scale_policy.hpp"
#include "lotd_pair_anchor.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdio>

using namespace ffvr;
using namespace lotd_camera;
namespace {
HANDLE mapping = nullptr;
SharedTracking *shared = nullptr;
FFVRNativeCamera::Logger logger = nullptr;
float units = 50;
bool autoScale = true, scaleResolved = false;
float playerHeightCm = 180;
void ResolveScale(void *controller) {
    if (!autoScale || scaleResolved)
        return;
    void *pawn = lotd_reflection::Object(controller, L"Pawn");
    bool crouched = false;
    if (!pawn || (lotd_reflection::Boolean(pawn, L"bIsCrouched", crouched) && crouched))
        return;
    auto height = lotd_reflection::Float(pawn, L"CollisionHeight");
    if (!height || *height < 50 || *height > 120)
        return;
    units = lotd::scale::WorldUnits(*height * 2, playerHeightCm, units);
    scaleResolved = true;
    if (logger) {
        char text[160]{};
        std::snprintf(text, sizeof(text),
                      "mode=Auto capsule_height=%.3f player_height_cm=%.1f units_per_m=%.3f",
                      double(*height * 2), double(playerHeightCm), double(units));
        logger("world_scale", text, 0);
    }
}
using CalcFn = void(__thiscall *)(void *, void **, Vec *, Rot *);
using SceneFn = void *(__thiscall *)(void *, void *, void *, void *, Vec, Rot, float);
CalcFn originalCalc = nullptr;
SceneFn originalScene = nullptr;
void *calcTarget = nullptr;
void *sceneTarget = nullptr;
std::uintptr_t drawReturn = 0, weaponReturn = 0;
thread_local unsigned weaponDepth = 0;
std::uint64_t serial = 0;
std::atomic<unsigned long long> observed{0}, applied{0}, trackedSamples{0}, projections{0}, rejected{0},
    visibility{0};
struct Frame {
    TrackingPose pose{};
    FFVRNativeCamera::RenderMetadata meta{};
    bool valid = false, projection = false;
    Vec base{}, eye{};
    Rot baseRotation{}, eyeRotation{};
    void *viewActor = nullptr;
    DWORD tick = 0;
    std::uint64_t serial = 0, weaponSerial = 0;
};
Frame frame;
PairAnchor pairAnchor;
Quat reference{0, 0, 0, 1};
Vec origin{};
std::uint32_t recenter = 0, host = 0;
bool anchored = false, installed = false;
std::atomic<float> lastNativePosition[3]{}, lastEyePosition[3]{};
std::atomic<std::uint32_t> lastViewActor{0};
std::atomic<void *> localController{nullptr}, localViewActor{nullptr};
bool getpose(TrackingPose &p) {
    if (!shared) {
        wchar_t name[96]{};
        TrackingName(name, 96, GetCurrentProcessId());
        mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
        if (!mapping)
            return false;
        shared = static_cast<SharedTracking *>(
            MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedTracking)));
        if (!shared) {
            CloseHandle(mapping);
            mapping = nullptr;
            return false;
        }
    }
    if (!ValidTracking(*shared, GetCurrentProcessId()) || !ReadTracking(*shared, p))
        return false;
    constexpr auto required = kOrientationValid | kPositionValid | kSessionFocused | kGameplay;
    if ((p.flags & required) != required || DWORD(GetTickCount() - p.tick) > 150 || p.requestedEye >= 2 ||
        (p.renderFlags & (kRenderStereo | kRenderRequestValid)) != (kRenderStereo | kRenderRequestValid) ||
        DWORD(GetTickCount() - p.requestTick) > 150 || !p.pairId || !p.requestId || !p.renderSampleId)
        return false;
    for (const auto &eye : p.eyes)
        for (float angle : eye.fov)
            if (!std::isfinite(angle) || std::fabs(angle) > 1.55f)
                return false;
    return true;
}
#if defined(_MSC_VER)
#include <intrin.h>
#define LOTD_CALLER() reinterpret_cast<std::uintptr_t>(_ReturnAddress())
#else
#define LOTD_CALLER() reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))
#endif
// PlayerCalcView already validates the sample. Keep that frozen packet through
// the complete world/weapon draw even if the host advances its request meanwhile.
bool renderpose(TrackingPose &p) {
    if (!frame.valid || !anchored || DWORD(GetTickCount() - frame.tick) > 150)
        return false;
    p = frame.pose;
    return true;
}
void __fastcall CalcHook(void *self, void *, void **actor, Vec *position, Rot *angles) {
    const auto caller = LOTD_CALLER();
    if (caller == weaponReturn && weaponDepth && position && angles) {
        TrackingPose p{};
        if (renderpose(p)) {
            *position = frame.eye;
            *angles = frame.eyeRotation;
            frame.weaponSerial = frame.serial;
            if (actor)
                *actor = frame.viewActor;
            static DWORD reported = 0;
            if (logger && DWORD(GetTickCount() - reported) > 1000) {
                reported = GetTickCount();
                char text[240]{};
                std::snprintf(
                    text, sizeof(text),
                    "frozen world eye reused: serial=%llu request=%llu eye=%u yaw=%ld pitch=%ld turn=%.3f",
                    static_cast<unsigned long long>(frame.serial),
                    static_cast<unsigned long long>(frame.pose.requestId), frame.pose.requestedEye,
                    long(angles->yaw), long(angles->pitch), double(p.renderTurnYaw));
                logger("weapon_view", text, 0);
            }
            return;
        }
    }
    originalCalc(self, actor, position, angles);
    if (caller != drawReturn || !position || !angles)
        return;
    localController.store(self, std::memory_order_release);
    ResolveScale(self);
    lotd_weapon::DiagnosticTick();
    if (actor && *actor)
        localViewActor.store(*actor, std::memory_order_release);
    ++observed;
    TrackingPose p{};
    if (!getpose(p)) {
        frame = {};
        lotd_inventory::Tick(0);
        ++rejected;
        return;
    }
    Quat head{p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]};
    if (!Normalize(head)) {
        ++rejected;
        return;
    }
    if (!anchored || recenter != p.recenterId || host != p.hostPid) {
        const bool sharedReference = (p.flags & kReferenceValid) != 0;
        const auto *heading = p.reference.orientation;
        if (!HeadingReference(sharedReference ? Quat{heading[0], heading[1], heading[2], heading[3]} : head,
                              reference)) {
            ++rejected;
            return;
        }
        const auto *center = sharedReference ? p.reference.position : p.position;
        origin = {center[0], center[1], center[2]};
        recenter = p.recenterId;
        host = p.hostPid;
        anchored = true;
        pairAnchor.Reset();
        if (logger)
            logger("camera_recenter", "heading only: OpenXR gravity/up preserved; native pitch/roll excluded",
                   0);
    }
    if (frame.valid && frame.meta.requestId == p.requestId)
        p = frame.pose;
    const auto &e = p.eyes[p.requestedEye].pose;
    Vec moved{};
    Rot rotated{};
    Vec nativeBase{};
    Rot levelBase{};
    pairAnchor.Resolve(p.pairId, *position, {0, angles->yaw, 0}, nativeBase, levelBase);
    if (!Transform(nativeBase, levelBase, reference, origin,
                   {e.orientation[0], e.orientation[1], e.orientation[2], e.orientation[3]},
                   {e.position[0], e.position[1], e.position[2]}, p.renderTurnYaw, units, moved, rotated)) {
        ++rejected;
        return;
    }
    if (!frame.valid || frame.meta.requestId != p.requestId) {
        frame = {};
        frame.pose = p;
    }
    frame.base = nativeBase;
    frame.baseRotation = levelBase;
    frame.eye = moved;
    frame.eyeRotation = rotated;
    frame.viewActor = actor ? *actor : nullptr;
    frame.tick = GetTickCount();
    frame.serial = ++serial;
    *position = moved;
    *angles = rotated;
    frame.valid = true;
    frame.meta.eyeIndex = p.requestedEye;
    frame.meta.pairId = p.pairId;
    frame.meta.requestId = p.requestId;
    frame.meta.sampleId = p.renderSampleId;
    frame.meta.requestTick = p.requestTick;
    frame.meta.width = p.renderWidth;
    frame.meta.height = p.renderHeight;
    frame.meta.flags |= kCaptureCameraApplied;
    ++applied;
    if ((p.flags & (kOrientationTracked | kPositionTracked)) == (kOrientationTracked | kPositionTracked))
        ++trackedSamples;
    lastNativePosition[0] = frame.base.x;
    lastNativePosition[1] = frame.base.y;
    lastNativePosition[2] = frame.base.z;
    lastEyePosition[0] = frame.eye.x;
    lastEyePosition[1] = frame.eye.y;
    lastEyePosition[2] = frame.eye.z;
    lastViewActor = std::uint32_t(reinterpret_cast<std::uintptr_t>(frame.viewActor));
    lotd_inventory::Tick(p.reserved);
}
void *__fastcall SceneHook(void *self, void *, void *viewport, void *target, void *actor, Vec position,
                           Rot angles, float fov) {
    if (frame.valid && std::isfinite(fov) && fov >= 30.f && fov < 145.f) {
        float aspect = 4.f / 3.f;
        HWND window = GetForegroundWindow();
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        RECT bounds{};
        if (pid == GetCurrentProcessId() && GetClientRect(window, &bounds) && bounds.right > bounds.left &&
            bounds.bottom > bounds.top)
            aspect =
                std::clamp(float(bounds.right - bounds.left) / float(bounds.bottom - bounds.top), 1.f, 2.4f);
        float slope = 0;
        for (const auto &eye : frame.pose.eyes) {
            for (int i = 0; i < 4; ++i) {
                const float v = std::fabs(std::tan(eye.fov[i])) * (i >= 2 ? aspect : 1.f);
                slope = std::max(slope, v);
            }
        }
        if (std::isfinite(slope) && slope > .01f) {
            const float expanded = std::clamp(2.f * std::atan(slope) * 180.f / pi + 4.f, fov, 145.f);
            if (expanded > fov) {
                fov = expanded;
                ++visibility;
            }
        }
    }
    return originalScene(self, viewport, target, actor, position, angles, fov);
}
} // namespace
namespace FFVRNativeCamera {
bool Initialize(const wchar_t *ini, Logger log) {
    logger = log;
    units = float(std::clamp<int>(GetPrivateProfileIntW(L"Camera", L"UnitsPerMeter", 50, ini), 10, 200));
    wchar_t scaleMode[24]{};
    GetPrivateProfileStringW(L"Camera", L"WorldScaleMode", L"Auto", scaleMode, 24, ini);
    autoScale = _wcsicmp(scaleMode, L"Manual") != 0;
    scaleResolved = false;
    playerHeightCm =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Camera", L"PlayerHeightCm", 180, ini), 140, 210));
    if (autoScale)
        units = 80;
    HMODULE engine = GetModuleHandleW(L"Engine.dll");
    if (!engine) {
        if (logger)
            logger("camera", "Engine.dll missing; camera disabled", 0);
        return false;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(engine);
    const unsigned char site[] = {0xe8, 0x2f, 0x3b, 0xef, 0xff};
    calcTarget = reinterpret_cast<void *>(GetProcAddress(
        engine, "?eventPlayerCalcView@APlayerController@@QAEXAAPAVAActor@@AAVFVector@@AAVFRotator@@@Z"));
    sceneTarget = reinterpret_cast<void *>(GetProcAddress(
        engine,
        "??0FPlayerSceneNode@@QAE@PAVUViewport@@PAVFRenderTarget@@PAVAActor@@VFVector@@VFRotator@@M@Z"));
    if (!calcTarget || !sceneTarget ||
        std::memcmp(reinterpret_cast<const void *>(base + 0x10e516), site, sizeof(site)) != 0) {
        if (logger)
            logger("camera", "unsupported engine fingerprint; camera disabled", 0);
        calcTarget = sceneTarget = nullptr;
        return false;
    }
    const unsigned char weaponSite[] = {0xe8, 0xea, 0x13, 0xf1, 0xff};
    if (std::memcmp(reinterpret_cast<const void *>(base + 0xf0c5b), weaponSite, 5)) {
        if (logger)
            logger("camera", "unsupported weapon camera caller", 0);
        return false;
    }
    drawReturn = base + 0x10e51b;
    weaponReturn = base + 0xf0c60;
    if (MH_CreateHook(calcTarget, reinterpret_cast<void *>(&CalcHook),
                      reinterpret_cast<void **>(&originalCalc)) != MH_OK) {
        if (logger)
            logger("camera", "camera hook creation failed", 0);
        return false;
    }
    if (MH_CreateHook(sceneTarget, reinterpret_cast<void *>(&SceneHook),
                      reinterpret_cast<void **>(&originalScene)) != MH_OK) {
        MH_RemoveHook(calcTarget);
        if (logger)
            logger("camera", "scene hook creation failed", 0);
        return false;
    }
    if (MH_EnableHook(calcTarget) != MH_OK) {
        MH_RemoveHook(sceneTarget);
        MH_RemoveHook(calcTarget);
        if (logger)
            logger("camera", "camera hook enable failed", 0);
        return false;
    }
    if (MH_EnableHook(sceneTarget) != MH_OK) {
        MH_DisableHook(calcTarget);
        MH_RemoveHook(sceneTarget);
        MH_RemoveHook(calcTarget);
        if (logger)
            logger("camera", "scene hook enable failed", 0);
        return false;
    }
    installed = true;
    lotd_video::Initialize(log);
    lotd_weapon::Initialize(ini, log);
    if (logger)
        logger("camera", "native PlayerCalcView and scene culling FOV hooks installed", 0);
    return true;
}
void Stop() {
    lotd_video::Stop();
    localViewActor.store(nullptr, std::memory_order_release);
    lotd_weapon::Stop();
    localController.store(nullptr, std::memory_order_release);
    if (installed) {
        MH_DisableHook(sceneTarget);
        MH_DisableHook(calcTarget);
        MH_RemoveHook(sceneTarget);
        MH_RemoveHook(calcTarget);
        installed = false;
    }
    if (shared)
        UnmapViewOfFile(shared);
    if (mapping)
        CloseHandle(mapping);
    shared = nullptr;
    mapping = nullptr;
    anchored = false;
}
void *LocalViewActor() { return localViewActor.load(std::memory_order_acquire); }
void *LocalController() { return localController.load(std::memory_order_acquire); }
float UnitsPerMeter() { return units; }
bool IsVRGameplay() {
    TrackingPose p{};
    return getpose(p);
}
bool GetGameplayContext(bool &gameplay) {
    TrackingPose p{};
    if (!shared || !ValidTracking(*shared, GetCurrentProcessId()) || !ReadTracking(*shared, p) ||
        DWORD(GetTickCount() - p.tick) > 250)
        return false;
    gameplay = (p.flags & kGameplay) != 0;
    return true;
}
bool GetMenuPointer(float &x, float &y) {
    TrackingPose p{};
    getpose(p);
    if (!shared || !ReadTracking(*shared, p) || !ValidTracking(*shared, GetCurrentProcessId()) ||
        DWORD(GetTickCount() - p.tick) > 150 || !(p.flags & kSessionFocused) || (p.flags & kGameplay) ||
        !p.menuPointerValid || !std::isfinite(p.menuPointerX) || !std::isfinite(p.menuPointerY))
        return false;
    x = std::clamp(p.menuPointerX, 0.f, 1.f);
    y = std::clamp(p.menuPointerY, 0.f, 1.f);
    return true;
}
std::uint32_t RecenterId() { return recenter; }
float Trigger(unsigned side) {
    TrackingPose p{};
    return side < 2 && renderpose(p) ? p.hands[side].trigger : 0.f;
}
void BeginWeaponView() { ++weaponDepth; }
void EndWeaponView() {
    if (weaponDepth)
        --weaponDepth;
}
bool WeaponViewSynced() {
    TrackingPose p{};
    return renderpose(p) && frame.weaponSerial == frame.serial;
}
std::uint64_t FrameSerial() {
    TrackingPose p{};
    return renderpose(p) ? frame.serial : 0;
}
bool GetControllerPose(unsigned side, Vec &position, Rot &rotation, Vec &eye) {
    TrackingPose p{};
    if (side >= 2 || !renderpose(p))
        return false;
    const auto &h = p.hands[side];
    constexpr auto flags = kOrientationValid | kPositionValid;
    if ((h.aimFlags & flags) != flags || (h.gripFlags & flags) != flags)
        return false;
    eye = frame.base;
    return Transform(frame.base, frame.baseRotation, reference, origin,
                     {h.aim.orientation[0], h.aim.orientation[1], h.aim.orientation[2], h.aim.orientation[3]},
                     {h.grip.position[0], h.grip.position[1], h.grip.position[2]}, p.renderTurnYaw, units,
                     position, rotation);
}
bool GetGripPose(unsigned side, Vec &position, Rot &rotation) {
    TrackingPose p{};
    if (side >= 2 || !renderpose(p))
        return false;
    const auto &h = p.hands[side];
    constexpr auto flags = kOrientationValid | kPositionValid;
    if ((h.gripFlags & flags) != flags)
        return false;
    return Transform(
        frame.base, frame.baseRotation, reference, origin,
        {h.grip.orientation[0], h.grip.orientation[1], h.grip.orientation[2], h.grip.orientation[3]},
        {h.grip.position[0], h.grip.position[1], h.grip.position[2]}, p.renderTurnYaw, units, position,
        rotation);
}
bool GetWeaponPose(Vec &position, Rot &rotation, Vec &eye) {
    return GetControllerPose(1, position, rotation, eye);
}
bool GetHeadPose(Vec &position, Rot &rotation) {
    TrackingPose p{};
    if (!renderpose(p))
        return false;
    return Transform(frame.base, frame.baseRotation, reference, origin,
                     {p.orientation[0], p.orientation[1], p.orientation[2], p.orientation[3]},
                     {p.position[0], p.position[1], p.position[2]}, p.renderTurnYaw, units, position,
                     rotation);
}
bool GetNativePose(Vec &position, Rot &rotation) {
    TrackingPose p{};
    if (!renderpose(p))
        return false;
    position = frame.base;
    rotation = frame.baseRotation;
    return true;
}
bool GetEyePose(Vec &position, Rot &rotation) {
    TrackingPose p{};
    if (!renderpose(p))
        return false;
    position = frame.eye;
    rotation = frame.eyeRotation;
    return true;
}
bool GetBodyPose(Vec &position, Rot &rotation) {
    TrackingPose p{};
    Rot head{};
    if (!renderpose(p) || !GetHeadPose(position, head))
        return false;
    rotation = {0,
                static_cast<std::int32_t>(static_cast<std::uint32_t>(frame.baseRotation.yaw) +
                                          static_cast<std::uint32_t>(Units(p.renderTurnYaw))),
                0};
    return true;
}
bool ProjectWorldPoint(Vec point, float width, float height, float &x, float &y) {
    if (!frame.valid || frame.pose.requestedEye >= 2)
        return false;
    return lotd_rig_math::Project(point, frame.eye, lotd_rig_math::FromRot(frame.eyeRotation),
                                  frame.pose.eyes[frame.pose.requestedEye].fov, width, height, x, y);
}
Stats GetStats() {
    Stats s{};
    s.installed = installed;
    s.supported = installed;
    s.observed = observed;
    s.applied = applied;
    s.projections = projections;
    s.rejected = rejected;
    s.visibility = visibility;
    s.tracked = trackedSamples;
    s.source = std::uint32_t(reinterpret_cast<std::uintptr_t>(LocalController()));
    s.route = std::uint32_t(reinterpret_cast<std::uintptr_t>(calcTarget));
    s.actor = lastViewActor;
    for (unsigned i = 0; i < 3; ++i) {
        s.nativePosition[i] = lastNativePosition[i];
        s.eyePosition[i] = lastEyePosition[i];
    }
    return s;
}
RenderMetadata GetRenderMetadata() { return frame.valid && frame.projection ? frame.meta : RenderMetadata{}; }
void EndFrame() {
    if (!frame.valid)
        return;
    frame.projection = false;
    frame.meta.flags &= ~kCaptureProjectionApplied;
    TrackingPose p{};
    if (!getpose(p) || p.requestId != frame.meta.requestId || p.pairId != frame.meta.pairId)
        frame = {};
}
bool ApplyTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX *input, D3DMATRIX &out) {
    if (input && state == D3DTS_VIEW && weaponDepth && frame.valid) {
        static DWORD last = 0;
        if (logger && DWORD(GetTickCount() - last) > 500) {
            last = GetTickCount();
            Vec right{input->_11, input->_21, input->_31}, up{input->_12, input->_22, input->_32},
                forward{input->_13, input->_23, input->_33};
            Vec actual = lotd_rig_math::Scale(
                lotd_rig_math::Add(lotd_rig_math::Add(lotd_rig_math::Scale(right, input->_41),
                                                      lotd_rig_math::Scale(up, input->_42)),
                                   lotd_rig_math::Scale(forward, input->_43)),
                -1);
            char text[260]{};
            std::snprintf(text, sizeof(text),
                          "eye_error_cm=%.4f actual=(%.3f %.3f %.3f) expected=(%.3f %.3f %.3f) forward=(%.4f "
                          "%.4f %.4f)",
                          double(lotd_rig_math::Length(lotd_rig_math::Sub(actual, frame.eye)) * 100 / units),
                          double(actual.x), double(actual.y), double(actual.z), double(frame.eye.x),
                          double(frame.eye.y), double(frame.eye.z), double(forward.x), double(forward.y),
                          double(forward.z));
            logger("weapon_view_matrix", text, 0);
        }
    }

    if (!input || state != D3DTS_PROJECTION || !frame.valid || std::fabs(input->_34 - 1.f) > .001f ||
        std::fabs(input->_44) > .001f)
        return false;
    const auto &f = frame.pose.eyes[frame.pose.requestedEye].fov;
    float l = std::tan(f[0]), r = std::tan(f[1]), u = std::tan(f[2]), d = std::tan(f[3]);
    if (r - l < .05f || u - d < .05f)
        return false;
    out = *input;
    if (weaponDepth) {
        float z = 0, offset = 0;
        if (RetuneNearPlane(input->_33, input->_43, units * .01f, z, offset)) {
            out._33 = z;
            out._43 = offset;
        }
    }
    out._11 = 2.f / (r - l);
    out._22 = 2.f / (u - d);
    out._31 = -(r + l) / (r - l);
    out._32 = -(u + d) / (u - d);
    frame.projection = true;
    frame.meta.flags |= kCaptureProjectionApplied;
    ++projections;
    return true;
}
} // namespace FFVRNativeCamera
