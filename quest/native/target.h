#pragma once
#include "bridge.h"
#include <GLES2/gl2ext.h>
#include <android/log.h>

namespace quest {
// The GL thread owns only the depth texture and FBOs. Colour storage belongs
// to OpenXR except while a session is unavailable (startup or suspension).
class RenderTargets {
    PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC attachViews{};
    GLuint depth{}, scratch{}, both{};
    bool direct{}, stereo{}, checkedViews{};
    int w{}, h{};
    EyeSize allocated{};

    GLuint arrayTexture(GLenum format) const {
        GLuint id{};
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D_ARRAY, id);
        glTexStorage3D(GL_TEXTURE_2D_ARRAY, 1, format, allocated.w, allocated.h, 2);
        glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
        return id;
    }

    void resize(EyeSize size) {
        if (depth && size == allocated) return;
        if (scratch) glDeleteTextures(1, &scratch);
        scratch = 0;
        if (depth) glDeleteTextures(1, &depth);
        allocated = size;
        depth = arrayTexture(GL_DEPTH24_STENCIL8);
        for (int i = 0; i < 2; ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, eye[i]);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, depth, 0, i);
        }
        if (both) {
            glBindFramebuffer(GL_FRAMEBUFFER, both);
            attachViews(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, depth, 0, 0, 2);
            attachViews(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, depth, 0, 0, 2);
            checkedViews = false;
        }
        __android_log_print(ANDROID_LOG_INFO, "FO2VR", "Direct render target %dx%d, Multiview %s",
                            size.w, size.h, both ? "available" : "unavailable, using two draws");
    }

public:
    GLuint texture{}, eye[2]{};
    unsigned singlePass{}, dualPass{};
#ifdef FO2_RACE_TEST
    unsigned previousTwoPass{};
#endif

    bool multiview() const { return stereo && both; }
    GLuint framebuffer() const { return multiview() ? both : eye[0]; }

    void init(int targetWidth, int targetHeight, bool supported) {
        w = targetWidth;
        h = targetHeight;
        glGenFramebuffers(2, eye);
        if (supported) {
            attachViews = reinterpret_cast<PFNGLFRAMEBUFFERTEXTUREMULTIVIEWOVRPROC>(
                eglGetProcAddress("glFramebufferTextureMultiviewOVR"));
            GLint maxViews{};
            glGetIntegerv(GL_MAX_VIEWS_OVR, &maxViews);
            if (attachViews && maxViews >= 2) glGenFramebuffers(1, &both);
        }
    }

    void begin(Camera& camera, bool driving) {
        texture = beginImage(camera, driving);
        direct = texture != 0;
        if (w != width || h != height) {
            if (direct) finishImage(camera, false);
            direct = false;
            camera.stereo = false;
        }
        if (!direct) camera.size = depth ? allocated : EyeSize{w, h};
        resize(camera.size);
        if (!direct) {
            if (!scratch) scratch = arrayTexture(GL_RGBA8);
            texture = scratch;
        }
        stereo = camera.stereo;
        for (int i = 0; i < (stereo ? 2 : 1); ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, eye[i]);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, i);
        }
        if (multiview()) {
            glBindFramebuffer(GL_FRAMEBUFFER, both);
            attachViews(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, 0, 2);
            if (!checkedViews) {
                checkedViews = true;
                // A colour-only FBO can be complete even if depth failed to attach.
                auto views = [](GLenum attachment) {
                    GLint count = 0;
                    glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, attachment,
                        GL_FRAMEBUFFER_ATTACHMENT_TEXTURE_NUM_VIEWS_OVR, &count);
                    return count;
                };
                GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
                if (status != GL_FRAMEBUFFER_COMPLETE || views(GL_COLOR_ATTACHMENT0) != 2 ||
                    views(GL_DEPTH_ATTACHMENT) != 2 || views(GL_STENCIL_ATTACHMENT) != 2) {
                    __android_log_print(ANDROID_LOG_WARN, "FO2VR", "Multiview FBO 0x%x, using two draws", status);
                    glDeleteFramebuffers(1, &both);
                    both = 0;
                }
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer());
    }

    void finish(const Camera& camera, bool valid) {
        if (!texture) return;
        // OpenXR only consumes colour. Discard the race's transient depth
        // and stencil while the drawing FBO is still intact, before a tile
        // renderer has to store both layers to external memory.
        constexpr GLenum transient[] = {GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT};
        if (multiview()) {
            glBindFramebuffer(GL_FRAMEBUFFER, both);
            glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, transient);
            attachViews(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0, 2);
        }
        for (int i = 0; i < (stereo ? 2 : 1); ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, eye[i]);
            if (stereo && !multiview()) glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, transient);
            glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, 0, 0, 0);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (direct) finishImage(camera, valid);
        texture = 0;
    }

    void destroy(const Camera& camera) {
        finish(camera, false);
        glDeleteFramebuffers(2, eye);
        if (both) glDeleteFramebuffers(1, &both);
        if (depth) glDeleteTextures(1, &depth);
        if (scratch) glDeleteTextures(1, &scratch);
        *this = {};
    }
};
} // namespace quest
