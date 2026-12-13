#pragma once

#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <algorithm>

namespace quest {
inline GLfloat textureAnisotropy(bool supported) {
    if (!supported) return 1.f;
    GLfloat limit = 1.f;
    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &limit);
    return std::min(8.f, limit);
}

// The same GL texture can later be sampled without mips. Restore its default
// in that case, and avoid state changes on repeated draws with the same sampler.
inline bool applyAnisotropy(GLenum target, bool renderTarget, GLint minFilter, GLfloat level, GLfloat& cached) {
    if (target != GL_TEXTURE_2D || renderTarget || level <= 1.f) return false;
    const bool filtered = minFilter == GL_LINEAR_MIPMAP_LINEAR || minFilter == GL_LINEAR_MIPMAP_NEAREST;
    const GLfloat value = filtered ? level : 1.f;
    if (cached == value) return false;
    glTexParameterf(target, GL_TEXTURE_MAX_ANISOTROPY_EXT, value);
    cached = value;
    return true;
}
} // namespace quest
