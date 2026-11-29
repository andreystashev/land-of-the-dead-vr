#pragma once
#include <cstdint>
#include <d3d8.h>
#include "lotd_camera_math.hpp"
namespace FFVRNativeCamera {
using Logger = void (*)(const char *event, const char *detail, long code);
struct RenderMetadata {
    std::uint32_t eyeIndex = 2, flags = 0;
    std::uint64_t pairId = 0, requestId = 0, sampleId = 0;
    std::uint32_t requestTick = 0, width = 0, height = 0;
};
struct Stats {
    std::uint64_t observed = 0, applied = 0, rejected = 0, tracked = 0;
    std::uint64_t projections = 0, visibility = 0, aim = 0, projectionRejected = 0;
    std::uint32_t source = 0, route = 0, actor = 0;
    float nativePosition[3]{}, eyePosition[3]{};
    bool installed = false, supported = false;
};
// MinHook must already be initialized. Only the fingerprinted GOG build is
// eligible, and writes occur immediately before the native camera setter.
bool Initialize(const wchar_t *iniPath, Logger log);
void Stop();
Stats GetStats();
void *LocalController();
void *LocalViewActor();
void BeginWeaponView();
void EndWeaponView();
std::uint64_t FrameSerial();
bool WeaponViewSynced();
bool GetNativePose(lotd_camera::Vec &position, lotd_camera::Rot &rotation);
bool GetEyePose(lotd_camera::Vec &position, lotd_camera::Rot &rotation);
bool GetBodyPose(lotd_camera::Vec &position, lotd_camera::Rot &rotation);
bool GetGripPose(unsigned side, lotd_camera::Vec &position, lotd_camera::Rot &rotation);
bool GetControllerPose(unsigned side, lotd_camera::Vec &position, lotd_camera::Rot &rotation,
                       lotd_camera::Vec &eye);
bool ProjectWorldPoint(lotd_camera::Vec point, float width, float height, float &x, float &y);
bool GetHeadPose(lotd_camera::Vec &position, lotd_camera::Rot &rotation);
bool GetWeaponPose(lotd_camera::Vec &position, lotd_camera::Rot &rotation, lotd_camera::Vec &eye);
bool IsVRGameplay();
bool GetGameplayContext(bool &gameplay);
bool GetMenuPointer(float &x, float &y);
std::uint32_t RecenterId();
float Trigger(unsigned side);
float UnitsPerMeter();
RenderMetadata GetRenderMetadata();
void EndFrame();
bool ApplyTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX *input, D3DMATRIX &output);
} // namespace FFVRNativeCamera
