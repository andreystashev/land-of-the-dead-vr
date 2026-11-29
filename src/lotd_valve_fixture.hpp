#pragma once
#include "lotd_reflection.hpp"
#include "lotd_rig_math.hpp"
// Reached only by the owned private-desktop test driver, never normal play.
namespace lotd_valve_fixture {
inline void *actor = nullptr;
inline void *beforeSkin = nullptr;
inline bool beforeHidden = false, beforeEnabled = false;
inline void *Skin(void *object) {
    auto *array = static_cast<unsigned char *>(lotd_reflection::Address(
        object, lotd_reflection::Property(object, L"Skins", "?StaticClass@UArrayProperty@@SAPAVUClass@@XZ")));
    if (!array)
        return nullptr;
    auto **data = *reinterpret_cast<void ***>(array);
    return data && *reinterpret_cast<int *>(array + 4) > 0 ? data[0] : nullptr;
}
inline void Setup(void *pawn, void *controller, FFVRNativeCamera::Logger log) {
    using namespace lotd_rig_math;
    auto engine = GetModuleHandleW(L"Engine.dll"), core = GetModuleHandleW(L"Core.dll");
    using Find = void *(__cdecl *)(void *, void *, const wchar_t *, int);
    auto find = reinterpret_cast<Find>(
        GetProcAddress(core, "?StaticFindObject@UObject@@SAPAV1@PAVUClass@@PAV1@PBGH@Z"));
    actor = find ? find(nullptr, reinterpret_cast<void *>(~std::uintptr_t(0)), L"CH03b.Key0", 0) : nullptr;
    if (!actor) {
        if (log)
            log("valve_test", "CH03b.Key0 not found", 0);
        return;
    }
    Vec valve = *reinterpret_cast<Vec *>(static_cast<unsigned char *>(actor) + 0x170);
    Rot face = *reinterpret_cast<Rot *>(static_cast<unsigned char *>(actor) + 0x17c);
    face.pitch = face.roll = 0;
    Vec place = Add(valve, Scale(FromRot(face).x, -48));
    auto eye = lotd_reflection::Float(pawn, L"BaseEyeHeight");
    place.z = valve.z - (eye ? *eye : 59);
    using Level = void *(__thiscall *)(void *);
    using Move = int(__thiscall *)(void *, void *, Vec, int, int, int);
    auto level = reinterpret_cast<Level>(GetProcAddress(engine, "?GetLevel@AActor@@QBEPAVULevel@@XZ"));
    auto move = reinterpret_cast<Move>(
        GetProcAddress(engine, "?FarMoveActor@ULevel@@UAEHPAVAActor@@VFVector@@HHH@Z"));
    if (move && level)
        move(level(pawn), pawn, place, 0, 1, 0);
    auto *physics = static_cast<unsigned char *>(lotd_reflection::Address(
        pawn, lotd_reflection::Property(pawn, L"Physics", "?StaticClass@UByteProperty@@SAPAVUClass@@XZ")));
    if (physics)
        *physics = 0;
    Rot look = ToRot(Point(Sub(valve, place), {0, 1, 0}));
    look.pitch = 0;
    look.yaw -= lotd_camera::Units(.7f);
    *reinterpret_cast<Rot *>(static_cast<unsigned char *>(controller) + 0x17c) = look;
    lotd_reflection::Boolean(actor, L"bIsEnabled", beforeEnabled);
    beforeSkin = Skin(actor);
    lotd_reflection::Boolean(actor, L"bHidden", beforeHidden);
    if (log) {
        char text[220]{};
        auto radius = lotd_reflection::Integer(controller, L"ActionRadius");
        auto itemRadius = lotd_reflection::Integer(actor, L"iActionableRadius");
        std::snprintf(text, sizeof(text),
                      "real flood gate valve found; body deliberately facing away; "
                      "position=(%.1f %.1f %.1f) actionRadius=%d itemRadius=%d",
                      double(place.x), double(place.y), double(place.z), radius ? *radius : -1,
                      itemRadius ? *itemRadius : -1);
        log("valve_test", text, 0);
    }
}
inline void Activate(void *controller, FFVRNativeCamera::Logger log) {
    if (!actor)
        return;
    unsigned char empty[128]{};
    bool dispatched = lotd_reflection::Invoke(controller, L"Action", empty), hidden = false, enabled = false;
    lotd_reflection::Boolean(actor, L"bIsEnabled", enabled);
    lotd_reflection::Boolean(actor, L"bHidden", hidden);
    if (log) {
        char text[200]{};
        std::snprintf(text, sizeof(text),
                      "dispatched=%d skin_changed=%d hidden_changed=%d "
                      "enabled_before=%d enabled_after=%d before=%p after=%p",
                      int(dispatched), int(Skin(actor) != beforeSkin), int(hidden != beforeHidden),
                      int(beforeEnabled), int(enabled), beforeSkin, Skin(actor));
        log("valve_result", text, 0);
    }
}
} // namespace lotd_valve_fixture
