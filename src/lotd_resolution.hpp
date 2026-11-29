#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace lotd::resolution {
enum class Mode { Original, Bilinear, FSR1 };
struct Size {
    unsigned width = 0, height = 0;
};
struct Limits {
    Size recommended{}, maximum{};
};
struct Settings {
    Mode mode = Mode::FSR1;
    unsigned percent = 100;
    Size overrideSize{};
};
inline Size Fit(Size size, Size maximum) {
    if (!size.width || !size.height || !maximum.width || !maximum.height)
        return {};
    const double ratio =
        std::min({1.0, double(maximum.width) / size.width, double(maximum.height) / size.height});
    return {std::max(1u, unsigned(std::floor(size.width * ratio))),
            std::max(1u, unsigned(std::floor(size.height * ratio)))};
}
inline Size Output(const Settings &settings, Limits runtime, Size source) {
    if (settings.mode == Mode::Original)
        return Fit(source, runtime.maximum);
    const double scale = std::clamp(settings.percent, 50u, 150u) * .01;
    Size desired{std::max(1u, unsigned(runtime.recommended.width * scale)),
                 std::max(1u, unsigned(runtime.recommended.height * scale))};
    if (settings.overrideSize.width)
        desired.width = settings.overrideSize.width;
    if (settings.overrideSize.height)
        desired.height = settings.overrideSize.height;
    return Fit(desired, runtime.maximum);
}
inline Size Allocation(const Settings &settings, Limits runtime, Size captureMaximum) {
    return Output(settings, runtime, captureMaximum);
}
} // namespace lotd::resolution
