#pragma once
#include <cmath>
#include <cstdint>
namespace lotd::wheel {
constexpr std::uint32_t tag = 0x4c000000u;
constexpr unsigned sectors = 8, capacity = 32;
inline std::uint32_t Encode(bool open, int selected, unsigned page, bool toggle = false) {
    return tag | 1u | (open ? 2u : 0u) |
           ((selected >= 0 && selected < int(sectors) ? unsigned(selected) + 1 : 0u) << 2) |
           ((page & 31u) << 8) | (toggle ? 1u << 16 : 0u);
}
inline bool Valid(std::uint32_t word) { return (word & 0xff000001u) == (tag | 1u); }
inline bool Open(std::uint32_t word) { return Valid(word) && (word & 2u); }
inline int Selected(std::uint32_t word) {
    int n = int((word >> 2) & 15u) - 1;
    return n >= 0 && n < int(sectors) ? n : -1;
}
inline unsigned Page(std::uint32_t word) { return (word >> 8) & 31u; }
inline bool Toggle(std::uint32_t word) { return (word & (1u << 16)) != 0; }
inline int Select(float x, float y, int previous = -1) {
    if (!std::isfinite(x) || !std::isfinite(y))
        return -1;
    const float magnitude = std::hypot(x, y);
    if (magnitude < .3f)
        return -1;
    if (magnitude < .45f)
        return previous;
    constexpr float pi = 3.141592654f, step = 2 * pi / sectors;
    float angle = std::atan2(x, y);
    if (angle < 0)
        angle += 2 * pi;
    if (previous >= 0 && previous < int(sectors)) {
        float delta = std::remainder(angle - previous * step, 2 * pi);
        if (std::fabs(delta) < step * .60f)
            return previous;
    }
    return int(std::floor(angle / step + .5f)) % sectors;
}
} // namespace lotd::wheel
