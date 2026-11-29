#include "lotd_rig.hpp"
#include "MinHook.h"
#include "lotd_contact_math.hpp"
#include "lotd_melee_cycle.hpp"
#include "lotd_pose_blend.hpp"
#include "lotd_reflection.hpp"
#include "lotd_rig_math.hpp"
#include "lotd_scale_policy.hpp"
#include "lotd_test_mode.hpp"
#include "lotd_tool_scale.hpp"
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <unordered_map>
#include <vector>
#include <windows.h>
namespace {
using namespace lotd_rig_math;
using Logger = FFVRNativeCamera::Logger;
using Coords = lotd_pose::BonePose;
using NameFn = const wchar_t *(__thiscall *)(void *);
using IsAFn = int(__thiscall *)(void *, void *);
using StaticFn = void *(*)();
using MakeNameFn = void *(__thiscall *)(unsigned *, const wchar_t *, int);
using MatchFn = int(__thiscall *)(void *, unsigned);
using CoordsFn = Coords *(__thiscall *)(void *, Coords *, unsigned);
using InstanceFn = void *(__thiscall *)(void *, void *);
using DirectionFn = int(__thiscall *)(void *, unsigned, Rot, Vec, float, int);
using RefreshFn = void(__thiscall *)(void *);
using DrawScaleFn = void(__thiscall *)(void *, float);
using BoneScaleFn = int(__thiscall *)(void *, int, float, unsigned);
// Layout verified against execTrace in the fingerprinted Engine build 2226.
struct CheckResult {
    void *next = nullptr;
    void *actor = nullptr;
    Vec location{}, normal{};
    void *primitive = nullptr;
    float time = 1;
    int item = -1;
    void *material = nullptr;
};
static_assert(sizeof(CheckResult) == 48 && offsetof(CheckResult, time) == 36);
using LevelFn = void *(__thiscall *)(void *);
using LineFn = int(__thiscall *)(void *, CheckResult &, void *, const Vec &, const Vec &, unsigned, Vec);
LevelFn getLevel = nullptr;
LineFn lineCheck = nullptr;
using PointFn = int(__thiscall *)(void *, CheckResult &, Vec, Vec, unsigned, void *, int);
PointFn pointCheck = nullptr;
NameFn getName = nullptr, nameString = nullptr;
IsAFn isa = nullptr;
StaticFn skeletal = nullptr;
MakeNameFn makeName = nullptr;
MatchFn match = nullptr;
CoordsFn coords = nullptr;
DirectionFn direction = nullptr;
RefreshFn refresh = nullptr;
Logger logger = nullptr;
DrawScaleFn drawScale = nullptr;
BoneScaleFn boneScale = nullptr;
float meshScale = .35f, meleeScale = .65f, shoulderHalfWidth = .18f, shoulderDrop = .24f, shoulderBack = .06f;
bool physicalScale = true;
float toolReferenceLength = 116.9346f;
float armLengthCm = 58, toolLengthCm = 125, reticleDistanceCm = 300;
float handRatio = 1.25f;
float reloadDistanceCm = 32;
bool fixedReticle = false;
struct Bone {
    unsigned name = 0, index = 0;
};
struct TwistHelper {
    Bone bone;
    Basis relative;
    Vec offset;
};
struct Arm {
    Bone upper, forearm, wrist;
    float a = 0, b = 0;
    Basis wristRelative{}, wristInForearm{};
    Basis upperFrame{}, foreFrame{};
    std::vector<TwistHelper> helpers;
    std::vector<unsigned> handBones;
    Vec palmOffset{}, palmLocal{};
    Vec upperY{}, foreY{}, goal{};
    bool applied = false;
    DWORD appliedTick = 0;
};
struct Part {
    Bone bone;
    Basis relative{};
    Vec offset{}, goal{}, scalePivot{};
    std::vector<unsigned> descendants;
};
struct Rig {
    void *actor = nullptr;
    void *mesh = nullptr;
    void *instance = nullptr;
    DWORD first = 0, last = 0, report = 0;
    std::uint64_t pair = 0;
    bool bound = false, scaled = false, meleeTool = false, needsHands = false;
    void *handPoseSource = nullptr;
    bool reloading = false, reloadSeen = false;
    DWORD reloadStarted = 0;
    DWORD reloadAnchorTick = 0;
    float reloadAnchorWeight = 0;
    std::vector<Vec> toolContactLocal;
    std::uint64_t aimPair = 0;
    Vec aimPoint{};
    Vec idleGripLocal{}, toolTipLocal{};
    bool hasToolTip = false, pinningGrip = false, gripSpaceMeasured = false;
    Basis gripSpace{};
    std::uint64_t reloadGeneration = 0;
    float controlWeight = 1, scale = .35f, toolRatio = 1;
    lotd_melee::NativeCycle melee;
    Rot attackRotation{};
    Arm arms[2];
    Vec shoulderLocal{};
    Vec hudPosition{};
    Rot hudRotation{};
    DWORD hudTick = 0;
    std::vector<Part> parts;
    std::vector<Bone> hidden, looseProps;
    bool propsVisible = false;
    Bone muzzle{};
    bool hasMuzzle = false;
    bool geometryCalibrated = false;
    bool geometryCalibrating = false;
    unsigned measureA = 0, measureB = 0;
    float expectedLength = 0;
    DWORD measureTick = 0;
    std::vector<Coords> displayedPose, transitionFrom;
    DWORD transitionStarted = 0, transitionDuration = 0;
    DWORD transitionElapsed = 0, transitionPrevious = 0;
    bool transitionPending = false;
    std::uint64_t poseSerial = 0;
    unsigned transition = 0;
    DWORD poseReportTick = 0;
    std::vector<Coords> measuredPose;
};
using VertsFn = void(__thiscall *)(void *, void *, Vec *, int, int &);
VertsFn getVertices = nullptr;
bool geometryDiagnostics = false;
bool handoffDiagnostics = false;
using ActiveAnimFn = unsigned *(__thiscall *)(void *, unsigned *, int);
using AnimatingFn = int(__thiscall *)(void *, int);
ActiveAnimFn activeAnim = nullptr;
AnimatingFn animating = nullptr;
using FindAnimFn = void *(__thiscall *)(void *, unsigned);
using SetAnimFn = void(__thiscall *)(void *, int, unsigned);
FindAnimFn findAnim = nullptr;
SetAnimFn setAnim = nullptr;
bool ReloadRunning(Rig &r, std::wstring &names) {
    bool running = false;
    if (!activeAnim || !animating)
        return false;
    for (int channel = 0; channel < 4; ++channel) {
        unsigned id = 0;
        activeAnim(r.instance, &id, channel);
        const wchar_t *raw = id ? nameString(&id) : nullptr;
        if (!raw)
            continue;
        std::wstring name = raw;
        std::transform(name.begin(), name.end(), name.begin(),
                       [](wchar_t c) { return c >= L'A' && c <= L'Z' ? c + 32 : c; });
        names += name + L" ";
        if (name.find(L"reload") != std::wstring::npos || name.find(L"load") != std::wstring::npos ||
            name.find(L"insert") != std::wstring::npos) {
            r.reloadSeen = true;
            if (animating(r.actor, channel))
                running = true;
        }
    }
    return running;
}
using AnimationFn = int(__thiscall *)(void *, float);
AnimationFn animationOriginal = nullptr;
void *animationTarget = nullptr;
thread_local void *drawingActor = nullptr;
thread_local bool applying = false;
using FrameFn = void(__thiscall *)(void *, void *, void *, Vec *, int, int &, unsigned);
FrameFn frameOriginal = nullptr;
void *frameTarget = nullptr;
struct Applying {
    Applying() { applying = true; }
    ~Applying() { applying = false; }
};
std::unordered_map<void *, Rig> rigs;
void *nativeHandsActor = nullptr;
Coords *PoseBuffer(Rig &r, int &count) {
    auto *bytes = static_cast<unsigned char *>(r.instance);
    count = *reinterpret_cast<int *>(bytes + 0xb8);
    if (count < 1 || count > 256)
        return nullptr;
    return *reinterpret_cast<Coords **>(bytes + 0xb4);
}
void StartTransition(Rig &r, DWORD now, unsigned mode, DWORD duration) {
    r.transitionFrom = r.displayedPose;
    r.transitionStarted = now;
    r.transitionDuration = duration;
    r.transition = r.transitionFrom.empty() ? 0 : mode;
    r.transitionElapsed = 0;
    r.transitionPrevious = now;
    r.transitionPending = true;
    if (logger) {
        char text[180]{};
        std::snprintf(text, sizeof(text),
                      "phase=%s source=last_displayed bones=%u duration_ms=%lu source_jump=0",
                      mode == 1 ? "attack" : "recovery", unsigned(r.transitionFrom.size()), duration);
        logger("pose_handoff", text, 0);
    }
}
bool Read(void *instance, Bone bone, Coords &out);

Vec RenderedPalm(const Arm &arm, const Coords &wrist) {
    const Basis axes{Unit(wrist.x), Unit(wrist.y), Unit(wrist.z)};
    return Add(wrist.origin, Apply(axes, Scale(arm.palmLocal, handRatio)));
}

void PinMeleeGrip(Rig &r, Coords *pose, unsigned count) {
    if (!r.hasToolTip)
        return;
    const auto &part = r.parts.front();
    const auto index = part.bone.index;
    if (index >= count)
        return;
    struct Pinning {
        Rig &rig;
        explicit Pinning(Rig &value) : rig(value) { rig.pinningGrip = true; }
        ~Pinning() { rig.pinningGrip = false; }
    } pinning(r);

    Coords root{}, wrist{};
    if (!Read(r.instance, part.bone, root) || !Read(r.instance, r.arms[1].wrist, wrist))
        return;
    const auto *actor = static_cast<const unsigned char *>(r.actor);
    const Basis actorAxes = FromRot(*reinterpret_cast<const Rot *>(actor + 0x17c));
    if (!r.gripSpaceMeasured) {
        // GetBoneCoords applies the mesh import transform as well as the actor
        // transform. Probe translation in the displayed pose to include both.
        const Vec original = r.displayedPose[index].origin;
        const auto measure = [&](Vec offset) {
            pose[index].origin = r.displayedPose[index].origin = Add(original, offset);
            Coords moved{};
            const bool ok = Read(r.instance, part.bone, moved);
            pose[index].origin = r.displayedPose[index].origin = original;
            return ok ? Scale(Unapply(actorAxes, Sub(moved.origin, root.origin)), 1.f / 16.f) : Vec{};
        };
        r.gripSpace = {measure({16, 0, 0}), measure({0, 16, 0}), measure({0, 0, 16})};
        r.gripSpaceMeasured = std::fabs(Dot(r.gripSpace.x, Cross(r.gripSpace.y, r.gripSpace.z))) > .00001f;
        if (!r.gripSpaceMeasured)
            return;
    }
    const Basis tool{Unit(root.x), Unit(root.y), Unit(root.z)};
    const Vec handle = Sub(root.origin, Apply(tool, Scale(part.scalePivot, r.toolRatio)));
    const Vec error = Unapply(actorAxes, Sub(RenderedPalm(r.arms[1], wrist), handle));
    const Basis map = r.gripSpace;
    const Vec yz = Cross(map.y, map.z), zx = Cross(map.z, map.x), xy = Cross(map.x, map.y);
    const Vec localDelta = Scale({Dot(error, yz), Dot(error, zx), Dot(error, xy)}, 1.f / Dot(map.x, yz));
    for (unsigned bone : part.descendants)
        if (bone < count)
            pose[bone].origin = r.displayedPose[bone].origin = Add(r.displayedPose[bone].origin, localDelta);
}

void CommitPose(Rig &r, DWORD now) {
    int count = 0;
    auto *pose = PoseBuffer(r, count);
    if (!pose)
        return;
    // Enlarge the skin of the hands around the grip, independently of arm reach
    // and tool size. This runs on the fresh pose, once, before its display
    // snapshot.
    for (auto &arm : r.arms) {
        if (arm.wrist.index >= unsigned(count) || !r.scale)
            continue;
        auto &wrist = pose[arm.wrist.index];
        Vec pivot = Add(wrist.origin, Apply(wrist.Axes(), Scale(arm.palmLocal, 1.f / r.scale)));
        for (unsigned index : arm.handBones) {
            if (index >= unsigned(count))
                continue;
            auto &bone = pose[index];
            lotd_pose::ScaleAbout(bone, pivot, handRatio);
        }
    }
    if (r.transition && r.transitionFrom.size() == unsigned(count)) {
        // A missing eye request must not consume the whole handoff off-screen.
        // Begin at the last shown pose, then bound catch-up after a render stall.
        if (r.transitionPending) {
            r.transitionPending = false;
            r.transitionStarted = now;
        } else
            r.transitionElapsed += std::min<DWORD>(now - r.transitionPrevious, 33);
        r.transitionPrevious = now;
        float t = lotd_pose::Progress(r.transitionElapsed, 0, r.transitionDuration);
        for (int i = 0; i < count; ++i)
            pose[i] = lotd_pose::Blend(r.transitionFrom[unsigned(i)], pose[i], t);
        if (t >= 1) {
            r.transition = 0;
            r.transitionFrom.clear();
        }
    }
    r.displayedPose.assign(pose, pose + count);
    r.poseSerial = FFVRNativeCamera::FrameSerial();
    PinMeleeGrip(r, pose, unsigned(count));
}
void RestoreDisplayPose(Rig &r) {
    if ((applying && !r.pinningGrip) || r.poseSerial != FFVRNativeCamera::FrameSerial())
        return;
    int count = 0;
    auto *pose = PoseBuffer(r, count);
    if (pose && r.displayedPose.size() == unsigned(count))
        std::copy(r.displayedPose.begin(), r.displayedPose.end(), pose);
}
// UE2 applies BoneScalers before absolute BoneDirectors. The latter replace the
// scaled basis with a unit rotation (Engine 2226 GetFrame, RVA 0x1e02cb).
// Resize the completed pose before either software or hardware skinning
// consumes it. Set the required magnitude rather than multiplying on each
// eye/frame.
void PreserveToolScale(Rig &r) {
    if (r.toolRatio == 1 || r.geometryCalibrating)
        return;
    auto *bytes = static_cast<unsigned char *>(r.instance);
    auto *bones = *reinterpret_cast<Coords **>(bytes + 0xb4);
    const int count = *reinterpret_cast<int *>(bytes + 0xb8);
    if (!bones || count < 1 || count > 256)
        return;
    for (const auto &part : r.parts) {
        if (part.bone.index >= unsigned(count))
            continue;
        auto &root = bones[part.bone.index];
        const float current = Length(root.x);
        if (!Finite(root.x) || current < .01f || current > 10)
            continue;
        const float factor = r.toolRatio / current;
        const Vec pivot = root.origin;
        for (const unsigned index : part.descendants) {
            if (index >= unsigned(count))
                continue;
            auto &bone = bones[index];
            bone.origin = Add(pivot, Scale(Sub(bone.origin, pivot), factor));
            bone.x = Scale(bone.x, factor);
            bone.y = Scale(bone.y, factor);
            bone.z = Scale(bone.z, factor);
        }
    }
}
void __fastcall FrameHook(void *instance, void *, void *actor, void *scene, Vec *vertices, int stride,
                          int &count, unsigned flags) {
    const auto key = drawingActor;
    auto lookup = [&]() -> Rig * {
        auto found = rigs.find(key);
        return found != rigs.end() && found->second.bound && found->second.instance == instance
                   ? &found->second
                   : nullptr;
    };
    Rig *rig = lookup();
    if (rig && !rig->geometryCalibrating && flags != 2) {
        int ignored = 0;
        frameOriginal(instance, actor, nullptr, nullptr, 0, ignored, 2);
        if ((rig = lookup())) {
            PreserveToolScale(*rig);
            RestoreDisplayPose(*rig);
        }
    }
    frameOriginal(instance, actor, scene, vertices, stride, count, flags);
    if (flags == 2 && (rig = lookup())) {
        PreserveToolScale(*rig);
        RestoreDisplayPose(*rig);
    }
}
struct MuzzleState {
    void *actor = nullptr;
    Vec position{};
    Rot rotation{};
    DWORD tick = 0;
    std::uint64_t serial = 0;
} muzzle;
int __fastcall AnimationHook(void *instance, void *, float dt) {
    int result = animationOriginal(instance, dt);
    if (!applying && drawingActor) {
        auto it = rigs.find(drawingActor);
        if (it != rigs.end() && it->second.bound && it->second.instance == instance) {
            it->second.pair = 0;
            lotd_rig::Update(drawingActor);
        }
    }
    return result;
}
Bone Find(void *instance, const wchar_t *name) {
    unsigned id = 0;
    makeName(&id, name, 0);
    int index = id ? match(instance, id) : -1;
    return index < 0 ? Bone{} : Bone{id, unsigned(index)};
}
bool Read(void *instance, Bone bone, Coords &out) {
    if (!bone.name)
        return false;
    coords(instance, &out, bone.index);
    return Finite(out.origin) && Finite(out.x) && Finite(out.y) && Finite(out.z);
}
std::vector<Vec> Vertices(Rig &r) {
    if (!getVertices)
        return {};
    std::vector<Vec> vertices(65536);
    int count = int(vertices.size());
    getVertices(r.instance, r.actor, vertices.data(), sizeof(Vec), count);
    if (count < 0 || count > int(vertices.size()))
        return {};
    vertices.resize(unsigned(count));
    return vertices;
}
// Space=1 in SetBoneDirection replaces animation with an absolute world
// rotation.
bool Set(Rig &r, Bone b, Basis axes, Vec translation = {}, float alpha = 1) {
    return b.name && direction(r.instance, b.name, ToRot(axes), translation, alpha * r.controlWeight, 1) != 0;
}
void RefreshNow(void *instance) {
    // In the checked UE2 build this is the evaluated pose frame stamp (see
    // GetBoneCoords). ForceBoneRefresh alone otherwise reuses bones evaluated
    // earlier in this engine frame.
    *reinterpret_cast<std::uint64_t *>(static_cast<unsigned char *>(instance) + 0x60) = 0;
    refresh(instance);
}
struct IdleCalibration {
    Rig &r;
    std::vector<unsigned char> channels;
    void *rows = nullptr;
    int count = 0;
    explicit IdleCalibration(Rig &rig) : r(rig) {
        unsigned idle = 0;
        makeName(&idle, L"Idle", 0);
        auto *bytes = static_cast<unsigned char *>(r.instance);
        count = *reinterpret_cast<int *>(bytes + 0xfc);
        rows = *reinterpret_cast<void **>(bytes + 0xf8);
        if (!rows || count < 1 || count > 16 || !findAnim || !setAnim || !idle || !findAnim(r.instance, idle))
            return;
        channels.resize(unsigned(count) * 0x70);
        std::memcpy(channels.data(), rows, channels.size());
        setAnim(r.instance, 0, idle);
        for (int i = 1; i < count; ++i)
            setAnim(r.instance, i, 0);
        RefreshNow(r.instance);
        if (logger)
            logger("binding_pose",
                   "neutral Idle animation used for attachment and anatomical "
                   "calibration",
                   0);
    }
    ~IdleCalibration() {
        if (channels.empty())
            return;
        auto *bytes = static_cast<unsigned char *>(r.instance);
        if (*reinterpret_cast<void **>(bytes + 0xf8) == rows &&
            *reinterpret_cast<int *>(bytes + 0xfc) == count) {
            std::memcpy(rows, channels.data(), channels.size());
            RefreshNow(r.instance);
            if (logger)
                logger("binding_pose", "original animation channels restored byte-for-byte", 0);
        }
    }
};
float HandleInsetMeters(const wchar_t *mesh) {
    if (!_wcsicmp(mesh, L"LeadPipe"))
        return .20f;
    if (!_wcsicmp(mesh, L"FireAxe"))
        return .16f;
    if (!_wcsicmp(mesh, L"Shovel"))
        return .24f;
    if (!_wcsicmp(mesh, L"BaseballBat"))
        return .12f;
    if (!_wcsicmp(mesh, L"Hammer"))
        return .09f;
    return .10f; // Golf club handle and slender tools with no explicit profile.
}
bool Bind(Rig &r) {
    IdleCalibration neutral(r);
    const wchar_t *labels[2][3] = {{L"Bip01 L UpperArm", L"Bip01 L Forearm", L"Bip01 L Hand"},
                                   {L"Bip01 R UpperArm", L"Bip01 R Forearm", L"Bip01 R Hand"}};
    Coords wrists[2]{};
    r.muzzle = Find(r.instance, L"Flash01");
    Coords barrel{};
    r.hasMuzzle = Read(r.instance, r.muzzle, barrel);
    Basis aim = r.hasMuzzle
                    ? barrel.Axes()
                    : FromRot(*reinterpret_cast<Rot *>(static_cast<unsigned char *>(r.actor) + 0x17c));
    Basis itemReference = aim;
    for (unsigned side = 0; side < 2; ++side) {
        auto &a = r.arms[side];
        a.upper = Find(r.instance, labels[side][0]);
        a.forearm = Find(r.instance, labels[side][1]);
        a.wrist = Find(r.instance, labels[side][2]);
        Coords u{}, f{};
        if (!Read(r.instance, a.upper, u) || !Read(r.instance, a.forearm, f) ||
            !Read(r.instance, a.wrist, wrists[side]))
            return false;
        a.a = Length(Sub(f.origin, u.origin));
        a.b = Length(Sub(wrists[side].origin, f.origin));
        if (a.a < 1 || a.a > 200 || a.b < 1 || a.b > 200)
            return false;
        wchar_t label[96]{};
        std::swprintf(label, 96, L"Bip01 %ls Finger1", side ? L"R" : L"L");
        Coords indexFinger{}, littleFinger{};
        bool fingers = Read(r.instance, Find(r.instance, label), indexFinger);
        std::swprintf(label, 96, L"Bip01 %ls Finger4", side ? L"R" : L"L");
        fingers = Read(r.instance, Find(r.instance, label), littleFinger) && fingers;
        Basis grip = aim;
        Vec palm = wrists[side].origin;
        if (fingers)
            fingers = GripFrame(wrists[side].origin, indexFinger.origin, littleFinger.origin, grip, palm);
        // Fists uses a reduced mitten skeleton. Its Biped wrist axes retain the
        // same anatomical convention as the full finger skeletons: X along the
        // palm.
        if (!fingers) {
            Basis gripToWrist =
                side ? Basis{{0, 0, -1}, {0, 1, 0}, {1, 0, 0}} : Basis{{0, 0, -1}, {0, -1, 0}, {-1, 0, 0}};
            grip = Multiply(wrists[side].Axes(), Relative(gripToWrist, Basis{}));
            palm = Add(wrists[side].origin, Scale(wrists[side].x, 8.f * r.scale));
        }
        // Firearms are calibrated to their actual barrel, not the knuckle
        // cross-axis. The grip origin stays physical while the controller's
        // aim orientation carries the complete hand-and-gun attachment.
        Basis reference = side == 1 && r.hasMuzzle && !r.meleeTool ? aim : grip;
        if (side == 1)
            itemReference = reference;
        a.wristRelative = Relative(reference, wrists[side].Axes());
        a.palmOffset = Unapply(reference, Sub(palm, wrists[side].origin));
        a.palmLocal = Unapply(wrists[side].Axes(), Sub(palm, wrists[side].origin));
        if (logger) {
            char text[180]{};
            std::snprintf(text, sizeof(text),
                          "side=%u hand_scale_pct=%.0f knuckle_width_cm=%.2f grip_fixed=1", side,
                          double(handRatio * 100),
                          double(fingers ? Length(Sub(indexFinger.origin, littleFinger.origin)) * handRatio *
                                               100 / FFVRNativeCamera::UnitsPerMeter()
                                         : 0));
            logger("hand_proportions", text, 0);
        }
        a.wristInForearm = Relative(f.Axes(), wrists[side].Axes());
        for (const wchar_t *suffix : {L"ForeTwist", L"ForeTwist1"}) {
            wchar_t helperName[96]{};
            std::swprintf(helperName, 96, L"Bip01 %ls %ls", side ? L"R" : L"L", suffix);
            Bone helper = Find(r.instance, helperName);
            Coords pose{};
            if (Read(r.instance, helper, pose))
                a.helpers.push_back(
                    {helper, Relative(f.Axes(), pose.Axes()), Unapply(f.Axes(), Sub(pose.origin, f.origin))});
        }
        ArmSolution authored{};
        if (SolveArm(u.origin, wrists[side].origin, Sub(f.origin, u.origin), a.a, a.b, u.y, f.y, authored)) {
            a.upperFrame = Relative(authored.upper, u.Axes());
            a.foreFrame = Relative(authored.forearm, f.Axes());
        }
        a.upperY = u.y;
        a.foreY = f.y;
        if (logger) {
            char t[240]{};
            std::snprintf(t, sizeof(t),
                          "hand profile side=%u gripLandmarks=%d wristOffset=(%.2f "
                          "%.2f %.2f) useGrip=%d",
                          side, int(fingers), double(a.palmOffset.x), double(a.palmOffset.y),
                          double(a.palmOffset.z), 1);
            logger("native_rig", t, 0);
        }
    }
    // These mesh layout offsets are used only with the version-checked LOTD
    // binaries.
    auto *bytes = static_cast<unsigned char *>(r.mesh);
    auto *ref = *reinterpret_cast<unsigned char **>(bytes + 0x1dc);
    int count = *reinterpret_cast<int *>(bytes + 0x1e0);
    if (!ref || count < 1 || count > 256)
        return false;
    for (auto &arm : r.arms) {
        arm.handBones.push_back(arm.wrist.index);
        for (int child = int(arm.wrist.index) + 1; child < count; ++child) {
            int ancestor = *reinterpret_cast<int *>(ref + child * 64 + 52);
            for (int depth = 0; ancestor > int(arm.wrist.index) && ancestor < count && depth < count; ++depth)
                ancestor = *reinterpret_cast<int *>(ref + ancestor * 64 + 52);
            if (ancestor == int(arm.wrist.index))
                arm.handBones.push_back(unsigned(child));
        }
    }
    Vec actorLocation = *reinterpret_cast<Vec *>(static_cast<unsigned char *>(r.actor) + 0x170);
    Basis actorRotation = FromRot(*reinterpret_cast<Rot *>(static_cast<unsigned char *>(r.actor) + 0x17c));
    Vec idlePalm = Add(wrists[1].origin, Apply(wrists[1].Axes(), r.arms[1].palmLocal));
    r.idleGripLocal = Unapply(actorRotation, Sub(idlePalm, actorLocation));
    if (handoffDiagnostics && logger) {
        for (int i = 0; i < count; ++i) {
            unsigned id = *reinterpret_cast<unsigned *>(ref + i * 64);
            const wchar_t *name = nameString(&id);
            char text[200]{};
            std::snprintf(text, sizeof(text), "mesh=%ls index=%d parent=%d bone=%ls", getName(r.mesh), i,
                          *reinterpret_cast<int *>(ref + i * 64 + 52), name ? name : L"?");
            logger("skeleton_audit", text, 0);
        }
    }
    if (handoffDiagnostics && logger) {
        auto models = *reinterpret_cast<unsigned char **>(static_cast<unsigned char *>(r.mesh) + 0x1ec);
        int lods = *reinterpret_cast<int *>(static_cast<unsigned char *>(r.mesh) + 0x1f0);
        if (models && lods > 0 && lods < 12) {
            for (int n = 0; n < lods; ++n) {
                auto lod = models + n * 0x11c;
                char text[240]{};
                std::snprintf(text, sizeof(text),
                              "mesh=%ls lod=%d soft_wedges=%d soft_sections=%d rigid_sections=%d",
                              getName(r.mesh), n, *reinterpret_cast<int *>(lod + 0x18),
                              *reinterpret_cast<int *>(lod + 0x20), *reinterpret_cast<int *>(lod + 0x2c));
                logger("mesh_sections", text, 0);
                auto rigid = *reinterpret_cast<unsigned char **>(lod + 0x28);
                int sections = *reinterpret_cast<int *>(lod + 0x2c);
                if (rigid && sections > 0 && sections < 32)
                    for (int section = 0; section < sections; ++section) {
                        unsigned bone = *reinterpret_cast<unsigned short *>(rigid + section * 20 + 12);
                        unsigned id =
                            bone < unsigned(count) ? *reinterpret_cast<unsigned *>(ref + bone * 64) : 0;
                        std::snprintf(text, sizeof(text), "mesh=%ls lod=%d section=%d bone=%u label=%ls",
                                      getName(r.mesh), n, section, bone, id ? nameString(&id) : L"?");
                        logger("mesh_rigid", text, 0);
                    }
            }
        }
    }
    const wchar_t *meshName = getName(r.mesh);
    bool hasPrimary = Find(r.instance, meshName).name != 0;
    for (int index = 1; index < count; ++index) {
        auto *row = ref + index * 64;
        int parent = *reinterpret_cast<int *>(row + 52);
        unsigned id = *reinterpret_cast<unsigned *>(row);
        const wchar_t *label = nameString(&id);
        if (r.actor == nativeHandsActor || !label || _wcsnicmp(label, L"Bip01", 5) == 0)
            continue;
        if (!_wcsnicmp(label, L"Shell", 5) || !_wcsnicmp(label, L"Bullet", 6) || !_wcsicmp(label, L"Round") ||
            !_wcsicmp(label, L"Cartridge") || !_wcsicmp(label, L"Ammo")) {
            boneScale(r.instance, 48 + int(r.looseProps.size()), .001f, id);
            r.looseProps.push_back({id, unsigned(index)});
            if (logger) {
                char text[160]{};
                std::snprintf(text, sizeof(text), "mesh=%ls bone=%ls visible_only_while_reloading=1",
                              getName(r.mesh), label);
                logger("native_reload_prop", text, 0);
            }
            continue;
        }
        if (parent != 0)
            continue;
        if (hasPrimary && _wcsicmp(label, meshName) && _wcsicmp(label, L"Clip") &&
            _wcsicmp(label, L"Flash01")) {
            boneScale(r.instance, 32 + int(r.hidden.size()), .001f, id);
            r.hidden.push_back({id, unsigned(index)});
            continue;
        }
        Coords c{};
        Bone b{id, unsigned(index)};
        if (!Read(r.instance, b, c))
            continue;
        Vec palm = Add(wrists[1].origin, Apply(wrists[1].Axes(), r.arms[1].palmLocal));
        Vec rootFromGrip = Sub(c.origin, palm);
        r.parts.push_back({b,
                           Relative(itemReference, c.Axes()),
                           Scale(Unapply(itemReference, rootFromGrip), r.toolRatio),
                           {},
                           Unapply(c.Axes(), rootFromGrip),
                           {}});
        auto &part = r.parts.back();
        part.descendants.push_back(unsigned(index));
        for (int child = index + 1; child < count; ++child) {
            int ancestor = *reinterpret_cast<int *>(ref + child * 64 + 52);
            for (int depth = 0; ancestor > index && ancestor < count && depth < count; ++depth)
                ancestor = *reinterpret_cast<int *>(ref + ancestor * 64 + 52);
            if (ancestor == index)
                part.descendants.push_back(unsigned(child));
        }
        if (logger) {
            char label8[128]{}, t[240]{};
            WideCharToMultiByte(CP_UTF8, 0, label, -1, label8, sizeof(label8), nullptr, nullptr);
            std::snprintf(t, sizeof(t), "weapon root bone=%s index=%d parent=%d", label8, index, parent);
            logger("native_rig", t, 0);
        }
    }
    Coords lu{}, ru{};
    if (!Read(r.instance, r.arms[0].upper, lu) || !Read(r.instance, r.arms[1].upper, ru))
        return false;
    auto *actorBytes = static_cast<unsigned char *>(r.actor);
    Vec root = *reinterpret_cast<Vec *>(actorBytes + 0x170);
    Basis actorAxes = FromRot(*reinterpret_cast<Rot *>(actorBytes + 0x17c));
    r.shoulderLocal = Unapply(actorAxes, Sub(Scale(Add(lu.origin, ru.origin), .5f), root));
    r.bound = true;
    if (logger) {
        void *pawn = lotd_reflection::Object(FFVRNativeCamera::LocalController(), L"Pawn");
        auto height = lotd_reflection::Float(pawn, L"CollisionHeight");
        auto eyeHeight = lotd_reflection::Float(pawn, L"BaseEyeHeight");
        Vec head{};
        Rot view{};
        CheckResult floor{};
        float above = -1, aboveFeet = -1;
        if (pawn && FFVRNativeCamera::GetHeadPose(head, view) && getLevel && lineCheck) {
            if (height)
                aboveFeet = head.z - (reinterpret_cast<Vec *>(static_cast<unsigned char *>(pawn) + 0x170)->z -
                                      *height);
            Vec down = head;
            down.z -= 500;
            int clear = lineCheck(getLevel(pawn), floor, pawn, down, head, 0xbf, {});
            bool staticFloor = false;
            if (!clear && floor.actor && lotd_reflection::Boolean(floor.actor, L"bStatic", staticFloor) &&
                staticFloor)
                above = head.z - floor.location.z;
        }
        char text[250]{};
        std::snprintf(text, sizeof(text),
                      "units_per_m=%.3f capsule_height=%.3f eye_height=%.3f "
                      "head_above_floor=%.3f "
                      "head_above_feet=%.3f arm_L=%.3f "
                      "arm_R=%.3f mesh_scale=%.3f",
                      double(FFVRNativeCamera::UnitsPerMeter()), double(height ? 2 * *height : 0),
                      double(eyeHeight ? *eyeHeight : 0), double(above), double(aboveFeet),
                      double(r.arms[0].a + r.arms[0].b), double(r.arms[1].a + r.arms[1].b), double(r.scale));
        logger("scale_audit", text, 0);
    }
    if (r.meleeTool && !r.parts.empty()) {
        r.geometryCalibrating = true;
        auto &part = r.parts.front();
        boneScale(r.instance, 8, 1.f, part.bone.name);
        RefreshNow(r.instance);
        auto before = Vertices(r);
        Coords pose{};
        if (!before.empty() && Read(r.instance, part.bone, pose)) {
            direction(r.instance, part.bone.name, ToRot(pose.Axes()), {20, 0, 0}, 1, 1);
            RefreshNow(r.instance);
            auto moved = Vertices(r);
            std::vector<unsigned> rigid;
            float largest = 0;
            if (before.size() == moved.size()) {
                for (unsigned i = 0; i < before.size(); ++i)
                    largest = std::max(largest, Length(Sub(before[i], moved[i])));
                for (unsigned i = 0; i < before.size(); ++i)
                    if (Length(Sub(before[i], moved[i])) > largest * .95f && largest > .1f)
                        rigid.push_back(i);
                r.needsHands = rigid.size() == before.size() && !rigid.empty();
                if (r.needsHands && logger)
                    logger("native_arms_required", "tool mesh contains no hand skin; attach stock fist skin",
                           0);
                float length = 0;
                for (unsigned a : rigid)
                    for (unsigned b : rigid) {
                        float distance = Length(Sub(before[a], before[b]));
                        if (distance > length) {
                            length = distance;
                            r.measureA = a;
                            r.measureB = b;
                        }
                    }
                if (physicalScale && length > .1f) {
                    if (!_wcsicmp(getName(r.mesh), L"shovel"))
                        toolReferenceLength = length;
                    float desired =
                        lotd::scale::MeshScale(std::max(toolReferenceLength, length), toolLengthCm,
                                               FFVRNativeCamera::UnitsPerMeter(), meleeScale);
                    float ratio = desired / r.scale;
                    for (auto &part : r.parts)
                        part.offset = Scale(part.offset, ratio / r.toolRatio);
                    r.toolRatio = ratio;
                    if (logger) {
                        char text[180]{};
                        std::snprintf(text, sizeof(text),
                                      "tool_length_cm=%.1f source_length=%.3f "
                                      "actor_scale=%.4f tool_ratio=%.4f",
                                      double(toolLengthCm * length / std::max(toolReferenceLength, length)),
                                      double(length), double(r.scale), double(r.toolRatio));
                        logger("physical_model_scale", text, 0);
                    }
                }
                r.geometryCalibrated = length > .1f;
                if (r.geometryCalibrated) {
                    auto probe = [&](Vec translation) {
                        direction(r.instance, part.bone.name, ToRot(pose.Axes()), translation, 1, 1);
                        RefreshNow(r.instance);
                        return Vertices(r);
                    };
                    auto movedY = probe({0, 20, 0});
                    auto movedZ = probe({0, 0, 20});
                    direction(r.instance, part.bone.name, {}, {}, 0, 1);
                    boneScale(r.instance, 8, 2.f, part.bone.name);
                    RefreshNow(r.instance);
                    auto doubled = Vertices(r);
                    boneScale(r.instance, 8, 1.f, part.bone.name);
                    RefreshNow(r.instance);
                    if (movedY.size() == before.size() && movedZ.size() == before.size() &&
                        doubled.size() == before.size()) {
                        unsigned index = r.measureA;
                        Vec dx = Sub(moved[index], before[index]);
                        Vec dy = Sub(movedY[index], before[index]);
                        Vec dz = Sub(movedZ[index], before[index]);
                        float determinant = Dot(dx, Cross(dy, dz));
                        Vec pivotA = Sub(Scale(before[r.measureA], 2), doubled[r.measureA]);
                        Vec pivotB = Sub(Scale(before[r.measureB], 2), doubled[r.measureB]);
                        float error = Length(Sub(pivotA, pivotB));
                        if (std::fabs(determinant) > .001f && error < .1f) {
                            Vec pivot = Scale(Add(pivotA, pivotB), .5f);
                            auto worldDelta = [&](Vec point) {
                                Vec d = Sub(point, pivot);
                                return Scale(
                                    Vec{Dot(d, Cross(dy, dz)), Dot(d, Cross(dz, dx)), Dot(d, Cross(dx, dy))},
                                    20.f / determinant);
                            };
                            Vec va = worldDelta(before[r.measureA]), vb = worldDelta(before[r.measureB]);
                            Vec gripDelta = Sub(idlePalm, pose.origin);
                            // On headed tools the farthest vertex from the authored palm can be the butt.
                            // Use the broader end for contact and the opposite end for the handle.
                            Vec axis = Unit(Sub(before[r.measureB], before[r.measureA]));
                            std::vector<Vec> ends[2];
                            for (unsigned vertex : rigid) {
                                float along = Dot(Sub(before[vertex], before[r.measureA]), axis);
                                if (along < length * .18f)
                                    ends[0].push_back(before[vertex]);
                                if (along > length * .82f)
                                    ends[1].push_back(before[vertex]);
                            }
                            float width[2]{};
                            Vec center[2]{};
                            for (unsigned side = 0; side < 2; ++side) {
                                for (Vec a : ends[side]) {
                                    center[side] = Add(center[side], a);
                                    for (Vec b : ends[side]) {
                                        Vec d = Sub(a, b);
                                        width[side] =
                                            std::max(width[side], Length(Sub(d, Scale(axis, Dot(d, axis)))));
                                    }
                                }
                                if (!ends[side].empty())
                                    center[side] = Scale(center[side], 1.f / float(ends[side].size()));
                            }
                            unsigned working =
                                Length(Sub(va, gripDelta)) > Length(Sub(vb, gripDelta)) ? 0 : 1;
                            if (width[0] > width[1] * 1.4f)
                                working = 0;
                            else if (width[1] > width[0] * 1.4f)
                                working = 1;
                            const Vec handle = worldDelta(center[1 - working]);
                            const Vec head = worldDelta(center[working]);
                            const Basis axes{Unit(pose.x), Unit(pose.y), Unit(pose.z)};
                            const Basis toolFrame =
                                Point(Sub(head, handle), r.needsHands ? pose.z : itemReference.y);
                            float butt = 0;
                            for (Vec vertex : ends[1 - working])
                                butt = std::min(butt, Dot(Sub(worldDelta(vertex), handle), toolFrame.x));
                            const float units = FFVRNativeCamera::UnitsPerMeter();
                            const float inset = std::min(HandleInsetMeters(meshName) * units / r.toolRatio,
                                                         Length(Sub(head, handle)) * .40f);
                            const Vec grip = Add(handle, Scale(toolFrame.x, butt + inset));
                            part.relative = Relative(toolFrame, pose.Axes());
                            part.offset = Scale(Unapply(toolFrame, Scale(grip, -1)), r.toolRatio);
                            part.scalePivot = Unapply(axes, Scale(grip, -1));
                            r.toolTipLocal = Unapply(axes, head);
                            if (logger) {
                                char text[220]{};
                                std::snprintf(text, sizeof(text),
                                              "mesh=%ls inset_cm=%.2f palm_to_head_cm=%.2f stock_hands=%d",
                                              meshName, double(inset * r.toolRatio * 100 / units),
                                              double(Length(Sub(grip, head)) * r.toolRatio * 100 / units),
                                              int(!r.needsHands));
                                logger("tool_grip_calibration", text, 0);
                            }
                            r.toolContactLocal.push_back(r.toolTipLocal);
                            for (unsigned axisIndex = 0; axisIndex < 3; ++axisIndex)
                                for (int sign : {-1, 1}) {
                                    Vec candidate{};
                                    float best = -1e30f;
                                    for (Vec vertex : ends[working]) {
                                        Vec point = Unapply(axes, worldDelta(vertex));
                                        float projection = sign * (axisIndex == 0   ? point.x
                                                                   : axisIndex == 1 ? point.y
                                                                                    : point.z);
                                        if (projection > best) {
                                            best = projection;
                                            candidate = point;
                                        }
                                    }
                                    if (best > -1e29f)
                                        r.toolContactLocal.push_back(candidate);
                                }
                            r.hasToolTip = true;
                        }
                        if (logger) {
                            char text[160]{};
                            std::snprintf(text, sizeof(text),
                                          "mesh=%ls measured_affine=1 pivot_error=%.5f "
                                          "valid=%d points=%u",
                                          getName(r.mesh), double(error), int(r.hasToolTip),
                                          unsigned(r.toolContactLocal.size()));
                            logger("tool_contact_calibration", text, 0);
                        }
                    }
                }
                r.expectedLength = length * r.toolRatio;
                if (logger) {
                    char text[200]{};
                    std::snprintf(text, sizeof(text),
                                  "rigid vertices=%u total=%u base_length=%.3f "
                                  "expected_length=%.3f pair=%u,%u",
                                  unsigned(rigid.size()), unsigned(before.size()), double(length),
                                  double(r.expectedLength), r.measureA, r.measureB);
                    logger("tool_geometry_calibration", text, 0);
                }
            }
        }
        direction(r.instance, part.bone.name, {}, {}, 0, 1);
        RefreshNow(r.instance);
        r.geometryCalibrating = false;
    }
    if (logger) {
        char t[240]{};
        std::snprintf(t, sizeof(t),
                      "bound native skeleton: arms L=%.2f+%.2f R=%.2f+%.2f "
                      "gunRoots=%u muzzle=%d",
                      double(r.arms[0].a), double(r.arms[0].b), double(r.arms[1].a), double(r.arms[1].b),
                      unsigned(r.parts.size()), int(r.hasMuzzle));
        logger("native_rig", t, 0);
    }
    return true;
}
} // namespace
namespace lotd_rig {
bool Initialize(const wchar_t *ini, Logger log) {
    logger = log;
    reloadDistanceCm =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"ReloadDistanceCm", 32, ini), 20, 60));
    wchar_t reticle[24]{};
    GetPrivateProfileStringW(L"Weapon", L"ReticleMode", L"Stock", reticle, 24, ini);
    fixedReticle = _wcsicmp(reticle, L"Fixed") == 0;
    reticleDistanceCm =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"ReticleDistanceCm", 300, ini), 100, 1000));
    wchar_t mode[24]{};
    GetPrivateProfileStringW(L"Weapon", L"ModelScaleMode", L"Physical", mode, 24, ini);
    physicalScale = _wcsicmp(mode, L"Legacy") != 0;
    armLengthCm = float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"ArmLengthCm", 58, ini), 45, 75));
    toolLengthCm =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"MeleeLengthCm", 125, ini), 70, 160));
    handRatio =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"HandScalePercent", 125, ini), 80, 160)) *
        .01f;
    meleeScale =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"MeleeMeshScalePct", 65, ini), 35, 100)) *
        .01f;
    meshScale =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"NativeMeshScalePct", 35, ini), 20, 100)) *
        .01f;
    shoulderHalfWidth =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"ShoulderHalfWidthCm", 18, ini), 12, 28)) *
        .01f;
    shoulderDrop =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"ShoulderDropCm", 24, ini), 15, 40)) * .01f;
    shoulderBack =
        float(std::clamp<int>(GetPrivateProfileIntW(L"Weapon", L"ShoulderBackCm", 6, ini), 0, 18)) * .01f;
    HMODULE core = GetModuleHandleW(L"Core.dll"), engine = GetModuleHandleW(L"Engine.dll");
    activeAnim = reinterpret_cast<ActiveAnimFn>(
        GetProcAddress(engine, "?GetActiveAnimSequence@USkeletalMeshInstance@@UAE?AVFName@@H@Z"));
    animating = reinterpret_cast<AnimatingFn>(GetProcAddress(engine, "?IsAnimating@AActor@@QBEHH@Z"));
    findAnim = reinterpret_cast<FindAnimFn>(
        GetProcAddress(engine, "?GetAnimNamed@USkeletalMeshInstance@@UAEPAXVFName@@@Z"));
    setAnim = reinterpret_cast<SetAnimFn>(
        GetProcAddress(engine, "?SetAnimSequence@USkeletalMeshInstance@@QAEXHVFName@@@Z"));
    geometryDiagnostics =
        lotd_test::Enabled(ini) && GetPrivateProfileIntW(L"Diagnostics", L"GeometryScale", 0, ini) != 0;
    handoffDiagnostics =
        lotd_test::Enabled(ini) && GetPrivateProfileIntW(L"Diagnostics", L"PoseHandoff", 0, ini) != 0;
    getVertices = reinterpret_cast<VertsFn>(GetProcAddress(engine, "?GetMeshVerts@USkeletalMeshInstance@@"
                                                                   "UAEXPAVAActor@@PAVFVector@@HAAH@Z"));
    if (!core || !engine)
        return false;
    getName = reinterpret_cast<NameFn>(GetProcAddress(core, "?GetName@UObject@@QBEPBGXZ"));
    nameString = reinterpret_cast<NameFn>(GetProcAddress(core, "??DFName@@QBEPBGXZ"));
    isa = reinterpret_cast<IsAFn>(GetProcAddress(core, "?IsA@UObject@@QBEHPAVUClass@@@Z"));
    skeletal =
        reinterpret_cast<StaticFn>(GetProcAddress(engine, "?StaticClass@USkeletalMesh@@SAPAVUClass@@XZ"));
    makeName = reinterpret_cast<MakeNameFn>(GetProcAddress(core, "??0FName@@QAE@PBGW4EFindName@@@Z"));
    match = reinterpret_cast<MatchFn>(
        GetProcAddress(engine, "?MatchRefBone@USkeletalMeshInstance@@QAEHVFName@@@Z"));
    coords = reinterpret_cast<CoordsFn>(
        GetProcAddress(engine, "?GetBoneCoords@USkeletalMeshInstance@@QAE?AVFCoords@@K@Z"));
    direction =
        reinterpret_cast<DirectionFn>(GetProcAddress(engine, "?SetBoneDirection@USkeletalMeshInstance@@"
                                                             "QAEHVFName@@VFRotator@@VFVector@@MH@Z"));
    refresh = reinterpret_cast<RefreshFn>(
        GetProcAddress(engine, "?ForceBoneRefresh@USkeletalMeshInstance@@UAEXXZ"));
    drawScale = reinterpret_cast<DrawScaleFn>(GetProcAddress(engine, "?SetDrawScale@AActor@@QAEXM@Z"));
    boneScale = reinterpret_cast<BoneScaleFn>(
        GetProcAddress(engine, "?SetBoneScale@USkeletalMeshInstance@@QAEHHMVFName@@@Z"));
    getLevel = reinterpret_cast<LevelFn>(GetProcAddress(engine, "?GetLevel@AActor@@QBEPAVULevel@@XZ"));
    lineCheck =
        reinterpret_cast<LineFn>(GetProcAddress(engine, "?SingleLineCheck@ULevel@@UAEHAAUFCheckResult@@"
                                                        "PAVAActor@@ABVFVector@@2KV4@@Z"));
    pointCheck =
        reinterpret_cast<PointFn>(GetProcAddress(engine, "?SinglePointCheck@ULevel@@UAEHAAUFCheckResult@@"
                                                         "VFVector@@1KPAVALevelInfo@@H@Z"));
    if (!(getLevel && lineCheck && boneScale && drawScale && getName && nameString && isa && skeletal &&
          makeName && match && coords && direction && refresh))
        return false;
    auto frame = reinterpret_cast<unsigned char *>(
        GetProcAddress(engine, "?GetFrame@USkeletalMeshInstance@@UAEXPAVAActor@@"
                               "PAVFLevelSceneNode@@PAVFVector@@HAAHK@Z"));
    if (frame && frame[0] == 0xe9) {
        std::int32_t delta = 0;
        std::memcpy(&delta, frame + 1, 4);
        frame += 5 + delta;
    }
    frameTarget = frame;
    if (!frame || MH_CreateHook(frame, reinterpret_cast<void *>(&FrameHook),
                                reinterpret_cast<void **>(&frameOriginal)) != MH_OK)
        return false;
    if (MH_EnableHook(frame) != MH_OK) {
        MH_RemoveHook(frame);
        frameOriginal = nullptr;
        return false;
    }
    if (logger)
        logger("native_rig", "post-pose tool scale preservation installed before skinning", 0);
    auto target = reinterpret_cast<unsigned char *>(
        GetProcAddress(engine, "?UpdateAnimation@USkeletalMeshInstance@@UAEHM@Z"));
    if (target && target[0] == 0xe9) {
        std::int32_t delta = 0;
        std::memcpy(&delta, target + 1, 4);
        target += 5 + delta;
    }
    animationTarget = target;
    if (target &&
        MH_CreateHook(target, reinterpret_cast<void *>(&AnimationHook),
                      reinterpret_cast<void **>(&animationOriginal)) == MH_OK &&
        MH_EnableHook(target) == MH_OK) {
        if (logger)
            logger("native_rig", "late animation reconciliation installed", 0);
    } else {
        animationOriginal = nullptr;
        if (logger)
            logger("native_rig", "late animation reconciliation unavailable", 0);
    }
    return true;
}
void BeginDraw(void *actor) { drawingActor = actor; }
void EndDraw() {
    auto it = rigs.find(drawingActor);
    if (it != rigs.end() && it->second.bound && !it->second.parts.empty()) {
        auto &r = it->second;
        Coords root{}, barrel{};
        if (Read(r.instance, r.parts[0].bone, root)) {
            // GetBoneCoords converts the pose through the actor transform. Cache
            // while PlaceBody is still in effect, before the native actor is
            // restored.
            r.hudPosition = Sub(root.origin, Apply(root.Axes(), Scale(r.parts[0].scalePivot, r.toolRatio)));
            r.hudRotation = ToRot(Read(r.instance, r.muzzle, barrel) ? barrel.Axes() : root.Axes());
            r.hudTick = GetTickCount();
        }
    }
    drawingActor = nullptr;
}

bool IsBound(void *actor) {
    auto it = rigs.find(actor);
    return it != rigs.end() && it->second.bound;
}
bool IsStable(void *actor, unsigned side) {
    auto it = rigs.find(actor);
    return side < 2 && it != rigs.end() && it->second.bound && !it->second.transition &&
           it->second.controlWeight >= .999f && it->second.arms[side].applied &&
           DWORD(GetTickCount() - it->second.arms[side].appliedTick) >= 100;
}
bool PlaceBody(void *actor, Vec &original, Vec &placed, Rot &originalRot, Rot &placedRot) {
    auto it = rigs.find(actor);
    if (it == rigs.end() || !it->second.bound)
        return false;
    Vec head{};
    if (!FFVRNativeCamera::GetBodyPose(head, placedRot))
        return false;
    auto *bytes = static_cast<unsigned char *>(actor);
    auto *location = reinterpret_cast<Vec *>(bytes + 0x170);
    auto *rotation = reinterpret_cast<Rot *>(bytes + 0x17c);
    original = *location;
    originalRot = *rotation;
    Vec shoulderMid = Add(head, {0, 0, -.22f * FFVRNativeCamera::UnitsPerMeter()});
    placed = Sub(shoulderMid, Apply(FromRot(placedRot), it->second.shoulderLocal));
    auto &rig = it->second;
    DWORD now = GetTickCount();
    float dt = rig.reloadAnchorTick ? float(std::min<DWORD>(now - rig.reloadAnchorTick, 33)) : 0;
    rig.reloadAnchorTick = now;
    rig.reloadAnchorWeight =
        std::clamp(rig.reloadAnchorWeight + (rig.reloading ? dt / 180.f : -dt / 240.f), 0.f, 1.f);
    if (rig.reloadAnchorWeight > 0) {
        Rot reloadRotation = placedRot;
        Vec liveHead{};
        Rot liveView{};
        if (FFVRNativeCamera::GetHeadPose(liveHead, liveView)) {
            reloadRotation.yaw = liveView.yaw;
            head = liveHead;
        }
        Basis axes = FromRot(reloadRotation);
        Vec center = Add(head, Apply(axes, Scale({reloadDistanceCm * .01f, .02f, -.20f},
                                                 FFVRNativeCamera::UnitsPerMeter())));
        Vec reloadPosition = Sub(center, Apply(axes, rig.idleGripLocal));
        placed = Add(placed, Scale(Sub(reloadPosition, placed), rig.reloadAnchorWeight));
        placedRot = lotd_melee::BlendRotation(placedRot, reloadRotation, rig.reloadAnchorWeight);
    }
    if (rig.reloadAnchorWeight > .999f && logger) {
        static DWORD reported = 0;
        if (now - reported > 100) {
            reported = now;
            Vec live{};
            Rot view{};
            FFVRNativeCamera::GetHeadPose(live, view);
            Vec actual = Add(placed, Apply(FromRot(placedRot), rig.idleGripLocal));
            Vec wanted =
                Add(live, Apply(FromRot({0, view.yaw, 0}), Scale({reloadDistanceCm * .01f, .02f, -.20f},
                                                                 FFVRNativeCamera::UnitsPerMeter())));
            char text[240]{};
            std::snprintf(
                text, sizeof(text),
                "position_error_cm=%.4f yaw_error_deg=%.4f head=(%.3f %.3f %.3f) "
                "heading=%ld",
                double(Length(Sub(actual, wanted)) * 100 / FFVRNativeCamera::UnitsPerMeter()),
                double(std::remainder(Radians(placedRot.yaw) - Radians(view.yaw), 6.2831853f) * 57.29578f),
                double(live.x), double(live.y), double(live.z), long(view.yaw));
            logger("reload_follow", text, 0);
        }
    }
    if (!Finite(placed) || Length(Sub(placed, original)) > FFVRNativeCamera::UnitsPerMeter() * 2)
        return false;
    *location = placed;
    *rotation = placedRot;
    return true;
}

bool Prepare(void *actor) {
    if (!actor || !direction || applying)
        return false;
    Applying applyGuard;
    bool gameplay = true;
    if (FFVRNativeCamera::GetGameplayContext(gameplay) && !gameplay) {
        auto it = rigs.find(actor);
        if (it != rigs.end() && it->second.bound) {
            auto &old = it->second;
            for (auto &a : old.arms) {
                Set(old, a.upper, {}, {}, 0);
                Set(old, a.forearm, {}, {}, 0);
                Set(old, a.wrist, {}, {}, 0);
                for (auto &helper : a.helpers)
                    Set(old, helper.bone, {}, {}, 0);
            }
            for (auto &p : old.parts)
                Set(old, p.bone, {}, {}, 0);
            for (unsigned i = 0; i < old.parts.size(); ++i)
                boneScale(old.instance, 8 + int(i), 1.f, old.parts[i].bone.name);
            for (unsigned i = 0; i < old.hidden.size(); ++i)
                boneScale(old.instance, 32 + int(i), 1.f, old.hidden[i].name);
            for (unsigned i = 0; i < old.looseProps.size(); ++i)
                boneScale(old.instance, 48 + int(i), 1.f, old.looseProps[i].name);
            drawScale(actor, 1.f);
            old = {};
            if (muzzle.actor == actor)
                muzzle = {};
        }
        return false;
    }
    if (!FFVRNativeCamera::FrameSerial())
        return false;
    auto mesh = *reinterpret_cast<void **>(static_cast<unsigned char *>(actor) + 0xd0);
    if (!mesh || !isa(mesh, skeletal()))
        return false;
    auto **table = *reinterpret_cast<void ***>(mesh);
    auto instance = reinterpret_cast<InstanceFn>(table[0x90 / 4])(mesh, actor);
    if (!instance)
        return false;
    DWORD now = GetTickCount();
    auto &r = rigs[actor];
    if (r.mesh != mesh || r.instance != instance) {
        r = {};
        r.actor = actor;
        r.mesh = mesh;
        r.instance = instance;
        r.first = now;
    }
    r.last = now;
    if (!r.bound) {
        if (!r.scaled) {
            const wchar_t *label = getName(mesh);
            bool fists = label && (!_wcsicmp(label, L"Fists") || !_wcsicmp(label, L"KungFu"));
            bool tool = !fists && lotd_reflection::Function(actor, L"Notify_MeleeDamage");
            r.scale = meshScale;
            if (physicalScale) {
                Coords upper{}, elbow{}, wrist{};
                if (Read(instance, Find(instance, L"Bip01 R UpperArm"), upper) &&
                    Read(instance, Find(instance, L"Bip01 R Forearm"), elbow) &&
                    Read(instance, Find(instance, L"Bip01 R Hand"), wrist)) {
                    auto current = lotd_reflection::Float(actor, L"DrawScale");
                    float original = current && *current > .01f ? *current : 1.f;
                    float source =
                        (Length(Sub(elbow.origin, upper.origin)) + Length(Sub(wrist.origin, elbow.origin))) /
                        original;
                    r.scale = lotd::scale::MeshScale(source, armLengthCm, FFVRNativeCamera::UnitsPerMeter(),
                                                     meshScale);
                }
            }
            r.meleeTool = tool;
            r.toolRatio = tool ? meleeScale / r.scale : 1.f;
            drawScale(actor, r.scale);
            if (logger) {
                char text[140]{};
                std::snprintf(text, sizeof(text),
                              "arms_scale=%.2f tool_scale=%.2f melee_tool=%d grip_pivot=1", double(r.scale),
                              double(r.scale * r.toolRatio), int(tool));
                logger("weapon_scale", text, 0);
            }
            r.scaled = true;
            RefreshNow(instance);
        }
        if (!Bind(r))
            return false;
        if (logger) {
            char text[120]{};
            std::snprintf(text, sizeof(text), "ready_before_first_draw=1 binding_ms=%lu mesh=%p",
                          DWORD(GetTickCount() - r.first), mesh);
            logger("weapon_binding", text, 0);
        }
    }
    return true;
}

void Update(void *actor) {
    if (applying || !Prepare(actor))
        return;
    Applying applyGuard;
    auto &r = rigs.find(actor)->second;
    void *instance = r.instance;
    void *mesh = r.mesh;
    DWORD now = GetTickCount();
    auto meta = FFVRNativeCamera::GetRenderMetadata();
    const auto serial = FFVRNativeCamera::FrameSerial();
    if (!serial || r.pair == serial)
        return;
    r.pair = serial;
    const bool wasActive = r.melee.active;
    r.melee.Weight(now);
    if (wasActive && !r.melee.active)
        StartTransition(r, now, 2, 240);
    if (r.reloading) {
        std::wstring names;
        bool running = ReloadRunning(r, names);
        if ((r.reloadSeen && !running && now - r.reloadStarted > 150) || now - r.reloadStarted > 20000) {
            r.reloading = false;
            StartTransition(r, now, 2, 240);
            if (logger) {
                char text[200]{};
                std::snprintf(text, sizeof(text),
                              "native sequence completed generation=%llu "
                              "elapsed_ms=%lu timeout=%d",
                              static_cast<unsigned long long>(r.reloadGeneration), now - r.reloadStarted,
                              int(now - r.reloadStarted > 20000));
                logger("reload_animation_end", text, 0);
            }
        }
    }
    if (r.propsVisible != r.reloading) {
        r.propsVisible = r.reloading;
        for (unsigned i = 0; i < r.looseProps.size(); ++i)
            boneScale(r.instance, 48 + int(i), r.propsVisible ? 1.f : .001f, r.looseProps[i].name);
        if (logger && !r.looseProps.empty())
            logger("reload_props",
                   r.propsVisible ? "stock ammunition visible during reload" : "idle ammunition hidden", 0);
    }
    r.controlWeight = (r.melee.active || r.reloading) ? 0.f : 1.f;
    // Remove the previous weapon translation before reading the native animated
    // pose. Do not infer that pose by subtracting a previous world-space offset.
    for (auto &part : r.parts)
        Set(r, part.bone, {}, {}, 0);
    for (auto &arm : r.arms) {
        Set(r, arm.upper, {}, {}, 0);
        Set(r, arm.forearm, {}, {}, 0);
        Set(r, arm.wrist, {}, {}, 0);
        for (auto &helper : arm.helpers)
            Set(r, helper.bone, {}, {}, 0);
    }
    RefreshNow(instance);
    if (r.melee.active || r.reloading) {
        if (r.toolRatio != 1 && !r.hasToolTip) {
            for (auto &part : r.parts) {
                Coords pose{};
                if (Read(instance, part.bone, pose))
                    direction(r.instance, part.bone.name, ToRot(pose.Axes()),
                              lotd::tool_scale::PivotDelta(pose.Axes(), part.scalePivot, r.toolRatio), 1, 1);
            }
            RefreshNow(instance);
        }
        for (auto &arm : r.arms)
            arm.applied = false;
        if (muzzle.actor == actor)
            muzzle = {};
        if (logger && DWORD(now - r.report) > 100) {
            r.report = now;
            Coords tip{};
            if (!r.parts.empty() && Read(instance, r.parts[0].bone, tip)) {
                Coords wrist{};
                Read(instance, r.arms[1].wrist, wrist);
                Rot angle = ToRot(tip.Axes());
                char text[640]{};
                std::snprintf(text, sizeof(text),
                              "native animation mode=%s generation=%llu control_weight=%.3f "
                              "weapon=(%.3f "
                              "%.3f %.3f) rotation=(%ld %ld %ld) wristR=(%.3f %.3f %.3f)",
                              r.melee.strong ? "strong" : "weak",
                              static_cast<unsigned long long>(r.melee.generation), double(r.controlWeight),
                              double(tip.origin.x), double(tip.origin.y), double(tip.origin.z),
                              long(angle.pitch), long(angle.yaw), long(angle.roll), double(wrist.origin.x),
                              double(wrist.origin.y), double(wrist.origin.z));
                if (r.reloading) {
                    Coords left{};
                    Read(instance, r.arms[0].wrist, left);
                    std::wstring names;
                    ReloadRunning(r, names);
                    std::snprintf(text, sizeof(text),
                                  "generation=%llu sequence=%ls left=(%.3f %.3f %.3f) "
                                  "right=(%.3f %.3f %.3f) "
                                  "weapon=(%.3f %.3f %.3f) rotation=(%ld %ld %ld)",
                                  static_cast<unsigned long long>(r.reloadGeneration), names.c_str(),
                                  double(left.origin.x), double(left.origin.y), double(left.origin.z),
                                  double(wrist.origin.x), double(wrist.origin.y), double(wrist.origin.z),
                                  double(tip.origin.x), double(tip.origin.y), double(tip.origin.z),
                                  long(angle.pitch), long(angle.yaw), long(angle.roll));
                    logger("reload_animation_pose", text, 0);
                } else
                    logger("melee_animation_pose", text, 0);
            }
        }
        CommitPose(r, now);
        return;
    }
    Vec head{};
    Rot headRot{};
    if (!FFVRNativeCamera::GetBodyPose(head, headRot))
        return;
    Basis body = FromRot(headRot);
    float errors[2] = {-1, -1};
    Vec right{};
    Rot rightRot{};
    bool rightValid = false;
    for (unsigned side = 0; side < 2; ++side) {
        auto &a = r.arms[side];
        Vec target{};
        Rot rot{};
        bool tracked = FFVRNativeCamera::GetGripPose(side, target, rot);
        if (r.handPoseSource) {
            auto source = rigs.find(r.handPoseSource);
            Coords wrist{};
            if (source != rigs.end() &&
                Read(source->second.instance, source->second.arms[side].wrist, wrist)) {
                auto &sourceArm = source->second.arms[side];
                target = RenderedPalm(sourceArm, wrist);
                rot = ToRot(Multiply(wrist.Axes(), Relative(sourceArm.wristRelative, Basis{})));
                tracked = true;
            }
        }
        if (!tracked) {
            if (a.applied) {
                Set(r, a.upper, {}, {}, 0);
                Set(r, a.forearm, {}, {}, 0);
                Set(r, a.wrist, {}, {}, 0);
                a.applied = false;
            }
            continue;
        }
        Vec physicalPalm = target;
        if (side == 1 && r.hasMuzzle && !r.meleeTool) {
            Vec unused{}, eye{};
            Rot controllerAim{};
            if (FFVRNativeCamera::GetControllerPose(side, unused, controllerAim, eye))
                rot = controllerAim;
        }
        target = Sub(target, Apply(FromRot(rot), a.palmOffset));
        Coords u{}, w{};
        if (!Read(instance, a.upper, u) || !Read(instance, a.wrist, w))
            continue;
        if (a.applied)
            errors[side] = Length(Sub(w.origin, a.goal));
        Vec pole = Add(Scale(body.y, side ? 1.f : -1.f), Vec{0, 0, -1.5f});
        const float units = FFVRNativeCamera::UnitsPerMeter();
        Vec shoulder =
            Add(head, Apply(body, {-shoulderBack * units, (side ? 1.f : -1.f) * shoulderHalfWidth * units,
                                   -shoulderDrop * units}));
        Basis wantedWrist = Multiply(FromRot(rot), a.wristRelative);
        Basis wantedForearm = Multiply(wantedWrist, Relative(a.wristInForearm, Basis{}));
        pole = ElbowPole(shoulder, target, wantedForearm.x, pole);
        ArmSolution solution{};
        if (!SolveArm(shoulder, target, pole, a.a, a.b, a.upperY, a.foreY, solution))
            continue;
        solution.upper = Multiply(solution.upper, a.upperFrame);
        solution.forearm = Multiply(solution.forearm, a.foreFrame);
        target = Sub(physicalPalm, Apply(wantedWrist, a.palmLocal));
        auto twist = DistributeTwist(solution.upper, solution.forearm, wantedWrist, a.wristInForearm);
        solution.upper = twist.upper;
        solution.forearm = twist.forearm;
        Set(r, a.upper, solution.upper, Sub(shoulder, u.origin));
        Set(r, a.forearm,
            solution.forearm); // Keep the palm on its physical controller beyond
                               // the authored arm reach.
        Set(r, a.wrist, wantedWrist, Sub(target, solution.wrist));
        if (!a.applied)
            a.appliedTick = now;
        a.applied = true;
        a.goal = target;
        if (side == 1) {
            right = physicalPalm;
            rightRot = rot;
            rightValid = true;
        }
    }
    float gunError = -1;
    if (!rightValid) {
        for (auto &part : r.parts) {
            if (r.toolRatio == 1)
                Set(r, part.bone, {}, {}, 0);
            else if (!r.hasToolTip) {
                Coords pose{};
                if (Read(instance, part.bone, pose))
                    direction(r.instance, part.bone.name, ToRot(pose.Axes()),
                              lotd::tool_scale::PivotDelta(pose.Axes(), part.scalePivot, r.toolRatio), 1, 1);
            }
        }
        if (muzzle.actor == actor)
            muzzle = {};
    }
    if (rightValid) {
        Basis aim = FromRot(rightRot);
        for (auto &part : r.parts) {
            Coords c{};
            if (!Read(instance, part.bone, c))
                continue;
            if (gunError < 0 && Length(part.goal) > 0)
                gunError = Length(Sub(c.origin, part.goal));
            Vec desired = Add(right, Apply(aim, part.offset));
            Vec translation = Sub(desired, c.origin);
            if (Length(translation) > 500)
                continue;
            if (r.toolRatio == 1)
                Set(r, part.bone, Multiply(aim, part.relative), translation);
            else {
                const Vec nativeDelta = lotd::tool_scale::PivotDelta(c.Axes(), part.scalePivot, r.toolRatio);
                const Vec blended =
                    Add(Scale(nativeDelta, 1 - r.controlWeight), Scale(translation, r.controlWeight));
                const Rot rotation = lotd_melee::BlendRotation(
                    ToRot(c.Axes()), ToRot(Multiply(aim, part.relative)), r.controlWeight);
                direction(r.instance, part.bone.name, rotation, blended, 1, 1);
            }
            part.goal = desired;
        }
    }
    RefreshNow(instance);
    Coords barrel{};
    // ForeTwist is a sibling of Forearm, parented to UpperArm in these Biped
    // meshes. Leaving it on the authored pose tears the skinned forearm even
    // when the main elbow/wrist coordinates are correct.
    for (unsigned helperIndex = 0; helperIndex < 2; ++helperIndex) {
        bool changed = false;
        for (auto &arm : r.arms) {
            if (!arm.applied || helperIndex >= arm.helpers.size())
                continue;
            auto &helper = arm.helpers[helperIndex];
            Coords forearm{}, current{};
            if (!Read(instance, arm.forearm, forearm) || !Read(instance, helper.bone, current))
                continue;
            Vec target = Add(forearm.origin, Apply(forearm.Axes(), helper.offset));
            Set(r, helper.bone, Multiply(forearm.Axes(), helper.relative), Sub(target, current.origin));
            changed = true;
        }
        if (changed)
            RefreshNow(instance);
    }
    for (unsigned side = 0; side < 2; ++side) {
        Coords actual{};
        if (r.arms[side].applied && Read(instance, r.arms[side].wrist, actual))
            errors[side] = Length(Sub(actual.origin, r.arms[side].goal));
    }
    if (rightValid && !r.parts.empty()) {
        Coords actual{};
        if (Read(instance, r.parts[0].bone, actual))
            gunError = Length(Sub(actual.origin, r.parts[0].goal));
    }
    if (DWORD(now - r.report) > 500 && logger) {
        if (handoffDiagnostics) {
            for (unsigned side = 0; side < 2; ++side) {
                auto &arm = r.arms[side];
                Coords forearm{};
                if (!arm.applied || !Read(instance, arm.forearm, forearm))
                    continue;
                float error = 0;
                for (auto &helper : arm.helpers) {
                    Coords actual{};
                    if (!Read(instance, helper.bone, actual))
                        continue;
                    Vec expected = Add(forearm.origin, Apply(forearm.Axes(), helper.offset));
                    error = std::max(error, Length(Sub(expected, actual.origin)));
                }
                char audit[140]{};
                std::snprintf(audit, sizeof(audit), "side=%u helpers=%u position_error=%.5f", side,
                              unsigned(arm.helpers.size()), double(error));
                logger("forearm_skin", audit, 0);
            }
        }
        r.report = now;
        char text[256]{};
        std::snprintf(text, sizeof(text),
                      "mesh=%p wrist_error_units L=%.3f R=%.3f gun=%.3f "
                      "targetR=(%.2f %.2f %.2f) pair=%llu",
                      mesh, double(errors[0]), double(errors[1]), double(gunError), double(right.x),
                      double(right.y), double(right.z), static_cast<unsigned long long>(meta.pairId));
        logger("native_rig", text, 0);
    }
    CommitPose(r, now);
    // Ballistics and reticle use the final displayed pose, including recovery.
    if (rightValid && r.hasMuzzle && Read(instance, r.muzzle, barrel))
        muzzle = {actor, barrel.origin, ToRot(barrel.Axes()), now, serial};
}
bool NeedsNativeHands(void *actor) {
    auto it = rigs.find(actor);
    return it != rigs.end() && it->second.needsHands;
}
bool PrepareNativeHands(void *actor) {
    nativeHandsActor = actor;
    return Prepare(actor);
}
void UpdateNativeHands(void *actor, void *weapon) {
    auto target = rigs.find(actor), source = rigs.find(weapon);
    if (target == rigs.end() || source == rigs.end())
        return;
    target->second.handPoseSource =
        (source->second.melee.active || source->second.transition) ? weapon : nullptr;
    target->second.pair = 0;
    Update(actor);
}
bool HandDebug(void *actor, unsigned side, Vec &palm, Vec &wristGoal) {
    auto it = rigs.find(actor);
    if (side >= 2 || it == rigs.end() || !it->second.bound)
        return false;
    auto &r = it->second;
    auto &a = r.arms[side];
    Coords w{};
    if (!a.applied || !Read(r.instance, a.wrist, w))
        return false;
    palm = Add(w.origin, Apply(w.Axes(), a.palmLocal));
    wristGoal = a.goal;
    return true;
}
bool WeaponHudPose(void *actor, Vec &position, Rot &rotation) {
    auto it = rigs.find(actor);
    if (it == rigs.end() || !it->second.bound || !it->second.hudTick ||
        DWORD(GetTickCount() - it->second.hudTick) > 100)
        return false;
    auto &r = it->second;
    rotation = r.hudRotation;
    position = r.hudPosition;
    return true;
}
std::uint64_t MuzzleSerial(void *actor) { return muzzle.actor == actor ? muzzle.serial : 0; }
bool Muzzle(void *actor, Vec &position, Rot &dir, unsigned maxAgeMs) {
    if (actor != muzzle.actor || !muzzle.tick || DWORD(GetTickCount() - muzzle.tick) > maxAgeMs)
        return false;
    position = muzzle.position;
    dir = muzzle.rotation;
    return true;
}
bool AimPoint(void *actor, Vec &point) {
    Vec start{}, head{};
    Rot aim{}, view{};
    if (!Muzzle(actor, start, aim) || !FFVRNativeCamera::GetHeadPose(head, view))
        return false;
    auto it = rigs.find(actor);
    if (it == rigs.end())
        return false;
    auto &r = it->second;
    auto meta = FFVRNativeCamera::GetRenderMetadata();
    if (!r.aimPair || r.aimPair != meta.pairId) {
        if (fixedReticle) {
            if (!lotd_contact::FixedDepth(start, FromRot(aim).x, head, FromRot(view).x,
                                          reticleDistanceCm * .01f * FFVRNativeCamera::UnitsPerMeter(),
                                          r.aimPoint))
                return false;
        } else {
            auto distance = lotd_reflection::Float(actor, L"TraceDist");
            float range = distance && std::isfinite(*distance) && *distance > 0 ? *distance : 10000.f;
            Vec end = Add(start, Scale(FromRot(aim).x, range));
            CheckResult hit{};
            void *pawn = lotd_reflection::Object(FFVRNativeCamera::LocalController(), L"Pawn");
            bool clear =
                !getLevel || !lineCheck || lineCheck(getLevel(actor), hit, pawn, end, start, 0xbf, {});
            r.aimPoint = !clear && Finite(hit.location) ? hit.location : end;
        }
        r.aimPair = meta.pairId;
        static DWORD report = 0;
        if (logger && DWORD(GetTickCount() - report) > 1000) {
            report = GetTickCount();
            char text[200]{};
            std::snprintf(text, sizeof(text), "plane_cm=%.1f pair=%llu point=(%.3f %.3f %.3f)",
                          double(reticleDistanceCm), static_cast<unsigned long long>(meta.pairId),
                          double(r.aimPoint.x), double(r.aimPoint.y), double(r.aimPoint.z));
            logger("native_aim", text, 0);
        }
    }
    point = r.aimPoint;
    return true;
}
void BeginMeleeAttack(void *actor, bool strong) {
    auto it = rigs.find(actor);
    if (it == rigs.end() || !it->second.bound)
        return;
    auto &r = it->second;
    const DWORD now = GetTickCount();
    if (!r.melee.Begin(now, strong))
        return;
    StartTransition(r, now, 1, 140);
    Vec head{};
    if (!FFVRNativeCamera::GetHeadPose(head, r.attackRotation)) {
        r.attackRotation = {};
    }
    r.attackRotation.roll = 0;
    r.pair = 0;
    if (logger)
        logger("melee_animation",
               strong ? "strong authored animation: release arm and weapon controls"
                      : "weak authored animation: release arm and weapon controls",
               0);
}
void BeginReload(void *actor) {
    auto it = rigs.find(actor);
    if (it == rigs.end() || !it->second.bound)
        return;
    auto &r = it->second;
    DWORD now = GetTickCount();
    if (r.reloading)
        return;
    r.reloading = true;
    r.reloadSeen = false;
    r.reloadStarted = now;
    ++r.reloadGeneration;
    StartTransition(r, now, 3, 140);
    r.pair = 0;
    if (logger)
        logger("reload_animation",
               "native full skeleton released: both hands, gun, magazine and shell "
               "bones",
               0);
}
std::uint64_t MeleeGeneration(void *actor) {
    auto it = rigs.find(actor);
    return it != rigs.end() ? it->second.melee.generation : 0;
}
void EndMeleeAttack(void *actor, std::uint64_t generation) {
    auto it = rigs.find(actor);
    if (it != rigs.end() && it->second.melee.Finish(GetTickCount(), generation)) {
        StartTransition(it->second, GetTickCount(), 2, 240);
        it->second.pair = 0;
        if (logger)
            logger("melee_animation",
                   "animation ended: blend last displayed full pose to live tracking "
                   "over 240 ms",
                   0);
    }
}
bool MeleeAttackDirection(void *actor, Rot &rotation) {
    auto it = rigs.find(actor);
    if (it == rigs.end() || !it->second.melee.active)
        return false;
    rotation = it->second.attackRotation;
    return true;
}
bool IsMelee(void *actor) {
    return IsBound(actor) && lotd_reflection::Function(actor, L"Notify_MeleeDamage");
}
bool ActionBusy(void *actor) {
    auto it = rigs.find(actor);
    return it == rigs.end() || !it->second.bound || it->second.reloading || it->second.melee.active ||
           it->second.transition != 0;
}
bool IsFists(void *actor) {
    auto it = rigs.find(actor);
    if (it == rigs.end() || !it->second.bound || it->second.hasMuzzle)
        return false;
    const wchar_t *name = getName(it->second.mesh);
    return name && (!_wcsicmp(name, L"Fists") || !_wcsicmp(name, L"KungFu"));
}
bool Fist(void *actor, unsigned side, Vec &p, Rot &rot) {
    if (!IsMelee(actor) || (!IsFists(actor) && side != 1))
        return false;
    Vec grip{};
    if (!FFVRNativeCamera::GetGripPose(side, grip, rot))
        return false;
    p = grip;
    auto it = rigs.find(actor);
    if (IsFists(actor) && it != rigs.end()) {
        Basis wrist = Multiply(FromRot(rot), it->second.arms[side].wristRelative);
        p = Add(p, Scale(wrist.x, .055f * FFVRNativeCamera::UnitsPerMeter()));
        rot = ToRot(wrist);
    } else {
        auto &r = it->second;
        Coords root{};
        if (!r.hasToolTip || r.parts.empty() || !Read(r.instance, r.parts.front().bone, root))
            return false;
        Basis axes{Unit(root.x), Unit(root.y), Unit(root.z)};
        p = Add(root.origin, Apply(axes, Scale(r.toolTipLocal, r.toolRatio)));
        rot = ToRot(axes);
    }
    return true;
}
bool MeleeSegment(void *actor, unsigned side, Vec &grip, Vec &tip) {
    Rot rotation{};
    return FFVRNativeCamera::GetGripPose(side, grip, rotation) && Fist(actor, side, tip, rotation);
}
bool MeleeShape(void *actor, unsigned side, ContactShape &shape) {
    shape = {};
    Vec tip{};
    Rot rot{};
    if (!Fist(actor, side, tip, rot))
        return false;
    shape.points[shape.count++] = tip;
    auto it = rigs.find(actor);
    if (it == rigs.end() || IsFists(actor))
        return true;
    auto &r = it->second;
    Coords root{};
    if (!Read(r.instance, r.parts.front().bone, root))
        return false;
    Basis axes{Unit(root.x), Unit(root.y), Unit(root.z)};
    for (unsigned n = 1; n < r.toolContactLocal.size() && shape.count < 8; ++n)
        shape.points[shape.count++] =
            Add(root.origin, Apply(axes, Scale(r.toolContactLocal[n], r.toolRatio)));
    return true;
}
bool Overlap(void *actor, Vec point, Contact &contact, float radiusMeters) {
    if (!pointCheck || !getLevel || !IsMelee(actor))
        return false;
    auto *source = FFVRNativeCamera::LocalViewActor();
    if (!source)
        return false;
    CheckResult hit{};
    float r = radiusMeters * FFVRNativeCamera::UnitsPerMeter();
    if (pointCheck(getLevel(source), hit, point, {r, r, r}, 0xbf, nullptr, 1) || !hit.actor ||
        hit.actor == source || hit.actor == actor)
        return false;
    auto health = lotd_reflection::Integer(hit.actor, L"Health");
    if (!health || *health <= 0)
        return false;
    contact = {hit.actor, point, Unit(hit.normal, {0, 0, 1}), hit.material, 0, true};
    return true;
}
bool Sweep(void *actor, Vec start, Vec end, Contact &contact, float radiusMeters) {
    if (!IsMelee(actor) || !getLevel || !lineCheck)
        return false;
    void *source = FFVRNativeCamera::LocalViewActor();
    if (!source)
        return false;
    void *level = getLevel(source);
    if (!level)
        return false;
    CheckResult result{};
    float radius = std::clamp(radiusMeters, 0.f, .25f) * FFVRNativeCamera::UnitsPerMeter();
    bool hit = !lineCheck(level, result, source, end, start, 0xbf, {radius, radius, radius}) &&
               result.actor && result.actor != actor && result.actor != source;
    if (hit)
        contact = {result.actor, result.location, result.normal, result.material, result.time};
    return hit;
}
bool AssistMeleeEnd(void *actor, Vec start, Vec &end, float radiusMeters) {
    if (radiusMeters <= 0 || !Finite(start) || !Finite(end))
        return false;
    Contact wide{};
    if (!Sweep(actor, start, end, wide, radiusMeters))
        return false;
    auto health = lotd_reflection::Integer(wide.actor, L"Health");
    if (!health || *health <= 0)
        return false;
    Vec center = *reinterpret_cast<Vec *>(static_cast<unsigned char *>(wide.actor) + 0x170);
    const float reach = Length(Sub(end, start));
    if (!Finite(center) || Length(Sub(center, start)) > reach)
        return false;
    Contact direct{};
    if (!Sweep(actor, start, center, direct, 0) || direct.actor != wide.actor)
        return false;
    end = Add(start,
              Scale(Unit(Sub(center, start)),
                    std::min(reach, Length(Sub(center, start)) + .02f * FFVRNativeCamera::UnitsPerMeter())));
    if (logger)
        logger("native_melee_assist",
               "visible living target within stock reach; native damage trace "
               "aimed at torso",
               0);
    return true;
}
void Forget(void *actor) {
    if (nativeHandsActor == actor)
        nativeHandsActor = nullptr;
    rigs.erase(actor);
    if (muzzle.actor == actor)
        muzzle = {};
}
void MeasureGeometry(void *actor) {
    if (handoffDiagnostics && !applying) {
        auto it = rigs.find(actor);
        if (it != rigs.end() && it->second.bound) {
            auto &r = it->second;
            DWORD now = GetTickCount();
            if (now - r.poseReportTick >= 10) {
                DWORD dt = now - r.poseReportTick;
                r.poseReportTick = now;
                int count = 0;
                auto *pose = PoseBuffer(r, count);
                if (pose && unsigned(count) == r.displayedPose.size()) {
                    float error = 0, step = 0, angle = 0;
                    for (int i = 0; i < count; ++i) {
                        error =
                            std::max(error, Length(Sub(pose[i].origin, r.displayedPose[unsigned(i)].origin)));
                        if (unsigned(count) == r.measuredPose.size()) {
                            step = std::max(step,
                                            Length(Sub(pose[i].origin, r.measuredPose[unsigned(i)].origin)));
                            const auto &old = r.measuredPose[unsigned(i)];
                            float trace = Dot(Unit(pose[i].x), Unit(old.x)) +
                                          Dot(Unit(pose[i].y), Unit(old.y)) +
                                          Dot(Unit(pose[i].z), Unit(old.z));
                            angle = std::max(angle, std::acos(std::clamp((trace - 1) * .5f, -1.f, 1.f)) *
                                                        180.f / lotd_camera::pi);
                        }
                    }
                    char text[300]{};
                    std::snprintf(
                        text, sizeof(text),
                        "actor=%p phase=%u active=%u generation=%llu age_ms=%lu "
                        "dt_ms=%lu pose_serial=%llu "
                        "render_serial=%llu rendered_error=%.6f step_cm=%.3f "
                        "angle_deg=%.3f",
                        actor, r.transition, unsigned(r.melee.active),
                        static_cast<unsigned long long>(r.melee.generation), now - r.transitionStarted, dt,
                        static_cast<unsigned long long>(r.poseSerial),
                        static_cast<unsigned long long>(FFVRNativeCamera::FrameSerial()), double(error),
                        double(step * r.scale / FFVRNativeCamera::UnitsPerMeter() * 100), double(angle));
                    if (logger)
                        logger("pose_render", text, 0);
                    r.measuredPose.assign(pose, pose + count);
                }
            }
        }
    }
    if (!geometryDiagnostics || applying)
        return;
    auto it = rigs.find(actor);
    if (it == rigs.end() || !it->second.geometryCalibrated)
        return;
    auto &r = it->second;
    DWORD now = GetTickCount();
    if (DWORD(now - r.measureTick) < 100)
        return;
    r.measureTick = now;
    Applying guard;
    auto vertices = Vertices(r);
    if (std::max(r.measureA, r.measureB) >= vertices.size())
        return;
    float length = Length(Sub(vertices[r.measureA], vertices[r.measureB]));
    Coords root{};
    Read(r.instance, r.parts[0].bone, root);
    auto scale = lotd_reflection::Float(actor, L"DrawScale");
    float stored = 0;
    int n = *reinterpret_cast<int *>(static_cast<unsigned char *>(r.instance) + 0x108);
    auto rows = *reinterpret_cast<unsigned char **>(static_cast<unsigned char *>(r.instance) + 0x104);
    if (rows && n > 8)
        stored = *reinterpret_cast<float *>(rows + 8 * 0x3c + 8);
    if (logger) {
        const char *state = r.melee.active ? (r.melee.strong ? "strong" : "weak") : "idle";
        Coords wrist{};
        if (r.hasToolTip && Read(r.instance, r.arms[1].wrist, wrist)) {
            const Basis tool{Unit(root.x), Unit(root.y), Unit(root.z)};
            const Vec handle = Sub(root.origin, Apply(tool, Scale(r.parts.front().scalePivot, r.toolRatio)));
            char grip[180]{};
            std::snprintf(grip, sizeof(grip), "mesh=%ls state=%s handoff=%u palm_error_cm=%.4f measured=%d",
                          getName(r.mesh), state, r.transition,
                          double(Length(Sub(RenderedPalm(r.arms[1], wrist), handle)) * 100 /
                                 FFVRNativeCamera::UnitsPerMeter()),
                          int(r.gripSpaceMeasured));
            logger("tool_grip_pose", grip, 0);
        }
        char text[300]{};
        std::snprintf(text, sizeof(text),
                      "state=%s length=%.4f expected=%.4f ratio=%.4f "
                      "actor_scale=%.3f stored_bone_scale=%.3f "
                      "axes=(%.3f %.3f %.3f)",
                      state, double(length), double(r.expectedLength), double(length / r.expectedLength),
                      double(scale ? *scale : 0), double(stored), double(Length(root.x)),
                      double(Length(root.y)), double(Length(root.z)));
        logger("tool_geometry", text, 0);
    }
}
void Stop() {
    if (frameOriginal) {
        MH_DisableHook(frameTarget);
        MH_RemoveHook(frameTarget);
        frameOriginal = nullptr;
    }
    if (animationOriginal) {
        MH_DisableHook(animationTarget);
        MH_RemoveHook(animationTarget);
        animationOriginal = nullptr;
    }
    rigs.clear();
    muzzle = {};
    drawingActor = nullptr;
}
} // namespace lotd_rig
