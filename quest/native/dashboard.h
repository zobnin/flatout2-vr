#pragma once
#include "stereo.h"
#include <algorithm>
#include <cstdint>
#include <cstring>

// Instrument layout adapted from Saikava/flatout2-vr (Ivan Filatov, MIT).
// Project the game's own sprites directly into both eyes. FlatOut scales
// its 640 x 480 HUD independently on X and Y, so the normalized rectangles
// are the same at the Quest port's logical resolution.
namespace quest::dashboard {
enum Card { Gauges, Position, Lap, Map, Rival, Panel };
enum class Pass { Off, Instruments, MapMesh, Particles };

struct Rect {
    float left, top, right, bottom;
    bool contains(Rect b) const {
        return b.left >= left && b.top >= top && b.right <= right && b.bottom <= bottom;
    }
};
struct Instrument {
    Rect bounds; // Region in which the game queues the sprites.
    Rect source; // Part of the screen fitted to the angular span below.
    float left, right, top, bottom; // Degrees relative to the wheel hub.
};
using Layout = std::array<Instrument, Panel>;
constexpr Layout race{{
    {{ .65f, .58f, 1.1f,1.1f}, {.710f,.645f,1,1},         -5.34f,  3.84f,12.30f, 5.98f},
    {{-.10f,-.10f, .30f,.16f}, {0,0,.230f,.150f},        -31.54f,-17.42f,12.88f, 7.68f},
    {{ .70f,-.10f,1.10f,.16f}, {.770f,0,1,.150f},         17.24f, 31.35f,12.88f, 7.68f},
    {{-.10f, .50f, .23f,.86f}, {.010f,.560f,.220f,.840f}, 25.16f, 36.47f, 7.29f,-1.21f},
    {{-.20f,.785f, .50f,1.1f}, {0,.740f,.620f,.970f},     24.59f, 62.18f,15.50f, 7.53f},
}};
constexpr Layout derby{{
    {{ .60f, .70f,1.20f,1.1f}, {.640f,.800f,1,.975f},       -9.75f,  8.25f,11.50f, 6.58f},
    {{-.10f,-.10f, .30f,.16f}, {0,0,.240f,.150f},          -31.54f,-16.81f,12.88f, 7.68f},
    {{ .70f,-.10f,1.10f,.16f}, {.760f,0,1,.150f},           16.62f, 31.35f,12.88f, 7.68f},
    {{-.10f, .38f, .40f,.93f}, {-.060f,.385f,.345f,.925f},  25.16f, 39.16f, 7.29f,-3.21f},
    {{-.20f,.785f, .50f,1.1f}, {0,.740f,.620f,.970f},       31.59f, 69.18f,15.50f, 7.53f},
}};
constexpr float rad = .01745329252f;

struct Band {
    float azimuth{}, elevation{}, radius{};
    bool arena{};
    const Layout& layout() const { return arena ? derby : race; }

    // Convert the original clip-space XY to horizontal and vertical angles.
    std::array<float, 4> angles(Card card) const {
        const auto& i = layout()[card];
        const auto& s = i.source;
        const float x = .5f * rad * (i.right - i.left) / (s.right - s.left);
        const float y = .5f * rad * (i.top - i.bottom) / (s.bottom - s.top);
        return {x, y, azimuth + rad*i.left + x*(1 - 2*s.left),
                      elevation + rad*i.top + y*(2*s.top - 1)};
    }

    Card classify(Rect b, bool particles) const {
        const float u = (b.left + b.right) * .5f, v = (b.top + b.bottom) * .5f;
        if (particles)
            return v < .45f ? Panel : u >= .6f ? Gauges : v >= .6f ? Rival : Panel;
        // Crash bonuses overlap the bottom of the map. The map mesh
        // has a separate pass, independent of the position of its icons.
        for (auto card : {Rival, Gauges, Position, Lap, Map})
            if (layout()[card].bounds.contains(b)) return card;
        // The bonus lettering briefly grows past the rival's rectangle.
        return u < .65f && v > .7f && b.top > .6f && b.right-b.left < .25f ? Rival : Panel;
    }
};

inline Rect bounds(const uint8_t* data, unsigned vertices) {
    Rect box{1e6f,1e6f,-1e6f,-1e6f};
    for (unsigned n = 0; n < vertices; ++n, data += 24) {
        float p[2];
        std::memcpy(p, data, sizeof p);
        box.left = std::min(box.left, p[0]);
        box.right = std::max(box.right, p[0]);
        box.top = std::min(box.top, p[1]);
        box.bottom = std::max(box.bottom, p[1]);
    }
    return {box.left / width, box.top / height, box.right / width, box.bottom / height};
}

// SpriteQueue (5AB5D0) writes four 24-byte XY/colour/UV vertices per
// sprite, with six consecutive indices. Keep entire quads and draw order
// even when the game batches several instruments under the same texture.
template<class Draw>
inline void drawSprites(const Band& band, bool particles, const uint8_t* data, unsigned count, Draw draw) {
    // A map icon near the bottom can also lie in the rival's rectangle.
    // Keep the whole texture batch together if it fits a single instrument.
    if (!particles && count > 1) {
        const auto box = bounds(data, 4*count);
        const auto group = band.classify(box, false);
        if (group != Panel && band.layout()[group].bounds.contains(box)) {
            draw(group, 0, 6*count);
            return;
        }
    }
    Card last = Panel;
    unsigned start = 0;
    for (unsigned i = 0; i < count; ++i, data += 4*24) {
        const auto card = band.classify(bounds(data, 4), particles);
        if (card != last) {
            if (start < i) draw(last, 6*start, 6*(i-start));
            last = card;
            start = i;
        }
    }
    if (start < count) draw(last, 6*start, 6*(count-start));
}

// Car axes to the untracked game view, with Z reflected on both sides
// for OpenXR. A reverse camera must leave the instruments behind the viewer.
inline Matrix carToSeat(const Matrix& car, const Matrix& camera) {
    Matrix m{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                m[4*i+j] += car[4*i+k] * camera[4*j+k] * ((i==2) != (j==2) ? -1.f : 1.f);
    m[15] = 1;
    return m;
}

struct View {
    Band band{};
    Matrix rotation{};
};
inline thread_local View view;
inline thread_local Pass pass{};
void queue(Pass next, const View* start = nullptr);
} // namespace quest::dashboard
