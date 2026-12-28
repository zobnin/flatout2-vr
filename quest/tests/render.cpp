// GPU smoke test for the actual final vertex transform. Uses Mesa surfaceless EGL on Linux.
#include "stereo.h"
#include "vertex.h"
#include "visibility.h"
#include "particles.h"
#include "cockpit.h"
#include "dashboard.h"
#include "anisotropy.h"
#include "alpha_test.h"
#include "handoff.h"
#include "fps.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <cassert>
#include <iostream>
#include <string_view>
#include <thread>
#include <vector>

using namespace quest;

static void testGlassConstants() {
    using Registers = std::array<float, 34 * 4>;
    struct Pipeline {
        Registers vs{};
        float getVSConstant(unsigned i) const { return vs.at(i); }
        void getVSConstantF(unsigned i, float* data, unsigned count) const {
            std::copy_n(&vs.at(i * 4), count * 4, data);
        }
        void setVSConstantF(unsigned i, const float* data, unsigned count) {
            std::copy_n(data, count * 4, &vs.at(i * 4));
        }
        void commitShaderConstants(Registers& program) const { program = vs; }
    } pipeline;
    for (unsigned i = 0; i < pipeline.vs.size(); ++i) pipeline.vs[i] = i * .01f;
    pipeline.vs[8 * 4 + 1] = 1.6f;
    pipeline.vs[32 * 4 + 3] = .75f;
    pipeline.vs[33 * 4] = .25f;
    pipeline.vs[33 * 4 + 1] = .5f;
    const auto original = pipeline.vs;
    auto expected = original;
    for (int i = 0; i < 3; ++i) {
        expected[5 * 4 + i] *= -1;
        expected[22 * 4 + i] *= .09f;
    }
    expected[5 * 4 + 3] = 3.2f - original[5 * 4 + 3];
    expected[32 * 4 + 3] = 1.f;
    expected[33 * 4] = expected[33 * 4 + 1] = 0.f;
    Registers program;
    for (int pane = 0; pane < 2; ++pane) {
        commitGlassConstants(pipeline, program);
        for (unsigned i = 0; i < program.size(); ++i)
            assert(std::abs(program[i] - expected[i]) < .00001f);
        assert(pipeline.vs == original);
    }
    pipeline.commitShaderConstants(program);
    assert(program == original);
    std::cout << "Clear cockpit glass, sun glints and register restoration passed\n";
}

GLuint compile(GLenum type, const std::string& source) {
    const char* str = source.c_str();
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &str, nullptr);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char error[1024]{};
        glGetShaderInfoLog(shader, sizeof(error), nullptr, error);
        std::cerr << error << '\n';
        std::abort();
    }
    return shader;
}

static void testAnisotropy() {
    assert(textureAnisotropy(false) == 1.f);
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    bool supported = false;
    for (GLint i = 0; i < n; ++i) {
        const auto* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, i));
        if (std::string_view(name) == "GL_EXT_texture_filter_anisotropic") supported = true;
    }
    if (!supported) {
        std::cout << "Anisotropy extension absent, checked fallback only\n";
        return;
    }
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexStorage2D(GL_TEXTURE_2D, 3, GL_RGBA8, 4, 4);
    GLfloat cached = 1.f, actual = 0.f, limit = 0.f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &limit);
    const GLfloat level = textureAnisotropy(true);
    assert(level == std::min(8.f, limit));
    assert(!applyAnisotropy(GL_TEXTURE_CUBE_MAP, false, GL_LINEAR_MIPMAP_LINEAR, level, cached));
    assert(!applyAnisotropy(GL_TEXTURE_2D, true, GL_LINEAR_MIPMAP_LINEAR, level, cached));
    for (GLint filter : {GL_LINEAR_MIPMAP_LINEAR, GL_LINEAR_MIPMAP_NEAREST}) {
        assert(applyAnisotropy(GL_TEXTURE_2D, false, filter, level, cached));
        assert(!applyAnisotropy(GL_TEXTURE_2D, false, filter, level, cached));
        glGetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &actual);
        assert(actual == level);
        assert(applyAnisotropy(GL_TEXTURE_2D, false, GL_LINEAR, level, cached));
        glGetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &actual);
        assert(actual == 1.f && glGetError() == GL_NO_ERROR);
    }
    glDeleteTextures(1, &tex);
    std::cout << "GLES anisotropy " << level << "x and sampler reset passed\n";
}

static void testPacing(EGLDisplay display, EGLConfig config, EGLContext share) {
    FrameRate rate;
    assert(!rate.tick(0, true, true));
    constexpr int64_t second = 1000000000;
    for (int i = 1; i <= 72; ++i) {
        auto sample = rate.tick(second * i / 72, true, i % 6 != 0);
        if (i < 72) assert(!sample);
        else assert(sample && sample->fps() == 60 && sample->repeats == 12);
    }
    assert(!rate.tick(2 * second, false, true)); // Menu starts its own window.
    rate.reset();
    assert(!rate.tick(10 * second, false, true));
    for (int i = 1; i < 72; ++i) assert(!rate.tick(10 * second + second * i / 72, false, true));
    auto sample = rate.tick(11 * second, false, true);
    assert(sample && sample->fps() == 72 && !sample->repeats);

    FrameHandoff frames;
    frames.start();
    assert(!frames.take());
    GLuint fbo, textures[3];
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glGenTextures(3, textures);
    for (auto texture : textures) {
        glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, GL_RGBA8, 1, 1, 2);
    }
    constexpr int pairs = 48;
    std::thread producer([&] {
        EGLint size[] = {EGL_WIDTH, 2, EGL_HEIGHT, 1, EGL_NONE};
        EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        auto surface = eglCreatePbufferSurface(display, config, size);
        auto context = eglCreateContext(display, config, share, version);
        assert(eglMakeCurrent(display, surface, surface, context));
        Camera camera{};
        for (int i = 1; i <= pairs; ++i) {
            const auto texture = frames.begin(camera);
            assert(texture == textures[i % 3]);
            assert(camera.stereo && camera.displayTime == i);
            camera.pose[0].position.x = float(i);
            uint8_t pixels[8] = {uint8_t(i), 0, 0, 255, 0, uint8_t(i + 100), 0, 255};
            glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
            glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, 1, 1, 2, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
            frames.finish(camera, true);
        }
        assert(!frames.begin(camera)); // Shutdown wakes a renderer waiting for another image.
        assert(glGetError() == GL_NO_ERROR);
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(display, context);
        eglDestroySurface(display, surface);
    });
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (int i = 1; i <= pairs; ++i) {
        Camera prediction{};
        prediction.stereo = true;
        prediction.displayTime = i;
        frames.offer(textures[i % 3], prediction);
        prediction.displayTime = i + 1;
        auto done = frames.take(until);
        assert(done && done->camera.displayTime == i);
        assert(done->timing.prepareMs >= 0 && done->timing.readyMs >= 0 && done->timing.renderWaitMs >= 0);
        assert(done->valid && done->camera.stereo && done->camera.pose[0].position.x == i);
        assert(done->texture == textures[i % 3]);
        uint8_t result[8]{};
        for (int eye = 0; eye < 2; ++eye) {
            glFramebufferTextureLayer(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, done->texture, 0, eye);
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, result + eye * 4);
        }
        assert(glGetError() == GL_NO_ERROR && result[0] == i && result[5] == i + 100);
    }
    frames.stop();
    producer.join();
    assert(!frames.take() && !frames.timeoutCount());
    frames.start();
    Camera camera{};
    frames.offer(textures[0], camera);
    assert(frames.withdraw());
    assert(!frames.begin(camera) && frames.timeoutCount() == 1);
    frames.offer(textures[1], camera);
    assert(frames.begin(camera) == textures[1]);
    assert(!frames.take(FrameHandoff::Clock::now()));
    assert(!frames.withdraw());
    frames.finish({}, false);
    assert(frames.withdraw() && !frames.take());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glDeleteTextures(3, textures);
    glDeleteFramebuffers(1, &fbo);
    std::cout << "FPS windows, shared texture and pose, timeout and shutdown passed\n";
}

static GLuint linkProgram(const std::string& vs, const std::string& fs) {
    GLuint program = glCreateProgram();
    for (GLuint shader : {compile(GL_VERTEX_SHADER, vs), compile(GL_FRAGMENT_SHADER, fs)}) {
        glAttachShader(program, shader);
        glDeleteShader(shader);
    }
    glBindAttribLocation(program, 0, "pos");
    glLinkProgram(program);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    assert(linked);
    return program;
}

static void testAlphaRange(const std::string& vs) {
    static_assert(useAlphaRange(), "The regular Quest build must use precomputed thresholds");
    // One pixel per (alpha, reference) pair for every D3DCMPFUNC.
    std::string fs = "#version 100\nprecision mediump float; uniform vec4 u_alphaTest;\n"
                     "void main(){ gl_FragColor=vec4(1.,1.,1.,floor(gl_FragCoord.x)/255.);";
    const auto program = linkProgram(vs, fs + alphaTest + "}");
    glUseProgram(program);
    const auto loc = glGetUniformLocation(program, "u_alphaTest");
    const float triangle[] = {-1,-1, 3,-1, -1,3};
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, triangle);
    std::vector<uint8_t> pixels(256 * 256 * 4);
    for (unsigned func = 0; func <= 8; ++func) {
        glClear(GL_COLOR_BUFFER_BIT);
        for (int ref = 0; ref < 256; ++ref) {
            const auto range = alphaRange(func, ref);
            glUniform4f(loc, range[0], range[1], range[2], 0.f);
            glViewport(0, ref, 256, 1);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glReadPixels(0, 0, 256, 256, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        assert(glGetError() == GL_NO_ERROR);
        for (int r = 0; r < 256; ++r) for (int a = 0; a < 256; ++a) {
            const bool pass[] = {true, false, a < r, a == r, a <= r, a > r, a != r, a >= r, true};
            assert((pixels[4 * (256*r+a)] != 0) == pass[func]);
        }
    }
    glDeleteProgram(program);
    std::cout << "GLES alpha comparisons for every 8-bit value and reference passed\n";
}

static void testCarClip(std::string vs, std::string fs) {
    addEyeTransform(vs, true);
    addCarClip(fs);
    const auto mv = multiviewSource(fs, false);
    assert(mv.find("in highp vec3 fo2CarClipPos;") != std::string::npos);
    assert(multiviewSource(vs, true).find("out highp vec3 fo2CarClipPos;") != std::string::npos);
    const auto program = linkProgram(vs, fs);
    glUseProgram(program);
    // Driver 25 cm left of centre in a one-metre-wide cabin.
    const Matrix car{1,0,0,0, 0,1,0,0, 0,0,1,0, 10,2,5,1};
    auto camera = car;
    camera[12] -= .25f;
    const auto clipLoc = glGetUniformLocation(program, "fo2CarClip");
    assert(clipLoc != -1);
    glUniform3f(glGetUniformLocation(program, "fo2View"), 1.25f, 1.5f, 1);
    glClearColor(0, 0, 0, 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    const float a = std::atan(1.f);
    ViewUniforms uniforms;
    for (auto clip : {CarClip::Body, CarClip::Cabin}) {
        const auto box = cockpit::clipTransform(car, camera, {{0,0,0}, {.7f,.4f,2}},
                                                {{0,.2f,0}, {.33f,.2f,.6f}}, clip);
        // Both passes share a program and eye revision.
        assert(uniforms.updateEyes(1, true, clip));
        glUniformMatrix4fv(clipLoc, 1, GL_FALSE, box.data());
        assert(!uniforms.updateEyes(1, true, clip));
        const bool scenery = clip == CarClip::Body;
        const float alpha = scenery ? 1.f : .5f;
        glUniform4f(glGetUniformLocation(program, "colour"), 1, 1, 1, alpha);
        for (float lean : {0.f, .2f}) for (float z : {.8f, 1.2f, 2.17f, 2.19f}) {
            // Cross the doors, the hood, its overhang and the road just beyond.
            const GLfloat quad[]{-2,-2,0,z, 2,-2,0,z, -2,2,0,z, 2,2,0,z};
            glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, quad);
            glClear(GL_COLOR_BUFFER_BIT);
            for (int eye : {0, 1}) {
                const float x = lean + (eye ? .032f : -.032f);
                const auto m = projection({{0,0,0,1}, {x,0,0}}, {-a,a,a,-a}, {});
                glViewport(eye*256, 0, 256, 256);
                glUniformMatrix4fv(glGetUniformLocation(program, "fo2Eye"), 1, GL_FALSE, m.data());
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                uint8_t row[256 * 4];
                glReadPixels(eye*256, 128, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
                for (int i = 0; i < 256; ++i) {
                    const float carX = -.25f + x + (i - 127.5f) * z / 128;
                    const bool clipped = scenery ? z < 2.18f && std::abs(carX) < .7f
                                                 : z < 1.f && std::abs(carX) < .5f;
                    assert(std::abs(row[4*i] - (clipped ? 0.f : 255.f * alpha)) <= 1);
                }
            }
        }
    }
    glDisable(GL_BLEND);
    glDeleteProgram(program);
    assert(glGetError() == GL_NO_ERROR);
    std::cout << "GLES hood and cabin clipping, translucent effects, both eyes and leaning passed\n";
}

static void testDashboard(std::string vs, const std::string& fs) {
    using namespace quest::dashboard;
    addEyeTransform(vs, false, true);
    const auto program = linkProgram(vs, fs);
    glUseProgram(program);
    const Band band{0, -9.14f*rad, .65f, false}; // gauges centred at eye height
    const auto a = band.angles(Gauges);
    glUniform2f(glGetUniformLocation(program, "fo2BandScale"), a[0], a[1]);
    glUniform3f(glGetUniformLocation(program, "fo2View"), a[2], a[3], band.radius);
    glUniform4f(glGetUniformLocation(program, "colour"), 1, 1, 1, 1);
    const GLfloat quad[] = {.42f,-1,0,1, 1,-1,0,1, .42f,-.29f,0,1, 1,-.29f,0,1};
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, quad);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    const float f = std::atan(1.f);
    auto draw = [&](float lean, float yaw, float occluder, bool visible) {
        glClearDepthf(1.f - nearPlane/occluder);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        for (int eye : {0, 1}) {
            glViewport(eye*256, 0, 256, 256);
            const float x = lean + (eye ? .032f : -.032f);
            XrPosef pose{{0,std::sin(yaw/2),0,std::cos(yaw/2)}, {x,0,0}};
            auto m = projection(pose, {-f,f,f,-f}, {});
            glUniformMatrix4fv(glGetUniformLocation(program, "fo2Eye"), 1, GL_FALSE, m.data());
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            uint8_t row[256*4];
            glReadPixels(eye*256, 128, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
            unsigned pixels = 0, sum = 0;
            for (unsigned i = 0; i < 256; ++i)
                if (row[i*4]) { ++pixels; sum += i; }
            if (!visible) { assert(!pixels); continue; }
            float angle = std::atan2(band.radius*std::sin(-.75f*rad)-x, band.radius*std::cos(-.75f*rad));
            assert(pixels > 16 && std::abs(float(sum)/pixels - (127.5f + 128*std::tan(angle+yaw))) < 1.5f);
        }
    };
    draw(0,0,.45f,false); // wheel
    draw(0,0,.65f,true);  // surface of the dash
    draw(.1f,.3f,1,true); // turn and lean
    draw(0,3.14f,1,false);
    glDisable(GL_DEPTH_TEST);
    glClearDepthf(1);
    glDeleteProgram(program);
    assert(glGetError() == GL_NO_ERROR);
    std::cout << "GLES dashboard depth, stereo disparity, head movement and occlusion passed\n";
}

static void testSkyDisc(GLuint program) {
    // A turned car faces +X. The moon is ahead at the start of the sweep.
    const Matrix seat{0,0,-1,0, 0,1,0,0, 1,0,0,0, 200,7,-150,1};
    const GLfloat quad[] = {-1,-1,0,1, 1,-1,0,1, -1,1,0,1, 1,1,0,1};
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, quad);
    glClearColor(0, 0, 0, 1);
    for (float degrees : {8.f, 25.f, 30.f}) {
        const float radius = degrees * .5f * .017453293f;
        for (float yaw : {-.68f, 0.f, .45f, .82f}) {
            Camera camera{};
            camera.stereo = true;
            for (int i : {0, 1}) {
                camera.pose[i] = {{0, std::sin(yaw/2), 0, std::cos(yaw/2)},
                                  {i ? .19f : .126f, .08f, -.1f}};
                camera.fov[i] = {i ? -.82f : -.98f, i ? .98f : .82f, .9f, -.9f};
            }
            auto disc = sceneView(camera);
            disc.sky = true;
            assert(particles::skyDiscView(disc, seat, {500,0,0}, 2*radius));
            setRenderScene(disc);
            glUniform3f(glGetUniformLocation(program, "fo2View"), disc.tanX, disc.tanY, stereoViewMode(true));
            glClear(GL_COLOR_BUFFER_BIT);
            for (int i : {0, 1}) {
                glViewport(i * 256, 0, 256, 256);
                const auto fov = camera.fov[i];
                auto m = relativeEye(projection(camera.pose[i], fov, {}), disc.rotation);
                glUniformMatrix4fv(glGetUniformLocation(program, "fo2Eye"), 1, GL_FALSE, m.data());
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                uint8_t row[256 * 4];
                glReadPixels(i * 256, 128, 256, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
                assert(glGetError() == GL_NO_ERROR);
                // Each eye sees a different number of pixels. The two edges
                // must still subtend the same angle, including partial clips.
                const float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
                for (int x = 0; x < 256; ++x) {
                    const float angle = std::atan(l + (r-l) * (x+.5f)/256);
                    const float distance = std::abs(angle-yaw);
                    if (std::abs(distance-radius) > .0001f)
                        assert(bool(row[x*4]) == (distance < radius));
                }
            }
        }
    }
    setRenderScene({});
    std::cout << "GLES moon and sun angular size, stereo and edge clipping passed\n";
}

static void testViewportFade(GLuint program) {
    // Inset the left and top edges by a pixel to expose any uncovered seam.
    const GLfloat quad[] = {-.992f,-1,0,1, 1,-1,0,1, -.992f,.992f,0,1, 1,.992f,0,1};
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, quad);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    std::vector<uint8_t> pixels(512 * 256 * 4);
    auto drawQuad = [&](bool fade, float colour, float alpha, float yaw) {
        viewportFade = fade;
        const float background = 1.f - colour;
        glClearColor(background, background, background, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glUniform4f(glGetUniformLocation(program, "colour"), colour, colour, colour, alpha);
        glUniform3f(glGetUniformLocation(program, "fo2View"), 1, 1, stereoViewMode(true));
        for (int eye : {0, 1}) {
            glViewport(eye * 256, 0, 256, 256);
            XrPosef pose{{0, std::sin(yaw / 2), 0, std::cos(yaw / 2)},
                         {eye ? .14f : .076f, .05f, -.11f}};
            auto m = projection(pose, {-.92f, .81f, .85f, -.86f}, {});
            glUniformMatrix4fv(glGetUniformLocation(program, "fo2Eye"), 1, GL_FALSE, m.data());
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        glReadPixels(0, 0, 512, 256, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        assert(glGetError() == GL_NO_ERROR);
    };
    for (float yaw : {0.f, 1.57f, 3.14f}) {
        // Race transitions can fade to black or flash white. Test each
        // against the opposite background so uncovered edges are visible.
        for (float colour : {0.f, 1.f}) {
            for (float alpha : {0.f, .5f, 1.f, .25f, 0.f}) {
                drawQuad(true, colour, alpha, yaw);
                const float expected = 255.f * (colour == 1.f ? alpha : 1.f - alpha);
                for (size_t i = 0; i < pixels.size(); i += 4)
                    for (size_t channel = 0; channel < 3; ++channel)
                        assert(std::abs(pixels[i + channel] - expected) <= 1.f);
            }
        }
        // The next ordinary HUD quad must still occupy just the flat panel.
        drawQuad(false, 0, 1, 0);
        for (int eye : {0, 1}) {
            const auto* row = pixels.data() + (128 * 512 + eye * 256) * 4;
            assert(row[0] == 255 && row[128 * 4] == 0 && row[255 * 4] == 255);
        }
    }
    glDisable(GL_BLEND);
    std::cout << "GLES black fade and white flash coverage, alpha and HUD restoration passed\n";
}

int main() {
    auto display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    assert(eglInitialize(display, nullptr, nullptr));
    EGLint attrs[] = {EGL_RENDERABLE_TYPE,
                      EGL_OPENGL_ES3_BIT,
                      EGL_SURFACE_TYPE,
                      EGL_PBUFFER_BIT,
                      EGL_RED_SIZE,
                      8,
                      EGL_DEPTH_SIZE,
                      24,
                      EGL_NONE};
    EGLConfig config{};
    EGLint count;
    assert(eglChooseConfig(display, attrs, &config, 1, &count) && count == 1);
    EGLint size[] = {EGL_WIDTH, 512, EGL_HEIGHT, 256, EGL_NONE};
    EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    auto surface = eglCreatePbufferSurface(display, config, size);
    auto context = eglCreateContext(display, config, EGL_NO_CONTEXT, version);
    assert(eglMakeCurrent(display, surface, surface, context));
    testGlassConstants();
    testAnisotropy();
    testPacing(display, config, context);
    std::string vs = "#version 100\nattribute vec4 pos;\nvoid main() { gl_Position=pos; }";
    std::string fs = "#version 100\nprecision mediump float; uniform vec4 colour;"
                     "void main(){gl_FragColor=colour;}";
    glEnableVertexAttribArray(0);
    testAlphaRange(vs);
    testCarClip(vs, fs);
    testDashboard(vs, fs);
    addEyeTransform(vs);
    assert(vs.find("fo2CarClip") == std::string::npos);
    auto program = linkProgram(vs, fs);
    glUseProgram(program);
    glUniform4f(glGetUniformLocation(program, "colour"), 1, 1, 1, 1);
    GLfloat vertices[] = {-.1f, -.1f, 0, 1, .1f, -.1f, 0, 1, 0, .1f, 0, 1};
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, vertices);
    auto draw = [&](int eye, float mode, float headX, bool turned = false) {
        glViewport(eye * 256, 0, 256, 256);
        const float a = std::atan(1.f);
        const float x = headX + (eye ? .032f : -.032f);
        XrPosef pose{{0, 0, 0, 1}, {x, 0, 0}};
        if (turned) pose = {{0, std::sqrt(.5f), 0, std::sqrt(.5f)}, {0, 0, -x}};
        auto m = projection(pose, {-a, a, a, -a}, {});
        if (turned) {
            Camera camera{};
            camera.stereo = true;
            camera.pose[0] = camera.pose[1] = pose;
            camera.fov[0] = camera.fov[1] = {-a, a, a, -a};
            m = relativeEye(m, sceneView(camera).rotation);
        }
        glUniformMatrix4fv(glGetUniformLocation(program, "fo2Eye"), 1, GL_FALSE, m.data());
        glUniform3f(glGetUniformLocation(program, "fo2View"), 1, 1, mode);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    };
    // Lean right and then return to the menu. The 2 m HUD should move half
    // as far as the 1 m triangle. Mono draws should ignore both eye poses.
    for (float headX : {0.f, .125f})
        // With the game already facing 90 degrees left the triangle directly
        // in front of its camera must have the same disparity as at zero yaw.
        for (auto [mode, turned] : {std::pair{1, false}, {1, true}, {2, false}, {0, false}}) {
            glClear(GL_COLOR_BUFFER_BIT);
            draw(0, mode, headX, turned);
            draw(1, mode, headX, turned);
            uint8_t row[512 * 4];
            glReadPixels(0, 128, 512, 1, GL_RGBA, GL_UNSIGNED_BYTE, row);
            assert(glGetError() == GL_NO_ERROR);
            for (int eye : {0, 1}) {
                int sum = 0, n = 0;
                for (int x = 0; x < 256; ++x)
                    if (row[(x + 256 * eye) * 4]) {
                        sum += x;
                        ++n;
                    }
                float expected = 127.5f;
                if (mode) expected += 128.f * ((eye ? -.032f : .032f) - headX) / mode;
                assert(n > 0 && std::abs(float(sum) / n - expected) < 1);
                assert(mode == 2 ? n <= 7 : n >= 11);
            }
        }
    std::cout << "GLES mono, stereo, 90 degree turn and HUD disparity passed\n";
    testSkyDisc(program);
    testViewportFade(program);
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
}
