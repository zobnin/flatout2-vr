#pragma once
#include "visibility.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace quest {
namespace particles {
// FlatOut's animated sprite batch (59ED70) emits four world-space vertices
// per record. Keep the engine's atlas coordinates, colours and ordering.
struct Sprite {
    XrVector3f position;
    float age;
    XrVector3f velocity;
    float unused[4];
    float size;
    uint32_t tile, colour;
    uint16_t growth, angle, spin, fade;
};
struct Vertex {
    XrVector3f position;
    uint32_t colour;
    float u, v;
};
struct Quad { Vertex v[4]; };
static_assert(sizeof(Sprite) == 64 && sizeof(Vertex) == 24 && sizeof(Quad) == 96);

// Both tree batches use the same vertex layout. The game gives every
// upright quad the same horizontal axis, derived from the view direction.
// Recover its signed half-width, then face each centre toward the game
// camera before head tracking. A single fixed axis would vanish side-on.
inline void orientTrees(XrVector3f origin, XrVector3f batchRight, void* vertices, unsigned count) {
    auto* dst = static_cast<unsigned char*>(vertices);
    for (unsigned i = 0; i < count; ++i, dst += sizeof(Quad)) {
        Quad quad;
        std::memcpy(&quad, dst, sizeof quad);
        auto& left = quad.v[0].position;
        auto& right = quad.v[1].position;
        const float x = .5f * (left.x + right.x);
        const float z = .5f * (left.z + right.z);
        const float half = .5f * ((right.x - left.x) * batchRight.x +
                                  (right.z - left.z) * batchRight.z);
        const float dx = x - origin.x, dz = z - origin.z;
        const float distance2 = dx*dx + dz*dz;
        if (!std::isfinite(distance2) || !std::isfinite(half)) continue;
        // Directly overhead there is no preferred azimuth. Use world X.
        float offsetX = half, offsetZ = 0;
        if (distance2 > 1e-6f) {
            const float scale = half / std::sqrt(distance2);
            offsetX = dz * scale;
            offsetZ = -dx * scale;
        }
        left.x = quad.v[3].position.x = x - offsetX;
        left.z = quad.v[3].position.z = z - offsetZ;
        right.x = quad.v[2].position.x = x + offsetX;
        right.z = quad.v[2].position.z = z + offsetZ;
        std::memcpy(dst, &quad, sizeof quad);
    }
}

inline XrVector3f cross(XrVector3f a, XrVector3f b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
inline float lengthSquared(XrVector3f a) { return a.x*a.x + a.y*a.y + a.z*a.z; }
inline XrVector3f scale(XrVector3f a, float s) { return {a.x*s, a.y*s, a.z*s}; }

// 597A40 has already computed the unit ray from the game camera to
// the light. Use world up so rolling the headset cannot spin the halo.
using FlareAxes = std::array<float, 12>;
inline bool flareAxes(XrVector3f forward, FlareAxes& axes) {
    if (!(std::abs(lengthSquared(forward) - 1.f) < .001f)) return false;
    XrVector3f right = cross({0, 1, 0}, forward);
    if (lengthSquared(right) < 1e-6f)
        right = cross({0, 0, 1}, forward);
    right = scale(right, 1.f / std::sqrt(lengthSquared(right)));
    const XrVector3f up = cross(forward, right);
    axes = {right.x, right.y, right.z, 0,
            up.x, up.y, up.z, 0,
            forward.x, forward.y, forward.z, 0};
    return true;
}

// The moon and sun are 2D quads drawn just after the sky dome. Give the
// quad its own square frustum centred on the light, with GlowSize as the
// full angle. The sky shader then projects its four rays into each eye.
inline bool skyDiscView(SceneView& disc, const Matrix& seat, XrVector3f direction, float diameter) {
    const float distance2 = lengthSquared(direction);
    if (!(distance2 > 0 && std::isfinite(distance2) && diameter > 0 && diameter < 3.14159265f))
        return false;
    FlareAxes axes;
    if (!flareAxes(scale(direction, 1.f / std::sqrt(distance2)), axes)) return false;
    // Express the world axes in the untracked seat basis, reflecting Z
    // on both sides to convert from FlatOut's +Z to OpenXR's -Z.
    for (int col = 0; col < 3; ++col) {
        const auto* axis = axes.data() + 4*col;
        for (int row = 0; row < 3; ++row) {
            const auto* base = seat.data() + 4*row;
            const float dot = axis[0]*base[0] + axis[1]*base[1] + axis[2]*base[2];
            disc.rotation[4*col+row] = (col == 2) != (row == 2) ? -dot : dot;
        }
    }
    disc.tanX = disc.tanY = std::tan(.5f * diameter);
    return true;
}

// A screen-parallel quad can cross the eye plane as the player turns.
// Face each sprite toward the tracked head instead. Both eyes see the
// same square and the same animation, even at the sides of the headset.
inline unsigned faceViewer(const Matrix& seat, XrVector3f head, const void* records, void* vertices,
                           unsigned count, float fraction, const void* rotations) {
    const auto axis = [&](int j) {
        return seat[12+j] + seat[j]*head.x + seat[4+j]*head.y - seat[8+j]*head.z;
    };
    const XrVector3f viewer{axis(0), axis(1), axis(2)};
    const XrVector3f up{seat[4], seat[5], seat[6]};
    unsigned limited = 0;
    for (unsigned i = 0; i < count; ++i) {
        Sprite s;
        std::memcpy(&s, static_cast<const unsigned char*>(records) + i*sizeof s, sizeof s);
        auto* dst = static_cast<unsigned char*>(vertices) + i*sizeof(Quad);
        const XrVector3f centre{s.position.x - fraction*s.velocity.x,
                                s.position.y - fraction*s.velocity.y,
                                s.position.z - fraction*s.velocity.z};
        const XrVector3f ray{centre.x - viewer.x, centre.y - viewer.y, centre.z - viewer.z};
        const float distance = std::sqrt(lengthSquared(ray));
        const float size = s.size - fraction * (s.growth / 4096.f);
        if (!(distance > nearPlane && std::isfinite(distance) && size > 0.f && std::isfinite(size))) {
            std::memset(dst, 0, sizeof(Quad));
            ++limited;
            continue;
        }
        const XrVector3f forward = scale(ray, 1.f/distance);
        XrVector3f right = cross(up, forward);
        float rightLength2 = lengthSquared(right);
        if (rightLength2 < 1e-6f) {
            right = cross({seat[8], seat[9], seat[10]}, forward);
            rightLength2 = lengthSquared(right);
        }
        if (!(rightLength2 >= 1e-6f && std::isfinite(rightLength2))) {
            std::memset(dst, 0, sizeof(Quad));
            ++limited;
            continue;
        }
        right = scale(right, 1.f/std::sqrt(rightLength2));
        const XrVector3f vertical = cross(forward, right);
        // Bound the angular size as the driver flies through an emitter.
        const float radius = std::min(size, .5f * (distance - nearPlane));
        limited += radius < size;
        const unsigned angle = (s.angle - int(std::nearbyint(fraction*s.spin))) & 1023;
        float cs[2]; // the engine's 1024-entry cosine/sine table
        std::memcpy(cs, static_cast<const unsigned char*>(rotations) + angle*sizeof cs, sizeof cs);
        const float a = radius*(cs[0] + cs[1]), b = radius*(cs[0] - cs[1]);
        const auto corner = [&](unsigned index, float x, float y) {
            XrVector3f p{centre.x + right.x*x + vertical.x*y,
                         centre.y + right.y*x + vertical.y*y,
                         centre.z + right.z*x + vertical.z*y};
            std::memcpy(dst + index*sizeof(Vertex), &p, sizeof p);
        };
        corner(0, -a, b);
        corner(1, b, a);
        corner(2, a, -b);
        corner(3, -b, -a);
    }
    return limited;
}
} // namespace particles
} // namespace quest
