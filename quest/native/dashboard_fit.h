#pragma once
#include "cockpit.h"
#include "dashboard.h"

// As in Saikava's LayCockpitCards, bring the whole band forward if
// the car's dashboard is closer than the nominal radius.
namespace quest::dashboard {
using cockpit::Point;

inline Point difference(Point a, Point b) {
    return {a[0]-b[0], a[1]-b[1], a[2]-b[2]};
}
inline float dot(Point a, Point b) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}
inline Point cross(Point a, Point b) {
    return {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
}
inline Point local(const Matrix& basis, Point world) {
    Point out;
    for (int i = 0; i < 3; ++i)
        out[i] = dot(world, {basis[4*i], basis[4*i+1], basis[4*i+2]});
    return out;
}

inline Band fromWheel(const Matrix& car, Point eye, Point hub, bool arena) {
    const auto d = local(car, difference(hub, eye));
    if (!(d[2] > .1f && d[2] < 1.5f && std::abs(d[0]) < .5f && std::abs(d[1]) < 1.f))
        return {};
    return {std::atan2(d[0], d[2]), std::atan2(d[1], std::hypot(d[0], d[2])), .732f, arena};
}

struct Batch {
    uint32_t vb, ib, stride;
    uint16_t base, first, count, start, indices;
    bool strip;
};

// Work in the body mesh's coordinates. Only the first layout of a car
// needs these rays, three across and three down each instrument.
struct Probe {
    Point eye;
    std::array<Point, 9 * Panel> rays;
    float radius;

    Probe(const Band& band, const Matrix& car, const Matrix& body, Point origin) : radius(band.radius) {
        eye = local(body, difference(origin, {body[12], body[13], body[14]}));
        size_t n = 0;
        for (const auto& i : band.layout()) {
            for (float x : {i.left, (i.left+i.right)*.5f, i.right}) {
                for (float y : {i.top, (i.top+i.bottom)*.5f, i.bottom}) {
                    const float az = band.azimuth + rad*x, el = band.elevation + rad*y;
                    const Point d{std::cos(el)*std::sin(az), std::sin(el), std::cos(el)*std::cos(az)};
                    Point world;
                    for (int k = 0; k < 3; ++k)
                        world[k] = dot(d, {car[k], car[4+k], car[8+k]});
                    rays[n++] = local(body, world);
                }
            }
        }
    }

    void triangle(Point a, Point b, Point c) {
        const auto ab = difference(b,a), ac = difference(c,a), normal = cross(ab, ac);
        const auto t = difference(eye,a);
        const float distance = -dot(normal, t);
        // The triangle's plane alone rules out most of the exterior.
        if (distance*distance > (radius+.02f)*(radius+.02f)*dot(normal,normal)) return;
        const auto u = cross(t, ac), v = cross(ab, t);
        for (auto ray : rays) {
            const float det = dot(normal,ray);
            if (std::abs(det) < 1e-8f) continue;
            const float h = distance / det;
            if (!(h > .45f && h < radius + .02f)) continue;
            const float x = dot(u,ray) / det, y = dot(v,ray) / det;
            if (x >= 0 && y >= 0 && x+y <= 1) radius = h - .02f;
        }
    }

    void mesh(const Batch& b, const uint8_t* vertices, size_t bytes, const uint16_t* indices, size_t count) {
        if (b.stride < sizeof(Point) || size_t(b.start) + b.indices > count ||
            (size_t(b.base) + b.first + b.count) * b.stride > bytes) return;
        for (unsigned j = 0; j+2 < b.indices; j += b.strip ? 1 : 3) {
            const auto* ix = indices + b.start + j;
            if (ix[0] == ix[1] || ix[1] == ix[2] || ix[2] == ix[0]) continue;
            Point p[3];
            int k = 0;
            for (; k < 3; ++k) {
                if (ix[k] < b.first || ix[k] >= b.first+b.count) break;
                std::memcpy(&p[k], vertices + size_t(b.base+ix[k]) * b.stride, sizeof(Point));
            }
            if (k == 3) triangle(p[0], p[1], p[2]);
        }
    }
};
void fit(Probe& probe, const Batch* batches, size_t count);
} // namespace quest::dashboard
