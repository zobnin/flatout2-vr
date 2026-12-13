#pragma once
#include "stereo.h"
#include <EGL/egl.h>
#include <GLES3/gl3.h>

namespace quest {
void startRenderer(EGLDisplay& display, EGLConfig& config, EGLContext& context, EGLSurface& surface);
// A nonzero return lends both layers of an OpenXR texture array to the GL
// thread. Finish all access before returning it, including on a device reset.
GLuint beginImage(Camera& camera, bool driving);
void finishImage(const Camera& camera, bool valid);
} // namespace quest
