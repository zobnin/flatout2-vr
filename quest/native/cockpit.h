#pragma once
#include "stereo.h"
#include <algorithm>
#include <cstdint>

// Adapted from Saikava/flatout2-vr (Ivan Filatov, MIT). See THIRD_PARTY_NOTICES.md.
namespace quest::cockpit {
using Point = std::array<float, 3>;

inline Point transform(const Matrix& m, const Point& p) {
    Point out;
    for (int i = 0; i < 3; ++i)
        out[i] = m[12+i] + p[0]*m[i] + p[1]*m[4+i] + p[2]*m[8+i];
    return out;
}

// FlatOut stores both collision boxes relative to the car's physics origin.
struct Bounds {
    Point centre, half;
};

// Map the game's tracked view (+Z forward) to a unit box around the car or cabin.
// Work before the eye transform so both eyes cut the same surface, even
// when the player leans or the game camera looks back.
inline Matrix clipTransform(const Matrix& car, const Matrix& camera,
                            const Bounds& bottom, const Bounds& top, CarClip clip) {
    if (clip == CarClip::Off) return {};
    // The upper collision box starts at the window sills. Extend it to
    // the floor and allow for the doors and the slope of the windscreens.
    // Limit the footprint to the body, including on cars with a short rear.
    constexpr Point margin{.17f, .12f, .40f};
    Matrix result{};
    for (int i = 0; i < 3; ++i) {
        if (!(top.half[i] > 0 && top.half[i] < 10 && bottom.half[i] > 0 && bottom.half[i] < 10))
            return {};
        float lo = bottom.centre[i] - bottom.half[i];
        float hi = top.centre[i] + top.half[i] + margin[i];
        if (i != 1 && clip == CarClip::Body) {
            // Keep grass out across the full footprint up to roof height.
            // Stock hoods and trunks can overhang the collision box by 17 and 22 cm.
            if (i == 2) lo -= .22f;
            hi = bottom.centre[i] + bottom.half[i] + (i == 2 ? .18f : 0.f);
        } else if (i != 1) {
            lo = std::max(lo, top.centre[i] - top.half[i] - margin[i]);
            hi = std::min(hi, bottom.centre[i] + bottom.half[i]);
        }
        if (!(hi > lo)) return {};
        const float scale = 2.f / (hi - lo);
        // Inverse rigid car transform times the camera-to-world basis.
        for (int j = 0; j < 3; ++j) {
            const float axis = car[4*i+j] * scale;
            for (int k = 0; k < 3; ++k)
                result[4*k+i] += axis * camera[4*k+j];
            result[12+i] += axis * (camera[12+j] - car[12+j]);
        }
        result[12+i] -= .5f * (hi + lo) * scale;
        if (!std::isfinite(result[12+i])) return {};
    }
    result[15] = 1;
    return result;
}

// Cache only the offset in car space. The driver's animation moves the
// head slightly during turns, but only the headset should move the eyes.
struct Seat {
    Point offset{0, .60f, -.01f};
    bool calibrated{};

    void calibrate(const Matrix& car, Point seat, const Matrix& head, Point centre) {
        if (calibrated) return;
        centre[1] -= .03f;
        centre[2] += .115f;
        auto p = transform(head, centre);
        for (int i = 0; i < 3; ++i) p[i] -= car[12+i];
        Point local;
        for (int i = 0; i < 3; ++i)
            local[i] = p[0]*car[4*i] + p[1]*car[4*i+1] + p[2]*car[4*i+2] - seat[i];
        // The first camera update can precede the first driving pose.
        if (std::abs(local[0]) < .3f && local[1] > .3f && local[1] < 1.f && std::abs(local[2]) < .4f) {
            offset = local;
            calibrated = true;
        }
    }

    XrVector3f eye(const Matrix& car, Point seat) const {
        for (int i = 0; i < 3; ++i) seat[i] += offset[i];
        const auto p = transform(car, seat);
        return {p[0], p[1], p[2]};
    }
};

// Both stock driver skeletons use bone 6 for the head, followed by
// left upper/lower arm and right upper/lower arm (zero-based).
constexpr unsigned headBone = 6, boneCount = 11;
using Arms = std::array<Matrix, 4>;

struct Sample {
    float time{}, weight{};
};

// 57ADA0 floors t * (duration - 1), then divides by the frame interval.
// Sample inside the adjacent frame, never wrapping at full steering lock.
inline Sample adjacent(float t, uint32_t duration, uint32_t interval, uint32_t frames) {
    if (!(t >= 0 && t < 1) || duration <= 1 || !interval || frames < 2) return {};
    const double span = duration - 1;
    const double frame = t * span / interval;
    const double next = std::floor(frame) + 1;
    const float weight = float(frame - std::floor(frame));
    if (weight <= 0 || next >= frames || next * interval > span) return {};
    return {float(std::min(1., (next + .5) * interval / span)), weight};
}

// Blend the two poses at the current steering input, with no time lag.
// Preserve bone scale as the basis vectors rotate between animation keys.
inline void blend(Matrix& a, const Matrix& b, float weight) {
    const auto length = [](const float* v) {
        return std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
    };
    for (int i = 0; i < 12; i += 4) {
        const float scale = (1-weight)*length(&a[i]) + weight*length(&b[i]);
        for (int j = i; j < i+3; ++j) a[j] += weight * (b[j] - a[j]);
        const float n = length(&a[i]);
        if (n > 1e-6f)
            for (int j = i; j < i+3; ++j) a[j] *= scale/n;
    }
    for (int i = 12; i < 15; ++i) a[i] += weight * (b[i] - a[i]);
}

// The game hides the whole driver. For the interior draw only, tuck the
// head into the neck so leaning forward and looking back can't reveal a face.
inline void hideHead(Matrix& head, Point centre) {
    centre[1] -= .12f;
    const auto neck = transform(head, centre);
    for (int i = 0; i < 3; ++i) {
        head[i] *= .01f;
        head[4+i] *= .01f;
        head[8+i] *= .01f;
        head[12+i] = neck[i] + .01f * (head[12+i] - neck[i]);
    }
}
} // namespace quest::cockpit
