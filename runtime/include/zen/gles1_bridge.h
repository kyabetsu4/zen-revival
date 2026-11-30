#pragma once

namespace zen {

enum class UpscaleMode {
    Pixel = 0, // Classic nearest-neighbor pixels
    Sharp = 1, // Sharp bilinear (eliminates shimmer on non-integer scaling)
    Xbr   = 2, // Real-time GPU xBR-lv2 edge-directed pixel-art upscaler
};

inline const char* upscale_mode_name(UpscaleMode m) {
    switch (m) {
        case UpscaleMode::Pixel: return "PIXEL";
        case UpscaleMode::Sharp: return "SHARP";
        case UpscaleMode::Xbr:   return "XBR HD";
    }
    return "PIXEL";
}

// Resolves OpenGL ES 1.1 symbols (libGLESv1_CM.so) to Desktop OpenGL compatibility functions.
// Also tracks virtual game viewport so 4:3 / 5:3 / 16:9 pillarboxing and GPU upscaling work transparently.
void gles1_set_viewport_rect(int x, int y, int width, int height);
void gles1_set_upscale_mode(UpscaleMode mode);
UpscaleMode gles1_get_upscale_mode();
void gles1_reset_shader();
void* gles1_resolve_symbol(const char* name);

} // namespace zen
