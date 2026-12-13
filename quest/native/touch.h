#pragma once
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
    int16_t rest, full;
};
static_assert(sizeof(Binding) == 16);
inline constexpr Binding defaults[] = {
    {0, B, 2}, {1, RightGrip, 2}, {2, LeftGrip, 2}, {3, X, 2}, {5, Y, 2}, {7, RightClick, 2},
    {10, Gas, 1, 0, 10000}, {11, Brake, 1, 0, 10000},
    {12, StickX, 1, 0, -10000}, {13, StickX, 1, 0, 10000},
    {18, ShiftDown, 2}, {19, ShiftUp, 2}
};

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
