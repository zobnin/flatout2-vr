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

static void testTrees() {
    using namespace quest::particles;
    const XrVector3f origin{7, 2, -8};
    const XrVector3f centres[] = {{7,5,2}, {17,6,-8}, {1,7,-16}, {7,8,-8}};
    // The right axis of each tree is independent of the batch's head yaw,
    // including the tree beside the car and the one directly overhead.
    const XrVector3f expected[] = {{1,0,0}, {0,0,-1}, {-.8f,0,.6f}, {1,0,0}};
    for (int degrees = -180; degrees <= 180; degrees += 5) {
        const float yaw = degrees * .017453293f;
        const XrVector3f axis{std::cos(yaw), 0, -std::sin(yaw)};
        Quad trees[4]{};
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                const float offset = j == 0 || j == 3 ? -2.f : 2.f;
                trees[i].v[j] = {{centres[i].x + axis.x * offset, centres[i].y + (j < 2 ? 3 : -3),
                                  centres[i].z + axis.z * offset},
                                 0xaabbcc00u + j, j * .25f, i * .125f};
            }
        }
        orientTrees(origin, axis, trees, 4);
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                const auto& v = trees[i].v[j];
                const float offset = j == 0 || j == 3 ? -2.f : 2.f;
                closeTo(v.position.x, centres[i].x + expected[i].x * offset);
                closeTo(v.position.z, centres[i].z + expected[i].z * offset);
                assert(v.position.y == centres[i].y + (j < 2 ? 3 : -3));
                assert(v.colour == 0xaabbcc00u + j && v.u == j * .25f && v.v == i * .125f);
            }
        }
        // Driving alongside the first tree changes its bearing by 90 degrees.
        orientTrees({-3, 2, 2}, expected[0], trees, 1);
        closeTo(trees[0].v[0].position.x, 7);
        closeTo(trees[0].v[0].position.z, 4);
        closeTo(trees[0].v[1].position.z, 0);
    }
}

static void testFlares() {
    using namespace quest::particles;
    FlareAxes axes{};
    assert(!flareAxes({}, axes));
    assert(!flareAxes({NAN, 0, 1}, axes));
    for (XrVector3f ray : {XrVector3f{0,0,1}, {1,0,0}, {-.48f,.6f,-.64f},
                          {0,1,0}, {0,-1,0}, {.0001f,1,0}}) {
        assert(flareAxes(ray, axes));
        const XrVector3f right{axes[0], axes[1], axes[2]};
        const XrVector3f up{axes[4], axes[5], axes[6]};
        closeTo(lengthSquared(right), 1);
        closeTo(lengthSquared(up), 1);
        // Unit axes keep both dimensions, even for a non-square flare.
        // The game's rotation axis also has to agree with the winding.
        const auto normal = cross(right, up);
        closeTo(normal.x, ray.x);
        closeTo(normal.y, ray.y);
        closeTo(normal.z, ray.z);
        assert(axes[8] == ray.x && axes[9] == ray.y && axes[10] == ray.z);
        assert(axes[3] == 0 && axes[7] == 0 && axes[11] == 0);
        if (std::abs(ray.y) < .99f) {
            closeTo(right.y, 0);
            assert(up.y > 0);
        }
    }
}

static void testSkyDisc() {
    using particles::skyDiscView;
    const Matrix seat{0,1,0,0, 0,0,1,0, 1,0,0,0, 4,5,6,1};
    SceneView sky{};
    sky.sky = true;
    constexpr float diameter = 8.f * .017453293f;
    assert(!skyDiscView(sky, seat, {}, diameter));
    assert(!skyDiscView(sky, seat, {0,1,1}, NAN));
    // The car is banked and the light is above the horizon. Transform
    // back to world space to check the texture stays upright in the sky.
    for (auto q : {XrQuaternionf{0,0,0,1}, {.5f,.5f,.5f,.5f}, {.6f,0,0,.8f}}) {
        Camera camera{};
        camera.pose[0].orientation = camera.pose[1].orientation = q;
        assert(headRotation(camera, sky.rotation));
        assert(skyDiscView(sky, seat, {0,30,40}, diameter));
        const auto world = turnCamera(seat, sky.rotation);
        const Matrix expected{1,0,0,0, 0,.8f,-.6f,0, 0,.6f,.8f,0, 4,5,6,1};
        for (int i = 0; i < 16; ++i) closeTo(world[i], expected[i]);
        closeTo(2*std::atan(sky.tanX), diameter);
        closeTo(sky.tanY, sky.tanX);
        camera.scene.displayTime = 42;
        recordScene(camera, sky);
        assert(camera.scene.displayTime == 42);
    }
}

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
    testTrees();
    testFlares();
    testSkyDisc();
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
