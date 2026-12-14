#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <iterator>

namespace quest::touch {
// DIJOYSTATE layout shared by OpenXR sampling, the default action map
// and the game's "Configure Controls" screen.
enum Axis : unsigned { StickX = 0, Gas = 2, Brake = 5 };
enum Button : unsigned { A, B, X, Y, LeftGrip, RightGrip, ShiftDown, ShiftUp, LeftClick, RightClick };
inline constexpr const char* buttonNames[] = {
    "A", "B", "X", "Y", "Left grip", "Right grip", "Right stick down", "Right stick up",
    "Left stick click", "Right stick click"
};
static_assert(std::size(buttonNames) == RightClick + 1);
inline std::atomic<bool> remapping{};

// FlatOut stores one 16-byte record per action. Axes have separate
// signed endpoints so the two pedals can both be down at the same time.
struct Binding {
    uint32_t action, code, type;
    int16_t rest{}, full{};

    constexpr bool operator==(const Binding& other) const {
        return action == other.action && code == other.code && type == other.type &&
               rest == other.rest && full == other.full;
    }
};
static_assert(sizeof(Binding) == 16);
using ActionMap = std::array<Binding, 20>;
static_assert(sizeof(ActionMap) == 0x140);

// The race polls control 7, which the PC layout maps to action 4 (Reverse Camera).
inline constexpr Binding lookBack{4, LeftGrip, 2};
inline constexpr Binding defaults[] = {
    {0, B, 2}, {1, RightGrip, 2}, {3, X, 2}, lookBack, {5, Y, 2}, {7, RightClick, 2},
    {10, Gas, 1, 0, 10000}, {11, Brake, 1, 0, 10000},
    {12, StickX, 1, 0, -10000}, {13, StickX, 1, 0, 10000},
    {18, ShiftDown, 2}, {19, ShiftUp, 2}
};

// Older Touch maps put the grip on unused action 2 and left Reverse Camera
// on its original keyboard key. Only replace that exact pair on load.
inline bool repairLookBack(ActionMap& map) {
    if (!(map[2] == Binding{2, LeftGrip, 2} && map[4] == Binding{4, 0x22, 0})) return false;
    map[2] = {2, 0x2e, 0}; // Restore the game's keyboard default for action 2.
    map[4] = lookBack;
    return true;
}

inline const char* name(Binding binding) {
    if (binding.type == 2 && binding.code < std::size(buttonNames)) return buttonNames[binding.code];
    if (binding.type == 1) {
        if (binding.code == Gas) return "Right trigger";
        if (binding.code == Brake) return "Left trigger";
        if (binding.code == StickX)
            return binding.full < binding.rest ? "Left stick left" : "Left stick right";
    }
    return "Unassigned";
}
} // namespace quest::touch
