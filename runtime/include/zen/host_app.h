#pragma once

#include "zen/gles1_bridge.h"

#include <SDL2/SDL.h>
#include <string>

namespace zen {

struct LaunchConfig {
    std::string apk_path;
    std::string save_dir;
    int window_width = 1280;
    int window_height = 800; // Steam Deck native 1280x800
    bool fullscreen = false;
    bool hide_touch_ui = true;
    float target_aspect = 0.0f;        // Fullscreen fill by default (toggleable with Y in launcher)
    int fps_override = 0;              // 0 = use plugin default, >0 = lock to specific FPS
    UpscaleMode upscale_mode = UpscaleMode::Sharp; // Sharp bilinear pixel scaling
};

// Abstract interface implemented by each game plugin (Zenonia 3, Zenonia 1, 2, 4, etc.)
class GamePlugin {
public:
    virtual ~GamePlugin() = default;

    virtual const char* id() const = 0;
    virtual const char* title() const = 0;

    // Load APK, .so library, register JNI handlers, apply UI hooks, and initialize game.
    virtual bool init(const LaunchConfig& cfg, int logical_w, int logical_h) = 0;

    // Render one frame (called at target_fps() inside the SDL2 + GL loop).
    virtual void render_frame() = 0;

    // Desired simulation/render FPS (e.g. Zenonia 3 calls SetSpeed(22)).
    virtual int target_fps() const { return 60; }

    // Logical touch/render coordinate space (320x240 for Zenonia 1, 400x240 for Zenonia 2 & 3).
    virtual int touch_width() const { return 400; }
    virtual int touch_height() const { return 240; }

    // Return true if the plugin wants to exit back to the Collection Launcher.
    virtual bool wants_exit() const { return false; }

    // Input callbacks (coordinates are already mapped into logical game viewport space).
    virtual void on_pointer_down(int x, int y) = 0;
    virtual void on_pointer_move(int x, int y) = 0;
    virtual void on_pointer_up(int x, int y) = 0;
    virtual void on_key_event(SDL_Keycode key, bool down) = 0;
    virtual void on_gamepad_button(SDL_GameControllerButton btn, bool down) = 0;

    // Lifecycle
    virtual void on_pause() {}
    virtual void on_resume() {}
    virtual void shutdown() = 0;
};

// Runs a GamePlugin inside an already-created SDL2+OpenGL window.
// Returns true if user requested returning to launcher, false if window was closed (SDL_QUIT).
bool run_plugin_in_window(SDL_Window* window,
                          SDL_GameController* controller,
                          GamePlugin& plugin,
                          const LaunchConfig& cfg);

// Convenience wrapper that creates the SDL2+OpenGL window and runs a single GamePlugin.
int run_host_app(GamePlugin& plugin, const LaunchConfig& cfg);

} // namespace zen
