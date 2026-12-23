#pragma once

#include "touch.h"
#include <cmath>
#include <vector>

namespace quest::prompts {
enum class Icon { A, B, X, Y, Menu, Left, Right, Down, Up, LS, RS, LG, RG, LT, RT, Unbound };

constexpr Icon icon(touch::Binding b) {
    constexpr Icon buttons[] = {Icon::A,  Icon::B,    Icon::X,  Icon::Y,  Icon::LG,
                                Icon::RG, Icon::Down, Icon::Up, Icon::LS, Icon::RS};
    static_assert(std::size(buttons) == std::size(touch::buttonNames));
    if (b.type == 2 && b.code < std::size(buttons)) return buttons[b.code];
    if (b.type == 1) {
        if (b.code == touch::Gas) return Icon::RT;
        if (b.code == touch::Brake) return Icon::LT;
        if (b.code == touch::StickX) return b.full < b.rest ? Icon::Left : Icon::Right;
    }
    return Icon::Unbound;
}

inline std::atomic<bool> stuntHud{};
inline std::atomic<Icon> launch{icon(touch::nitro)}, reset{icon(touch::resetCar)}, players{icon(touch::playerList)};
inline void update(const touch::ActionMap& map) {
    launch = icon(map[touch::nitro.action]);
    reset = icon(map[touch::resetCar.action]);
    players = icon(map[touch::playerList.action]);
}

struct Layout {
    bool keyboard;
    Icon back, ragdoll, playerList;

    bool operator==(const Layout& b) const {
        return keyboard == b.keyboard && back == b.back && ragdoll == b.ragdoll &&
               playerList == b.playerList;
    }
};
inline Layout layout() {
    const bool menu = touch::remapping || touch::drivingHints;
    // The PC HUD shares ragdoll_btn between the stunt action and #RESET#.
    const Icon ragdoll = stuntHud ? launch.load() : reset.load();
    return {touch::keyboardHints && !menu, menu ? Icon::Menu : Icon::B, ragdoll, players.load()};
}

// pc_buttons.bed uses 128 x 64 logical units. Match only the stock DXT3
// image (or its smaller mips if loaded at reduced texture quality).
inline bool matches(unsigned width, unsigned height, const std::vector<uint8_t>& blocks) {
    if ((width != 256 && width != 128 && width != 64) || height * 2 != width ||
        blocks.size() != width * height)
        return false;
    uint32_t hash = 2166136261u;
    for (uint8_t byte : blocks)
        hash = (hash ^ byte) * 16777619u;
    return hash == (width == 256 ? 0xfeb0b2a8u : width == 128 ? 0xf21ccc1bu : 0x30fcf59fu);
}

// Letter outlines in a 20-unit button. Keep the white marks thick enough
// to survive the menu quad's minification and the game's fade animation.
inline bool letter(char c, float x, float y) {
    const float ax = std::abs(x), ay = std::abs(y);
    if (ay > 5) return false;
    const auto bowl = [](float x, float y) {
        const float d = x * x + y * y;
        return d <= 9 && d >= 1.21f;
    };
    switch (c) {
    case 'A': return std::abs(ax - 2.7f - .35f * y) <= 1.1f || (ax < 3 && std::abs(y - 1.7f) < .9f);
    case 'B':
        return (x >= -3.6f && (x <= -1.55f || (x < .65f && (ay < 1 || ay > 3.1f)))) ||
               (x >= .65f && bowl(x - .65f, ay - 2));
    case 'X': return std::abs(ax - .7f * ay) < 1.25f;
    case 'Y': return y > .6f ? ax < 1.05f : std::abs(ax + .68f * (y - .6f)) < 1.2f;
    case 'L': return ax <= 3.4f && (x <= -1.35f || y >= 3.1f);
    case 'R':
        return (x >= -3.6f && (x <= -1.55f || (x < .6f && (y < -3.1f || std::abs(y) < 1)))) ||
               (x >= .6f && bowl(x - .6f, y + 2)) || (y > 0 && std::abs(x - .61f * y) < 1.15f);
    case 'T': return ax <= 3.9f && (y <= -3.1f || ax < 1.05f);
    case 'G':
        return (ax * ax + .7f * y * y <= 18 && ax * ax + .7f * y * y >= 5 && (x < 0 || ay >= 2 || y > 0)) ||
               (x >= 0 && x <= 4.2f && y >= -.5f && y <= 1.2f);
    case 'S':
        return (ay < .95f && ax < 1.15f) ||
               ((y < 0 ? x : -x) > -.75f && (y < 0 ? x : -x) < 3.15f && ay > 3.1f) ||
               ((y < 0 ? x : -x) <= -.75f && bowl(ax - .75f, ay - 2));
    default: return false;
    }
}

inline bool mark(Icon i, float x, float y) {
    switch (i) {
    case Icon::A: return letter('A', x, y);
    case Icon::B: return letter('B', x, y);
    case Icon::X: return letter('X', x, y);
    case Icon::Y: return letter('Y', x, y);
    case Icon::Menu: return std::abs(x) < 5 && (std::abs(y) < .85f || std::abs(std::abs(y) - 3.4f) < .85f);
    case Icon::Left:
    case Icon::Right: return letter('L', x, y);
    case Icon::Up:
    case Icon::Down: return letter('R', x, y);
    case Icon::Unbound: return std::abs(x) < 3.7f && std::abs(y) < .95f;
    default:
        const char first = i == Icon::LS || i == Icon::LG || i == Icon::LT ? 'L' : 'R';
        const char second = i == Icon::LS || i == Icon::RS ? 'S' : i == Icon::LG || i == Icon::RG ? 'G' : 'T';
        return letter(first, (x + 3.1f) * 1.5f, y * 1.2f) || letter(second, (x - 3.1f) * 1.5f, y * 1.2f);
    }
}

// Draw the disk, light rim, dark keyline and optional direction chevron.
// Coordinates are in the original sprite sheet, independent of resolution.
inline int shade(Icon i, float x, float y) {
    if (i == Icon::Left || i == Icon::Right || i == Icon::Up || i == Icon::Down) {
        const bool horizontal = i == Icon::Left || i == Icon::Right;
        const int sign = i == Icon::Left || i == Icon::Up ? -1 : 1;
        const float u = sign * (horizontal ? x : y) * 1.1f, v = std::abs(horizontal ? y : x);
        if (u > 5.4f && v < 5.5f && std::abs(u + v - 10.1f) < 2.f)
            return v < 4.7f && std::abs(u + v - 10.1f) < 1.3f ? 255 : 16;
        x = (x + (horizontal ? sign * 2.8f : 0)) * 1.33f;
        y = (y + (horizontal ? 0 : sign * 2.3f)) * 1.33f;
    }
    const float d = x * x + y * y;
    if (d > 110.25f) return -1;
    if (d > 95) return 12;
    if (d > 67 || mark(i, x, y)) return 255;
    return 27;
}

inline std::vector<uint8_t> draw(Layout layout) {
    std::vector<uint8_t> pixels(256 * 128 * 4);
    auto button = [&](Icon i, float cx, float cy) {
        for (int y = int(2 * cy) - 22; y < int(2 * cy) + 22; ++y)
            for (int x = int(2 * cx) - 22; x < int(2 * cx) + 22; ++x) {
                int sum = 0, count = 0;
                for (int dy = 0; dy < 3; ++dy)
                    for (int dx = 0; dx < 3; ++dx) {
                        const int value =
                            shade(i, (x + (dx + .5f) / 3) * .5f - cx, (y + (dy + .5f) / 3) * .5f - cy);
                        if (value >= 0) {
                            sum += value;
                            ++count;
                        }
                    }
                if (!count) continue;
                auto* p = &pixels[(y * 256 + x) * 4];
                p[0] = p[1] = p[2] = uint8_t(sum / count);
                p[3] = uint8_t((count * 255 + 4) / 9);
            }
    };
    button(Icon::A, 14.5f, 12);
    button(layout.ragdoll, 41.5f, 12);
    button(Icon::Left, 67.5f, 11.5f);
    button(Icon::Right, 93.5f, 12.5f);
    button(Icon::X, 16.5f, 36);
    button(layout.back, 41.5f, 35.5f);
    button(layout.playerList, 66, 34.5f);
    return pixels;
}

// Area filter straight-alpha marks without darkening transparent edges.
inline void halve(std::vector<uint8_t>& pixels, unsigned width) {
    const unsigned height = width > 2 ? width / 2 : 1;
    for (unsigned y = 0; y < height; y += 2)
        for (unsigned x = 0; x < width; x += 2) {
            unsigned alpha = 0, light = 0;
            for (unsigned dy : {0u, height > 1 ? 1u : 0u})
                for (unsigned dx : {0u, 1u}) {
                    auto* p = &pixels[4 * ((y + dy) * width + x + dx)];
                    alpha += p[3];
                    light += p[3] * p[0];
                }
            auto* p = &pixels[4 * ((y / 2) * (width / 2) + x / 2)];
            p[0] = p[1] = p[2] = alpha ? uint8_t(light / alpha) : 0;
            p[3] = uint8_t((alpha + 2) / 4);
        }
    pixels.resize(width * (height > 1 ? height : 2));
}
} // namespace quest::prompts
