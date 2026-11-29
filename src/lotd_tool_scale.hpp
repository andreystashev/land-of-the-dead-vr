#pragma once
#include "lotd_rig_math.hpp"
namespace lotd::tool_scale {
// Scale only the tool around its authored grip point. The grip stays fixed;
// arm and finger geometry are never resized.
inline lotd_camera::Vec PivotDelta(lotd_rig_math::Basis axes, lotd_camera::Vec rootFromGrip, float ratio) {
    using namespace lotd_rig_math;
    Basis rotation{Unit(axes.x), Unit(axes.y), Unit(axes.z)};
    return Apply(rotation, Scale(rootFromGrip, ratio - 1));
}
} // namespace lotd::tool_scale
