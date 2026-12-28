#pragma once
#include <array>
#ifdef FO2_RACE_TEST
#include "race_test.h"
#endif

namespace quest {
// Shader source and uniform packing must always use the same variant.
#ifdef FO2_RACE_TEST
using race::useAlphaRange;
#else
constexpr bool useAlphaRange() { return true; }
#endif

// D3D9 compares the rounded 8-bit alpha against ALPHAREF. Prepare the
// inclusive range and the one possible excluded value when the state
// changes, instead of selecting one of eight comparisons in every fragment.
constexpr std::array<float, 3> alphaRange(unsigned func, float ref) {
    switch (func) {
    case 1: return {256, 255, -1};     // NEVER
    case 2: return {0, ref - 1, -1};   // LESS
    case 3: return {ref, ref, -1};     // EQUAL
    case 4: return {0, ref, -1};       // LESSEQUAL
    case 5: return {ref + 1, 255, -1}; // GREATER
    case 6: return {0, 255, ref};      // NOTEQUAL
    case 7: return {ref, 255, -1};     // GREATEREQUAL
    default: return {0, 255, -1};      // ALWAYS or disabled
    }
}

inline constexpr char alphaTest[] = R"(
    float at_a = floor(clamp(gl_FragColor.a, 0.0, 1.0) * 255.0 + 0.5);
    if (at_a < u_alphaTest.x || at_a > u_alphaTest.y || at_a == u_alphaTest.z) discard;
)";
} // namespace quest
