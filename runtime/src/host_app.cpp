#include "zen/host_app.h"
#include "zen/gles1_bridge.h"

#ifdef __ANDROID__
#include <GLES2/gl2.h>
#else
#include <GL/gl.h>
#endif
#include <SDL2/SDL.h>
#include <algorithm>
#include <cstdio>

namespace zen {

namespace {

struct ViewportRect {
    int x = 0;
    int y = 0;
    int w = 800;
    int h = 480;
};

ViewportRect compute_viewport(int win_w, int win_h, float target_aspect) {
    ViewportRect vp{};
    if (target_aspect <= 0.0f) {
        vp = {0, 0, win_w, win_h};
        return vp;
    }
    float win_aspect = static_cast<float>(win_w) / static_cast<float>(std::max(1, win_h));
    if (win_aspect > target_aspect) {
        vp.h = win_h;
        vp.w = static_cast<int>(win_h * target_aspect + 0.5f);
        vp.x = (win_w - vp.w) / 2;
        vp.y = 0;
    } else {
        vp.w = win_w;
        vp.h = static_cast<int>(win_w / target_aspect + 0.5f);
        vp.x = 0;
        vp.y = (win_h - vp.h) / 2;
    }
    return vp;
}

} // namespace

bool run_plugin_in_window(SDL_Window* window,
                          SDL_GameController* controller,
                          GamePlugin& plugin,
                          const LaunchConfig& cfg) {
    SDL_SetWindowTitle(window, plugin.title());

    // Reset any OpenGL state left over from the Collection Launcher UI
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glBindTexture(GL_TEXTURE_2D, 0);
#ifdef __ANDROID__
    glUseProgram(0);
#else
    glDisable(GL_TEXTURE_2D);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
#endif

    int win_w = cfg.window_width;
    int win_h = cfg.window_height;
    SDL_GL_GetDrawableSize(window, &win_w, &win_h);

    const int logical_w = 800;
    const int logical_h = 480;
    const int touch_w = plugin.touch_width();
    const int touch_h = plugin.touch_height();
    const float effective_aspect = (cfg.target_aspect > 0.0f)
        ? (static_cast<float>(touch_w) / static_cast<float>(std::max(1, touch_h)))
        : 0.0f;
    ViewportRect vp = compute_viewport(win_w, win_h, effective_aspect);
    gles1_set_viewport_rect(vp.x, vp.y, vp.w, vp.h);
    gles1_set_upscale_mode(cfg.upscale_mode);

    if (!plugin.init(cfg, logical_w, logical_h)) {
        std::fprintf(stderr, "[HostApp] Plugin init failed for %s\n", plugin.id());
        return true;
    }

    auto map_pointer = [&](int mx, int my, int& gx, int& gy) -> bool {
        int ww = 1, wh = 1;
        SDL_GetWindowSize(window, &ww, &wh);
        float sx = static_cast<float>(win_w) / static_cast<float>(std::max(1, ww));
        float sy = static_cast<float>(win_h) / static_cast<float>(std::max(1, wh));
        float dx = mx * sx - vp.x;
        float dy = my * sy - (win_h - (vp.y + vp.h));
        if (vp.w <= 0 || vp.h <= 0) return false;
        gx = static_cast<int>(dx * touch_w / vp.w);
        gy = static_cast<int>(dy * touch_h / vp.h);
        gx = std::max(0, std::min(touch_w - 1, gx));
        gy = std::max(0, std::min(touch_h - 1, gy));
        return true;
    };

    bool running = true;
    bool return_to_launcher = true;
    bool mouse_down = false;
    bool is_fullscreen = cfg.fullscreen;
    bool back_held = false;
    bool start_held = false;
    Uint32 next_frame_ms = SDL_GetTicks();

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_QUIT:
                    running = false;
                    return_to_launcher = false;
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                        SDL_GL_GetDrawableSize(window, &win_w, &win_h);
                        vp = compute_viewport(win_w, win_h, effective_aspect);
                        gles1_set_viewport_rect(vp.x, vp.y, vp.w, vp.h);
                    }
                    break;
                case SDL_KEYDOWN:
                    if (ev.key.repeat) break;
                    if (ev.key.keysym.sym == SDLK_F11) {
                        is_fullscreen = !is_fullscreen;
                        SDL_SetWindowFullscreen(window, is_fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
                    } else if (ev.key.keysym.sym == SDLK_AC_BACK ||
                               (ev.key.keysym.sym == SDLK_ESCAPE && (ev.key.keysym.mod & KMOD_SHIFT))) {
                        running = false;
                    } else {
                        plugin.on_key_event(ev.key.keysym.sym, true);
                    }
                    break;
                case SDL_KEYUP:
                    plugin.on_key_event(ev.key.keysym.sym, false);
                    break;
                case SDL_MOUSEBUTTONDOWN:
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        mouse_down = true;
                        int gx, gy;
                        if (map_pointer(ev.button.x, ev.button.y, gx, gy)) {
                            plugin.on_pointer_down(gx, gy);
                        }
                    }
                    break;
                case SDL_MOUSEMOTION:
                    if (mouse_down) {
                        int gx, gy;
                        if (map_pointer(ev.motion.x, ev.motion.y, gx, gy)) {
                            plugin.on_pointer_move(gx, gy);
                        }
                    }
                    break;
                case SDL_MOUSEBUTTONUP:
                    if (ev.button.button == SDL_BUTTON_LEFT && mouse_down) {
                        mouse_down = false;
                        int gx, gy;
                        if (map_pointer(ev.button.x, ev.button.y, gx, gy)) {
                            plugin.on_pointer_up(gx, gy);
                        }
                    }
                    break;
                case SDL_FINGERDOWN: {
                    int ww = 1, wh = 1;
                    SDL_GetWindowSize(window, &ww, &wh);
                    int gx, gy;
                    if (map_pointer(static_cast<int>(ev.tfinger.x * ww), static_cast<int>(ev.tfinger.y * wh), gx, gy)) {
                        plugin.on_pointer_down(gx, gy);
                    }
                    break;
                }
                case SDL_FINGERMOTION: {
                    int ww = 1, wh = 1;
                    SDL_GetWindowSize(window, &ww, &wh);
                    int gx, gy;
                    if (map_pointer(static_cast<int>(ev.tfinger.x * ww), static_cast<int>(ev.tfinger.y * wh), gx, gy)) {
                        plugin.on_pointer_move(gx, gy);
                    }
                    break;
                }
                case SDL_FINGERUP: {
                    int ww = 1, wh = 1;
                    SDL_GetWindowSize(window, &ww, &wh);
                    int gx, gy;
                    if (map_pointer(static_cast<int>(ev.tfinger.x * ww), static_cast<int>(ev.tfinger.y * wh), gx, gy)) {
                        plugin.on_pointer_up(gx, gy);
                    }
                    break;
                }
                case SDL_CONTROLLERBUTTONDOWN: {
                    auto btn = static_cast<SDL_GameControllerButton>(ev.cbutton.button);
                    if (btn == SDL_CONTROLLER_BUTTON_BACK) back_held = true;
                    if (btn == SDL_CONTROLLER_BUTTON_START) start_held = true;
                    if (back_held && start_held) {
                        running = false;
                        break;
                    }
                    plugin.on_gamepad_button(btn, true);
                    break;
                }
                case SDL_CONTROLLERBUTTONUP: {
                    auto btn = static_cast<SDL_GameControllerButton>(ev.cbutton.button);
                    if (btn == SDL_CONTROLLER_BUTTON_BACK) back_held = false;
                    if (btn == SDL_CONTROLLER_BUTTON_START) start_held = false;
                    plugin.on_gamepad_button(btn, false);
                    break;
                }
                default:
                    break;
            }
        }

        int requested_fps = (cfg.fps_override > 0) ? cfg.fps_override : plugin.target_fps();
        int fps = std::max(1, std::min(120, requested_fps));
        Uint32 frame_ms = static_cast<Uint32>(1000 / fps);
        Uint32 now = SDL_GetTicks();
        if (static_cast<Sint32>(now - next_frame_ms) < 0) {
            Uint32 wait_ms = next_frame_ms - now;
            SDL_Delay(wait_ms > 8 ? 8 : wait_ms);
            continue;
        }
        next_frame_ms = (now - next_frame_ms > frame_ms * 4) ? (now + frame_ms) : (next_frame_ms + frame_ms);

        glViewport(0, 0, win_w, win_h);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        glViewport(vp.x, vp.y, vp.w, vp.h);
        plugin.render_frame();
        SDL_GL_SwapWindow(window);

        if (plugin.wants_exit()) {
            running = false;
        }
    }

    gles1_reset_shader();
    plugin.shutdown();
    return return_to_launcher;
}

int run_host_app(GamePlugin& plugin, const LaunchConfig& cfg) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_HAPTIC) != 0) {
        std::fprintf(stderr, "[HostApp] SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN;
    if (cfg.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;

    SDL_Window* window = SDL_CreateWindow(
        plugin.title(),
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        cfg.window_width, cfg.window_height,
        flags
    );
    if (!window) {
        std::fprintf(stderr, "[HostApp] SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(window);
    if (!gl_ctx) {
        std::fprintf(stderr, "[HostApp] SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_GL_SetSwapInterval(1);

    SDL_GameController* controller = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            controller = SDL_GameControllerOpen(i);
            if (controller) {
                std::fprintf(stderr, "[HostApp] Opened controller: %s\n", SDL_GameControllerName(controller));
                break;
            }
        }
    }

    run_plugin_in_window(window, controller, plugin, cfg);

    if (controller) SDL_GameControllerClose(controller);
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}

} // namespace zen
