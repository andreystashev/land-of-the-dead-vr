#pragma once
#include "lotd_rig_math.hpp"
namespace lotd_pose {
using namespace lotd_rig_math;
using lotd_camera::Quat;
struct BonePose {
    Vec origin{}, x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1};
    Basis Axes() const { return {x, y, z}; }
};
static_assert(sizeof(BonePose) == 48);
inline void ScaleAbout(BonePose &bone, Vec pivot, float ratio) {
    bone.origin = Add(pivot, Scale(Sub(bone.origin, pivot), ratio));
    bone.x = Scale(bone.x, ratio);
    bone.y = Scale(bone.y, ratio);
    bone.z = Scale(bone.z, ratio);
}
inline Quat Orientation(Basis basis) {
    basis = {Unit(basis.x), Unit(basis.y), Unit(basis.z)};
    const float trace = basis.x.x + basis.y.y + basis.z.z;
    Quat q{};
    if (trace > 0) {
        float s = 2 * std::sqrt(trace + 1);
        q = {(basis.y.z - basis.z.y) / s, (basis.z.x - basis.x.z) / s, (basis.x.y - basis.y.x) / s, s * .25f};
    } else if (basis.x.x > basis.y.y && basis.x.x > basis.z.z) {
        float s = 2 * std::sqrt(1 + basis.x.x - basis.y.y - basis.z.z);
        q = {s * .25f, (basis.y.x + basis.x.y) / s, (basis.z.x + basis.x.z) / s, (basis.y.z - basis.z.y) / s};
    } else if (basis.y.y > basis.z.z) {
        float s = 2 * std::sqrt(1 + basis.y.y - basis.x.x - basis.z.z);
        q = {(basis.y.x + basis.x.y) / s, s * .25f, (basis.z.y + basis.y.z) / s, (basis.z.x - basis.x.z) / s};
    } else {
        float s = 2 * std::sqrt(1 + basis.z.z - basis.x.x - basis.y.y);
        q = {(basis.z.x + basis.x.z) / s, (basis.z.y + basis.y.z) / s, s * .25f, (basis.x.y - basis.y.x) / s};
    }
    lotd_camera::Normalize(q);
    return q;
}
inline Basis Axes(Quat q) {
    return {lotd_camera::Rotate(q, {1, 0, 0}), lotd_camera::Rotate(q, {0, 1, 0}),
            lotd_camera::Rotate(q, {0, 0, 1})};
}
inline Quat Slerp(Quat a, Quat b, float t) {
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0) {
        b = {-b.x, -b.y, -b.z, -b.w};
        dot = -dot;
    }
    float x = 1 - t, y = t;
    if (dot < .9995f) {
        float angle = std::acos(std::clamp(dot, -1.f, 1.f)), sine = std::sin(angle);
        x = std::sin((1 - t) * angle) / sine;
        y = std::sin(t * angle) / sine;
    }
    Quat q{a.x * x + b.x * y, a.y * x + b.y * y, a.z * x + b.z * y, a.w * x + b.w * y};
    lotd_camera::Normalize(q);
    return q;
}
inline BonePose Blend(const BonePose &a, const BonePose &b, float t) {
    if (t <= 0)
        return a;
    if (t >= 1)
        return b;
    Basis axes = Axes(Slerp(Orientation(a.Axes()), Orientation(b.Axes()), t));
    auto length = [&](Vec x, Vec y) { return Length(x) * (1 - t) + Length(y) * t; };
    return {Add(Scale(a.origin, 1 - t), Scale(b.origin, t)), Scale(axes.x, length(a.x, b.x)),
            Scale(axes.y, length(a.y, b.y)), Scale(axes.z, length(a.z, b.z))};
}
inline float Progress(std::uint32_t now, std::uint32_t started, std::uint32_t duration) {
    float t = std::min(1.f, float(std::uint32_t(now - started)) / float(duration));
    return t * t * (3 - 2 * t);
}
} // namespace lotd_pose
