#pragma once
#include "lotd_camera_math.hpp"
namespace lotd_camera {
// Native simulation advances between eye renders. Both eyes must nevertheless
// use the same camera origin, body heading and controller-to-world transform.
struct PairAnchor {
    std::uint64_t pair = 0;
    Vec position{};
    Rot rotation{};
    void Reset() { *this = {}; }
    void Resolve(std::uint64_t id, Vec nativePosition, Rot nativeRotation, Vec &outPosition,
                 Rot &outRotation) {
        if (!pair || pair != id) {
            pair = id;
            position = nativePosition;
            rotation = nativeRotation;
        }
        outPosition = position;
        outRotation = rotation;
    }
};
} // namespace lotd_camera
