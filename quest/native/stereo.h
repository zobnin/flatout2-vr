#pragma once

#include <array>
#include <cmath>
#include <openxr/openxr.h>

namespace quest {
// Keep the game's 4:3 coordinate system stable. The XR render size can
// change between images without resetting the D3D device or the race.
constexpr int width = 2048, height = 1536;
constexpr float nearPlane = .05f;
struct EyeSize {
    int w = width, h = height;
    bool operator==(EyeSize b) const { return w == b.w && h == b.h; }
    bool operator!=(EyeSize b) const { return !(*this == b); }
    int x(int pixel) const { return w == width ? pixel : int(std::lround(pixel * (double(w) / width))); }
    int y(int pixel) const { return h == height ? pixel : int(std::lround(pixel * (double(h) / height))); }
};
using Matrix = std::array<float, 16>; // Column-major, as consumed by GLES.
enum class CarClip : uint8_t { Off, Body, Cabin };
struct SceneSample {
    XrTime displayTime{};
    XrVector3f gamePosition{};
    uint32_t physicsTicks{};
    float angleDegrees{};
    XrVector3f renderPosition{};
    float motionLagMs{};
#ifdef FO2_RACE_TEST
    XrVector3f car{};
    unsigned racePhase{}, drivers{};
    bool cockpit{};
#endif
};

inline Matrix rotationMatrix(float x, float y, float z, float w) {
    return {
        1-2*(y*y+z*z), 2*(x*y+z*w), 2*(x*z-y*w), 0,
        2*(x*y-z*w), 1-2*(x*x+z*z), 2*(y*z+x*w), 0,
        2*(x*z+y*w), 2*(y*z-x*w), 1-2*(x*x+y*y), 0,
        0, 0, 0, 1
    };
}

struct Camera {
    XrPosef pose[2]{};
    XrVector3f headOffset{};
    XrFovf fov[2]{};
    Matrix eye[2]{};
    EyeSize size{};
    bool stereo = false;
    XrTime displayTime{};
    SceneSample scene{};
    unsigned skyDraws{}; // Per image, retained when the scene switches back to the track.
#ifdef FO2_RACE_TEST
    struct Work {
        unsigned draws{}, twoPass{};
        double shadersMs{}, texturesMs{}, fileMs{}, syncMs{};
    } work;
#endif
};

// Inverse of the tracked eye pose followed by its asymmetric OpenXR projection.
// The original camera faces -Z here. Units are metres in seated LOCAL space.
inline Matrix projection(XrPosef pose, XrFovf fov, XrVector3f origin) {
    const auto [x, y, z, w] = pose.orientation;
    const auto p = pose.position;
    const float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
    const float b = std::tan(fov.angleDown), t = std::tan(fov.angleUp);
    Matrix m = {1 - 2 * y * y - 2 * z * z,
                2 * x * y - 2 * z * w,
                2 * x * z + 2 * y * w,
                0,
                2 * x * y + 2 * z * w,
                1 - 2 * x * x - 2 * z * z,
                2 * y * z - 2 * x * w,
                0,
                2 * x * z - 2 * y * w,
                2 * y * z + 2 * x * w,
                1 - 2 * x * x - 2 * y * y,
                0,
                0,
                0,
                0,
                1};
    for (int i = 0; i < 3; ++i)
        m[12 + i] = (origin.x - p.x) * m[i] + (origin.y - p.y) * m[4 + i] + (origin.z - p.z) * m[8 + i];
    for (int i = 0; i < 16; i += 4) {
        const float depth = -m[i + 2];
        m[i] = (2 * m[i] - (r + l) * depth) / (r - l);
        m[i + 1] = (2 * m[i + 1] - (t + b) * depth) / (t - b);
        m[i + 2] = depth - 2.f * nearPlane * m[i + 3]; // infinite far plane
        m[i + 3] = depth;
    }
    return m;
}

// The game's HUD strips use the same format as particle strips. The W row
// stays constant for every screen vertex even when depth testing is enabled.
inline bool screenProjection(const float* rows) {
    return std::abs(rows[12]) + std::abs(rows[13]) + std::abs(rows[14]) < 1e-6f &&
           std::abs(rows[15]) > 1e-6f;
}

// D3D shaders commonly store the world-view-projection rows in c0..c3.
// For an unscaled model their XYZ lengths recover the projection scale.
// Reject orthographic matrices and nonuniform scales.
inline bool perspective(const float* rows, float& x, float& y) {
    auto dot = [rows](int a, int b) {
        const float *u = rows + 4 * a, *v = rows + 4 * b;
        return u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
    };
    float xx = dot(0, 0), yy = dot(1, 1), ww = dot(3, 3);
    if (!(std::abs(ww - 1) < .03f && std::abs(dot(2, 3) - ww) < .03f && std::abs(dot(0, 3)) < .02f &&
          std::abs(dot(1, 3)) < .02f && xx > .1f && xx < 16 && yy > .1f && yy < 20))
        return false;
    x = std::sqrt(ww / xx);
    y = std::sqrt(ww / yy);
    return true;
}
} // namespace quest
