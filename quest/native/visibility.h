#pragma once
#include "stereo.h"
#include <algorithm>
#include <cstring>

namespace quest {
enum class CockpitGlass : uint8_t { Off, Whole, Broken };

// The scene pose is sampled before the engine builds its visible lists.
// The renderer may already be working on a different frame.
struct SceneView {
    Matrix rotation{};
    Matrix viewToBody{}, viewToCabin{}; // Zero outside the local driver's cockpit.
    XrVector3f headOffset{};
    float tanX{}, tanY{};
    SceneSample sample{};
    bool sky{};
    CarClip clip{};
    CockpitGlass glass{};

    const Matrix& clipMatrix() const {
        return clip == CarClip::Body ? viewToBody : viewToCabin;
    }
};

// Camera-to-world rotation in OpenXR space. The two eye orientations can
// differ on a headset with canted displays. Take their shortest-arc midpoint.
inline bool headRotation(const Camera& camera, Matrix& rotation) {
    const auto a = camera.pose[0].orientation, b = camera.pose[1].orientation;
    const float sign = a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w < 0 ? -1.f : 1.f;
    float x = a.x + sign*b.x, y = a.y + sign*b.y, z = a.z + sign*b.z, w = a.w + sign*b.w;
    const float len = std::sqrt(x*x + y*y + z*z + w*w);
    if (!(len > 1.f && len < 2.01f)) return false;
    x /= len; y /= len; z /= len; w /= len;
    rotation = {
        1-2*(y*y+z*z), 2*(x*y+z*w), 2*(x*z-y*w), 0,
        2*(x*y-z*w), 1-2*(x*x+z*z), 2*(y*z+x*w), 0,
        2*(x*z+y*w), 2*(y*z-x*w), 1-2*(x*x+y*y), 0,
        0, 0, 0, 1
    };
    return true;
}

inline SceneView sceneView(const Camera& camera) {
    SceneView view;
    if (!camera.stereo || !headRotation(camera, view.rotation)) return {};
    view.headOffset = camera.headOffset;
    view.sample.displayTime = camera.displayTime;
    float horizontal = 0, vertical = 0;
    for (auto f : camera.fov) {
        horizontal = std::max({horizontal, -f.angleLeft, f.angleRight});
        vertical = std::max({vertical, -f.angleDown, f.angleUp});
    }
    // Cover both eyes, with six degrees of headroom while a frame is queued.
    if (!(horizontal > 0 && vertical > 0 && horizontal < 1.4f && vertical < 1.4f)) return {};
    view.tanX = std::tan(horizontal + .105f);
    view.tanY = std::tan(vertical + .105f);
    return view;
}

// The culling basis and the final eye matrices may come from different
// predictions. Compare the two head rotations once per tracked scene.
inline void recordScene(Camera& camera, const SceneView& scene) {
    // The sky can use the moon or sun direction instead of the culling pose.
    if (scene.sky) return;
    camera.scene = scene.sample;
    Matrix rendered;
    if (!headRotation(camera, rendered)) return;
    float trace = 0;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            trace += rendered[4*i+j] * scene.rotation[4*i+j];
    camera.scene.angleDegrees = std::acos(std::clamp(.5f * (trace - 1.f), -1.f, 1.f)) * 57.29578f;
}

// The camera at +0x80 stores right, up, forward and position. FlatOut
// looks along +Z. Reflect Z on both sides of the OpenXR rotation.
inline Matrix turnCamera(const Matrix& original, const Matrix& rotation) {
    Matrix result = original;
    for (int axis = 0; axis < 3; ++axis) {
        for (int row = 0; row < 3; ++row) {
            float value = 0;
            for (int k = 0; k < 3; ++k)
                value += original[4*k+row] * rotation[4*axis+k] * ((k==2) != (axis==2) ? -1.f : 1.f);
            result[4*axis+row] = value;
        }
    }
    return result;
}

// A spark trail consists of six sections. The CPU transforms their seven
// endpoints to view space before submitting a strip with an identity view.
// Project each physical point through the same tracked view as the cars.
inline Matrix sparkView(const Matrix& basis) {
    Matrix result{};
    for (int axis = 0; axis < 3; ++axis) {
        for (int j = 0; j < 3; ++j) {
            result[4*j+axis] = basis[4*axis+j];
            result[12+axis] -= basis[4*axis+j] * basis[12+j];
        }
    }
    result[15] = 1;
    return result;
}

// Convert the game's rotated view back to seated axes before applying the
// exact eye matrix. This leaves head translation and IPD entirely in GLES.
inline Matrix relativeEye(const Matrix& eye, const Matrix& rotation) {
    Matrix result = eye;
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 4; ++row)
            result[col*4+row] = eye[row]*rotation[col*4] + eye[4+row]*rotation[col*4+1] +
                                eye[8+row]*rotation[col*4+2];
    return result;
}

// The cockpit moves the render origin and brings the culling plane in
// to the eyes' near distance. Restore the entire edit after the scene.
struct CameraEdit {
    unsigned char* camera{};
    Matrix original{}, seat{};
    std::array<float, 5> extents{};
    static constexpr size_t sparkCameraBytes = 0x130 + 7 * sizeof(Matrix);

    // 58AF10 extracts the far plane by subtracting almost equal float
    // rows of the world-view-projection matrix. Small changes in yaw then
    // change which distant groups survive both visibility traversals.
    // Construct that plane directly from the tracked camera instead.
    static constexpr size_t planeBytes = 12 * 4 * sizeof(float);
    bool stabilizeVisibility(void* planes, void* objectScale) const {
        if (!camera) return false;
        float farZ, scale;
        Matrix basis;
        std::memcpy(basis.data(), camera + 0x80, sizeof basis);
        std::memcpy(&farZ, camera + 0x104, sizeof farZ);
        std::memcpy(&scale, objectScale, sizeof scale);
        if (!(farZ > 1 && farZ < 100000 && scale > 0 && std::isfinite(scale))) return false;
        // Keep a small reserve for scenery at the game's draw limit.
        // Match the distance cutoff for smaller objects in the second
        // traversal. Neither change affects fog, the projection or PVS.
        constexpr float reserve = 1.125f;
        float farPlane[4] = {-basis[8], -basis[9], -basis[10], farZ * reserve};
        for (int i = 0; i < 3; ++i) farPlane[3] += basis[8+i] * basis[12+i];
        auto* bytes = static_cast<unsigned char*>(planes);
        std::memcpy(bytes + 0x10, farPlane, sizeof farPlane);
        for (float& v : farPlane) v = std::abs(v);
        std::memcpy(bytes + 0x70, farPlane, sizeof farPlane);
        scale *= reserve;
        std::memcpy(objectScale, &scale, sizeof scale);
        return true;
    }

    void writeSparkCamera(void* destination) const {
        auto* bytes = static_cast<unsigned char*>(destination);
        // Preserve the position used for distance checks and the camera
        // that the batch rebinds afterwards. Keep the game's history intact.
        std::memcpy(bytes, camera, 0x104);
        Matrix basis;
        std::memcpy(basis.data(), camera+0x80, sizeof basis);
        const auto inverse = sparkView(basis);
        for (int i = 0; i < 7; ++i)
            std::memcpy(bytes + 0x130 + i * sizeof(Matrix), inverse.data(), sizeof inverse);
    }

    bool begin(void* data, const SceneView& view, const XrVector3f* eye = nullptr) {
        if (camera || !data || !(view.tanX > 0 && view.tanY > 0)) return false;
        auto* bytes = static_cast<unsigned char*>(data);
        std::memcpy(original.data(), bytes+0x80, sizeof original);
        std::memcpy(extents.data(), bytes+0xf0, sizeof extents);
        float nearZ = extents[4];
        if (!(nearZ > 0 && nearZ < 100 && extents[0] < 0 && extents[1] > 0 &&
              extents[2] < 0 && extents[3] > 0)) return false;
        for (int i = 0; i < 12; i += 4) {
            const float* v = original.data()+i;
            if (!(std::abs(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]-1.f) < .02f)) return false;
        }
        camera = bytes;
        // Keep the camera and the player's car on the same simulation tick.
        seat = original;
        if (eye) {
            seat[12] = eye->x;
            seat[13] = eye->y;
            seat[14] = eye->z;
            nearZ = std::min(nearZ, nearPlane);
        }
        const Matrix basis = turnCamera(seat, view.rotation);
        const float x = nearZ*view.tanX, y = nearZ*view.tanY;
        const float bounds[] = {-x,x,-y,y,nearZ};
        std::memcpy(camera+0x80, basis.data(), sizeof basis);
        std::memcpy(camera+0xf0, bounds, sizeof bounds);
        return true;
    }

    void restore() {
        if (!camera) return;
        std::memcpy(camera+0x80, original.data(), sizeof original);
        std::memcpy(camera+0xf0, extents.data(), sizeof extents);
        camera = nullptr;
    }
};

// Only the render thread accesses this state. Pass markers travel through
// the same command queue as the draws they bracket.
inline thread_local SceneView renderScene{};
inline thread_local bool sceneChanged = false;
inline thread_local bool viewportFade = false;
inline bool carClipEnabled(bool hud) {
    return renderScene.clip != CarClip::Off && renderScene.clipMatrix()[15] != 0 &&
           !hud && !viewportFade && !renderScene.sky && renderScene.tanX > 0;
}
inline float stereoViewMode(bool hud) {
    if (viewportFade) return -1.f;
    return renderScene.sky ? 3.f : hud ? 2.f : 1.f;
}
inline void setRenderScene(const SceneView& scene) {
    renderScene = scene;
    sceneChanged = true;
}
SceneView predictedScene();
void queueScene(const SceneView& scene);
void queueCarClip(CarClip clip);
void queueCockpitGlass(CockpitGlass glass);
void queueViewportFade(bool active);
} // namespace quest
