#include "stereo.h"
#include "vertex.h"
#include <cassert>
#include <iostream>

using namespace quest;
static bool near(float x, float y) { return std::abs(x - y) < 1e-5f; }
static auto project(const Matrix& m, float x, float y, float z) {
    std::array<float, 4> out{};
    for (int i = 0; i < 4; ++i)
        out[i] = x * m[i] + y * m[i + 4] + z * m[i + 8] + m[i + 12];
    for (int i = 0; i < 3; ++i)
        out[i] /= out[3];
    return out;
}
int main() {
    ViewUniforms world, other;
    assert(world.updateView(1, 1, 1) && world.updateEyes(1, true));
    assert(!world.updateView(1, 1, 1) && !world.updateEyes(1, true));
    assert(other.updateView(1, 1, 1) && other.updateEyes(1, true));
    assert(world.updateView(1, 1, 3) && !world.updateEyes(1, true)); // Sky
    assert(world.updateView(1, 1, 2) && world.updateEyes(1, false)); // HUD
    assert(world.updateView(0, 0, 0) && !world.updateView(0, 0, 0));
    assert(world.updateView(1, 1, 1) && world.updateEyes(1, true));
    assert(world.updateView(.8f, 1, 1) && world.updateEyes(2, true));
    assert(world.updateView(.8f, .9f, 1) && !world.updateEyes(2, true));
    XrFovf fov{std::atan(-1.f), std::atan(1.f), std::atan(1.f), std::atan(-1.f)};
    XrPosef pose{{0, 0, 0, 1}, {-.032f, 0, 0}};
    Matrix l = projection(pose, fov, {});
    pose.position.x = .032f;
    Matrix r = projection(pose, fov, {});
    assert(near(project(l, 0, 0, -1)[0], .032f));
    assert(near(project(r, 0, 0, -1)[0], -.032f));
    assert(near(project(l, 0, 0, -10)[0], .0032f));
    assert(near(project(l, 0, 0, -.05f)[2], -1));
    pose.position = {1, 2, 3};
    fov.angleLeft = std::atan(-.7f);
    fov.angleDown = std::atan(-.6f);
    Matrix asymmetric = projection(pose, fov, pose.position);
    assert(near(project(asymmetric, -.7f, -.6f, -1)[0], -1));
    assert(near(project(asymmetric, -.7f, -.6f, -1)[1], -1));
    assert(near(project(asymmetric, 1, 1, -1)[0], 1));
    pose.orientation = {0, std::sqrt(.5f), 0, std::sqrt(.5f)};
    Matrix yaw = projection(pose, fov, pose.position);
    assert(near(project(yaw, -1, 0, 0)[3], 1));
    assert(near(project(yaw, -1, 0, 0)[0], project(asymmetric, 0, 0, -1)[0]));
    float x = 1, y = 1;
    float rows[] = {1.25f, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1.001f, -.1f, 0, 0, 1, 0};
    assert(perspective(rows, x, y) && near(x, .8f) && near(y, .5f));
    assert(!screenProjection(rows));
    rows[14] = 0;
    assert(!perspective(rows, x, y) && near(x, .8f) && near(y, .5f));
    assert(!screenProjection(rows));
    rows[15] = 1;
    assert(screenProjection(rows));
    std::string shader = "void main() { gl_Position = vec4(0.0); }";
    addEyeTransform(shader);
    assert(shader.find("uniform highp mat4 fo2Eye") < shader.find("void main()"));
    assert(shader.find("gl_Position = fo2Eye") > shader.find("gl_Position = vec4"));
    auto mv = multiviewSource("#version 100\nattribute vec4 pos; varying vec4 uv;\n" + shader, true);
    assert(mv.find("#version 300 es") == 0 && mv.find("layout(num_views = 2) in;") != std::string::npos);
    assert(mv.find("fo2Eyes[gl_ViewID_OVR]") != std::string::npos);
    assert(mv.find("in vec4 pos; out vec4 uv;") != std::string::npos);
    auto fs = multiviewSource("#version 100\nprecision mediump float; varying vec4 uv;\n"
                              "void main() {gl_FragColor=texture2D(s,uv.xy);}", false);
    assert(fs.find("fo2Color=texture(s,uv.xy)") != std::string::npos);
    assert(fs.find("in vec4 uv;") != std::string::npos);
    std::cout << "Stereo projection and shader tests passed\n";
}
