#pragma once
#include "ffvr_native_camera.hpp"
namespace lotd_rig {
bool Initialize(const wchar_t *ini, FFVRNativeCamera::Logger log);
bool PlaceBody(void *actor, lotd_camera::Vec &original, lotd_camera::Vec &placed,
               lotd_camera::Rot &originalRot, lotd_camera::Rot &placedRot);
void Update(void *actor);
bool Prepare(void *actor);
void BeginDraw(void *actor);
void EndDraw();
bool IsBound(void *actor);
bool NeedsNativeHands(void *actor);
bool PrepareNativeHands(void *actor);
void UpdateNativeHands(void *actor, void *weapon);
bool HandDebug(void *actor, unsigned side, lotd_camera::Vec &palm, lotd_camera::Vec &wristGoal);
bool IsStable(void *actor, unsigned side);
bool AimPoint(void *actor, lotd_camera::Vec &point);
bool WeaponHudPose(void *actor, lotd_camera::Vec &position, lotd_camera::Rot &rotation);
void BeginReload(void *actor);
std::uint64_t MuzzleSerial(void *actor);
bool Muzzle(void *actor, lotd_camera::Vec &position, lotd_camera::Rot &direction, unsigned maxAgeMs = 100);
struct Contact {
    void *actor = nullptr;
    lotd_camera::Vec location{}, normal{};
    void *material = nullptr;
    float time = 1;
    bool overlap = false;
};
struct ContactShape {
    lotd_camera::Vec points[8]{};
    unsigned count = 0;
};
bool MeleeShape(void *actor, unsigned side, ContactShape &shape);
bool Overlap(void *actor, lotd_camera::Vec point, Contact &contact, float radiusMeters);
void BeginMeleeAttack(void *actor, bool strong);
void EndMeleeAttack(void *actor, std::uint64_t generation);
std::uint64_t MeleeGeneration(void *actor);
bool MeleeAttackDirection(void *actor, lotd_camera::Rot &rotation);
bool IsMelee(void *actor);
bool ActionBusy(void *actor);
bool MeleeSegment(void *actor, unsigned side, lotd_camera::Vec &grip, lotd_camera::Vec &tip);
bool IsFists(void *actor);
bool Fist(void *actor, unsigned side, lotd_camera::Vec &position, lotd_camera::Rot &rotation);
bool Sweep(void *actor, lotd_camera::Vec start, lotd_camera::Vec end, Contact &contact,
           float radiusMeters = .055f);
bool AssistMeleeEnd(void *actor, lotd_camera::Vec start, lotd_camera::Vec &end, float radiusMeters);
void Forget(void *actor);
void MeasureGeometry(void *actor);
void Stop();
} // namespace lotd_rig
