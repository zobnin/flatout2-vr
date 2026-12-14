#include "stereo.h"
#include "vertex.h"
#include "dashboard.h"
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
static void testInstruments() {
    using namespace quest::dashboard;
    Band band{0, -.4f, .68f, false};
    for (bool arena : {false, true}) {
        band.arena = arena;
        for (auto card : {Gauges, Position, Lap, Map, Rival}) {
            const auto& instrument = band.layout()[card];
            const auto& s = instrument.source;
            const auto a = band.angles(card);
            assert(near(a[2]+a[0]*(2*s.left-1), instrument.left*rad));
            assert(near(a[2]+a[0]*(2*s.right-1), instrument.right*rad));
            assert(near(a[3]+a[1]*(1-2*s.top), band.elevation+instrument.top*rad));
            assert(near(a[3]+a[1]*(1-2*s.bottom), band.elevation+instrument.bottom*rad));
        }
        assert(band.classify({.43f,.3f,.57f,.52f}, false) == Panel); // countdown
        assert(band.classify({.03f,.80f,.18f,.91f}, false) == Rival);
        assert(band.classify({.70f,.55f,.85f,.8f}, true) == Gauges);
        assert(band.classify({.25f,.70f,.40f,.9f}, true) == Rival);
        assert(band.classify({.25f,.20f,.40f,.3f}, true) == Panel);
    }
    assert(band.classify({.03f,.42f,.35f,.9f}, false) == Map);
    assert(band.classify({.62f,.78f,.98f,.97f}, false) == Gauges);
    band.arena = false;
    // Mixed texture batch. Two glyphs of the same word stay together.
    float sprites[6][4][6]{};
    const Rect boxes[] = {{.03f,0,.1f,.1f}, {.11f,0,.2f,.1f}, {.7f,0,.9f,.1f},
                          {.01f,.58f,.22f,.84f}, {.75f,.7f,1,1}, {.43f,.3f,.57f,.52f}};
    for (unsigned i = 0; i < 6; ++i)
        for (unsigned k = 0; k < 4; ++k) {
            sprites[i][k][0] = (k & 1 ? boxes[i].right : boxes[i].left) * width;
            sprites[i][k][1] = (k & 2 ? boxes[i].bottom : boxes[i].top) * height;
        }
    unsigned draws = 0, indices = 0;
    const Card expected[] = {Position, Lap, Map, Gauges, Panel};
    drawSprites(band, false, reinterpret_cast<const uint8_t*>(sprites), 6,
                [&](Card c, unsigned start, unsigned n) {
        assert(draws < 5 && c == expected[draws] && start == indices && n == (draws ? 6 : 12));
        ++draws;
        indices += n;
    });
    assert(draws == 5 && indices == 36);
    // A second map icon crosses into the rival area at the lower edge.
    for (auto& v : sprites[4]) { v[0] = .1f*width; v[1] = .8f*height; }
    drawSprites(band, false, reinterpret_cast<const uint8_t*>(sprites+3), 2,
                [&](Card c, unsigned start, unsigned n) {
        assert(c == Map && start == 0 && n == 12);
        ++draws;
    });
    assert(draws == 6);
}
int main() {
    testInstruments();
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
