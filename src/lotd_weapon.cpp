#include "lotd_weapon.hpp"
#include "MinHook.h"
#include "ffvr_capture.hpp"
#include "lotd_canvas.hpp"
#include "lotd_diagnostics.hpp"
#include "lotd_fist_motion.hpp"
#include "lotd_inventory.hpp"
#include "lotd_reflection.hpp"
#include "lotd_rig.hpp"
#include "lotd_rig_math.hpp"
#include "lotd_test_driver.hpp"
#include "lotd_test_mode.hpp"
#include "lotd_weapon_math.hpp"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <unordered_set>
#include <windows.h>
namespace {
using namespace lotd_camera;
using CallFn = void(__thiscall *)(void *, void *, void *, void *);
using DrawFn = void(__thiscall *)(void *, void *, int, int, float);
using NameFn = const wchar_t *(__thiscall *)(void *);
struct Plane {
    float x, y, z, w;
};
using TileFn = void(__thiscall *)(void *, void *, float, float, float, float, float, float, float, float,
                                  float, Plane, Plane);
CallFn callOriginal = nullptr;
DrawFn drawOriginal = nullptr;
TileFn tileOriginal = nullptr;
NameFn getName = nullptr;
using TextFn = void(__thiscall *)(void *, void *, void *);
TextFn textOriginal = nullptr;
void *textTarget = nullptr;
TextFn soundOriginal = nullptr;
void *soundTarget = nullptr;
using PlaySoundFn = void(__thiscall *)(void *, void *, unsigned char, float, unsigned, float, float,
                                       unsigned);
PlaySoundFn playSound = nullptr;
using TickFn = void(__thiscall *)(void *, float);
TickFn guiTickOriginal = nullptr;
void *guiTickTarget = nullptr;
using IsAFn = int(__thiscall *)(void *, void *);
using StaticFn = void *(*)();
IsAFn isa = nullptr;
StaticFn guiClass = nullptr;
void *callTarget = nullptr;
void *drawTarget = nullptr;
void *tileTarget = nullptr;
FFVRNativeCamera::Logger logFn = nullptr;
thread_local unsigned crossDepth = 0, weaponHudDepth = 0, fireDepth = 0, healthDepth = 0;
thread_local unsigned ammoTextIndex = 0;
thread_local bool healthFirst = true;
thread_local float healthX = 0, healthY = 0, healthScale = 1;
thread_local void *drawingWeapon = nullptr;
struct FistTrace {
    bool active = false;
    Vec start{}, end{};
    Rot rotation{};
} fistTrace;
lotd_melee::Motion fistMotion[2];
void *fistWeapon = nullptr;
lotd_rig::ContactShape previousSwingShape[2]{};
thread_local unsigned buttonMeleeDamageDepth = 0, incomingDamageDepth = 0;
using FindFunctionFn = void *(__thiscall *)(void *, unsigned, int);
using EventFn = void(__thiscall *)(void *, void *, void *, void *);
FindFunctionFn findFunction = nullptr;
EventFn processEvent = nullptr, eventOriginal = nullptr;
void *eventTarget = nullptr;
float meleeAssist = .12f;
float reticleScale = .5f;
bool physicalSwings = true;
thread_local bool remappingMelee = false;
thread_local bool gestureSound = false;
thread_local unsigned gestureSoundCalls = 0;
bool automatedTest = false;
enum class ReticleMode { Stock, RightEye, LeftEye, Stereo, Fixed };
ReticleMode reticleMode = ReticleMode::Stock;
thread_local FistTrace firearmRay{};
thread_local unsigned controllerHudDepth = 0;
thread_local bool promptTaken = false;
void *nativeArmActor = nullptr;
void *nativeArmOwner = nullptr;
std::atomic<void *> localWeapon{nullptr};
std::atomic<DWORD> lastWeaponTick{0};
std::atomic<unsigned> shotOverrides{0}, reticlesHidden{0};
std::unordered_set<void *> quantityAudited;
void __fastcall SoundHook(void *actor, void *, void *stack, void *result) {
    if (gestureSound) {
        ++gestureSoundCalls;
        if (logFn)
            logFn("gesture_audio", "native execDemoPlaySound dispatched", 0);
    }
    soundOriginal(actor, stack, result);
}
bool Is(const wchar_t *value, const wchar_t *wanted) { return value && _wcsicmp(value, wanted) == 0; }
BOOL CALLBACK FindGameWindow(HWND window, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(window) && GetWindow(window, GW_OWNER) == nullptr) {
        RECT rect{};
        if (GetClientRect(window, &rect) && rect.right - rect.left >= 320 && rect.bottom - rect.top >= 200) {
            *reinterpret_cast<HWND *>(out) = window;
            return FALSE;
        }
    }
    return TRUE;
}
HWND GameWindow() {
    static HWND window = nullptr;
    DWORD pid = 0;
    if (window && IsWindow(window))
        GetWindowThreadProcessId(window, &pid);
    if (pid != GetCurrentProcessId()) {
        window = nullptr;
        EnumWindows(FindGameWindow, reinterpret_cast<LPARAM>(&window));
    }
    return window;
}
unsigned TriggerFist(void *weapon) {
    bool alternate = false;
    lotd_reflection::Boolean(weapon, L"bDoAltFire", alternate);
    return !lotd_rig::IsFists(weapon) ? 1u : alternate ? 1u : 0u;
}
bool FirePose(Vec &position, Rot &aim, Vec &eye) {
    eye = {};
    // Input/script ticks also run between eye requests, when no render packet
    // is active. Aim at the last displayed barrel instead of falling back to
    // the native body camera on those alternating ticks.
    bool gameplay = false;
    return FFVRNativeCamera::GetGameplayContext(gameplay) && gameplay &&
           lotd_rig::Muzzle(localWeapon.load(std::memory_order_acquire), position, aim, 250);
}
void InstallGuiHook();
void GuiContext(void *self) {
    InstallGuiHook();
    bool active = false;
    if (!self || !lotd_reflection::Boolean(self, L"bActive", active)) {
        static bool reported = false;
        if (!reported && self && logFn) {
            reported = true;
            char text[160]{};
            auto p =
                lotd_reflection::Property(self, L"bActive", "?StaticClass@UBoolProperty@@SAPAVUClass@@XZ");
            std::snprintf(text, sizeof(text), "GUI status reflection failed: self=%p property=%p", self, p);
            logFn("native_context", text, 0);
        }
        return;
    }
    auto x = lotd_reflection::Float(self, L"MouseX"), y = lotd_reflection::Float(self, L"MouseY");
    auto width = lotd_reflection::Integer(self, L"ResX"), height = lotd_reflection::Integer(self, L"ResY");
    RECT bounds{};
    int windowWidth = 0, windowHeight = 0;
    if (GetClientRect(GameWindow(), &bounds)) {
        windowWidth = bounds.right - bounds.left;
        windowHeight = bounds.bottom - bounds.top;
    }
    if (!width)
        width = &windowWidth;
    if (!height)
        height = &windowHeight;
    float u = 0, v = 0;
    if (active && x && y && width && height && *width > 0 && *height > 0 &&
        FFVRNativeCamera::GetMenuPointer(u, v)) {
        *x = u * float(*width - 1);
        *y = v * float(*height - 1);
    }
    ffvr::capture::InputContext(active, x ? *x : 0, y ? *y : 0, width ? float(*width) : 0,
                                height ? float(*height) : 0);
    static int last = -1;
    if (last != int(active)) {
        last = int(active);
        if (logFn)
            logFn("native_context", active ? "GUI active: menu" : "GUI inactive: gameplay", 0);
    }
}
void __fastcall GuiTickHook(void *self, void *, float dt) {
    GuiContext(self);
    guiTickOriginal(self, dt);
    GuiContext(self);
}
void InstallGuiHook() {
    if (guiTickOriginal)
        return;
    HMODULE gui = GetModuleHandleW(L"GUI.dll");
    if (!gui)
        return;
    auto target =
        reinterpret_cast<unsigned char *>(GetProcAddress(gui, "?NativeTick@UGUIController@@UAEXM@Z"));
    if (!target)
        return;
    if (target[0] == 0xe9) {
        std::int32_t delta = 0;
        std::memcpy(&delta, target + 1, 4);
        target += 5 + delta;
    }
    const unsigned char expected[] = {0x51, 0x56, 0x8b, 0xf1, 0x8b};
    if (std::memcmp(target, expected, 5))
        return;
    guiTickTarget = target;
    if (MH_CreateHook(guiTickTarget, reinterpret_cast<void *>(&GuiTickHook),
                      reinterpret_cast<void **>(&guiTickOriginal)) != MH_OK) {
        guiTickOriginal = nullptr;
        return;
    }
    if (MH_EnableHook(guiTickTarget) != MH_OK) {
        MH_RemoveHook(guiTickTarget);
        guiTickOriginal = nullptr;
        return;
    }
    if (logFn)
        logFn("native_context", "native GUI status and controller pointer hook installed", 0);
}
thread_local unsigned actionDepth = 0;
struct ActionView {
    Rot saved{};
    Rot *rotation = nullptr;
    ActionView(void *self, const wchar_t *name) {
        bool gameplay = false;
        Vec head{};
        Rot view{};
        if (self == FFVRNativeCamera::LocalController() && Is(name, L"Action") &&
            FFVRNativeCamera::GetGameplayContext(gameplay) && gameplay &&
            FFVRNativeCamera::GetHeadPose(head, view)) {
            rotation = reinterpret_cast<Rot *>(static_cast<unsigned char *>(self) + 0x17c);
            saved = *rotation;
            view.roll = 0;
            *rotation = view;
            ++actionDepth;
            // Action consumes a cached actor. Refresh through the game's own range,
            // visibility and priority rules while the view follows the headset.
            if (actionDepth == 1) {
                unsigned char empty[64]{};
                lotd_reflection::Invoke(self, L"CheckForActionableActor", empty);
            }
            if (logFn) {
                char text[180]{};
                std::snprintf(text, sizeof(text),
                              "Action target=%ls head_yaw=%ld head_pitch=%ld previous_yaw=%ld",
                              lotd_reflection::Object(self, L"objActionableActor")
                                  ? getName(lotd_reflection::Object(self, L"objActionableActor"))
                                  : L"none",
                              long(view.yaw), long(view.pitch), long(saved.yaw));
                logFn("native_action", text, 0);
            }
        }
    }
    ~ActionView() {
        if (rotation) {
            *rotation = saved;
            --actionDepth;
        }
    }
};
void __fastcall EventHook(void *self, void *, void *function, void *parameters, void *result) {
    auto weapon = localWeapon.load(std::memory_order_acquire);
    const wchar_t *name =
        function && (self == FFVRNativeCamera::LocalController() || self == weapon || self == nativeArmActor)
            ? getName(function)
            : nullptr;
    if (self == nativeArmActor && Is(name, L"Destroyed")) {
        lotd_rig::Forget(self);
        nativeArmActor = nullptr;
        nativeArmOwner = nullptr;
    }
    ActionView view(self, name);
    FistTrace saved = firearmRay;
    bool ray = false;
    if (self == weapon && !fireDepth && !lotd_rig::IsMelee(self) &&
        (Is(name, L"TraceFire") || Is(name, L"ProjectileFire"))) {
        Vec origin{}, eye{};
        Rot aim{};
        if (FirePose(origin, aim, eye)) {
            firearmRay = {true, origin, {}, aim};
            ++fireDepth;
            ray = true;
        }
    }
    eventOriginal(self, function, parameters, result);
    if (ray) {
        --fireDepth;
        firearmRay = saved;
    }
}

void PhysicalMelee(void *weapon) {
    using namespace lotd_rig_math;
    auto meta = FFVRNativeCamera::GetRenderMetadata();
    if (!meta.sampleId || meta.eyeIndex >= 2)
        return;
    if (!physicalSwings || lotd_inventory::Active() || !lotd_rig::IsMelee(weapon) ||
        lotd_rig::ActionBusy(weapon)) {
        for (auto &m : fistMotion)
            m.Reset();
        fistWeapon = nullptr;
        return;
    }
    if (fistWeapon != weapon) {
        for (auto &m : fistMotion)
            m.Reset();
        fistWeapon = weapon;
        if (logFn)
            logFn("native_melee", "physical swing tracking enabled for current melee weapon", 0);
    }
    Vec head{}, motionOrigin{};
    Rot bodyRot{}, nativeRot{};
    if (!FFVRNativeCamera::GetBodyPose(head, bodyRot) ||
        !FFVRNativeCamera::GetNativePose(motionOrigin, nativeRot))
        return;
    Basis body = FromRot(bodyRot);
    float units = FFVRNativeCamera::UnitsPerMeter();
    const bool fists = lotd_rig::IsFists(weapon);
    for (unsigned side = 0; side < 2; ++side) {
        if (FFVRNativeCamera::Trigger(0) > .3f || FFVRNativeCamera::Trigger(1) > .3f) {
            fistMotion[side].Reset();
            continue;
        }
        Vec physicalGrip{};
        Rot physicalRotation{};
        lotd_rig::ContactShape shape{};
        if (!FFVRNativeCamera::GetGripPose(side, physicalGrip, physicalRotation) ||
            !lotd_rig::MeleeShape(weapon, side, shape)) {
            fistMotion[side].Reset();
            continue;
        }
        const Vec tip = shape.points[0];
        const auto trackingSpace = [&](Vec point) {
            return Scale(Unapply(body, Sub(point, motionOrigin)), 1.f / units);
        };
        const Vec relative = trackingSpace(tip);
        const lotd_melee::SwingSample motion{relative, fists ? relative : trackingSpace(physicalGrip)};
        Vec old{};
        static DWORD poseReport = 0;
        if (logFn && side == 1 && DWORD(meta.requestTick - poseReport) > 1000) {
            poseReport = meta.requestTick;
            char text[200]{};
            std::snprintf(text, sizeof(text), "tip_body_m=(%.3f %.3f %.3f) sample=%llu", double(relative.x),
                          double(relative.y), double(relative.z),
                          static_cast<unsigned long long>(meta.sampleId));
            logFn("swing_pose", text, 0);
        }
        if (fistMotion[side].sample == meta.sampleId)
            continue;
        auto oldShape = previousSwingShape[side];
        previousSwingShape[side] = shape;
        for (unsigned n = 0; n < shape.count; ++n)
            previousSwingShape[side].points[n] = trackingSpace(shape.points[n]);
        float speed = 0;
        if (!fistMotion[side].Update(motion, meta.requestTick, FFVRNativeCamera::RecenterId(), meta.sampleId,
                                     old, speed))
            continue;
        if (fistMotion[side].began) {
            // A gesture never enters NormalFire or starts a canned arm animation.
            // Native material impact below supplies blood, sound and damage on
            // contact.
            gestureSound = true;
            gestureSoundCalls = 0;
            void *swingSound =
                lotd_reflection::Object(lotd_reflection::Object(weapon, L"AmmoType"), L"FireSound");
            if (!swingSound)
                swingSound = lotd_reflection::Object(weapon, L"FireSound");
            if (!swingSound) {
                // DOTZ melee sounds are imported from the weapon audio package; the
                // inherited FireSound fields can remain None on these script weapons.
                using Static = void *(*)();
                using Load =
                    void *(__cdecl *)(void *, void *, const wchar_t *, const wchar_t *, unsigned, void *);
                auto soundClass = reinterpret_cast<Static>(
                    GetProcAddress(GetModuleHandleW(L"Engine.dll"), "?StaticClass@USound@@SAPAVUClass@@XZ"));
                auto load = reinterpret_cast<Load>(GetProcAddress(
                    GetModuleHandleW(L"Core.dll"), "?StaticLoadObject@UObject@@SAPAV1@PAVUClass@@PAV1@"
                                                   "PBG2KPAVUPackageMap@@@Z"));
                auto mesh = *reinterpret_cast<void **>(static_cast<unsigned char *>(weapon) + 0xd0);
                const wchar_t *meshName = mesh && getName ? getName(mesh) : nullptr;
                if (soundClass && load && meshName) {
                    std::wstring path = L"DOTZXWeapons.Mixdown.MixdownMelee";
                    path += meshName;
                    path += L"Primary";
                    swingSound = load(soundClass(), nullptr, path.c_str(), nullptr, 0, nullptr);
                }
            }
            // ProcessEvent does not execute indexed native PlaySound. The generated
            // DemoPlaySound event wrapper reaches the same engine audio path.
            bool played = swingSound && playSound;
            if (played)
                playSound(weapon, swingSound, 3, .8f, 0, 0, 1, 0);
            gestureSound = false;
            if (logFn) {
                char text[150]{};
                std::snprintf(text, sizeof(text),
                              "side=%u speed_mps=%.2f sound=%d native_animation=0 audio_calls=%u", side,
                              double(speed), int(played), gestureSoundCalls);
                logFn("melee_gesture", text, 0);
            }
        }
        Vec start = Add(motionOrigin, Apply(body, Scale(old, units))), delta = Sub(tip, start);
        Vec end = Add(tip, Scale(Unit(delta), .06f * units));
        lotd_rig::Contact contact{};
        bool contactFound = false;
        const auto visible = [&](const lotd_rig::Contact &candidate, Vec point) {
            lotd_rig::Contact blocker{};
            return !lotd_rig::Sweep(weapon, physicalGrip, point, blocker, 0) ||
                   blocker.actor == candidate.actor;
        };
        auto trace = [&](Vec from, Vec to) {
            lotd_rig::Contact candidate{};
            if (lotd_rig::Sweep(weapon, from, to, candidate, fists ? .055f : .035f) &&
                visible(candidate, candidate.location) && (!contactFound || candidate.time < contact.time)) {
                contact = candidate;
                contactFound = true;
            }
        };
        if (oldShape.count == shape.count) {
            for (unsigned n = 0; n < shape.count; ++n) {
                Vec previous = Add(motionOrigin, Apply(body, Scale(oldShape.points[n], units)));
                trace(previous, shape.points[n]);
            }
            for (unsigned n = 1; n < shape.count; ++n)
                trace(shape.points[0], shape.points[n]);
        }
        for (unsigned n = 0; n < shape.count; ++n) {
            lotd_rig::Contact inside{};
            if (lotd_rig::Overlap(weapon, shape.points[n], inside, .035f) &&
                visible(inside, shape.points[n]) && (!contactFound || inside.time < contact.time)) {
                contact = inside;
                contactFound = true;
            }
        }
        if (!contactFound) {
            static DWORD lastMiss = 0;
            if (logFn && DWORD(meta.requestTick - lastMiss) >= 500) {
                lastMiss = meta.requestTick;
                char text[180]{};
                std::snprintf(text, sizeof(text), "swing side=%u speed_mps=%.2f contact=0 sample=%llu", side,
                              double(speed), static_cast<unsigned long long>(meta.sampleId));
                logFn("native_melee", text, 0);
            }
            continue;
        }
        unsigned id = 0;
        auto make = reinterpret_cast<lotd_reflection::NameFn>(
            GetProcAddress(GetModuleHandleW(L"Core.dll"), "??0FName@@QAE@PBGW4EFindName@@@Z"));
        if (!make || !findFunction || !processEvent)
            continue;
        make(&id, L"ProcessTraceHitOnMat", 0);
        void *ammunition = lotd_reflection::Object(weapon, L"AmmoType");
        void *fn = id && ammunition ? findFunction(ammunition, id, 0) : nullptr;
        if (!fn) {
            if (logFn)
                logFn("native_melee", "contact found but native ammunition handler missing", 0);
            continue;
        }
        fistTrace = {true, start, end, ToRot(Point(delta, body.y))};
        fistMotion[side].Commit(meta.requestTick);
        if (logFn) {
            char text[260]{};
            std::snprintf(text, sizeof(text),
                          "physical fist side=%u speed_mps=%.2f start=(%.2f %.2f "
                          "%.2f) end=(%.2f %.2f %.2f)",
                          side, double(speed), double(start.x), double(start.y), double(start.z),
                          double(end.x), double(end.y), double(end.z));
            logFn("native_melee", text, 0);
            char target[240]{};
            std::snprintf(target, sizeof(target),
                          "target=%ls points=%u speed=%.3f stroke=%llu direction=(%.3f %.3f "
                          "%.3f)",
                          getName(contact.actor), shape.count, double(speed),
                          static_cast<unsigned long long>(fistMotion[side].generation), double(delta.x),
                          double(delta.y), double(delta.z));
            logFn(contact.overlap ? "melee_contact_overlap" : "melee_contact_sweep", target, 0);
            logFn("melee_contact", target, 0);
        }
        struct HitParameters {
            void *weapon;
            void *other;
            Vec location, normal, x, y, z;
            void *material;
        };
        static_assert(sizeof(HitParameters) == 72);
        Basis axes = Point(delta, body.y);
        HitParameters hit{weapon, contact.actor, contact.location, contact.normal,
                          axes.x, axes.y,        axes.z,           contact.material};
        void *altProperty =
            lotd_reflection::Property(weapon, L"bDoAltFire", "?StaticClass@UBoolProperty@@SAPAVUClass@@XZ");
        auto *altBits = static_cast<unsigned *>(lotd_reflection::Address(weapon, altProperty));
        unsigned mask =
            altProperty ? *reinterpret_cast<unsigned *>(static_cast<unsigned char *>(altProperty) + 0x6c) : 0;
        unsigned saved = altBits ? *altBits & mask : 0;
        if (altBits && mask)
            *altBits = (*altBits & ~mask) | ((speed >= 2.4f || (fists && side == 1)) ? mask : 0);
        processEvent(ammunition, fn, &hit, nullptr);
        if (altBits && mask)
            *altBits = (*altBits & ~mask) | saved;
        fistTrace = {};
    }
}
void __fastcall CallHook(void *self, void *, void *stack, void *result, void *function) {
    const wchar_t *name = function && getName ? getName(function) : nullptr;
    ActionView actionView(self, name);
    if (automatedTest && actionDepth && logFn) {
        char detail[200]{};
        std::snprintf(detail, sizeof(detail), "object=%ls function=%ls", getName(self), name ? name : L"?");
        logFn("action_call", detail, 0);
    }
    if (Is(name, L"Destroyed")) {
        if (self == nativeArmActor) {
            nativeArmActor = nullptr;
            nativeArmOwner = nullptr;
        }
        lotd_rig::Forget(self);
        if (localWeapon.load() == self) {
            localWeapon.store(nullptr);
            lastWeaponTick.store(0);
            fistWeapon = nullptr;
        }
    }
    const bool viewWeapon =
        Is(name, L"drawFirstPersonWeapon") && FFVRNativeCamera::LocalController() != nullptr;
    const bool local =
        lotd_weapon_math::IsRecentLocal(localWeapon.load(std::memory_order_acquire), self, GetTickCount(),
                                        lastWeaponTick.load(std::memory_order_acquire));
    bool gameplayContext = false;
    const bool nativeGameplay = FFVRNativeCamera::GetGameplayContext(gameplayContext) && gameplayContext;
    // Animation callbacks and trigger mapping survive a gap between eye
    // requests. They must not depend on one render packet still being valid.
    const bool meleeButton = local && nativeGameplay && lotd_rig::IsMelee(self);
    void *dispatched = function;
    bool remapped = false;
    if (meleeButton && !remappingMelee && (Is(name, L"Fire") || Is(name, L"AltFire"))) {
        unsigned id = 0;
        auto make = reinterpret_cast<lotd_reflection::NameFn>(
            GetProcAddress(GetModuleHandleW(L"Core.dll"), "??0FName@@QAE@PBGW4EFindName@@@Z"));
        make(&id, Is(name, L"Fire") ? L"AltFire" : L"Fire", 0);
        if (id && findFunction) {
            if (void *other = findFunction(self, id, 0)) {
                dispatched = other;
                remappingMelee = true;
                remapped = true;
                if (logFn)
                    logFn("melee_input",
                          Is(name, L"Fire") ? "right trigger -> strong alternate attack"
                                            : "left trigger -> weak primary attack",
                          0);
            }
        }
    }
    const auto finishGeneration =
        meleeButton && Is(name, L"CheckAnimating") ? lotd_rig::MeleeGeneration(self) : 0;
    if (meleeButton && !gestureSound && Is(name, L"PlayFiring")) {
        bool strong = false;
        lotd_reflection::Boolean(self, L"bDoAltFire", strong);
        lotd_rig::BeginMeleeAttack(self, strong);
    }
    const bool kick = Is(name, L"WeaponKick") && local && nativeGameplay;
    void *kickController = kick ? FFVRNativeCamera::LocalController() : nullptr;
    Rot savedView{};
    if (kickController)
        savedView = *reinterpret_cast<Rot *>(static_cast<unsigned char *>(kickController) + 0x17c);
    const bool hud = Is(name, L"DrawToHud") && local;
    const bool fire = (Is(name, L"TraceFire") || Is(name, L"ProjectileFire")) && local;
    const bool cross = Is(name, L"DrawCrossHair");
    FistTrace savedFirearmRay = firearmRay;
    if (fire && !meleeButton) {
        Vec origin{}, eye{};
        Rot aim{};
        if (FirePose(origin, aim, eye))
            firearmRay = {true, origin, {}, aim};
    }
    const bool controllerHud = Is(name, L"DrawToHud") && self == FFVRNativeCamera::LocalController();
    if (controllerHud) {
        ++controllerHudDepth;
        promptTaken = false;
    }
    void *oldDrawing = drawingWeapon;
    const wchar_t *objectName = self && getName ? getName(self) : nullptr;
    const bool health = Is(name, L"drawQuantity") && objectName && wcsncmp(objectName, L"LifeBar", 7) == 0;
    if (Is(name, L"drawQuantity") && logFn && quantityAudited.insert(self).second) {
        char text[180]{};
        std::snprintf(text, sizeof(text), "object=%ls health_path=%d", objectName ? objectName : L"?",
                      int(health));
        logFn("hud_quantity", text, 0);
    }
    if (health) {
        ++healthDepth;
        healthFirst = true;
    }
    if (viewWeapon) {
        drawingWeapon = self;
        localWeapon.store(self, std::memory_order_release);
        lastWeaponTick.store(GetTickCount(), std::memory_order_release);
    }
    if (hud) {
        ++weaponHudDepth;
        ammoTextIndex = 0;
    }
    if (fire)
        ++fireDepth;
    if (cross)
        ++crossDepth;
    const bool damageCall = (fistTrace.active || buttonMeleeDamageDepth) && Is(name, L"TakeDamage");
    const bool logDamage = damageCall && incomingDamageDepth == 0;
    if (damageCall)
        ++incomingDamageDepth;
    int *healthBefore = logDamage ? lotd_reflection::Integer(self, L"Health") : nullptr;
    int previousHealth = healthBefore ? *healthBefore : 0;
    if (local && Is(name, L"PlayReloading") && nativeGameplay) {
        lotd_rig::BeginReload(self);
        if (logFn)
            logFn("weapon_reload", "native reload started; full authored hands and weapon animation", 0);
    }
    const bool nativeMeleeDamage = fire && meleeButton;
    if (nativeMeleeDamage)
        ++buttonMeleeDamageDepth;
    callOriginal(self, stack, result, dispatched);
    if (nativeMeleeDamage)
        --buttonMeleeDamageDepth;
    if (self == FFVRNativeCamera::LocalController() && Is(name, L"DrawToHud"))
        lotd_inventory::Draw();
    if (remapped)
        remappingMelee = false;
    if (finishGeneration)
        lotd_rig::EndMeleeAttack(self, finishGeneration);
    if ((Is(name, L"SetControllerStatus") || Is(name, L"CloseMenu") || Is(name, L"CloseAll") ||
         Is(name, L"OpenMenu") || Is(name, L"ReplaceMenu") || Is(name, L"CloseTo")) &&
        isa && guiClass && isa(self, guiClass()))
        GuiContext(self);
    // CallFunction must consume bytecode arguments before restoring camera
    // recoil.
    if (kickController)
        *reinterpret_cast<Rot *>(static_cast<unsigned char *>(kickController) + 0x17c) = savedView;
    if (health)
        --healthDepth;
    if (fire)
        --fireDepth;
    if (hud)
        --weaponHudDepth;
    if (cross)
        --crossDepth;
    if (viewWeapon)
        drawingWeapon = oldDrawing;
    if (fireDepth && Is(name, L"AdjustAim") && self != FFVRNativeCamera::LocalController() && result &&
        shotOverrides.load() > 0 && shotOverrides.load() <= 3 && logFn) {
        const Rot actual = *static_cast<Rot *>(result);
        char text[160]{};
        std::snprintf(text, sizeof(text), "weapon returned shot yaw=%ld pitch=%ld",
                      static_cast<long>(actual.yaw), static_cast<long>(actual.pitch));
        logFn("weapon_aim", text, 0);
    }
    if (logDamage && logFn) {
        char text[160]{};
        std::snprintf(text, sizeof(text), "native TakeDamage target=%p health=%d -> %d", self, previousHealth,
                      healthBefore ? *healthBefore : 0);
        logFn("native_melee_damage", text, 0);
    }
    if (damageCall)
        --incomingDamageDepth;
    if (fireDepth && Is(name, L"getTraceFireEnd") && self == localWeapon.load(std::memory_order_acquire) &&
        result && lotd_rig::IsMelee(self)) {
        Vec palm{};
        Rot grip{};
        if (meleeButton) {
            Vec head{};
            Rot view{};
            if (FFVRNativeCamera::GetHeadPose(head, view)) {
                auto distance = lotd_reflection::Float(self, L"TraceDist");
                if (distance && std::isfinite(*distance) && *distance > 0) {
                    float range = *distance;
                    Vec end =
                        lotd_rig_math::Add(head, lotd_rig_math::Scale(lotd_rig_math::FromRot(view).x, range));
                    bool assisted = lotd_rig::AssistMeleeEnd(self, head, end, meleeAssist);
                    *static_cast<Vec *>(result) = end;
                    if (logFn) {
                        char text[180]{};
                        std::snprintf(text, sizeof(text),
                                      "stock TraceDist=%.2f units (%.2f m) assist=%d head-directed=1",
                                      double(range), double(range / FFVRNativeCamera::UnitsPerMeter()),
                                      int(assisted));
                        logFn("native_melee_trace", text, 0);
                    }
                }
            }
        } else if (fistTrace.active)
            *static_cast<Vec *>(result) = fistTrace.end;
        else if (lotd_rig::Fist(self, TriggerFist(self), palm, grip))
            *static_cast<Vec *>(result) =
                lotd_rig_math::Add(palm, lotd_rig_math::Scale(lotd_rig_math::FromRot(grip).x,
                                                              .15f * FFVRNativeCamera::UnitsPerMeter()));
    }
    if (fireDepth && (Is(name, L"GetTraceStart") || Is(name, L"GetFireStart")) &&
        self == localWeapon.load(std::memory_order_acquire) && result) {
        Vec hand{}, eye{};
        Rot pose{};
        if (meleeButton) {
            if (FFVRNativeCamera::GetHeadPose(hand, pose))
                *static_cast<Vec *>(result) = hand;
        } else if (fistTrace.active)
            *static_cast<Vec *>(result) = fistTrace.start;
        else if (lotd_rig::Fist(self, TriggerFist(self), hand, pose))
            *static_cast<Vec *>(result) = hand;
        else if (firearmRay.active) {
            *static_cast<Vec *>(result) = firearmRay.start;
        } else if (FirePose(hand, pose, eye)) {
            *static_cast<Vec *>(result) = hand;
            if (logFn && shotOverrides.load() < 3)
                logFn("weapon_aim", "shot origin follows native muzzle", 0);
        }
    }
    if (fireDepth && Is(name, L"AdjustAim") && self == FFVRNativeCamera::LocalController() && result) {
        Vec hand{}, eye{};
        Rot pose{}, shot{};
        if (FirePose(hand, pose, eye) &&
            lotd_weapon_math::ShotRotation(hand, pose, hand, FFVRNativeCamera::UnitsPerMeter(), shot)) {
            *static_cast<Rot *>(result) = shot;
            lotd_diagnostics::Shot(hand, shot);
            const auto n = ++shotOverrides;
            if ((n <= 3 || n % 100 == 0) && logFn) {
                char text[256]{};
                std::snprintf(text, sizeof(text), "native muzzle shot=%u yaw=%ld pitch=%ld", n,
                              static_cast<long>(shot.yaw), static_cast<long>(shot.pitch));
                logFn("weapon_aim", text, 0);
            }
        }
    }
    if (fireDepth && firearmRay.active && result &&
        (Is(name, L"GetViewRotation") || Is(name, L"AdjustAim")) &&
        (self == FFVRNativeCamera::LocalController() ||
         self == lotd_reflection::Object(FFVRNativeCamera::LocalController(), L"Pawn")))
        *static_cast<Rot *>(result) = firearmRay.rotation;
    if (fireDepth && firearmRay.active && Is(name, L"getTraceFireEnd") && self == localWeapon.load() &&
        result && logFn) {
        Vec end = *static_cast<Vec *>(result);
        char text[330]{};
        std::snprintf(text, sizeof(text),
                      "weapon=%ls origin=(%.4f %.4f %.4f) end=(%.4f %.4f %.4f) yaw=%ld pitch=%ld pair=%llu",
                      getName(self), double(firearmRay.start.x), double(firearmRay.start.y),
                      double(firearmRay.start.z), double(end.x), double(end.y), double(end.z),
                      long(firearmRay.rotation.yaw), long(firearmRay.rotation.pitch),
                      static_cast<unsigned long long>(FFVRNativeCamera::GetRenderMetadata().pairId));
        logFn("ballistic_ray", text, 0);
    }
    if (controllerHud)
        --controllerHudDepth;
    if (fire)
        firearmRay = savedFirearmRay;
}
bool CanvasSize(void *canvas, float &w, float &h) { return lotd::canvas::Size(canvas, w, h); }
bool HudPoint(void *canvas, bool health, unsigned index, float dx, float dy, float &x, float &y) {
    using namespace lotd_rig_math;
    float width = 0, height = 0;
    if (!CanvasSize(canvas, width, height))
        return false;
    Vec point{}, head{};
    Rot r{};
    if (health) {
        if (!FFVRNativeCamera::GetHeadPose(head, r))
            return false;
        Basis axes = FromRot(r);
        float u = FFVRNativeCamera::UnitsPerMeter();
        point = Add(head, Apply(axes, {1.15f * u, (-.30f + dx) * u, (-.27f - dy) * u}));
    } else {
        Rot aim{};
        if (!lotd_rig::WeaponHudPose(localWeapon.load(), point, aim) ||
            !FFVRNativeCamera::GetHeadPose(head, r))
            return false;
        float u = FFVRNativeCamera::UnitsPerMeter();
        Basis axes = FromRot(r);
        point = Add(point, Add(Scale(axes.x, .07f * u), Vec{0, 0, .10f * u}));
        point = Add(point, Add(Scale(axes.y, (float(index) * .035f + dx) * u), Vec{0, 0, -dy * u}));
    }
    return FFVRNativeCamera::ProjectWorldPoint(point, width, height, x, y);
}
void __fastcall TextHook(void *canvas, void *, void *stack, void *result) {
    if (lotd_inventory::Drawing()) {
        textOriginal(canvas, stack, result);
        return;
    }
    bool centered = false;
    if (controllerHudDepth && !healthDepth && !weaponHudDepth && !promptTaken &&
        lotd_reflection::Boolean(canvas, L"bCenter", centered) && centered &&
        FFVRNativeCamera::IsVRGameplay()) {
        promptTaken = true;
        auto message = lotd_reflection::String(FFVRNativeCamera::LocalController(), L"BestActionMessage");
        auto x = lotd_reflection::Float(canvas, L"CurX"), y = lotd_reflection::Float(canvas, L"CurY");
        Vec head{};
        Rot view{};
        float width = 0, height = 0, px = 0, py = 0;
        if (!message.empty() && x && y && CanvasSize(canvas, width, height) &&
            FFVRNativeCamera::GetHeadPose(head, view)) {
            auto basis = lotd_rig_math::FromRot(view);
            float units = FFVRNativeCamera::UnitsPerMeter();
            Vec anchor =
                lotd_rig_math::Add(head, lotd_rig_math::Apply(basis, {1.5f * units, 0, -.20f * units}));
            if (FFVRNativeCamera::ProjectWorldPoint(anchor, width, height, px, py)) {
                lotd::canvas::Region region(canvas);
                float oldX = *x, oldY = *y;
                auto sx = lotd_reflection::Float(canvas, L"FontScaleX"),
                     sy = lotd_reflection::Float(canvas, L"FontScaleY");
                float oldSX = sx ? *sx : 1, oldSY = sy ? *sy : 1, ux = 0, uy = 0;
                if (region.ox)
                    *region.ox = px - width * .5f;
                *x = 0;
                *y = py;
                if (sx && sy &&
                    FFVRNativeCamera::ProjectWorldPoint(
                        lotd_rig_math::Add(anchor, lotd_rig_math::Scale(basis.z, .035f * units)), width,
                        height, ux, uy))
                    *sx = *sy = std::clamp(std::fabs(py - uy) / lotd::canvas::FontHeight(canvas), .1f, 10.f);
                textOriginal(canvas, stack, result);
                *x = oldX;
                *y = oldY;
                if (sx)
                    *sx = oldSX;
                if (sy)
                    *sy = oldSY;
                static DWORD report = 0;
                if (logFn && DWORD(GetTickCount() - report) > 1000) {
                    report = GetTickCount();
                    char text[200]{};
                    std::snprintf(
                        text, sizeof(text), "eye=%u pair=%llu screen=(%.2f %.2f) depth_cm=150",
                        FFVRNativeCamera::GetRenderMetadata().eyeIndex,
                        static_cast<unsigned long long>(FFVRNativeCamera::GetRenderMetadata().pairId),
                        double(px), double(py));
                    logFn("action_prompt", text, 0);
                }
                return;
            }
        }
    }
    auto x = lotd_reflection::Float(canvas, L"CurX"), y = lotd_reflection::Float(canvas, L"CurY");
    float width = 0, height = 0;
    const bool ammo = weaponHudDepth && !crossDepth && !healthDepth && FFVRNativeCamera::IsVRGameplay() &&
                      x && y && CanvasSize(canvas, width, height);
    if (!ammo) {
        textOriginal(canvas, stack, result);
        return;
    }
    float oldX = *x, oldY = *y, px = 0, py = 0;
    lotd::canvas::Region fullViewport(canvas);
    auto sx = lotd_reflection::Float(canvas, L"FontScaleX"),
         sy = lotd_reflection::Float(canvas, L"FontScaleY");
    float oldSX = sx ? *sx : 1, oldSY = sy ? *sy : 1;
    auto style = static_cast<unsigned char *>(lotd_reflection::Address(
        canvas, lotd_reflection::Property(canvas, L"Style", "?StaticClass@UByteProperty@@SAPAVUClass@@XZ")));
    unsigned char oldStyle = style ? *style : 0;
    if (HudPoint(canvas, false, ammoTextIndex++, 0, 0, px, py)) {
        static DWORD report = 0;
        if (logFn && ammoTextIndex == 1 && DWORD(GetTickCount() - report) > 1000) {
            report = GetTickCount();
            char text[200]{};
            std::snprintf(text, sizeof(text),
                          "ammo anchor screen=(%.1f %.1f) original=(%.1f %.1f) "
                          "viewport=%.0fx%.0f",
                          double(px), double(py), double(oldX), double(oldY), double(width), double(height));
            logFn("weapon_hud", text, 0);
        }
        *x = px;
        *y = py;
        float upX = 0, upY = 0;
        if (sx && sy && HudPoint(canvas, false, ammoTextIndex - 1, 0, -.022f, upX, upY)) {
            float scale = std::clamp(std::fabs(upY - py) / lotd::canvas::FontHeight(canvas), .1f, 10.f);
            *sx = scale;
            *sy = scale;
        }
    } else if (style)
        *style = 0;
    textOriginal(canvas, stack, result);
    *x = oldX;
    *y = oldY;
    if (sx)
        *sx = oldSX;
    if (sy)
        *sy = oldSY;
    if (style)
        *style = oldStyle;
}
struct PendingReticle {
    void *canvas = nullptr, *material = nullptr;
    float args[9]{};
    Plane p{}, q{};
    std::uint64_t serial = 0;
} pendingReticle;
void __fastcall TileHook(void *canvas, void *, void *material, float a, float b, float c, float d, float e,
                         float f, float g, float h, float i, Plane p, Plane q) {
    if (lotd_inventory::Drawing()) {
        tileOriginal(canvas, material, a, b, c, d, e, f, g, h, i, p, q);
        return;
    }
    const wchar_t *name = material && getName ? getName(material) : nullptr;
    if (healthDepth && FFVRNativeCamera::IsVRGameplay()) {
        if (healthFirst) {
            healthFirst = false;
            healthX = a;
            healthY = b;
            healthScale = d > 1 ? .12f / d : .001f;
        }
        float x = 0, y = 0, xx = 0, yy = 0;
        if (!HudPoint(canvas, true, 0, (a - healthX) * healthScale, (b - healthY) * healthScale, x, y) ||
            !HudPoint(canvas, true, 0, (a - healthX + c) * healthScale, (b - healthY + d) * healthScale, xx,
                      yy))
            return;
        a = x;
        b = y;
        c = xx - x;
        d = yy - y;
    }
    const bool reticle = crossDepth || (weaponHudDepth && Is(name, L"Reticule"));
    if (weaponHudDepth && !healthDepth && !reticle && FFVRNativeCamera::IsVRGameplay()) {
        float w = 0, h = 0;
        if (CanvasSize(canvas, w, h) && b > h * .65f)
            return;
    }
    if (reticle && lotd_inventory::Active())
        return;
    if (reticle && reticleMode == ReticleMode::Stock && automatedTest && logFn) {
        const auto meta = FFVRNativeCamera::GetRenderMetadata();
        if (meta.eyeIndex < 2 && meta.pairId) {
            char detail[180]{};
            std::snprintf(detail, sizeof(detail), "eye=%u pair=%llu tile=(%.2f %.2f %.2f %.2f) material=%ls",
                          meta.eyeIndex, static_cast<unsigned long long>(meta.pairId), double(a), double(b),
                          double(c), double(d), name ? name : L"?");
            logFn("stock_reticle", detail, 0);
        }
    }
    if (reticle && reticleMode != ReticleMode::Stock) {
        Vec start{};
        Rot aim{};
        if (FFVRNativeCamera::IsVRGameplay()) {
            const auto serial = FFVRNativeCamera::FrameSerial();
            if (serial && lotd_rig::MuzzleSerial(localWeapon.load()) != serial) {
                pendingReticle = {canvas, material, {a, b, c, d, e, f, g, h, i}, p, q, serial};
                return;
            }
            auto eye = FFVRNativeCamera::GetRenderMetadata().eyeIndex;
            if ((reticleMode == ReticleMode::RightEye && eye != 1) ||
                (reticleMode == ReticleMode::LeftEye && eye != 0))
                return;
            if (!lotd_rig::Muzzle(localWeapon.load(std::memory_order_acquire), start, aim)) {
                ++reticlesHidden;
                return;
            }
            Vec point{};
            if (!lotd_rig::AimPoint(localWeapon.load(std::memory_order_acquire), point)) {
                ++reticlesHidden;
                return;
            }
            float width = 0, height = 0;
            float x = 0, y = 0;
            if (!CanvasSize(canvas, width, height) ||
                !FFVRNativeCamera::ProjectWorldPoint(point, width, height, x, y)) {
                ++reticlesHidden;
                return;
            }
            static std::uint64_t drawnSerial = 0;
            if (serial && drawnSerial == serial)
                return;
            drawnSerial = serial;
            float aspect = c > 0 ? d / c : 1.f;
            c = width * .006f * (reticleScale / .5f);
            d = c * aspect;
            a = x - c * .5f;
            b = y - d * .5f;
            if (automatedTest && logFn) {
                char text[240]{};
                std::snprintf(text, sizeof(text),
                              "eye=%u pair=%llu render_serial=%llu muzzle_serial=%llu impact=(%.4f %.4f "
                              "%.4f) pixel=(%.4f %.4f)",
                              eye,
                              static_cast<unsigned long long>(FFVRNativeCamera::GetRenderMetadata().pairId),
                              static_cast<unsigned long long>(serial),
                              static_cast<unsigned long long>(lotd_rig::MuzzleSerial(localWeapon.load())),
                              double(point.x), double(point.y), double(point.z), double(x), double(y));
                logFn("reticle_projection", text, 0);
            }
        }
    }
    tileOriginal(canvas, material, a, b, c, d, e, f, g, h, i, p, q);
}
unsigned InventoryCount(void *pawn) {
    unsigned count = 0;
    for (void *p = lotd_reflection::Object(pawn, L"Inventory"); p && count < 128;
         p = lotd_reflection::Object(p, L"Inventory"))
        ++count;
    return count;
}
void *StockArmActor(void *pawn) {
    if (nativeArmOwner == pawn && nativeArmActor)
        return nativeArmActor;
    nativeArmActor = nullptr;
    nativeArmOwner = pawn;
    unsigned inventoryBefore = InventoryCount(pawn);
    using Static = void *(*)();
    using Load = void *(__cdecl *)(void *, void *, const wchar_t *, const wchar_t *, unsigned, void *);
    using Level = void *(__thiscall *)(void *);
    // Engine 2226: the actor template precedes the flags; owner and instigator follow them.
    using Spawn = void *(__thiscall *)(void *level, void *type, unsigned name, Vec position, Rot rotation,
                                       void *actorTemplate, int noCollisionFail, int remoteOwned, void *owner,
                                       void *instigator);
    auto core = GetModuleHandleW(L"Core.dll"), engine = GetModuleHandleW(L"Engine.dll");
    auto actorClass =
        reinterpret_cast<Static>(GetProcAddress(engine, "?StaticClass@AActor@@SAPAVUClass@@XZ"));
    auto load = reinterpret_cast<Load>(
        GetProcAddress(core, "?StaticLoadClass@UObject@@SAPAVUClass@@PAV2@PAV1@PBG2KPAVUPackageMap@@@Z"));
    auto level = reinterpret_cast<Level>(GetProcAddress(engine, "?GetLevel@AActor@@QBEPAVULevel@@XZ"));
    auto spawn = reinterpret_cast<Spawn>(GetProcAddress(
        engine,
        "?SpawnActor@ULevel@@UAEPAVAActor@@PAVUClass@@VFName@@VFVector@@VFRotator@@PAV2@HH4PAVAPawn@@@Z"));
    using Flags = void(__thiscall *)(void *, unsigned);
    auto setFlags = reinterpret_cast<Flags>(GetProcAddress(core, "?SetFlags@UObject@@QAEXK@Z"));
    if (actorClass && load && level && spawn && setFlags) {
        void *cls = load(actorClass(), nullptr, L"DOTZWeapons.FistWeapon", nullptr, 0, nullptr);
        if (cls)
            nativeArmActor = spawn(level(pawn), cls, 0,
                                   *reinterpret_cast<Vec *>(static_cast<unsigned char *>(pawn) + 0x170), {},
                                   nullptr, 1, 0, pawn, pawn);
    }
    if (nativeArmActor) {
        // RF_Transient is 0x4000 in this engine's Core.Object; never serialize the skin carrier.
        setFlags(nativeArmActor, 0x4000);
        auto tick = lotd_reflection::Property(nativeArmActor, L"bStatic",
                                              "?StaticClass@UBoolProperty@@SAPAVUClass@@XZ");
        if (auto bits = static_cast<unsigned *>(lotd_reflection::Address(nativeArmActor, tick)))
            *bits |= *reinterpret_cast<unsigned *>(static_cast<unsigned char *>(tick) + 0x6c);
        auto prop = lotd_reflection::Property(nativeArmActor, L"bHidden",
                                              "?StaticClass@UBoolProperty@@SAPAVUClass@@XZ");
        if (auto bits = static_cast<unsigned *>(lotd_reflection::Address(nativeArmActor, prop)))
            *bits |= *reinterpret_cast<unsigned *>(static_cast<unsigned char *>(prop) + 0x6c);
        if (logFn)
            logFn("native_arms_created",
                  InventoryCount(pawn) == inventoryBefore
                      ? "transient stock fist skin; inventory_unchanged=1 tick=0 input=0"
                      : "ERROR: native skin altered inventory",
                  0);
    }
    return nativeArmActor;
}
void DrawMissingNativeHands(void *canvas, void *weapon, float fov) {
    if (!lotd_rig::NeedsNativeHands(weapon))
        return;
    void *pawn = lotd_reflection::Object(FFVRNativeCamera::LocalController(), L"Pawn");
    void *arms = StockArmActor(pawn);
    bool hidden = false;
    if (!arms) {
        static bool reported = false;
        if (!reported && logFn) {
            reported = true;
            logFn("native_arms_missing", "no stock arm actor or fists in inventory", 0);
        }
        return;
    }
    lotd_reflection::Boolean(arms, L"bHidden", hidden);
    auto location = reinterpret_cast<Vec *>(static_cast<unsigned char *>(arms) + 0x170);
    auto angle = reinterpret_cast<Rot *>(static_cast<unsigned char *>(arms) + 0x17c);
    Vec savedLocation = *location;
    Rot savedRotation = *angle;
    *location = *reinterpret_cast<Vec *>(static_cast<unsigned char *>(weapon) + 0x170);
    *angle = *reinterpret_cast<Rot *>(static_cast<unsigned char *>(weapon) + 0x17c);
    lotd_rig::BeginDraw(arms);
    if (lotd_rig::PrepareNativeHands(arms)) {
        Vec before{}, placed{};
        Rot rotation{}, placedRotation{};
        bool moved = lotd_rig::PlaceBody(arms, before, placed, rotation, placedRotation);
        lotd_rig::UpdateNativeHands(arms, weapon);
        auto prop =
            lotd_reflection::Property(arms, L"bHidden", "?StaticClass@UBoolProperty@@SAPAVUClass@@XZ");
        auto bits = static_cast<unsigned *>(lotd_reflection::Address(arms, prop));
        unsigned saved = bits ? *bits : 0;
        if (bits)
            *bits &= ~*reinterpret_cast<unsigned *>(static_cast<unsigned char *>(prop) + 0x6c);
        FFVRNativeCamera::BeginWeaponView();
        drawOriginal(canvas, arms, 0, 0, fov);
        FFVRNativeCamera::EndWeaponView();
        if (bits) {
            unsigned mask = *reinterpret_cast<unsigned *>(static_cast<unsigned char *>(prop) + 0x6c);
            *bits = (*bits & ~mask) | (saved & mask);
        }
        if (moved) {
            *reinterpret_cast<Vec *>(static_cast<unsigned char *>(arms) + 0x170) = before;
            *reinterpret_cast<Rot *>(static_cast<unsigned char *>(arms) + 0x17c) = rotation;
        }
        static DWORD last = 0;
        if (logFn && DWORD(GetTickCount() - last) > 500) {
            last = GetTickCount();
            logFn("native_arms_draw", "stock fist skin rendered once; hidden state restored", 0);
        }
    }
    lotd_rig::EndDraw();
    *location = savedLocation;
    *angle = savedRotation;
}
void __fastcall DrawHook(void *canvas, void *, void *actor, int wire, int clear, float fov) {
    lotd_inventory::ObserveCanvas(canvas);
    if (actor && actor == drawingWeapon) {
        LARGE_INTEGER start{}, afterRig{}, afterDraw{}, frequency{};
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&start);
        lotd_rig::BeginDraw(actor);
        if (!lotd_rig::Prepare(actor)) {
            lotd_test_driver::Tick(actor);
            lotd_rig::EndDraw();
            return;
        }
        Vec original{}, placed{};
        Rot originalRot{}, placedRot{};
        bool moved = lotd_rig::PlaceBody(actor, original, placed, originalRot, placedRot);
        lotd_rig::Update(actor);
        QueryPerformanceCounter(&afterRig);
        FFVRNativeCamera::BeginWeaponView();
        drawOriginal(canvas, actor, wire, clear, fov);
        QueryPerformanceCounter(&afterDraw);
        static DWORD costReport = 0;
        static double rigSum = 0, drawSum = 0, maxMs = 0;
        static unsigned costSamples = 0;
        double rigMs = double(afterRig.QuadPart - start.QuadPart) * 1000 / frequency.QuadPart,
               drawMs = double(afterDraw.QuadPart - afterRig.QuadPart) * 1000 / frequency.QuadPart;
        rigSum += rigMs;
        drawSum += drawMs;
        maxMs = std::max(maxMs, rigMs + drawMs);
        ++costSamples;
        if (logFn && GetTickCount() - costReport > 1000) {
            char text[180]{};
            std::snprintf(text, sizeof(text), "samples=%u rig_ms=%.3f draw_ms=%.3f max_ms=%.3f", costSamples,
                          rigSum / costSamples, drawSum / costSamples, maxMs);
            logFn("render_cost", text, 0);
            costReport = GetTickCount();
            costSamples = 0;
            rigSum = drawSum = maxMs = 0;
        }
        FFVRNativeCamera::EndWeaponView();
        if (pendingReticle.canvas && pendingReticle.serial == FFVRNativeCamera::FrameSerial()) {
            auto pending = pendingReticle;
            pendingReticle = {};
            ++crossDepth;
            TileHook(pending.canvas, nullptr, pending.material, pending.args[0], pending.args[1],
                     pending.args[2], pending.args[3], pending.args[4], pending.args[5], pending.args[6],
                     pending.args[7], pending.args[8], pending.p, pending.q);
            --crossDepth;
        }
        lotd_diagnostics::Sample(actor);
        lotd_rig::MeasureGeometry(actor);
        PhysicalMelee(actor);
        lotd_test_driver::Tick(actor);
        lotd_inventory::Draw();
        lotd_rig::EndDraw();
        DrawMissingNativeHands(canvas, actor, fov);
        if (moved) {
            auto *location = reinterpret_cast<Vec *>(static_cast<unsigned char *>(actor) + 0x170);
            if (std::memcmp(location, &placed, sizeof(placed)) == 0)
                *location = original;
            auto *rotation = reinterpret_cast<Rot *>(static_cast<unsigned char *>(actor) + 0x17c);
            if (std::memcmp(rotation, &placedRot, sizeof(placedRot)) == 0)
                *rotation = originalRot;
        }
        return;
    }
    drawOriginal(canvas, actor, wire, clear, fov);
}

} // namespace
namespace lotd_weapon {
void DiagnosticTick() {
    if (automatedTest) {
        void *pawn = lotd_reflection::Object(FFVRNativeCamera::LocalController(), L"Pawn");
        lotd_test_driver::Tick(lotd_reflection::Object(pawn, L"Weapon"));
    }
}
bool Initialize(const wchar_t *ini, FFVRNativeCamera::Logger logger) {
    if (GetPrivateProfileIntW(L"Weapon", L"Enabled", 1, ini) == 0) {
        if (logger)
            logger("weapon_aim", "disabled by configuration", 0);
        return false;
    }
    logFn = logger;
    wchar_t reticle[24]{};
    GetPrivateProfileStringW(L"Weapon", L"ReticleMode", L"Stock", reticle, 24, ini);
    reticleMode = Is(reticle, L"RightEye")  ? ReticleMode::RightEye
                  : Is(reticle, L"LeftEye") ? ReticleMode::LeftEye
                  : Is(reticle, L"Stereo")  ? ReticleMode::Stereo
                  : Is(reticle, L"Fixed")   ? ReticleMode::Fixed
                                            : ReticleMode::Stock;
    reticleScale =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"ReticleScalePercent", 50, ini), 10, 100)) *
        .01f;
    meleeAssist =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"MeleeAssistRadiusCm", 12, ini), 0, 25)) *
        .01f;
    lotd_inventory::Initialize(logger);
    wchar_t meleeMode[32]{};
    GetPrivateProfileStringW(L"Weapon", L"MeleeMode", L"Hybrid", meleeMode, 32, ini);
    physicalSwings = _wcsicmp(meleeMode, L"Buttons") != 0;
    automatedTest = lotd_test::Enabled(ini);
    lotd_test_driver::Initialize(ini, logger);
    lotd_diagnostics::Initialize(ini, logger);
    HMODULE core = GetModuleHandleW(L"Core.dll"), engine = GetModuleHandleW(L"Engine.dll");
    if (!core || !engine)
        return false;
    getName = reinterpret_cast<NameFn>(GetProcAddress(core, "?GetName@UObject@@QBEPBGXZ"));
    callTarget = reinterpret_cast<void *>(
        GetProcAddress(core, "?CallFunction@UObject@@UAEXAAUFFrame@@QAXPAVUFunction@@@Z"));
    drawTarget = reinterpret_cast<void *>(GetProcAddress(engine, "?DrawActor@UCanvas@@QAEXPAVAActor@@HHM@Z"));
    tileTarget = reinterpret_cast<void *>(
        GetProcAddress(engine, "?DrawTile@UCanvas@@UAEXPAVUMaterial@@MMMMMMMMMVFPlane@@1@Z"));
    findFunction = reinterpret_cast<FindFunctionFn>(
        GetProcAddress(core, "?FindFunction@UObject@@QAEPAVUFunction@@VFName@@H@Z"));
    processEvent =
        reinterpret_cast<EventFn>(GetProcAddress(core, "?ProcessEvent@UObject@@UAEXPAVUFunction@@PAX1@Z"));
    isa = reinterpret_cast<IsAFn>(GetProcAddress(core, "?IsA@UObject@@QBEHPAVUClass@@@Z"));
    guiClass = reinterpret_cast<StaticFn>(
        GetProcAddress(engine, "?StaticClass@UBaseGUIController@@SAPAVUClass@@XZ"));
    if (!getName || !callTarget || !drawTarget || !tileTarget)
        return false;
    const unsigned char callBytes[] = {0xe9, 0xba, 0xb8, 0x03, 0x00},
                        drawBytes[] = {0xe9, 0x73, 0xa9, 0x0e, 0x00},
                        tileBytes[] = {0xe9, 0xea, 0x69, 0x0e, 0x00};
    if (std::memcmp(callTarget, callBytes, 5) || std::memcmp(drawTarget, drawBytes, 5) ||
        std::memcmp(tileTarget, tileBytes, 5)) {
        if (logFn)
            logFn("weapon_aim", "unsupported engine/core fingerprint; disabled", 0);
        return false;
    }
    if (!lotd_rig::Initialize(ini, logFn)) {
        if (logFn)
            logFn("native_rig", "missing engine exports", 0);
        return false;
    }
    void *targets[] = {callTarget, drawTarget, tileTarget};
    void *detours[] = {reinterpret_cast<void *>(&CallHook), reinterpret_cast<void *>(&DrawHook),
                       reinterpret_cast<void *>(&TileHook)};
    void **originals[] = {reinterpret_cast<void **>(&callOriginal), reinterpret_cast<void **>(&drawOriginal),
                          reinterpret_cast<void **>(&tileOriginal)};
    unsigned created = 0, enabled = 0;
    for (; created < 3; ++created)
        if (MH_CreateHook(targets[created], detours[created], originals[created]) != MH_OK)
            break;
    if (created == 3)
        for (; enabled < 3; ++enabled)
            if (MH_EnableHook(targets[enabled]) != MH_OK)
                break;
    if (enabled != 3) {
        while (enabled)
            MH_DisableHook(targets[--enabled]);
        while (created)
            MH_RemoveHook(targets[--created]);
        callOriginal = nullptr;
        drawOriginal = nullptr;
        tileOriginal = nullptr;
        if (logFn)
            logFn("weapon_aim", "hook installation failed", 0);
        return false;
    }
    auto text = reinterpret_cast<unsigned char *>(
        GetProcAddress(engine, "?execDrawText@UCanvas@@QAEXAAUFFrame@@QAX@Z"));
    if (text && text[0] == 0xe9) {
        std::int32_t delta = 0;
        std::memcpy(&delta, text + 1, 4);
        text += 5 + delta;
    }
    textTarget = text;
    if (textTarget &&
        MH_CreateHook(textTarget, reinterpret_cast<void *>(&TextHook),
                      reinterpret_cast<void **>(&textOriginal)) == MH_OK &&
        MH_EnableHook(textTarget) == MH_OK) {
        if (logFn)
            logFn("weapon_hud", "stereo health plane and gun-anchored native ammo text installed", 0);
    } else {
        textOriginal = nullptr;
        if (logFn)
            logFn("weapon_hud", "ammo text hook unavailable", 0);
    }
    eventTarget =
        reinterpret_cast<void *>(GetProcAddress(core, "?ProcessEvent@UObject@@UAEXPAVUFunction@@PAX1@Z"));
    if (eventTarget && *static_cast<unsigned char *>(eventTarget) == 0xe9) {
        std::int32_t delta = 0;
        std::memcpy(&delta, static_cast<unsigned char *>(eventTarget) + 1, 4);
        eventTarget = static_cast<unsigned char *>(eventTarget) + 5 + delta;
    }
    if (eventTarget && MH_CreateHook(eventTarget, reinterpret_cast<void *>(&EventHook),
                                     reinterpret_cast<void **>(&eventOriginal)) == MH_OK) {
        if (MH_EnableHook(eventTarget) != MH_OK) {
            MH_RemoveHook(eventTarget);
            eventOriginal = nullptr;
        }
    }
    if (logFn)
        logFn("native_action_hook",
              eventOriginal ? "ProcessEvent and script Action routes installed"
                            : "ProcessEvent hook unavailable; script Action route remains",
              0);
    InstallGuiHook();
    playSound = reinterpret_cast<PlaySoundFn>(
        GetProcAddress(engine, "?eventDemoPlaySound@AActor@@QAEXPAVUSound@@EMKMMK@Z"));
    auto *sound = reinterpret_cast<unsigned char *>(
        GetProcAddress(engine, "?execDemoPlaySound@AActor@@QAEXAAUFFrame@@QAX@Z"));
    if (sound && sound[0] == 0xe9) {
        std::int32_t delta = 0;
        std::memcpy(&delta, sound + 1, 4);
        sound += 5 + delta;
    }
    soundTarget = sound;
    if (soundTarget && MH_CreateHook(soundTarget, reinterpret_cast<void *>(&SoundHook),
                                     reinterpret_cast<void **>(&soundOriginal)) == MH_OK) {
        if (MH_EnableHook(soundTarget) != MH_OK) {
            MH_RemoveHook(soundTarget);
            soundOriginal = nullptr;
        }
    }
    if (logFn)
        logFn("weapon_aim", "native skeletal arms, muzzle fire and stereo reticle hooks installed", 0);
    return true;
}
void Stop() {
    lotd_inventory::Stop();
    if (eventOriginal) {
        MH_DisableHook(eventTarget);
        MH_RemoveHook(eventTarget);
        eventOriginal = nullptr;
    }
    if (soundOriginal) {
        MH_DisableHook(soundTarget);
        MH_RemoveHook(soundTarget);
        soundOriginal = nullptr;
    }
    if (textOriginal) {
        MH_DisableHook(textTarget);
        MH_RemoveHook(textTarget);
        textOriginal = nullptr;
    }
    if (guiTickOriginal) {
        MH_DisableHook(guiTickTarget);
        MH_RemoveHook(guiTickTarget);
        guiTickOriginal = nullptr;
    }
    for (auto &m : fistMotion)
        m.Reset();
    fistWeapon = nullptr;
    lotd_rig::Stop();
    lotd_diagnostics::Stop();
    localWeapon.store(nullptr, std::memory_order_release);
    lastWeaponTick.store(0, std::memory_order_release);
    if (tileOriginal) {
        MH_DisableHook(tileTarget);
        MH_RemoveHook(tileTarget);
        tileOriginal = nullptr;
    }
    if (drawOriginal) {
        MH_DisableHook(drawTarget);
        MH_RemoveHook(drawTarget);
        drawOriginal = nullptr;
    }
    if (callOriginal) {
        MH_DisableHook(callTarget);
        MH_RemoveHook(callTarget);
        callOriginal = nullptr;
    }
}
} // namespace lotd_weapon
