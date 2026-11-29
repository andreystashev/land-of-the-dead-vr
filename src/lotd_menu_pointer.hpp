#pragma once
#include "ffvr_hands_math.hpp"
namespace lotd_menu {
// Intersect the right aim ray with the actual OpenXR menu quad in LOCAL space.
inline bool Hit(const ffvr::hands::Pose &aim, const ffvr::hands::Pose &panel, float width, float height,
                float &u, float &v) {
    using namespace ffvr::hands;
    Quat q{}, a{};
    if (width <= 0 || height <= 0 || !Normalize(panel.orientation, q) || !Normalize(aim.orientation, a) ||
        !Finite(aim.position))
        return false;
    auto start = Rotate(Conjugate(q), Sub(aim.position, panel.position));
    auto dir = Rotate(Conjugate(q), Rotate(a, {0, 0, -1}));
    if (dir.z >= -.001f)
        return false;
    float t = -start.z / dir.z;
    if (t < 0 || t > 10)
        return false;
    auto p = Add(start, Scale(dir, t));
    u = .5f + p.x / width;
    v = .5f - p.y / height;
    return std::isfinite(u) && std::isfinite(v) && u >= 0 && u <= 1 && v >= 0 && v <= 1;
}
} // namespace lotd_menu
