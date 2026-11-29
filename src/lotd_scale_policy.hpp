#pragma once
#include <algorithm>
#include <cmath>
namespace lotd::scale {
inline float WorldUnits(float capsuleHeight, float playerHeightCm, float fallback) {
    if (!std::isfinite(capsuleHeight) || capsuleHeight < 100 || capsuleHeight > 240 ||
        !std::isfinite(playerHeightCm) || playerHeightCm < 140 || playerHeightCm > 210)
        return fallback;
    return std::clamp(capsuleHeight / (playerHeightCm * .01f), 40.f, 160.f);
}
inline float MeshScale(float sourceLength, float lengthCm, float units, float fallback) {
    if (!std::isfinite(sourceLength) || sourceLength < 1 || sourceLength > 500 || !std::isfinite(lengthCm) ||
        lengthCm <= 0 || !std::isfinite(units) || units < 10)
        return fallback;
    return std::clamp(lengthCm * .01f * units / sourceLength, .1f, 2.f);
}
} // namespace lotd::scale
