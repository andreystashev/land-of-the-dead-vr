#include "lotd_test_driver.hpp"
#include "lotd_reflection.hpp"
#include "lotd_rig.hpp"
#include "lotd_rig_math.hpp"
#include "lotd_test_mode.hpp"
#include "lotd_valve_fixture.hpp"
#include <cstdio>
namespace {
using namespace lotd_camera;
bool automatedTest = false, testMeleeOnly = false, testButtonMelee = false, testInventory = false,
     testTarget = false, testWeakFirst = false;
void *testZombie = nullptr;
bool testGrip = false;
std::wstring gripWeapon = L"golfclub";
bool testRevolver = false;
bool testRifle = false, testShotgun = false, testSwings = false, testValve = false;
std::wstring swingTool = L"shovel", swingDirection = L"horizontal";
DWORD testStarted = 0;
unsigned testStage = ~0u;
FFVRNativeCamera::Logger logFn = nullptr;
// All spawning and property changes below are unreachable outside the exact
// owned test-install path plus Diagnostics/AutomatedTest. The original game is
// never used.
void *SpawnFixtureActor(void *pawn, const wchar_t *path, Vec position, Rot rotation) {
    using Static = void *(*)();
    using Load = void *(__cdecl *)(void *, void *, const wchar_t *, const wchar_t *, unsigned, void *);
    using Level = void *(__thiscall *)(void *);
    using Spawn = void *(__thiscall *)(void *, void *, unsigned, Vec, Rot, void *, int, int, void *, void *);
    HMODULE engine = GetModuleHandleW(L"Engine.dll"), core = GetModuleHandleW(L"Core.dll");
    auto actorClass =
        reinterpret_cast<Static>(GetProcAddress(engine, "?StaticClass@AActor@@SAPAVUClass@@XZ"));
    auto load =
        reinterpret_cast<Load>(GetProcAddress(core, "?StaticLoadClass@UObject@@SAPAVUClass@@PAV2@PAV1@"
                                                    "PBG2KPAVUPackageMap@@@Z"));
    auto level = reinterpret_cast<Level>(GetProcAddress(engine, "?GetLevel@AActor@@QBEPAVULevel@@XZ"));
    auto spawn = reinterpret_cast<Spawn>(
        GetProcAddress(engine, "?SpawnActor@ULevel@@UAEPAVAActor@@PAVUClass@@VFName@@VFVector@@"
                               "VFRotator@@PAV2@HH4PAVAPawn@@@Z"));
    if (!actorClass || !load || !level || !spawn)
        return nullptr;
    void *cls = load(actorClass(), nullptr, path, nullptr, 0, nullptr);
    return cls ? spawn(level(pawn), cls, 0, position, rotation, nullptr, 1, 0, nullptr, nullptr) : nullptr;
}

void SpawnTarget(void *pawn, void *weapon, bool physical = false) {
    if (testZombie) {
        using Level = void *(__thiscall *)(void *);
        const HMODULE engine = GetModuleHandleW(L"Engine.dll");
        auto level = reinterpret_cast<Level>(GetProcAddress(engine, "?GetLevel@AActor@@QBEPAVULevel@@XZ"));
        using Destroy = int(__thiscall *)(void *, void *, int);
        auto destroy =
            reinterpret_cast<Destroy>(GetProcAddress(engine, "?DestroyActor@ULevel@@UAEHPAVAActor@@H@Z"));
        if (level && destroy)
            destroy(level(pawn), testZombie, 1);
        testZombie = nullptr;
    }
    Vec head{};
    Rot view{};
    if (!FFVRNativeCamera::GetHeadPose(head, view))
        return;
    Vec position = lotd_rig_math::Add(head, lotd_rig_math::Scale(lotd_rig_math::FromRot({0, view.yaw, 0}).x,
                                                                 .85f * FFVRNativeCamera::UnitsPerMeter()));
    position.z = reinterpret_cast<Vec *>(static_cast<unsigned char *>(pawn) + 0x170)->z;
    if (physical) {
        Vec grip{}, tip{};
        if (!lotd_rig::MeleeSegment(weapon, 1, grip, tip))
            return;
        position = lotd_rig_math::Add(
            tip, lotd_rig_math::Scale(swingDirection == L"horizontal"
                                          ? lotd_rig_math::FromRot({0, view.yaw, 0}).y
                                          : Vec{0, 0, swingDirection == L"down" ? -1.f : 1.f},
                                      .40f * FFVRNativeCamera::UnitsPerMeter()));
    }
    void *target =
        SpawnFixtureActor(pawn, L"XDOTZCharacters.xMiddleAgedMale", position, {0, view.yaw + 32768, 0});
    testZombie = target;
    if (logFn) {
        char text[200]{};
        std::snprintf(text, sizeof(text), "actor=%p tool=%ls direction=%ls position=(%.3f %.3f %.3f)", target,
                      swingTool.c_str(), physical ? swingDirection.c_str() : L"button", double(position.x),
                      double(position.y), double(position.z));
        logFn("isolated_target", text, 0);
    }
    if (target) {
        if (physical) {
            unsigned char physics[16]{};
            lotd_reflection::Invoke(target, L"SetPhysics", physics);
            auto *value = static_cast<unsigned char *>(lotd_reflection::Address(
                target, lotd_reflection::Property(target, L"Physics",
                                                  "?StaticClass@UByteProperty@@SAPAVUClass@@XZ")));
            if (value)
                *value = 0;
        }
        if (auto health = lotd_reflection::Integer(target, L"Health"))
            *health = 1000;
        if (auto speed = lotd_reflection::Float(target, L"GroundSpeed"))
            *speed = 0;
    }
    if (logFn)
        logFn("isolated_test",
              target ? "spawned native zombie damage target at 0.85 m" : "native zombie spawn failed", 0);
}
bool TestInvoke(void *object, const wchar_t *name, void *params) {
    return lotd_reflection::Invoke(object, name, params);
}
const wchar_t *MeleeCommand(const std::wstring &weapon) {
    if (weapon == L"leadpipe")
        return L"pipe";
    if (weapon == L"fireaxe")
        return L"axe";
    if (weapon == L"baseballbat")
        return L"bat";
    return weapon.c_str();
}
void EquipFixtureWeapon(void *pawn, bool shotgun = false) {
    using Name = const wchar_t *(__thiscall *)(void *);
    auto getName =
        reinterpret_cast<Name>(GetProcAddress(GetModuleHandleW(L"Core.dll"), "?GetName@UObject@@QBEPBGXZ"));
    if (!getName)
        return;
    void *item = lotd_reflection::Object(pawn, L"Inventory");
    for (unsigned n = 0; item && n < 128; ++n, item = lotd_reflection::Object(item, L"Inventory")) {
        const wchar_t *name = getName(item);
        std::wstring expected = testGrip       ? gripWeapon + L"Weapon"
                                : testRevolver ? L"RevolverWeapon"
                                : testRifle    ? L"RifleWeapon"
                                : shotgun      ? L"ShotgunWeapon"
                                : testSwings   ? swingTool + L"Weapon"
                                               : L"ShovelWeapon";
        if (!name || _wcsnicmp(name, expected.c_str(), expected.size()))
            continue;
        auto current = lotd_reflection::Object(pawn, L"Weapon");
        if (current != item && lotd_reflection::SetObject(pawn, L"PendingWeapon", item)) {
            int accepted = 0;
            if (current)
                TestInvoke(current, L"PutDown", &accepted);
            else {
                unsigned char empty[16]{};
                TestInvoke(pawn, L"ChangedWeapon", empty);
            }
            if (logFn)
                logFn("isolated_test", "exact fixture selected through PendingWeapon/PutDown", 0);
        }
        return;
    }
}
void TestTick(void *weapon) {
    if (!automatedTest)
        return;
    void *controller = FFVRNativeCamera::LocalController();
    void *pawn = lotd_reflection::Object(controller, L"Pawn");
    if (!pawn)
        return;
    static DWORD lastClose = 0;
    auto gui = lotd_reflection::Object(lotd_reflection::Object(controller, L"Player"), L"GUIController");
    bool menu = false;
    if (lotd_reflection::Boolean(gui, L"bActive", menu) && menu && DWORD(GetTickCount() - lastClose) > 500) {
        lastClose = GetTickCount();
        int close[2] = {1, 1};
        TestInvoke(controller, L"ClientCloseMenu", close);
    }
    {
        bool clear = false;
        if (lotd_reflection::Boolean(controller, L"bClearScreen", clear) && clear) {
            int completed = 1;
            TestInvoke(controller, L"VideoComplete", &completed);
            if (logFn)
                logFn("isolated_test", "completed skipped movie through native controller callback", 0);
        }
    }
    DWORD now = GetTickCount();
    if (!testStarted) {
        if (!lotd_rig::IsBound(weapon) || !FFVRNativeCamera::FrameSerial())
            return;
        testStarted = now;
        if (logFn)
            logFn("isolated_clock", "pawn ready", 0);
    }
    unsigned stage = unsigned(now - testStarted) / 500;
    if (stage == testStage)
        return;
    unsigned previousStage = testStage;
    testStage = stage;
    auto due = [&](unsigned at) { return stage >= at && (previousStage == ~0u || previousStage < at); };
    unsigned char empty[128]{};
    // Private fixture: nearby live enemies must not kill the camera owner.
    if (auto prop = lotd_reflection::Property(controller, L"bGodMode",
                                              "?StaticClass@UBoolProperty@@SAPAVUClass@@XZ")) {
        if (auto bits = static_cast<unsigned *>(lotd_reflection::Address(controller, prop)))
            *bits |= *reinterpret_cast<unsigned *>(static_cast<unsigned char *>(prop) + 0x6c);
    }
    if (testGrip) {
        if (due(2)) {
            TestInvoke(controller, gripWeapon.c_str(), empty);
            EquipFixtureWeapon(pawn);
        }
        if ((gripWeapon == L"glock" || gripWeapon == L"revolver") && (due(8) || due(10) || due(12))) {
            float ray[3]{};
            if (logFn)
                logFn("isolated_ray", "zero spread begin", 0);
            TestInvoke(weapon, L"TraceFire", ray);
            if (logFn)
                logFn("isolated_ray", "zero spread end", 0);
        }
        if (due(16)) {
            float amount = 1;
            TestInvoke(controller, L"Fire", &amount);
        }
        return;
    }
    if (testValve) {
        if (due(2))
            lotd_valve_fixture::Setup(pawn, controller, logFn);
        if (due(6))
            lotd_valve_fixture::Activate(controller, logFn);
        return;
    }
    if (due(4)) {
        if (auto health = lotd_reflection::Integer(pawn, L"Health"))
            *health = 75;
    }
    if (testMeleeOnly)
        return;
    if (due(2)) {
        const wchar_t *requested = testButtonMelee ? MeleeCommand(swingTool)
                                   : testInventory ? L"all"
                                   : testRifle     ? L"gun"
                                   : testRevolver  ? L"revolver"
                                   : testShotgun   ? L"shotgun"
                                                   : L"glock";
        bool gun = false;
        if (testButtonMelee && swingTool == L"fist") {
            if (auto *fists = SpawnFixtureActor(pawn, L"DOTZWeapons.FistWeapon", {}, {})) {
                void *params[2] = {pawn, nullptr};
                gun = TestInvoke(fists, L"GiveTo", params);
            }
        } else {
            gun = TestInvoke(controller, requested, empty);
        }
        if (logFn) {
            char text[160]{};
            std::snprintf(text, sizeof(text), "native weapon command=%ls dispatched=%d", requested, int(gun));
            logFn("isolated_test", text, 0);
        }
        if (testButtonMelee || testRevolver || testRifle || testShotgun)
            EquipFixtureWeapon(pawn, testShotgun);
    }
    if ((due(6) || due(25)) && testTarget && testSwings)
        SpawnTarget(pawn, weapon, true);
    void *ammo = lotd_reflection::Object(weapon, L"AmmoType");
    if (auto count = lotd_reflection::Integer(ammo, L"AmmoAmount"))
        *count = 999;
    if (testInventory)
        return;
    if (testShotgun) {
        float amount = 1;
        if (stage == 8 || stage == 12 || stage == 32 || stage == 36)
            TestInvoke(weapon, L"Fire", &amount);
        if (stage == 16 || stage == 40)
            TestInvoke(weapon, L"ForceReload", empty);
        return;
    }
    if (stage < 8 || stage > 55)
        return;
    unsigned action = (stage - 8) % 12;
    float amount = 1;
    if (testButtonMelee) {
        if (testSwings) {
            if (due(12) || due(18)) {
                SpawnTarget(pawn, weapon);
                TestInvoke(controller, due(12) ? L"AltFire" : L"Fire", &amount);
                for (const wchar_t *held : {L"bFire", L"bAltFire"}) {
                    auto key = lotd_reflection::Address(
                        controller, lotd_reflection::Property(controller, held,
                                                              "?StaticClass@UByteProperty@@SAPAVUClass@@XZ"));
                    if (key)
                        *static_cast<unsigned char *>(key) = 0;
                }
            }
            return;
        }
        if (due(8) || due(14) || due(20)) {
            // Give every damage assertion a fresh target. A skipped half-second
            // stage must not leave the previous zombie in its invulnerable flinch.
            if (testTarget)
                SpawnTarget(pawn, weapon);
            const wchar_t *attack = ((!due(14)) != testWeakFirst) ? L"Fire" : L"AltFire";
            if (lotd_reflection::Function(weapon, attack)) {
                TestInvoke(controller, attack, &amount);
                for (const wchar_t *held : {L"bFire", L"bAltFire"}) {
                    auto key = lotd_reflection::Address(
                        controller, lotd_reflection::Property(controller, held,
                                                              "?StaticClass@UByteProperty@@SAPAVUClass@@XZ"));
                    if (key)
                        *static_cast<unsigned char *>(key) = 0;
                }
                if (logFn)
                    logFn("isolated_test",
                          !std::wcscmp(attack, L"Fire") ? "right trigger path requested"
                                                        : "left trigger path requested",
                          0);
            }
        }
        return;
    }

    if (action < 3) {
        bool ok = TestInvoke(weapon, L"Fire", &amount);
        if (!lotd_rig::ActionBusy(weapon)) {
            float ray[3]{};
            if (logFn)
                logFn("isolated_ray", "zero spread begin", 0);
            TestInvoke(weapon, L"TraceFire", ray);
            if (logFn)
                logFn("isolated_ray", "zero spread end", 0);
        }
        if (logFn)
            logFn("isolated_test", ok ? "native weapon Fire" : "Fire unavailable", 0);
    }
    if (action == 3) {
        bool ok = TestInvoke(weapon, L"ForceReload", empty);
        if (logFn)
            logFn("isolated_test", ok ? "native weapon ForceReload" : "ForceReload unavailable", 0);
    }
}
} // namespace
namespace lotd_test_driver {
void Initialize(const wchar_t *ini, FFVRNativeCamera::Logger logger) {
    logFn = logger;
    wchar_t tool[32]{}, direction[32]{};
    GetPrivateProfileStringW(L"Diagnostics", L"SwingTool", L"shovel", tool, 32, ini);
    swingTool = tool;
    GetPrivateProfileStringW(L"Diagnostics", L"SwingDirection", L"horizontal", direction, 32, ini);
    swingDirection = direction;
    automatedTest = lotd_test::Enabled(ini);
    testGrip = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"Grip", 0, ini) != 0;
    wchar_t grip[32]{};
    GetPrivateProfileStringW(L"Diagnostics", L"GripWeapon", L"golfclub", grip, 32, ini);
    gripWeapon = grip;
    testValve = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"Valve", 0, ini) != 0;
    wchar_t reload[32]{};
    GetPrivateProfileStringW(L"Diagnostics", L"ReloadWeapon", L"glock", reload, 32, ini);
    testShotgun = automatedTest && !_wcsicmp(reload, L"shotgun");
    testRifle = automatedTest && !_wcsicmp(reload, L"rifle");
    testRevolver = automatedTest && !_wcsicmp(reload, L"revolver");
    testButtonMelee = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"ButtonMelee", 0, ini) != 0;
    testInventory = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"Inventory", 0, ini) != 0;
    testMeleeOnly = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"MeleeOnly", 0, ini) != 0;
    testTarget = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"MeleeTarget", 0, ini) != 0;
    testWeakFirst = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"WeakFirst", 0, ini) != 0;
    testSwings = automatedTest && GetPrivateProfileIntW(L"Diagnostics", L"SwingTarget", 0, ini) != 0;
    if (automatedTest && logFn)
        logFn("isolated_test", "test driver enabled for owned test-install only", 0);
}
void Tick(void *weapon) { TestTick(weapon); }
} // namespace lotd_test_driver
