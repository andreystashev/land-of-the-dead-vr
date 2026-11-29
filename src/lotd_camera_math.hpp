#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>
namespace lotd_camera {
constexpr float pi = 3.14159265358979323846f;
struct Vec {
    float x, y, z;
};
struct Rot {
    std::int32_t pitch, yaw, roll;
};
struct Quat {
    float x, y, z, w;
};
inline Quat Mul(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat Inverse(Quat a) { return {-a.x, -a.y, -a.z, a.w}; }
inline bool Normalize(Quat &a) {
    const float n = a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w;
    if (!std::isfinite(n) || n < .25f || n > 4.f)
        return false;
    const float s = 1.f / std::sqrt(n);
    a = {a.x * s, a.y * s, a.z * s, a.w * s};
    return true;
}
inline Vec Rotate(Quat q, Vec v) {
    const auto a = Mul(Mul(q, {v.x, v.y, v.z, 0}), Inverse(q));
    return {a.x, a.y, a.z};
}
// OpenXR LOCAL has gravity-aligned +Y. Recenter changes heading only; a
// pitched/rolled headset must never redefine the room's vertical axis.
inline bool HeadingReference(Quat head, Quat &reference) {
    if (!Normalize(head))
        return false;
    const Vec forward = Rotate(head, {0, 0, -1}), right = Rotate(head, {1, 0, 0});
    float yaw = 0;
    if (std::hypot(forward.x, forward.z) > .05f)
        yaw = std::atan2(forward.x, -forward.z);
    else if (std::hypot(right.x, right.z) > .05f)
        yaw = std::atan2(right.z, right.x);
    else
        return false;
    reference = {0, -std::sin(yaw * .5f), 0, std::cos(yaw * .5f)};
    return true;
}
inline float ViewYaw(Vec forward, Vec right) {
    return std::hypot(forward.x, forward.z) < .001f ? std::atan2(right.z, right.x)
                                                    : std::atan2(forward.x, -forward.z);
}
inline bool RelativeViewYaw(Quat reference, Quat view, float &yaw) {
    if (!Normalize(reference) || !Normalize(view))
        return false;
    const auto relative = Mul(Inverse(reference), view);
    yaw = ViewYaw(Rotate(relative, {0, 0, -1}), Rotate(relative, {1, 0, 0}));
    return std::isfinite(yaw);
}
inline float Radians(std::int32_t value) { return float(value) * 2.f * pi / 65536.f; }
inline std::int32_t Units(float radians) {
    return static_cast<std::int32_t>(std::lround(radians * 65536.f / (2.f * pi)));
}
inline bool RetuneNearPlane(float scale, float offset, float nearDistance, float &outScale,
                            float &outOffset) {
    if (!std::isfinite(scale) || !std::isfinite(offset) || !std::isfinite(nearDistance) ||
        nearDistance <= 0 || scale < 1 || offset >= 0)
        return false;
    if (std::fabs(scale - 1) < .000001f) {
        outScale = 1;
        outOffset = -nearDistance;
        return true;
    }
    float farDistance = -offset / (scale - 1);
    if (!std::isfinite(farDistance) || farDistance <= nearDistance + 1)
        return false;
    outScale = farDistance / (farDistance - nearDistance);
    outOffset = -nearDistance * outScale;
    return true;
}
inline bool Transform(const Vec &basePosition, const Rot &baseRotation, Quat reference, Vec origin,
                      Quat eyeOrientation, Vec eyePosition, float bodyTurn, float units, Vec &outPosition,
                      Rot &outRotation) {
    if (!Normalize(reference) || !Normalize(eyeOrientation) || !std::isfinite(bodyTurn) ||
        !std::isfinite(units) || units < 10 || units > 200)
        return false;
    for (float n : {basePosition.x, basePosition.y, basePosition.z, origin.x, origin.y, origin.z,
                    eyePosition.x, eyePosition.y, eyePosition.z})
        if (!std::isfinite(n))
            return false;
    const Quat relative = Mul(Inverse(reference), eyeOrientation);
    const Vec forward = Rotate(relative, {0, 0, -1}), right = Rotate(relative, {1, 0, 0});
    const float horizontal = std::hypot(forward.x, forward.z);
    if (!std::isfinite(horizontal))
        return false;
    const float headYaw = ViewYaw(forward, right), headPitch = std::atan2(forward.y, horizontal);
    const float headRoll =
        horizontal < .001f
            ? 0.f
            : std::atan2(right.y, right.x * (-forward.z) / horizontal + right.z * forward.x / horizontal);
    const Vec delta = Rotate(Inverse(reference),
                             {eyePosition.x - origin.x, eyePosition.y - origin.y, eyePosition.z - origin.z});
    if (std::fabs(delta.x) > 2 || std::fabs(delta.y) > 2 || std::fabs(delta.z) > 2)
        return false;
    const float y = Radians(baseRotation.yaw) + bodyTurn, p = Radians(baseRotation.pitch);
    const float cy = std::cos(y), sy = std::sin(y), cp = std::cos(p), sp = std::sin(p);
    const Vec fwd{cp * cy, cp * sy, sp}, side{-sy, cy, 0}, up{-sp * cy, -sp * sy, cp};
    outPosition = {basePosition.x + units * (side.x * delta.x + up.x * delta.y - fwd.x * delta.z),
                   basePosition.y + units * (side.y * delta.x + up.y * delta.y - fwd.y * delta.z),
                   basePosition.z + units * (side.z * delta.x + up.z * delta.y - fwd.z * delta.z)};
    const auto add = [](std::int32_t base, std::int32_t deltaUnits) {
        return static_cast<std::int32_t>(static_cast<std::uint32_t>(base) +
                                         static_cast<std::uint32_t>(deltaUnits));
    };
    outRotation = {add(baseRotation.pitch, Units(headPitch)),
                   add(baseRotation.yaw, Units(headYaw + bodyTurn)),
                   add(baseRotation.roll, Units(-headRoll))};
    return true;
}
} // namespace lotd_camera
