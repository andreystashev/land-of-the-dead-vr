#pragma once
#include "lotd_camera_math.hpp"
namespace lotd_weapon_math {
inline bool IsRecentLocal(const void *current, const void *candidate, std::uint32_t now, std::uint32_t seen) {
    return current && current == candidate && seen && std::uint32_t(now - seen) <= 250;
}
inline bool ShotRotation(const lotd_camera::Vec &hand, const lotd_camera::Rot &direction,
                         const lotd_camera::Vec &eye, float units, lotd_camera::Rot &result) {
    using namespace lotd_camera;
    if (!std::isfinite(units) || units < 10.f || units > 200.f)
        return false;
    const float y = Radians(direction.yaw), p = Radians(direction.pitch), d = units * 20.f, cp = std::cos(p);
    Vec v{hand.x + std::cos(y) * cp * d - eye.x, hand.y + std::sin(y) * cp * d - eye.y,
          hand.z + std::sin(p) * d - eye.z};
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) || std::hypot(v.x, v.y) < .001f)
        return false;
    result = {Units(std::atan2(v.z, std::hypot(v.x, v.y))), Units(std::atan2(v.y, v.x)), 0};
    return true;
}
} // namespace lotd_weapon_math
