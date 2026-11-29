#pragma once
#include "lotd_camera_math.hpp"
namespace lotd_rig_math {
using lotd_camera::Radians;
using lotd_camera::Rot;
using lotd_camera::Units;
using lotd_camera::Vec;
inline Vec Add(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec Sub(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec Scale(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec Cross(Vec a, Vec b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float Length(Vec a) { return std::sqrt(Dot(a, a)); }
inline bool Finite(Vec a) { return std::isfinite(a.x) && std::isfinite(a.y) && std::isfinite(a.z); }
inline Vec Unit(Vec a, Vec fallback = {1, 0, 0}) {
    float n = Length(a);
    return n > .00001f && std::isfinite(n) ? Scale(a, 1 / n) : fallback;
}
struct Basis {
    Vec x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
};
inline Vec Apply(Basis m, Vec v) { return Add(Add(Scale(m.x, v.x), Scale(m.y, v.y)), Scale(m.z, v.z)); }
inline Vec Unapply(Basis m, Vec v) { return {Dot(m.x, v), Dot(m.y, v), Dot(m.z, v)}; }
inline Basis Multiply(Basis a, Basis b) { return {Apply(a, b.x), Apply(a, b.y), Apply(a, b.z)}; }
inline Basis Relative(Basis a, Basis b) { return {Unapply(a, b.x), Unapply(a, b.y), Unapply(a, b.z)}; }
inline Basis FromRot(Rot r) {
    float p = Radians(r.pitch), y = Radians(r.yaw), roll = Radians(r.roll);
    float cp = std::cos(p), sp = std::sin(p), cy = std::cos(y), sy = std::sin(y), cr = std::cos(roll),
          sr = std::sin(roll);
    return {{cp * cy, cp * sy, sp},
            {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, -sr * cp},
            {-(cr * sp * cy + sr * sy), sr * cy - cr * sp * sy, cr * cp}};
}
inline Rot ToRot(Basis b) {
    float h = std::hypot(b.x.x, b.x.y);
    if (h < .0001f)
        return {Units(std::atan2(b.x.z, h)), Units(std::atan2(-b.y.x, b.y.y)), 0};
    return {Units(std::atan2(b.x.z, h)), Units(std::atan2(b.x.y, b.x.x)), Units(std::atan2(-b.y.z, b.z.z))};
}
inline Basis Point(Vec x, Vec yHint) {
    x = Unit(x);
    Vec y = Sub(yHint, Scale(x, Dot(x, yHint)));
    if (Length(y) < .001f)
        y = Cross(std::fabs(x.z) < .9f ? Vec{0, 0, 1} : Vec{0, 1, 0}, x);
    y = Unit(y);
    return {x, y, Unit(Cross(x, y))};
}
inline bool GripFrame(Vec wrist, Vec index, Vec little, Basis &grip, Vec &palm) {
    Vec knuckles = Scale(Add(index, little), .5f);
    Vec longitudinal = Sub(knuckles, wrist), across = Sub(index, little);
    if (Length(longitudinal) < .01f || Length(across) < .01f || Length(Cross(across, longitudinal)) < .01f)
        return false;
    grip = Point(across, Cross(across, longitudinal));
    palm = Add(wrist, Scale(longitudinal, .5f));
    return true;
}
inline bool Project(Vec point, Vec eye, Basis axes, const float *fov, float width, float height, float &sx,
                    float &sy) {
    if (!Finite(point) || !Finite(eye) || !fov || width <= 0 || height <= 0)
        return false;
    Vec delta = Sub(point, eye);
    float depth = Dot(delta, axes.x);
    if (depth <= .1f)
        return false;
    float l = std::tan(fov[0]), r = std::tan(fov[1]), u = std::tan(fov[2]), d = std::tan(fov[3]);
    if (!std::isfinite(l + r + u + d) || r - l < .05f || u - d < .05f)
        return false;
    float nx = (2 * Dot(delta, axes.y) / depth - r - l) / (r - l),
          ny = (2 * Dot(delta, axes.z) / depth - u - d) / (u - d);
    if (std::fabs(nx) > 1.2f || std::fabs(ny) > 1.2f)
        return false;
    sx = width * .5f * (1 + nx);
    sy = height * .5f * (1 - ny);
    return true;
}
struct ArmSolution {
    Vec elbow{}, wrist{};
    Basis upper{}, forearm{};
    float targetError = 0;
};
inline Basis ForearmTwist(Basis forearm, Basis wrist, Basis wristInForearm) {
    // Keep the elbow bend plane, and carry hand pronation on the forearm.
    Basis desired = Multiply(wrist, Relative(wristInForearm, Basis{}));
    float angle = std::atan2(Dot(desired.y, forearm.z) - Dot(desired.z, forearm.y),
                             Dot(desired.y, forearm.y) + Dot(desired.z, forearm.z));
    float c = std::cos(angle), s = std::sin(angle);
    return {forearm.x, Add(Scale(forearm.y, c), Scale(forearm.z, s)),
            Sub(Scale(forearm.z, c), Scale(forearm.y, s))};
}
struct ArmTwist {
    Basis upper, forearm;
    float upperAngle, forearmAngle;
};
inline Basis Roll(Basis axes, float angle) {
    float c = std::cos(angle), s = std::sin(angle);
    return {axes.x, Add(Scale(axes.y, c), Scale(axes.z, s)), Sub(Scale(axes.z, c), Scale(axes.y, s))};
}
inline ArmTwist DistributeTwist(Basis upper, Basis forearm, Basis wrist, Basis wristInForearm) {
    Basis desired = Multiply(wrist, Relative(wristInForearm, Basis{}));
    float angle = std::atan2(Dot(desired.y, forearm.z) - Dot(desired.z, forearm.y),
                             Dot(desired.y, forearm.y) + Dot(desired.z, forearm.z));
    float u = std::clamp(angle * .25f, -.6f, .6f), f = std::clamp(angle * .65f, -1.35f, 1.35f);
    return {Roll(upper, u), Roll(forearm, u + f), u, f};
}
inline Vec ElbowPole(Vec shoulder, Vec target, Vec handForward, Vec bodyPole) {
    Vec reach = Unit(Sub(target, shoulder));
    Vec hand = Sub(Scale(handForward, -1), Scale(reach, Dot(Scale(handForward, -1), reach)));
    Vec body = Sub(bodyPole, Scale(reach, Dot(bodyPole, reach)));
    return Add(Scale(Unit(body, {0, 0, -1}), 1.5f), Scale(hand, .25f));
}
inline Basis LimitWristBend(Basis forearm, Basis wrist, float maximum = 1.3962634f) {
    float angle = std::acos(std::clamp(Dot(forearm.x, wrist.x), -1.f, 1.f));
    if (angle <= maximum)
        return wrist;
    Vec axis = Unit(Cross(wrist.x, forearm.x), forearm.y);
    float a = angle - maximum, c = std::cos(a), s = std::sin(a);
    auto rotate = [&](Vec v) {
        return Add(Add(Scale(v, c), Scale(Cross(axis, v), s)), Scale(axis, Dot(axis, v) * (1 - c)));
    };
    return {rotate(wrist.x), rotate(wrist.y), rotate(wrist.z)};
}
inline bool SolveArm(Vec shoulder, Vec target, Vec pole, float upper, float lower, Vec upHint, Vec foreHint,
                     ArmSolution &out) {
    if (!Finite(shoulder) || !Finite(target) || !Finite(pole) || !std::isfinite(upper) ||
        !std::isfinite(lower) || upper < .1f || lower < .1f)
        return false;
    Vec delta = Sub(target, shoulder);
    float actual = Length(delta);
    Vec direction = Unit(delta);
    float distance = std::clamp(actual, std::fabs(upper - lower) + .001f, upper + lower - .001f);
    Vec bend = Sub(pole, Scale(direction, Dot(pole, direction)));
    if (Length(bend) < .001f)
        bend = Cross(direction, {0, 0, 1});
    if (Length(bend) < .001f)
        bend = {0, 1, 0};
    bend = Unit(bend);
    float along = (upper * upper - lower * lower + distance * distance) / (2 * distance);
    float away = std::sqrt(std::max(0.f, upper * upper - along * along));
    out.elbow = Add(shoulder, Add(Scale(direction, along), Scale(bend, away)));
    out.wrist = Add(shoulder, Scale(direction, distance));
    Vec ux = Unit(Sub(out.elbow, shoulder)), fx = Unit(Sub(out.wrist, out.elbow));
    Vec jointZ = Unit(Cross(ux, fx), Unit(Cross(ux, upHint)));
    out.upper = {ux, Unit(Cross(jointZ, ux)), jointZ};
    out.forearm = {fx, Unit(Cross(jointZ, fx)), jointZ};
    (void)foreHint;
    out.targetError = Length(Sub(out.wrist, target));
    return true;
}
} // namespace lotd_rig_math
