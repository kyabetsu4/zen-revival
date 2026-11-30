#include "zen/gl_ui.h"

#include <cstdio>

namespace zen {

#ifdef __ANDROID__

namespace {

GLuint g_ui_prog = 0;
GLint g_loc_proj = -1;
GLint g_loc_use_tex = -1;
GLint g_loc_tex = -1;
GLint g_attr_pos = -1;
GLint g_attr_uv = -1;
GLint g_attr_col = -1;
float g_proj[16] = {};

constexpr const char* kUiVert = R"GLSL(
attribute vec2 aPos;
attribute vec2 aUV;
attribute vec4 aCol;
uniform mat4 uProj;
varying vec2 vUV;
varying vec4 vCol;
void main() {
    vUV = aUV;
    vCol = aCol;
    gl_Position = uProj * vec4(aPos, 0.0, 1.0);
}
)GLSL";

constexpr const char* kUiFrag = R"GLSL(
precision mediump float;
uniform sampler2D uTex;
uniform float uUseTex;
varying vec2 vUV;
varying vec4 vCol;
void main() {
    vec4 t = mix(vec4(1.0), texture2D(uTex, vUV), uUseTex);
    gl_FragColor = t * vCol;
}
)GLSL";

void ensure_ui_program() {
    if (g_ui_prog) return;
    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512] = {};
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            std::fprintf(stderr, "[GL_UI] Shader compile error: %s\n", log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };
    GLuint vs = compile(GL_VERTEX_SHADER, kUiVert);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kUiFrag);
    if (!vs || !fs) return;
    g_ui_prog = glCreateProgram();
    glAttachShader(g_ui_prog, vs);
    glAttachShader(g_ui_prog, fs);
    glLinkProgram(g_ui_prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    g_loc_proj = glGetUniformLocation(g_ui_prog, "uProj");
    g_loc_use_tex = glGetUniformLocation(g_ui_prog, "uUseTex");
    g_loc_tex = glGetUniformLocation(g_ui_prog, "uTex");
    g_attr_pos = glGetAttribLocation(g_ui_prog, "aPos");
    g_attr_uv = glGetAttribLocation(g_ui_prog, "aUV");
    g_attr_col = glGetAttribLocation(g_ui_prog, "aCol");
}

} // namespace

void ui_begin_frame(int win_w, int win_h, float logical_w, float logical_h) {
    ensure_ui_program();
    glViewport(0, 0, win_w, win_h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glClearColor(0.03f, 0.04f, 0.06f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // Ortho (0..logical_w, logical_h..0)
    for (int i = 0; i < 16; ++i) g_proj[i] = 0.0f;
    g_proj[0] = 2.0f / logical_w;
    g_proj[5] = -2.0f / logical_h;
    g_proj[10] = -1.0f;
    g_proj[12] = -1.0f;
    g_proj[13] = 1.0f;
    g_proj[15] = 1.0f;

    glUseProgram(g_ui_prog);
    glUniformMatrix4fv(g_loc_proj, 1, GL_FALSE, g_proj);
    glUniform1i(g_loc_tex, 0);
}

void ui_draw_quad(const UiVertex verts[4], GLuint tex) {
    if (!g_ui_prog) return;
    UiVertex tris[6] = {
        verts[0], verts[1], verts[2],
        verts[0], verts[2], verts[3],
    };
    if (tex != 0) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glUniform1f(g_loc_use_tex, 1.0f);
    } else {
        glUniform1f(g_loc_use_tex, 0.0f);
    }
    glEnableVertexAttribArray(g_attr_pos);
    glEnableVertexAttribArray(g_attr_uv);
    glEnableVertexAttribArray(g_attr_col);
    glVertexAttribPointer(g_attr_pos, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex), &tris[0].x);
    glVertexAttribPointer(g_attr_uv,  2, GL_FLOAT, GL_FALSE, sizeof(UiVertex), &tris[0].u);
    glVertexAttribPointer(g_attr_col, 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex), &tris[0].r);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glDisableVertexAttribArray(g_attr_pos);
    glDisableVertexAttribArray(g_attr_uv);
    glDisableVertexAttribArray(g_attr_col);
}

void ui_end_frame() {
    glUseProgram(0);
}

void ui_reset_gl() {
    if (g_ui_prog) {
        glDeleteProgram(g_ui_prog);
        g_ui_prog = 0;
    }
}

#else

void ui_begin_frame(int win_w, int win_h, float logical_w, float logical_h) {
    glViewport(0, 0, win_w, win_h);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    glClearColor(0.03f, 0.04f, 0.06f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, logical_w, logical_h, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

void ui_draw_quad(const UiVertex verts[4], GLuint tex) {
    if (tex != 0) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
    } else {
        glDisable(GL_TEXTURE_2D);
    }
    glBegin(GL_QUADS);
    for (int i = 0; i < 4; ++i) {
        glColor4f(verts[i].r, verts[i].g, verts[i].b, verts[i].a);
        if (tex != 0) glTexCoord2f(verts[i].u, verts[i].v);
        glVertex2f(verts[i].x, verts[i].y);
    }
    glEnd();
    if (tex != 0) {
        glDisable(GL_TEXTURE_2D);
    }
}

void ui_end_frame() {}
void ui_reset_gl() {}

#endif

} // namespace zen
