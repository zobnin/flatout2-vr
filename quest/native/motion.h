#pragma once
#include "stereo.h"
#include <algorithm>
#include <optional>

namespace quest::motion {
// The game advances in 10 ms steps. Keep a cursor between the last two
// distinct simulation samples, advancing it on the OpenXR display clock.
struct Frame {
    uint32_t steps{}, span{};
    float back{}; // Fraction from the newest sample toward the older one.
};

class Clock {
    XrTime time{};
    uint32_t ticks{}, span{}, settling{};
    double lag{};

public:
    Frame advance(XrTime displayTime, uint32_t physicsTicks) {
        const auto steps = physicsTicks - ticks;
        const auto elapsed = displayTime - time;
        // A repeated image, a duplicated prediction during recovery or a
        // long simulation step breaks the relationship between the two
        // clocks. Keep the entire scene on game time until cadence settles.
        const bool reset = !time || elapsed < 7500000 || elapsed > 15500000 || steps > 2;
        if (time && reset) settling = 8;
        time = displayTime;
        ticks = physicsTicks;
        if (reset) {
            span = 0;
            lag = 0;
            return {};
        }
        // A fresh image at 120 Hz can still be on the same tick.
        if (steps) span = steps;
        const double dt = elapsed / 10000000.;
        lag += steps - dt;
        // Slowly centre the cursor about half a tick behind, with 1 ms
        // extra for scheduling jitter. Never predict past a collision.
        lag += (.6 - lag) * (dt / 80.);
        lag = std::clamp(lag, 0., std::min(1.5, double(span)));
        if (settling) {
            --settling;
            return {steps, span, 0};
        }
        return {steps, span, span ? float(lag / span) : 0.f};
    }
};

// The same rigid motion applies to the chassis, attached parts, driver's
// world-space bones and cockpit. Subtract the pivot before rotating to
// retain precision away from the track origin.
struct Delta {
    Matrix rotation;
    std::array<float, 3> pivot, target;

    Matrix apply(const Matrix& m) const {
        Matrix out = m;
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 12; j += 4)
                out[j+i] = rotation[i]*m[j] + rotation[4+i]*m[j+1] + rotation[8+i]*m[j+2];
            out[12+i] = target[i] + rotation[i]*(m[12]-pivot[0]) +
                        rotation[4+i]*(m[13]-pivot[1]) + rotation[8+i]*(m[14]-pivot[2]);
        }
        return out;
    }
};

class History {
    uint32_t id{};
    Matrix previous{}, current{};

public:
    std::optional<Delta> sample(uint32_t key, const Matrix& pose, Frame frame, bool camera = true) {
        if (!frame.span || !key || key != id) {
            id = key;
            previous = current = pose;
            return {};
        }
        if (frame.steps) previous = current;
        current = pose;
        if (!frame.back || previous == current) return {};

        // Skip teleports. The chase camera also cuts on a sudden turn.
        float distance2 = 0;
        Delta d{};
        for (int i = 0; i < 3; ++i) {
            const float dx = previous[12+i] - current[12+i];
            distance2 += dx*dx;
            d.pivot[i] = current[12+i];
            d.target[i] = current[12+i] + frame.back*dx;
        }
        const float limit = 1.5f * frame.span; // 150 m/s
        if (!(distance2 < limit*limit)) return {};
        auto dot = [&](int i, int j) {
            return previous[i]*current[j] + previous[4+i]*current[4+j] + previous[8+i]*current[8+j];
        };
        const float diagonal[] = {dot(0,0), dot(1,1), dot(2,2)};
        const float trace = diagonal[0] + diagonal[1] + diagonal[2];
        if (!(trace >= -1.05f && trace < 3.05f) || (camera && trace <= 2.4f)) return {};

        // Convert previous * current^T to a quaternion. Near a half turn
        // w approaches zero, so divide by the largest axis component instead.
        float v[3], w;
        if (trace > 0) {
            w = .5f * std::sqrt(1 + trace);
            const float k = .25f / w;
            v[0] = k*(dot(2,1) - dot(1,2));
            v[1] = k*(dot(0,2) - dot(2,0));
            v[2] = k*(dot(1,0) - dot(0,1));
        } else {
            int i = diagonal[1] > diagonal[0] ? 1 : 0;
            if (diagonal[2] > diagonal[i]) i = 2;
            const int j = (i+1)%3, k = (i+2)%3;
            v[i] = .5f * std::sqrt(1 + diagonal[i] - diagonal[j] - diagonal[k]);
            const float scale = .25f / v[i];
            v[j] = scale*(dot(i,j) + dot(j,i));
            v[k] = scale*(dot(i,k) + dot(k,i));
            w = scale*(dot(k,j) - dot(j,k));
        }
        // Choose the shorter arc from identity. Check the input rotation
        // before blending: a valid midpoint can have length 1/sqrt(2).
        const float xyz2 = v[0]*v[0] + v[1]*v[1] + v[2]*v[2];
        if (!(std::abs(w*w + xyz2 - 1) < .05f)) return {};
        const float weight = w < 0 ? -frame.back : frame.back;
        const float t = 1 - frame.back + weight*w;
        const float inv = 1.f / std::sqrt(weight*weight*xyz2 + t*t);
        const float s = weight * inv;
        d.rotation = rotationMatrix(v[0]*s, v[1]*s, v[2]*s, t*inv);
        return d;
    }
};
} // namespace quest::motion
