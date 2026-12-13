#pragma once
#include "stereo.h"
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

inline XrVector3f cross(XrVector3f a, XrVector3f b) {
    return {a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x};
}
inline float lengthSquared(XrVector3f a) { return a.x*a.x + a.y*a.y + a.z*a.z; }
inline XrVector3f scale(XrVector3f a, float s) { return {a.x*s, a.y*s, a.z*s}; }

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
