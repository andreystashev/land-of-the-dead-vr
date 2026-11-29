#pragma once
#include "lotd_reflection.hpp"
#include <algorithm>
namespace lotd::canvas {
inline float Number(void *c, const wchar_t *key) {
    if (auto p = lotd_reflection::Float(c, key))
        return *p;
    if (auto p = lotd_reflection::Integer(c, key))
        return float(*p);
    return 0;
}
inline bool Size(void *c, float &width, float &height) {
    width = Number(c, L"SizeX");
    height = Number(c, L"SizeY");
    if (width <= 0 || height <= 0) {
        width = Number(c, L"ClipX");
        height = Number(c, L"ClipY");
    }
    return std::isfinite(width) && std::isfinite(height) && width > 0 && height > 0;
}
struct Region {
    float *ox, *oy, *cx, *cy;
    float x, y, w, h;
    explicit Region(void *c)
        : ox(lotd_reflection::Float(c, L"OrgX")), oy(lotd_reflection::Float(c, L"OrgY")),
          cx(lotd_reflection::Float(c, L"ClipX")), cy(lotd_reflection::Float(c, L"ClipY")), x(ox ? *ox : 0),
          y(oy ? *oy : 0), w(cx ? *cx : 0), h(cy ? *cy : 0) {
        float sw = 0, sh = 0;
        if (Size(c, sw, sh)) {
            if (ox)
                *ox = 0;
            if (oy)
                *oy = 0;
            if (cx)
                *cx = sw;
            if (cy)
                *cy = sh;
        }
    }
    ~Region() {
        if (ox)
            *ox = x;
        if (oy)
            *oy = y;
        if (cx)
            *cx = w;
        if (cy)
            *cy = h;
    }
};
inline float FontHeight(void *c) {
    using Measure = void(__cdecl *)(void *, void *, float, float, int &, int &, const wchar_t *, ...);
    static auto measure = reinterpret_cast<Measure>(GetProcAddress(
        GetModuleHandleW(L"Engine.dll"), "?WrappedStrLenf@UCanvas@@UAAXPAVUFont@@MMAAH1PBGZZ"));
    int w = 0, h = 0;
    void *font = lotd_reflection::Object(c, L"Font");
    if (measure && font)
        measure(c, font, 1, 1, w, h, L"%s", L"M");
    return float(std::max(1, h));
}
} // namespace lotd::canvas
