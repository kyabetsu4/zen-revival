#include "zen/gles1_bridge.h"

#include <GL/gl.h>
#include <GL/glext.h>
#include <SDL2/SDL.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace zen {

namespace {

constexpr GLenum kGLFixed = 0x140C;

int g_vp_x = 0;
int g_vp_y = 0;
int g_vp_w = 800;
int g_vp_h = 480;

int g_tex_w = 0;
int g_tex_h = 0;
UpscaleMode g_upscale_mode = UpscaleMode::Xbr;

struct ShaderApi {
    bool loaded = false;
    bool ok = false;
    PFNGLCREATESHADERPROC create_shader = nullptr;
    PFNGLSHADERSOURCEPROC shader_source = nullptr;
    PFNGLCOMPILESHADERPROC compile_shader = nullptr;
    PFNGLGETSHADERIVPROC get_shader_iv = nullptr;
    PFNGLGETSHADERINFOLOGPROC get_shader_log = nullptr;
    PFNGLCREATEPROGRAMPROC create_program = nullptr;
    PFNGLATTACHSHADERPROC attach_shader = nullptr;
    PFNGLLINKPROGRAMPROC link_program = nullptr;
    PFNGLGETPROGRAMIVPROC get_program_iv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC get_program_log = nullptr;
    PFNGLUSEPROGRAMPROC use_program = nullptr;
    PFNGLGETUNIFORMLOCATIONPROC get_uniform_loc = nullptr;
    PFNGLUNIFORM1IPROC uniform_1i = nullptr;
    PFNGLUNIFORM2FPROC uniform_2f = nullptr;
    PFNGLDELETESHADERPROC delete_shader = nullptr;

    GLuint prog_sharp = 0;
    GLint loc_sharp_tex = -1;
    GLint loc_sharp_size = -1;

    GLuint prog_xbr = 0;
    GLint loc_xbr_tex = -1;
    GLint loc_xbr_size = -1;
};

ShaderApi g_gl;

constexpr const char* kVertSrc = R"GLSL(
#version 120
varying vec2 vTexCoord;
void main() {
    vTexCoord = gl_MultiTexCoord0.xy;
    gl_Position = ftransform();
}
)GLSL";

constexpr const char* kFragSharpSrc = R"GLSL(
#version 120
uniform sampler2D uTex;
uniform vec2 uTexSize;
varying vec2 vTexCoord;
void main() {
    vec2 texel = vTexCoord * uTexSize;
    vec2 f = fract(texel);
    // Sharp bilinear warp: crisp pixel centers, smooth anti-aliased transitions at pixel edges
    vec2 sharpness = clamp((f - 0.5) * 4.0 + 0.5, 0.0, 1.0);
    vec2 uv = (floor(texel) + sharpness) / uTexSize;
    gl_FragColor = texture2D(uTex, uv);
}
)GLSL";

// Hyllian xBR-lv2 edge-directed pixel-art upscaler (GLSL 1.20)
constexpr const char* kFragXbrSrc = R"GLSL(
#version 120
uniform sampler2D uTex;
uniform vec2 uTexSize;
varying vec2 vTexCoord;

float yuvDist(vec3 a, vec3 b) {
    vec3 d = abs(a - b);
    float y = 0.299 * d.r + 0.587 * d.g + 0.114 * d.b;
    float u = 0.147 * d.r + 0.289 * d.g + 0.436 * d.b;
    float v = 0.615 * d.r + 0.515 * d.g + 0.100 * d.b;
    return 48.0 * y + 7.0 * u + 6.0 * v;
}

vec3 px(vec2 base, vec2 off, vec2 inv) {
    return texture2D(uTex, (base + off + 0.5) * inv).rgb;
}

vec3 evalCorner(vec3 pe, vec3 pi, vec3 ph, vec3 pf, vec3 pg, vec3 pc,
                vec3 pd, vec3 pb, vec3 pf4, vec3 pi4, vec3 ph5, vec3 pi5,
                float u, float v) {
    float e = yuvDist(pe, pc) + yuvDist(pe, pg) + yuvDist(pi, ph5) + yuvDist(pi, pf4) + 4.0 * yuvDist(ph, pf);
    float i = yuvDist(ph, pd) + yuvDist(ph, pi5) + yuvDist(pf, pi4) + yuvDist(pf, pb) + 4.0 * yuvDist(pe, pi);
    if (e >= i || yuvDist(pe, pf) <= 0.01 || yuvDist(pe, ph) <= 0.01) {
        return pe;
    }
    float ke = yuvDist(pf, pg);
    float ki = yuvDist(ph, pc);
    bool left = (2.0 * ke <= ki) && (yuvDist(pe, pg) > 0.01) && (yuvDist(pd, pg) > 0.01);
    bool up   = (ke >= 2.0 * ki) && (yuvDist(pe, pc) > 0.01) && (yuvDist(pb, pc) > 0.01);

    vec3 blendCol = (yuvDist(pe, pf) <= yuvDist(pe, ph)) ? pf : ph;
    float dist;
    if (left && !up) {
        dist = (u + 2.0 * v) - 2.0;
    } else if (up && !left) {
        dist = (2.0 * u + v) - 2.0;
    } else {
        dist = (u + v) - 1.5;
    }
    float alpha = clamp(dist * 4.0 + 0.5, 0.0, 1.0);
    return mix(pe, blendCol, alpha);
}

void main() {
    vec2 inv = 1.0 / uTexSize;
    vec2 tc = vTexCoord * uTexSize;
    vec2 base = floor(tc);
    vec2 fp = fract(tc);

    vec3 A1 = px(base, vec2(-1.0, -2.0), inv);
    vec3 B1 = px(base, vec2( 0.0, -2.0), inv);
    vec3 C1 = px(base, vec2( 1.0, -2.0), inv);

    vec3 A0 = px(base, vec2(-2.0, -1.0), inv);
    vec3 A  = px(base, vec2(-1.0, -1.0), inv);
    vec3 B  = px(base, vec2( 0.0, -1.0), inv);
    vec3 C  = px(base, vec2( 1.0, -1.0), inv);
    vec3 C4 = px(base, vec2( 2.0, -1.0), inv);

    vec3 D0 = px(base, vec2(-2.0,  0.0), inv);
    vec3 D  = px(base, vec2(-1.0,  0.0), inv);
    vec3 E  = px(base, vec2( 0.0,  0.0), inv);
    vec3 F  = px(base, vec2( 1.0,  0.0), inv);
    vec3 F4 = px(base, vec2( 2.0,  0.0), inv);

    vec3 G0 = px(base, vec2(-2.0,  1.0), inv);
    vec3 G  = px(base, vec2(-1.0,  1.0), inv);
    vec3 H  = px(base, vec2( 0.0,  1.0), inv);
    vec3 I  = px(base, vec2( 1.0,  1.0), inv);
    vec3 I4 = px(base, vec2( 2.0,  1.0), inv);

    vec3 G5 = px(base, vec2(-1.0,  2.0), inv);
    vec3 H5 = px(base, vec2( 0.0,  2.0), inv);
    vec3 I5 = px(base, vec2( 1.0,  2.0), inv);

    vec3 col;
    if (fp.x >= 0.5 && fp.y >= 0.5) {
        col = evalCorner(E, I, H, F, G, C, D, B, F4, I4, H5, I5, fp.x, fp.y);
    } else if (fp.x < 0.5 && fp.y >= 0.5) {
        col = evalCorner(E, G, D, H, A, I, B, F, H5, G5, D0, G0, 1.0 - fp.x, fp.y);
    } else if (fp.x >= 0.5 && fp.y < 0.5) {
        col = evalCorner(E, C, F, B, I, A, H, D, B1, C1, F4, C4, fp.x, 1.0 - fp.y);
    } else {
        col = evalCorner(E, A, B, D, C, G, F, H, D0, A0, B1, A1, 1.0 - fp.x, 1.0 - fp.y);
    }
    gl_FragColor = vec4(col, 1.0);
}
)GLSL";

GLuint compile_program(const char* name, const char* vsrc, const char* fsrc) {
    auto make_shader = [&](GLenum type, const char* src) -> GLuint {
        GLuint s = g_gl.create_shader(type);
        g_gl.shader_source(s, 1, &src, nullptr);
        g_gl.compile_shader(s);
        GLint status = 0;
        g_gl.get_shader_iv(s, GL_COMPILE_STATUS, &status);
        if (!status) {
            char log[512] = {};
            g_gl.get_shader_log(s, sizeof(log), nullptr, log);
            std::fprintf(stderr, "[GL/Upscale] %s shader compile failed: %s\n", name, log);
            g_gl.delete_shader(s);
            return 0;
        }
        return s;
    };

    GLuint vs = make_shader(GL_VERTEX_SHADER, vsrc);
    GLuint fs = make_shader(GL_FRAGMENT_SHADER, fsrc);
    if (!vs || !fs) {
        if (vs) g_gl.delete_shader(vs);
        if (fs) g_gl.delete_shader(fs);
        return 0;
    }

    GLuint prog = g_gl.create_program();
    g_gl.attach_shader(prog, vs);
    g_gl.attach_shader(prog, fs);
    g_gl.link_program(prog);
    g_gl.delete_shader(vs);
    g_gl.delete_shader(fs);

    GLint linked = 0;
    g_gl.get_program_iv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512] = {};
        g_gl.get_program_log(prog, sizeof(log), nullptr, log);
        std::fprintf(stderr, "[GL/Upscale] %s program link failed: %s\n", name, log);
        return 0;
    }
    return prog;
}

void ensure_shaders_initialized() {
    if (g_gl.loaded) return;
    g_gl.loaded = true;

#define LOAD_GL(field, type, sym) g_gl.field = reinterpret_cast<type>(SDL_GL_GetProcAddress(sym))
    LOAD_GL(create_shader, PFNGLCREATESHADERPROC, "glCreateShader");
    LOAD_GL(shader_source, PFNGLSHADERSOURCEPROC, "glShaderSource");
    LOAD_GL(compile_shader, PFNGLCOMPILESHADERPROC, "glCompileShader");
    LOAD_GL(get_shader_iv, PFNGLGETSHADERIVPROC, "glGetShaderiv");
    LOAD_GL(get_shader_log, PFNGLGETSHADERINFOLOGPROC, "glGetShaderInfoLog");
    LOAD_GL(create_program, PFNGLCREATEPROGRAMPROC, "glCreateProgram");
    LOAD_GL(attach_shader, PFNGLATTACHSHADERPROC, "glAttachShader");
    LOAD_GL(link_program, PFNGLLINKPROGRAMPROC, "glLinkProgram");
    LOAD_GL(get_program_iv, PFNGLGETPROGRAMIVPROC, "glGetProgramiv");
    LOAD_GL(get_program_log, PFNGLGETPROGRAMINFOLOGPROC, "glGetProgramInfoLog");
    LOAD_GL(use_program, PFNGLUSEPROGRAMPROC, "glUseProgram");
    LOAD_GL(get_uniform_loc, PFNGLGETUNIFORMLOCATIONPROC, "glGetUniformLocation");
    LOAD_GL(uniform_1i, PFNGLUNIFORM1IPROC, "glUniform1i");
    LOAD_GL(uniform_2f, PFNGLUNIFORM2FPROC, "glUniform2f");
    LOAD_GL(delete_shader, PFNGLDELETESHADERPROC, "glDeleteShader");
#undef LOAD_GL

    if (!g_gl.create_shader || !g_gl.create_program || !g_gl.use_program || !g_gl.uniform_2f) {
        std::fprintf(stderr, "[GL/Upscale] GLSL 1.20 not available; falling back to nearest\n");
        return;
    }

    g_gl.prog_sharp = compile_program("SharpBilinear", kVertSrc, kFragSharpSrc);
    if (g_gl.prog_sharp) {
        g_gl.loc_sharp_tex = g_gl.get_uniform_loc(g_gl.prog_sharp, "uTex");
        g_gl.loc_sharp_size = g_gl.get_uniform_loc(g_gl.prog_sharp, "uTexSize");
    }

    g_gl.prog_xbr = compile_program("xBR-lv2", kVertSrc, kFragXbrSrc);
    if (g_gl.prog_xbr) {
        g_gl.loc_xbr_tex = g_gl.get_uniform_loc(g_gl.prog_xbr, "uTex");
        g_gl.loc_xbr_size = g_gl.get_uniform_loc(g_gl.prog_xbr, "uTexSize");
    }

    g_gl.ok = (g_gl.prog_sharp != 0 || g_gl.prog_xbr != 0);
    if (g_gl.ok) {
        std::fprintf(stderr, "[GL/Upscale] GPU shaders ready (SHARP=%u, XBR=%u)\n",
                     g_gl.prog_sharp, g_gl.prog_xbr);
    }
}

struct FixedArrayState {
    bool is_fixed = false;
    GLint size = 0;
    GLsizei stride = 0;
    const void* ptr = nullptr;
    std::vector<GLfloat> converted;
};

FixedArrayState g_vert_state;
FixedArrayState g_tex_state;
FixedArrayState g_color_state;

inline GLfloat fixed_to_float(int32_t x) {
    return static_cast<GLfloat>(x) / 65536.0f;
}

void convert_fixed_array(FixedArrayState& st, GLint first, GLsizei count) {
    if (!st.is_fixed || !st.ptr || st.size <= 0 || count <= 0) return;
    const GLsizei total_verts = first + count;
    st.converted.resize(static_cast<size_t>(total_verts * st.size));
    const GLsizei byte_stride = (st.stride != 0) ? st.stride : (st.size * 4);
    const auto* base = static_cast<const uint8_t*>(st.ptr);
    for (GLsizei v = first; v < total_verts; ++v) {
        const auto* src = reinterpret_cast<const int32_t*>(base + static_cast<size_t>(v) * byte_stride);
        GLfloat* dst = &st.converted[static_cast<size_t>(v * st.size)];
        for (GLint c = 0; c < st.size; ++c) {
            dst[c] = fixed_to_float(src[c]);
        }
    }
}

void shim_glClearColorx(int32_t r, int32_t g, int32_t b, int32_t a) {
    glClearColor(fixed_to_float(r), fixed_to_float(g), fixed_to_float(b), fixed_to_float(a));
}

void shim_glOrthof(GLfloat left, GLfloat right, GLfloat bottom, GLfloat top, GLfloat zNear, GLfloat zFar) {
    glOrtho(left, right, bottom, top, zNear, zFar);
}

void shim_glTexParameterx(GLenum target, GLenum pname, int32_t param) {
    glTexParameteri(target, pname, param);
}

void shim_glViewport(GLint /*x*/, GLint /*y*/, GLsizei /*w*/, GLsizei /*h*/) {
    glViewport(g_vp_x, g_vp_y, g_vp_w, g_vp_h);
}

void shim_glVertexPointer(GLint size, GLenum type, GLsizei stride, const void* ptr) {
    if (type == kGLFixed) {
        g_vert_state.is_fixed = true;
        g_vert_state.size = size;
        g_vert_state.stride = stride;
        g_vert_state.ptr = ptr;
    } else {
        g_vert_state.is_fixed = false;
        glVertexPointer(size, type, stride, ptr);
    }
}

void shim_glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const void* ptr) {
    if (type == kGLFixed) {
        g_tex_state.is_fixed = true;
        g_tex_state.size = size;
        g_tex_state.stride = stride;
        g_tex_state.ptr = ptr;
    } else {
        g_tex_state.is_fixed = false;
        glTexCoordPointer(size, type, stride, ptr);
    }
}

void shim_glColorPointer(GLint size, GLenum type, GLsizei stride, const void* ptr) {
    if (type == kGLFixed) {
        g_color_state.is_fixed = true;
        g_color_state.size = size;
        g_color_state.stride = stride;
        g_color_state.ptr = ptr;
    } else {
        g_color_state.is_fixed = false;
        glColorPointer(size, type, stride, ptr);
    }
}

void shim_glTexImage2D(GLenum target, GLint level, GLint internalformat,
                       GLsizei width, GLsizei height, GLint border,
                       GLenum format, GLenum type, const void* pixels) {
    if (target == GL_TEXTURE_2D && level == 0 && width >= 256 && height >= 256) {
        g_tex_w = width;
        g_tex_h = height;
    }
    glTexImage2D(target, level, internalformat, width, height, border, format, type, pixels);
}

void shim_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (g_vert_state.is_fixed) {
        convert_fixed_array(g_vert_state, first, count);
        glVertexPointer(g_vert_state.size, GL_FLOAT, 0, g_vert_state.converted.data());
    }
    if (g_tex_state.is_fixed) {
        convert_fixed_array(g_tex_state, first, count);
        glTexCoordPointer(g_tex_state.size, GL_FLOAT, 0, g_tex_state.converted.data());
    }
    if (g_color_state.is_fixed) {
        convert_fixed_array(g_color_state, first, count);
        glColorPointer(g_color_state.size, GL_FLOAT, 0, g_color_state.converted.data());
    }

    bool used_shader = false;
    if (g_upscale_mode != UpscaleMode::Pixel && g_tex_w > 0 && g_tex_h > 0 && glIsEnabled(GL_TEXTURE_2D)) {
        ensure_shaders_initialized();
        if (g_gl.ok) {
            if (g_upscale_mode == UpscaleMode::Xbr && g_gl.prog_xbr) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                g_gl.use_program(g_gl.prog_xbr);
                g_gl.uniform_1i(g_gl.loc_xbr_tex, 0);
                g_gl.uniform_2f(g_gl.loc_xbr_size, static_cast<GLfloat>(g_tex_w), static_cast<GLfloat>(g_tex_h));
                used_shader = true;
            } else if (g_upscale_mode == UpscaleMode::Sharp && g_gl.prog_sharp) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                g_gl.use_program(g_gl.prog_sharp);
                g_gl.uniform_1i(g_gl.loc_sharp_tex, 0);
                g_gl.uniform_2f(g_gl.loc_sharp_size, static_cast<GLfloat>(g_tex_w), static_cast<GLfloat>(g_tex_h));
                used_shader = true;
            }
        }
    } else if (g_upscale_mode == UpscaleMode::Pixel && glIsEnabled(GL_TEXTURE_2D)) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }

    glDrawArrays(mode, first, count);

    if (used_shader) {
        g_gl.use_program(0);
    }
}

void shim_glTexSubImage2D(GLenum target, GLint level, GLint xoffset, GLint yoffset,
                          GLsizei width, GLsizei height, GLenum format, GLenum type, const void* pixels) {
    static const bool dump = (std::getenv("ZEN_DUMP_FRAME") != nullptr);
    static int frame_cnt = 0;
    if (dump && (frame_cnt == 60 || frame_cnt == 120) && pixels && width >= 200 && height >= 160) {
        char path[64];
        std::snprintf(path, sizeof(path), "/tmp/zen_frame%d.ppm", frame_cnt);
        if (FILE* f = std::fopen(path, "wb")) {
            std::fprintf(f, "P6\n%d %d\n255\n", width, height);
            if (type == GL_UNSIGNED_BYTE && format == GL_RGBA) {
                const auto* p8 = static_cast<const uint8_t*>(pixels);
                for (int i = 0; i < width * height; ++i) {
                    std::fwrite(&p8[i * 4], 1, 3, f);
                }
            } else if (type == GL_UNSIGNED_BYTE && format == GL_RGB) {
                std::fwrite(pixels, 1, static_cast<size_t>(width) * static_cast<size_t>(height) * 3, f);
            } else {
                const auto* p16 = static_cast<const uint16_t*>(pixels);
                for (int i = 0; i < width * height; ++i) {
                    uint16_t c = p16[i];
                    uint8_t rgb[3] = {
                        static_cast<uint8_t>(((c >> 11) & 0x1F) * 255 / 31),
                        static_cast<uint8_t>(((c >> 5) & 0x3F) * 255 / 63),
                        static_cast<uint8_t>((c & 0x1F) * 255 / 31),
                    };
                    std::fwrite(rgb, 1, 3, f);
                }
            }
            std::fclose(f);
            std::fprintf(stderr, "[GL] Saved %s (%dx%d fmt=0x%x type=0x%x)\n", path, width, height, format, type);
        }
    }
    ++frame_cnt;
    glTexSubImage2D(target, level, xoffset, yoffset, width, height, format, type, pixels);
}

void shim_glActiveTexture(GLenum texture) {
    static auto fn = reinterpret_cast<PFNGLACTIVETEXTUREPROC>(SDL_GL_GetProcAddress("glActiveTexture"));
    if (fn) fn(texture);
}

} // namespace

void gles1_set_viewport_rect(int x, int y, int width, int height) {
    g_vp_x = x;
    g_vp_y = y;
    g_vp_w = width;
    g_vp_h = height;
}

void gles1_set_upscale_mode(UpscaleMode mode) {
    g_upscale_mode = mode;
}

UpscaleMode gles1_get_upscale_mode() {
    return g_upscale_mode;
}

void gles1_reset_shader() {
    if (g_gl.use_program) {
        g_gl.use_program(0);
    }
}

void* gles1_resolve_symbol(const char* name) {
    if (!name) return nullptr;

#define GL_SYM(n, fn) if (std::strcmp(name, n) == 0) return reinterpret_cast<void*>(fn)

    GL_SYM("glActiveTexture", shim_glActiveTexture);
    GL_SYM("glBindTexture", glBindTexture);
    GL_SYM("glClear", glClear);
    GL_SYM("glClearColor", glClearColor);
    GL_SYM("glClearColorx", shim_glClearColorx);
    GL_SYM("glColorPointer", shim_glColorPointer);
    GL_SYM("glDisable", glDisable);
    GL_SYM("glDisableClientState", glDisableClientState);
    GL_SYM("glDrawArrays", shim_glDrawArrays);
    GL_SYM("glDrawElements", glDrawElements);
    GL_SYM("glEnable", glEnable);
    GL_SYM("glEnableClientState", glEnableClientState);
    GL_SYM("glGenTextures", glGenTextures);
    GL_SYM("glDeleteTextures", glDeleteTextures);
    GL_SYM("glHint", glHint);
    GL_SYM("glLoadIdentity", glLoadIdentity);
    GL_SYM("glMatrixMode", glMatrixMode);
    GL_SYM("glNormalPointer", glNormalPointer);
    GL_SYM("glOrthof", shim_glOrthof);
    GL_SYM("glTexCoordPointer", shim_glTexCoordPointer);
    GL_SYM("glTexEnvf", glTexEnvf);
    GL_SYM("glTexEnvi", glTexEnvi);
    GL_SYM("glTexImage2D", shim_glTexImage2D);
    GL_SYM("glTexParameteri", glTexParameteri);
    GL_SYM("glTexParameterf", glTexParameterf);
    GL_SYM("glTexParameterx", shim_glTexParameterx);
    GL_SYM("glTexSubImage2D", shim_glTexSubImage2D);
    GL_SYM("glVertexPointer", shim_glVertexPointer);
    GL_SYM("glViewport", shim_glViewport);
    GL_SYM("glBlendFunc", glBlendFunc);
    GL_SYM("glColor4f", glColor4f);
    GL_SYM("glColor4ub", glColor4ub);
    GL_SYM("glScissor", glScissor);
    GL_SYM("glPushMatrix", glPushMatrix);
    GL_SYM("glPopMatrix", glPopMatrix);
    GL_SYM("glTranslatef", glTranslatef);
    GL_SYM("glScalef", glScalef);
    GL_SYM("glRotatef", glRotatef);

#undef GL_SYM
    return nullptr;
}

} // namespace zen
