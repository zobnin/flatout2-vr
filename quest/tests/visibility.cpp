#include "visibility.h"
#include "particles.h"
#include <cassert>
#include <iostream>

using namespace quest;
using Point = std::array<float, 4>;

static Point transform(const Matrix& m, Point p) {
    Point r{};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            r[row] += m[col*4+row] * p[col];
    return r;
}

static void closeTo(float a, float b) { assert(std::abs(a-b) < 1e-4f); }

static void testSprites() {
    using namespace quest::particles;
    Matrix seat = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    Sprite s{};
    s.position = {0, 4, 0}; // Directly overhead, first cross product is zero.
    s.size = 1;
    float rotations[2] = {1, 0};
    Quad q{};
    q.v[0].colour = 0xaabbccdd;
    q.v[0].u = .25f;
    assert(faceViewer(seat, {}, &s, &q, 1, 0, rotations) == 0);
    for (const auto& v : q.v) {
        closeTo(std::abs(v.position.x), 1);
        closeTo(v.position.y, 4);
        closeTo(std::abs(v.position.z), 1);
    }
    assert(q.v[0].colour == 0xaabbccdd && q.v[0].u == .25f);
    // A broken basis can have two parallel unit axes. Never emit NaNs.
    seat[9] = 1;
    seat[10] = 0;
    assert(faceViewer(seat, {}, &s, &q, 1, 0, rotations) == 1);
    for (const auto& v : q.v) {
        closeTo(lengthSquared(v.position), 0);
        assert(!v.colour);
    }
}

int main() {
    testSprites();
    Camera camera{};
    camera.fov[0] = {-.99f, .78f, .9f, -.87f};
    camera.fov[1] = {-.78f, 1.0f, .82f, -.89f};
    assert(!sceneView(camera).tanX);
    camera.stereo = true;
    assert(!sceneView(camera).tanX); // invalid tracking
    const Matrix base = {1,0,0,0, 0,1,0,0, 0,0,1,0, 7,8,9,1};
    const float s = std::sqrt(.5f);
    camera.pose[0].orientation = {0,s,0,s};
    camera.pose[1].orientation = {0,-s,0,-s}; // same rotation, opposite quaternion
    const auto left = sceneView(camera);
    assert(left.tanX > std::tan(1.f) && left.tanY > std::tan(.9f));
    Camera rendered = camera;
    rendered.pose[0].orientation = rendered.pose[1].orientation = {0,0,0,1};
    recordScene(rendered, left);
    closeTo(rendered.scene.angleDegrees, 90.f);
    recordScene(rendered, sceneView(rendered));
    closeTo(rendered.scene.angleDegrees, 0.f);
    auto turned = turnCamera(base, left.rotation);
    closeTo(turned[8], -1);
    closeTo(turned[10], 0);
    for (int i = 12; i < 16; ++i) assert(turned[i] == base[i]);

    // The render thread can be a frame behind the game. Its exact eye pose,
    // eye separation and asymmetric projection must survive either way.
    const XrQuaternionf rotations[] = {{0,0,0,1}, {0,s,0,s}, {0,-s,0,s}, {0,1,0,0},
                                       {s,0,0,s}, {0,0,s,s}, {.5f,-.5f,.5f,.5f}};
    for (const auto q : rotations) {
        camera.pose[0].orientation = camera.pose[1].orientation = q;
        auto scene = sceneView(camera);
        const auto basis = turnCamera(base, scene.rotation);
        Point original{1.3f,-.64f,-6.f,1};
        Point local{};
        for (int i = 0; i < 3; ++i) {
            local[i] = basis[4*i]*original[0] + basis[4*i+1]*original[1] - basis[4*i+2]*original[2];
        }
        local[2] = -local[2];
        local[3] = 1;
        for (int i = 0; i < 2; ++i) {
            XrPosef eye{{0,.6f,0,.8f}, {i ? .032f : -.032f, .04f, .09f}};
            Matrix exact = projection(eye, camera.fov[i], {});
            Point expected = transform(exact, original);
            Point observed = transform(relativeEye(exact, scene.rotation), local);
            for (int k = 0; k < 4; ++k) closeTo(expected[k], observed[k]);
        }
    }

    std::array<unsigned char, 0x120> data{};
    const float bounds[] = {-.1f,.1f,-.075f,.075f,.1f,500.f};
    std::memcpy(data.data()+0x80, base.data(), sizeof base);
    std::memcpy(data.data()+0xf0, bounds, sizeof bounds);
    const auto saved = data;
    CameraEdit edit;
    assert(!edit.begin(data.data(), {}));
    assert(edit.begin(data.data(), left));
    assert(!edit.begin(data.data(), left));
    float changed[6];
    std::memcpy(changed, data.data()+0xf0, sizeof changed);
    closeTo(changed[0], -.1f*left.tanX);
    closeTo(changed[3], .1f*left.tanY);
    assert(changed[4] == bounds[4] && changed[5] == bounds[5]);
    assert(std::memcmp(data.data()+0x80, turned.data(), sizeof turned) == 0);
    std::array<unsigned char, CameraEdit::sparkCameraBytes> sparkCamera{};
    edit.writeSparkCamera(sparkCamera.data());
    assert(std::memcmp(sparkCamera.data(), data.data(), 0x104) == 0);
    // A world point on the car must remain at the same view coordinates
    // in every section, even with nonzero camera position and head yaw.
    const Point contact{1.f, -.5f, 4.f, 1.f};
    const auto world = transform(turned, contact);
    for (int i = 0; i < 7; ++i) {
        Matrix inverse;
        std::memcpy(inverse.data(), sparkCamera.data()+0x130+i*sizeof(Matrix), sizeof inverse);
        const auto projected = transform(inverse, world);
        for (int j = 0; j < 4; ++j) closeTo(projected[j], contact[j]);
    }
    edit.restore();
    assert(data == saved);
    std::cout << "Tracked camera, per-eye compensation and camera restore passed\n";
}
