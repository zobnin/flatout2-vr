#pragma once
#include "stereo.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace quest {
// Adapted from Saikava/flatout2-vr (Ivan Filatov, MIT). Mirror the cube
// lookup about eye height so the sun glint still comes from the sky.
// Work on the render thread's register cache, without guest D3D queries.
template<class Pipeline, class Program>
inline void commitGlassConstants(Pipeline& pipeline, Program& program) {
    constexpr float glintStrength = .09f;
    std::array<float, 4> worldY, specular;
    std::array<float, 8> tintAndFresnel;
    pipeline.getVSConstantF(5, worldY.data(), 1);
    pipeline.getVSConstantF(22, specular.data(), 1);
    pipeline.getVSConstantF(32, tintAndFresnel.data(), 2);
    const float eyeY = pipeline.getVSConstant(8 * 4 + 1);
    auto up = worldY, glint = specular;
    auto glass = tintAndFresnel;
    for (int i = 0; i < 3; ++i) {
        up[i] = -up[i];
        glint[i] *= glintStrength;
    }
    up[3] = 2 * eyeY - worldY[3];
    // pro_car_window blends with ONE, SRCALPHA. Full transmission (c32.w)
    // and zero Fresnel (c33.xy) leave only the cube alpha glint to add.
    glass[3] = 1.f;
    glass[4] = glass[5] = 0.f;
    pipeline.setVSConstantF(5, up.data(), 1);
    pipeline.setVSConstantF(22, glint.data(), 1);
    pipeline.setVSConstantF(32, glass.data(), 2);
    pipeline.commitShaderConstants(program);
    // Restore the cached registers immediately. The next car may reuse
    // the same program without sending another set of constants.
    pipeline.setVSConstantF(5, worldY.data(), 1);
    pipeline.setVSConstantF(22, specular.data(), 1);
    pipeline.setVSConstantF(32, tintAndFresnel.data(), 2);
}

// Uniforms persist across program switches. Each program needs its own copy
// of the last view and the identity of the last multiview matrix pair.
struct ViewUniforms {
    float tanX{}, tanY{}, mode = -2;
    uint64_t eyeRevision = UINT64_MAX;
    bool tracked{};
    CarClip clip{};

    bool updateView(float x, float y, float nextMode) {
        if (x == tanX && y == tanY && mode == nextMode) return false;
        tanX = x;
        tanY = y;
        mode = nextMode;
        return true;
    }

    // Scenery and smoke can use the same program in the same eye pair.
    bool updateEyes(uint64_t revision, bool sceneRelative, CarClip volume = CarClip::Off) {
        if (eyeRevision == revision && tracked == sceneRelative && clip == volume) return false;
        eyeRevision = revision;
        tracked = sceneRelative;
        clip = volume;
        return true;
    }
};

// Apply the eye transform after MojoShader has finished writing clip coordinates.
// Preserve every other output, including fog and material texture coordinates.
inline void addEyeTransform(std::string& src, bool clipCar = false, bool dashboard = false) {
    src.insert(src.find("void main()"), "uniform highp mat4 fo2Eye;\nuniform highp vec3 fo2View;\n");
    if (dashboard) {
        // Only instrument shaders need the curved surface. fo2View holds
        // the angular origin and the radius in metres. Use the original
        // screen position, including any animation the game has applied.
        src.insert(src.find("void main()"), "uniform highp vec2 fo2BandScale;\n");
        src.insert(src.rfind('}'), R"(
    highp vec2 angle = fo2View.xy + fo2BandScale * (gl_Position.xy / gl_Position.w);
    highp vec3 direction = vec3(sin(angle.x) * cos(angle.y), sin(angle.y), -cos(angle.x) * cos(angle.y));
    gl_Position = fo2Eye * vec4(fo2View.z * direction, 1.0);
    // Bias the depth 15 mm towards the eye without changing disparity.
    // The wheel and hands still occlude the dashboard.
    if (gl_Position.w > 0.015)
        gl_Position.z = gl_Position.w + (gl_Position.z - gl_Position.w) * gl_Position.w / (gl_Position.w - 0.015);
)");
        return;
    }
    if (clipCar) {
        // Use the same view-space position as the eye transform, with D3D's +Z.
        src.insert(src.find("void main()"), "uniform highp mat4 fo2CarClip;\nvarying highp vec3 fo2CarClipPos;\n");
        src.insert(src.rfind('}'), "\n    fo2CarClipPos = (fo2CarClip * vec4(gl_Position.xy * fo2View.xy, gl_Position.w, 1.0)).xyz;\n");
    }
    src.insert(src.rfind('}'), R"(
    if (fo2View.z > 0.5) {
        if (fo2View.z < 1.5 || fo2View.z > 2.5) {
            // The sky is a direction at infinity. Preserve head rotation,
            // but never translate it with the viewer or either eye.
            bool sky = fo2View.z > 2.5;
            gl_Position = fo2Eye * vec4(gl_Position.xy * fo2View.xy, -gl_Position.w, sky ? 0.0 : 1.0);
            // A sky face can span both sides of the eye plane. Keep it
            // midway between the depth clip planes even at grazing angles.
            // Depth testing and writes are off for this background pass.
            if (sky) gl_Position.z = 0.0;
        } else {
            // The ordinary HUD uses a flat panel. Keep its original depth.
            vec4 hud = fo2Eye * vec4(gl_Position.xy * vec2(0.96, 0.72),
                                     -2.0 * gl_Position.w, gl_Position.w);
            hud.z = gl_Position.z * (hud.w / gl_Position.w);
            gl_Position = hud;
        }
    } else if (fo2View.z < -0.5) {
        // The fade covers each eye in clip space, even during a
        // head turn. Snap its four corners past D3D's half-pixel offset.
        gl_Position.xy = sign(gl_Position.xy) * gl_Position.w;
    }
)");
}

// Interpolate the position, not the distance to the box. A single grass
// triangle or smoke quad can cross the cabin with all vertices outside.
inline void addCarClip(std::string& src) {
    src.insert(src.find("void main()"), "varying highp vec3 fo2CarClipPos;\n");
    src.insert(src.rfind('}'), "\n    if (all(lessThan(abs(fo2CarClipPos), vec3(1.0)))) discard;\n");
}

// Both the fixed function generator and the game's MojoShader translator
// produce ES 1.00. Upgrade the final pair together, after all D3D-specific
// edits. Keep the original sources for offscreen draws and the fallback.
inline std::string multiviewSource(std::string src, bool vertex) {
    auto replace = [&](std::string_view from, std::string_view to) {
        for (size_t at = 0; (at = src.find(from, at)) != std::string::npos; at += to.size())
            src.replace(at, from.size(), to);
    };
    replace("#version 100", "#version 300 es");
    replace("varying ", vertex ? "out " : "in ");
    replace("attribute ", "in ");
    replace("texture2DProj(", "textureProj(");
    replace("texture2DLod(", "textureLod(");
    replace("textureCubeLod(", "textureLod(");
    replace("texture2D(", "texture(");
    replace("textureCube(", "texture(");
    if (vertex) {
        replace("#version 300 es", "#version 300 es\n#extension GL_OVR_multiview2 : require\n"
                                   "layout(num_views = 2) in;");
        replace("uniform highp mat4 fo2Eye;", "uniform highp mat4 fo2Eyes[2];\n"
                                             "#define fo2Eye fo2Eyes[gl_ViewID_OVR]");
    } else {
        replace("#extension GL_EXT_frag_depth : enable", "");
        replace("gl_FragDepthEXT", "gl_FragDepth");
        replace("gl_FragColor", "fo2Color");
        replace("gl_FragData[0]", "fo2Color");
        replace("precision mediump float;", "precision mediump float;\n"
                                            "layout(location = 0) out mediump vec4 fo2Color;");
    }
    return src;
}
} // namespace quest
