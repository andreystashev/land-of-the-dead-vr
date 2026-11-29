#include "lotd_diagnostics.hpp"
#include "lotd_rig.hpp"
#include "lotd_reflection.hpp"
#include <windows.h>
#include <cstdio>
#include <cmath>
#include <cwchar>
#include <algorithm>
namespace {
using namespace lotd_camera;
struct Coords {
    Vec origin, x, y, z;
};
using NameFn = const wchar_t *(__thiscall *)(void *);
using IsAFn = int(__thiscall *)(void *, void *);
using StaticFn = void *(*)();
using FNameFn = void *(__thiscall *)(unsigned *, const wchar_t *, int);
using MatchFn = int(__thiscall *)(void *, unsigned);
using CoordsFn = Coords *(__thiscall *)(void *, Coords *, unsigned);
using InstanceFn = void *(__thiscall *)(void *, void *);
FILE *file = nullptr;
DWORD period = 500, last = 0;
NameFn getName = nullptr;
IsAFn isa = nullptr;
StaticFn skeletal = nullptr;
FNameFn makeName = nullptr;
MatchFn match = nullptr;
CoordsFn getCoords = nullptr;
bool Finite(Vec v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::fabs(v.x) < 10000000.f &&
           std::fabs(v.y) < 10000000.f && std::fabs(v.z) < 10000000.f;
}
void Vector(Vec v) {
    if (!Finite(v)) {
        std::fputs("null", file);
        return;
    }
    std::fprintf(file, "[%.3f,%.3f,%.3f]", double(v.x), double(v.y), double(v.z));
}
void Rotation(Rot r) { std::fprintf(file, "[%ld,%ld,%ld]", long(r.pitch), long(r.yaw), long(r.roll)); }
void Pose(const char *label, bool valid, Vec p, Rot r) {
    std::fprintf(file, ",\"%s\":", label);
    if (!valid || !Finite(p)) {
        std::fputs("null", file);
        return;
    }
    std::fputs("{\"position\":", file);
    Vector(p);
    std::fputs(",\"rotation_unreal\":", file);
    Rotation(r);
    std::fputc('}', file);
}
void Bone(void *instance, const wchar_t *name, const char *key) {
    std::fprintf(file, ",\"%s\":", key);
    unsigned id = 0;
    makeName(&id, name, 0);
    const int index = id ? match(instance, id) : -1;
    if (index < 0) {
        std::fputs("null", file);
        return;
    }
    Coords c{};
    getCoords(instance, &c, unsigned(index));
    if (!Finite(c.origin) || !Finite(c.x)) {
        std::fputs("null", file);
        return;
    }
    std::fprintf(file, "{\"index\":%d,\"position\":", index);
    Vector(c.origin);
    std::fputs(",\"x_axis\":", file);
    Vector(c.x);
    std::fputs(",\"y_axis\":", file);
    Vector(c.y);
    std::fputs(",\"z_axis\":", file);
    Vector(c.z);
    std::fputc('}', file);
}
} // namespace
namespace lotd_diagnostics {
bool Initialize(const wchar_t *ini, FFVRNativeCamera::Logger logger) {
    const bool enabled = GetPrivateProfileIntW(L"Weapon", L"Diagnostics", 1, ini) != 0;
    HMODULE core = GetModuleHandleW(L"Core.dll"), engine = GetModuleHandleW(L"Engine.dll"),
            own = GetModuleHandleW(L"LOTDVRProbe.dll");
    if (!core || !engine || !own)
        return false;
    getName = reinterpret_cast<NameFn>(GetProcAddress(core, "?GetName@UObject@@QBEPBGXZ"));
    isa = reinterpret_cast<IsAFn>(GetProcAddress(core, "?IsA@UObject@@QBEHPAVUClass@@@Z"));
    skeletal =
        reinterpret_cast<StaticFn>(GetProcAddress(engine, "?StaticClass@USkeletalMesh@@SAPAVUClass@@XZ"));
    makeName = reinterpret_cast<FNameFn>(GetProcAddress(core, "??0FName@@QAE@PBGW4EFindName@@@Z"));
    match = reinterpret_cast<MatchFn>(
        GetProcAddress(engine, "?MatchRefBone@USkeletalMeshInstance@@QAEHVFName@@@Z"));
    getCoords = reinterpret_cast<CoordsFn>(
        GetProcAddress(engine, "?GetBoneCoords@USkeletalMeshInstance@@QAE?AVFCoords@@K@Z"));
    if (!getName || !isa || !skeletal || !makeName || !match || !getCoords)
        return false;
    if (!enabled)
        return true;
    wchar_t path[32768]{};
    DWORD n = GetModuleFileNameW(own, path, 32768);
    if (!n || n >= 32768)
        return false;
    wchar_t *slash = wcsrchr(path, L'\\');
    if (!slash)
        return false;
    std::swprintf(slash + 1, 32768 - (slash + 1 - path), L"hands-diagnostics-%lu.jsonl",
                  GetCurrentProcessId());
    file = _wfopen(path, L"ab");
    if (!file) {
        if (logger)
            logger("hand_diagnostics", "failed to open diagnostics file", GetLastError());
        return false;
    }
    period = DWORD(
        std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"DiagnosticsIntervalMs", 500, ini), 100, 5000));
    std::fprintf(file,
                 "{\"event\":\"session\",\"pid\":%lu,\"tick_ms\":%llu,\"interval_ms\":%lu,\"units_per_"
                 "meter\":%.1f,\"weapon_mode\":\"native_bone_ik\",\"bone_coordinates\":\"native_skeleton_"
                 "world\",\"hand_anchor\":\"palm\",\"pose_source\":\"frozen_xr_eye\"}\n",
                 GetCurrentProcessId(), static_cast<unsigned long long>(GetTickCount64()), period,
                 double(FFVRNativeCamera::UnitsPerMeter()));
    std::fflush(file);
    if (logger)
        logger("hand_diagnostics", "recording hands-diagnostics-<pid>.jsonl", 0);
    return true;
}
void Sample(void *actor) {
    if (!file || !actor)
        return;
    DWORD now = GetTickCount();
    if (last && DWORD(now - last) < period)
        return;
    last = now;
    auto mesh = *reinterpret_cast<void **>(static_cast<unsigned char *>(actor) + 0xd0);
    if (!mesh || !isa(mesh, skeletal()))
        return;
    auto **vtable = *reinterpret_cast<void ***>(mesh);
    auto instance = reinterpret_cast<InstanceFn>(vtable[0x90 / 4])(mesh, actor);
    if (!instance)
        return;
    char name[96]{};
    WideCharToMultiByte(CP_UTF8, 0, getName(mesh), -1, name, sizeof(name), nullptr, nullptr);
    for (char *p = name; *p; ++p)
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' ||
              *p == '-'))
            *p = '_';
    Vec head{}, left{}, right{}, base1{}, base2{};
    Rot headRot{}, leftRot{}, rightRot{};
    bool hv = FFVRNativeCamera::GetHeadPose(head, headRot),
         lv = FFVRNativeCamera::GetControllerPose(0, left, leftRot, base1),
         rv = FFVRNativeCamera::GetControllerPose(1, right, rightRot, base2);
    auto *bytes = static_cast<unsigned char *>(actor);
    const auto root = *reinterpret_cast<Vec *>(bytes + 0x170);
    const auto rootRot = *reinterpret_cast<Rot *>(bytes + 0x17c);
    std::fprintf(file, "{\"event\":\"sample\",\"tick_ms\":%llu,\"mesh\":\"%s\",\"units_per_meter\":%.1f",
                 static_cast<unsigned long long>(GetTickCount64()), name,
                 double(FFVRNativeCamera::UnitsPerMeter()));
    std::fprintf(file, ",\"rig_bound\":%s", lotd_rig::IsBound(actor) ? "true" : "false");
    std::fprintf(file, ",\"left_stable\":%s,\"right_stable\":%s",
                 lotd_rig::IsStable(actor, 0) ? "true" : "false",
                 lotd_rig::IsStable(actor, 1) ? "true" : "false");
    Vec lp{}, rp{}, body{}, renderEye{}, leftPalm{}, rightPalm{}, leftGoal{}, rightGoal{};
    Rot lr{}, rr{}, br{}, er{};
    bool lgv = FFVRNativeCamera::GetGripPose(0, lp, lr), rgv = FFVRNativeCamera::GetGripPose(1, rp, rr),
         bv = FFVRNativeCamera::GetBodyPose(body, br), ev = FFVRNativeCamera::GetEyePose(renderEye, er),
         ld = lotd_rig::HandDebug(actor, 0, leftPalm, leftGoal),
         rd = lotd_rig::HandDebug(actor, 1, rightPalm, rightGoal);
    std::fprintf(file, ",\"render_serial\":%llu",
                 static_cast<unsigned long long>(FFVRNativeCamera::FrameSerial()));
    std::fprintf(file, ",\"weapon_view_synced\":%s", FFVRNativeCamera::WeaponViewSynced() ? "true" : "false");
    Pose("left_grip", lgv, lp, lr);
    Pose("right_grip", rgv, rp, rr);
    Pose("body", bv, body, br);
    Pose("render_eye", ev, renderEye, er);
    Vec native{};
    Rot nr{};
    bool nv = FFVRNativeCamera::GetNativePose(native, nr);
    Pose("native_camera", nv, native, nr);
    Pose("left_palm", ld, leftPalm, {});
    Pose("right_palm", rd, rightPalm, {});
    Pose("left_wrist_target", ld, leftGoal, {});
    Pose("right_wrist_target", rd, rightGoal, {});
    auto clip = lotd_reflection::Integer(actor, L"ReloadCount");
    void *ammo = lotd_reflection::Object(actor, L"AmmoType");
    auto reserve = lotd_reflection::Integer(ammo, L"AmmoAmount");
    std::fputs(",\"clip_ammo\":", file);
    if (clip)
        std::fprintf(file, "%d", *clip);
    else
        std::fputs("null", file);
    std::fputs(",\"reserve_ammo\":", file);
    if (reserve)
        std::fprintf(file, "%d", *reserve);
    else
        std::fputs("null", file);
    Pose("head", hv, head, headRot);
    Pose("left_controller", lv, left, leftRot);
    Pose("right_controller", rv, right, rightRot);
    Pose("original_actor_root", true, root, rootRot);
    Bone(instance, L"Bip01 R UpperArm", "right_upper_arm");
    Bone(instance, L"Bip01 R Forearm", "right_forearm");
    Bone(instance, L"Bip01 R Hand", "right_wrist");
    Bone(instance, L"Bip01 L UpperArm", "left_upper_arm");
    Bone(instance, L"Bip01 L Forearm", "left_forearm");
    Bone(instance, L"Bip01 L Hand", "left_wrist");
    Bone(instance, L"Flash01", "muzzle");
    std::fputs("}\n", file);
    std::fflush(file);
}
void Shot(const Vec &start, const Rot &aim) {
    if (!file)
        return;
    std::fprintf(file, "{\"event\":\"shot\",\"tick_ms\":%llu,\"source\":\"native_muzzle\",\"origin\":",
                 static_cast<unsigned long long>(GetTickCount64()));
    Vector(start);
    std::fputs(",\"rotation_unreal\":", file);
    Rotation(aim);
    std::fputs("}\n", file);
    std::fflush(file);
}
void Stop() {
    if (file) {
        std::fprintf(file, "{\"event\":\"end\",\"tick_ms\":%llu}\n",
                     static_cast<unsigned long long>(GetTickCount64()));
        std::fclose(file);
        file = nullptr;
    }
    last = 0;
}
} // namespace lotd_diagnostics
