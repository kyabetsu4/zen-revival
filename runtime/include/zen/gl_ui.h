#pragma once

#ifdef __ANDROID__
#include <GLES2/gl2.h>
#else
#include <GL/gl.h>
#endif

#include <cstdint>

namespace zen {

struct UiVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

// Cross-platform 2D UI quad/triangle renderer (Desktop GL 2.1 on Linux, OpenGL ES 2.0 on Android).
void ui_begin_frame(int win_w, int win_h, float logical_w, float logical_h);
void ui_draw_quad(const UiVertex verts[4], GLuint tex = 0);
void ui_end_frame();
void ui_reset_gl();

} // namespace zen
