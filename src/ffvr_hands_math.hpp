#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// Portable OpenXR LOCAL-space geometry. These are controller-driven proxies,
// not the original game's skeleton, skin or weapon/muzzle transforms.
namespace ffvr::hands {
struct Vec3 {
    float x = 0, y = 0, z = 0;
};
struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
struct Pose {
    Vec3 position{};
    Quat orientation{};
};
struct Eye {
    Pose pose{};
    float angleLeft = -.8f, angleRight = .8f, angleUp = .8f, angleDown = -.8f;
};
struct Controller {
    Pose grip{}, aim{};
    bool gripValid = false, aimValid = false;
    float trigger = 0, squeeze = 0;
    std::uint32_t sampleTick = 0;
};
struct Vertex {
    float x = 0, y = 0, z = 0, w = 1, r = 1, g = 1, b = 1, a = 1;
};
struct Color {
    float r = 1, g = 1, b = 1, a = 1;
};
inline Vec3 Add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 Scale(Vec3 a, float n) { return {a.x * n, a.y * n, a.z * n}; }
inline Vec3 Sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline bool Finite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
inline bool Normalize(Quat raw, Quat &result) {
    const float n = raw.x * raw.x + raw.y * raw.y + raw.z * raw.z + raw.w * raw.w;
    if (!std::isfinite(n) || n < .25f || n > 4.f)
        return false;
    const float scale = 1.f / std::sqrt(n);
    result = {raw.x * scale, raw.y * scale, raw.z * scale, raw.w * scale};
    return true;
}
inline Quat Conjugate(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Vec3 Rotate(Quat q, Vec3 p) {
    const auto t = Scale(Cross({q.x, q.y, q.z}, p), 2.f);
    return Add(p, Add(Scale(t, q.w), Cross({q.x, q.y, q.z}, t)));
}
inline Quat AxisX(float angle) { return {std::sin(angle * .5f), 0, 0, std::cos(angle * .5f)}; }
inline Quat Multiply(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline bool ValidPose(const Pose &p) {
    Quat normalized;
    return Finite(p.position) && Dot(p.position, p.position) < 1000000.f &&
           Normalize(p.orientation, normalized);
}
inline bool ValidEye(const Eye &eye) {
    return ValidPose(eye.pose) && std::isfinite(eye.angleLeft) && std::isfinite(eye.angleRight) &&
           std::isfinite(eye.angleUp) && std::isfinite(eye.angleDown) && eye.angleLeft > -1.55f &&
           eye.angleRight < 1.55f && eye.angleDown > -1.55f && eye.angleUp < 1.55f &&
           eye.angleRight - eye.angleLeft > .05f && eye.angleUp - eye.angleDown > .05f;
}
// Row-vector-independent projection into D3D homogeneous clip coordinates:
// OpenXR is right handed, forward -Z; D3D depth is [0,w]. GPU clipping handles
// triangles intersecting the near plane rather than clamping their vertices.
inline bool Project(Vec3 world, const Eye &eye, Color color, Vertex &vertex) {
    if (!Finite(world) || !ValidEye(eye))
        return false;
    Quat q;
    Normalize(eye.pose.orientation, q);
    const auto v = Rotate(Conjugate(q), Sub(world, eye.pose.position));
    const float l = std::tan(eye.angleLeft), r = std::tan(eye.angleRight), u = std::tan(eye.angleUp),
                d = std::tan(eye.angleDown);
    constexpr float nearZ = .025f, farZ = 20.f;
    vertex = {2.f * v.x / (r - l) + (r + l) * v.z / (r - l),
              2.f * v.y / (u - d) + (u + d) * v.z / (u - d),
              farZ * v.z / (nearZ - farZ) + farZ * nearZ / (nearZ - farZ),
              -v.z,
              color.r,
              color.g,
              color.b,
              color.a};
    return std::isfinite(vertex.x) && std::isfinite(vertex.y) && std::isfinite(vertex.z) &&
           std::isfinite(vertex.w);
}
inline bool Fresh(const Controller &hand, std::uint32_t now) { return now - hand.sampleTick <= 150; }
inline bool InReach(const Pose &pose, const Eye &eye) {
    const auto distance = Sub(pose.position, eye.pose.position);
    return Dot(distance, distance) <= 16.f;
}
inline float Analog(float value) { return std::isfinite(value) ? std::clamp(value, 0.f, 1.f) : 0.f; }

inline void Box(std::vector<Vertex> &mesh, const Eye &eye, const Pose &parent, Vec3 center, Vec3 half,
                Quat local, Color color) {
    static constexpr unsigned indices[] = {0, 2, 1, 1, 2, 3, 4, 5, 6, 5, 7, 6, 0, 1, 4, 1, 5, 4,
                                           2, 6, 3, 3, 6, 7, 0, 4, 2, 2, 4, 6, 1, 3, 5, 3, 7, 5};
    Quat orientation;
    if (!Normalize(parent.orientation, orientation))
        return;
    Vertex corners[8]{};
    for (unsigned i = 0; i < 8; ++i) {
        const Vec3 corner{(i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z};
        const auto world = Add(parent.position, Rotate(orientation, Add(center, Rotate(local, corner))));
        if (!Project(world, eye, color, corners[i]))
            return;
    }
    static constexpr Vec3 normals[] = {{0, 0, -1}, {0, 0, 1}, {0, -1, 0}, {0, 1, 0}, {-1, 0, 0}, {1, 0, 0}};
    const Vec3 light{.30304576f, .80812204f, .50507627f};
    for (unsigned face = 0; face < 6; ++face) {
        const auto normal = Rotate(orientation, Rotate(local, normals[face]));
        const float shade = .45f + .55f * std::max(0.f, Dot(normal, light));
        for (unsigned corner = 0; corner < 6; ++corner) {
            auto vertex = corners[indices[face * 6 + corner]];
            vertex.r *= shade;
            vertex.g *= shade;
            vertex.b *= shade;
            mesh.push_back(vertex);
        }
    }
}
inline void Glove(std::vector<Vertex> &mesh, const Eye &eye, const Controller &hand, unsigned side) {
    const Color cloth = side ? Color{.78f, .27f, .08f, 1} : Color{.10f, .42f, .67f, 1};
    const Color fingers = side ? Color{.98f, .53f, .18f, 1} : Color{.22f, .69f, .92f, 1};
    const Color rubber{.045f, .055f, .07f, 1};
    Box(mesh, eye, hand.grip, {0, -.018f, .043f}, {.030f, .020f, .025f}, {}, rubber);
    Box(mesh, eye, hand.grip, {0, 0, -.008f}, {.039f, .018f, .037f}, {}, cloth);
    Box(mesh, eye, hand.grip, {0, -.038f, .014f}, {.019f, .033f, .020f}, {}, rubber);
    Box(mesh, eye, hand.grip, {0, .020f, -.010f}, {.032f, .003f, .027f}, {}, fingers);
    const float squeeze = Analog(hand.squeeze), trigger = Analog(hand.trigger);
    for (unsigned finger = 0; finger < 4; ++finger) {
        const float order = side ? float(finger) : float(3 - finger);
        Vec3 start{-.027f + order * .018f, 0, -.043f};
        const float bend = .14f + (finger == 0 ? trigger : squeeze) * .72f;
        for (unsigned segment = 0; segment < 3; ++segment) {
            const float length = (segment == 0   ? .024f
                                  : segment == 1 ? .020f
                                                 : .016f) *
                                 (finger == 3 ? .83f : 1.f);
            const Quat rotation = AxisX(-bend * float(segment + 1));
            const auto center = Add(start, Rotate(rotation, {0, 0, -length * .5f}));
            Box(mesh, eye, hand.grip, center, {.0075f, .008f, length * .5f}, rotation,
                segment == 2 ? cloth : fingers);
            start = Add(start, Rotate(rotation, {0, 0, -length}));
        }
    }
    const float thumbSide = side ? -1.f : 1.f;
    Vec3 start{thumbSide * .043f, -.003f, .006f};
    const float angle = thumbSide * .65f;
    const Quat yaw{0, std::sin(angle * .5f), 0, std::cos(angle * .5f)};
    for (unsigned segment = 0; segment < 2; ++segment) {
        const auto rotation = Multiply(yaw, AxisX(-.25f - squeeze * .7f * float(segment + 1)));
        const float length = .025f;
        Box(mesh, eye, hand.grip, Add(start, Rotate(rotation, {0, 0, -length * .5f})),
            {.010f, .009f, length * .5f}, rotation, fingers);
        start = Add(start, Rotate(rotation, {0, 0, -length}));
    }
}
inline std::vector<Vertex> BuildMesh(const Eye &eye, const std::array<Controller, 2> &hands,
                                     std::uint32_t now, bool focused) {
    std::vector<Vertex> mesh;
    if (!focused || !ValidEye(eye))
        return mesh;
    mesh.reserve(1500);
    const auto &hand = hands[1];
    if (Fresh(hand, now) && hand.gripValid && hand.aimValid && ValidPose(hand.grip) && ValidPose(hand.aim) &&
        InReach(hand.grip, eye)) {
        Pose pointer = hand.aim;
        pointer.position = hand.grip.position;
        const Color color{1.f, .17f, .08f, .95f};
        Box(mesh, eye, pointer, {0, 0, -3.f}, {.022f, .0025f, .001f}, {}, color);
        Box(mesh, eye, pointer, {0, 0, -3.f}, {.0025f, .022f, .001f}, {}, color);
    }
    return mesh;
}
} // namespace ffvr::hands
