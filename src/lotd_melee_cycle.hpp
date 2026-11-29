#pragma once
#include "lotd_rig_math.hpp"
#include <cstdint>
namespace lotd_melee {
struct NativeCycle {
    bool active = false, recovering = false, strong = false;
    std::uint32_t started = 0, ended = 0;
    std::uint64_t generation = 0;
    bool Begin(std::uint32_t now, bool alternate) {
        if (active && strong == alternate && std::uint32_t(now - started) < 100)
            return false;
        active = true;
        recovering = false;
        strong = alternate;
        started = now;
        ++generation;
        return true;
    }
    bool Finish(std::uint32_t now, std::uint64_t expected) {
        if (!active || expected != generation)
            return false;
        active = false;
        recovering = true;
        ended = now;
        return true;
    }
    float Weight(std::uint32_t now) {
        if (active && std::uint32_t(now - started) >= 3500)
            Finish(now, generation);
        if (active)
            return 0;
        if (!recovering)
            return 1;
        float t = std::min(1.f, float(std::uint32_t(now - ended)) / 180.f);
        if (t >= 1)
            recovering = false;
        return t * t * (3 - 2 * t);
    }
};
inline lotd_camera::Rot BlendRotation(lotd_camera::Rot a, lotd_camera::Rot b, float t) {
    auto blend = [&](std::int32_t x, std::int32_t y) {
        auto delta = static_cast<std::int16_t>(static_cast<std::uint16_t>(y - x));
        return x + static_cast<std::int32_t>(float(delta) * t);
    };
    return {blend(a.pitch, b.pitch), blend(a.yaw, b.yaw), blend(a.roll, b.roll)};
}
} // namespace lotd_melee
