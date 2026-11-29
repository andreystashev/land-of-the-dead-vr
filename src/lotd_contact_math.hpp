#pragma once
#include "lotd_rig_math.hpp"
namespace lotd_contact {
using namespace lotd_rig_math;
inline bool FixedDepth(Vec start, Vec direction, Vec head, Vec forward, float depth, Vec &point) {
    float denominator = Dot(direction, forward);
    if (!Finite(start) || !Finite(direction) || denominator < .05f || depth <= 0)
        return false;
    float distance = (depth - Dot(Sub(start, head), forward)) / denominator;
    if (!std::isfinite(distance) || distance <= 0 || distance > depth * 20)
        return false;
    point = Add(start, Scale(direction, distance));
    return Finite(point);
}
} // namespace lotd_contact
