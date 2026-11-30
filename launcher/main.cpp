#include "collection_ui.h"
#include "zen/host_app.h"
#ifndef __ANDROID__
#include "zenonia3_plugin.h"
#include "zenonia4_plugin.h"
#endif
#ifdef ZEN_HAS_ARM32
#include "nexus2_arm32_plugin.h"
#endif

#include <SDL2/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>

namespace {

void print_usage(const char* argv0) {
    std::fprintf(stderr,
        "Usage: %s [options]\n"
        "  Without --apk, opens the Zenonia 1-4 Collection Launcher.\n"
        "Options:\n"
        "  --apk <path>        Direct-launch a specific Zenonia 3 APK\n"
        "  --apks-dir <dir>    Directory containing Zenonia 1-4 APKs (default: ~/.local/share/zen-revival/apks)\n"
        "  --save-dir <dir>    Save directory (default: ~/.local/share/zen-revival/saves)\n"
        "  --fullscreen        Start in fullscreen (recommended for Steam Deck)\n"
        "  --show-touch-ui     Keep the original on-screen touch controls visible\n"
        "  --stretch           Stretch to fill window instead of 5:3 pillarbox\n"
        "  --fps <N>           Override frame rate cap (default: 30)\n",
        argv0);
}

std::string default_data_root() {
#ifdef __ANDROID__
    if (const char* ext = SDL_AndroidGetExternalStoragePath(); ext && *ext) {
        return std::string(ext);
    }
    if (const char* intl = SDL_AndroidGetInternalStoragePath(); intl && *intl) {
        return std::string(intl);
    }
    return "/sdcard/zen-revival";
#else
    const char* home = std::getenv("HOME");
    if (home && *home) {
        return std::string(home) + "/.local/share/zen-revival";
    }
    return ".";
#endif
}

} // namespace

int main(int argc, char** argv) {
    zen::LaunchConfig cfg;
    std::string data_root = default_data_root();
    std::string apks_dir = data_root + "/apks";
    std::string saves_root = data_root + "/saves";
    std::string direct_game = "zenonia3";

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--apk") == 0 && i + 1 < argc) {
            cfg.apk_path = argv[++i];
        } else if (std::strcmp(argv[i], "--game") == 0 && i + 1 < argc) {
            direct_game = argv[++i];
        } else if (std::strcmp(argv[i], "--apks-dir") == 0 && i + 1 < argc) {
            apks_dir = argv[++i];
        } else if (std::strcmp(argv[i], "--save-dir") == 0 && i + 1 < argc) {
            saves_root = argv[++i];
        } else if (std::strcmp(argv[i], "--fullscreen") == 0) {
            cfg.fullscreen = true;
        } else if (std::strcmp(argv[i], "--show-touch-ui") == 0) {
            cfg.hide_touch_ui = false;
        } else if (std::strcmp(argv[i], "--stretch") == 0) {
            cfg.target_aspect = 0.0f;
        } else if (std::strcmp(argv[i], "--fps") == 0 && i + 1 < argc) {
            cfg.fps_override = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--upscale") == 0 && i + 1 < argc) {
            const char* m = argv[++i];
            if (std::strcmp(m, "pixel") == 0) cfg.upscale_mode = zen::UpscaleMode::Pixel;
            else if (std::strcmp(m, "sharp") == 0) cfg.upscale_mode = zen::UpscaleMode::Sharp;
            else cfg.upscale_mode = zen::UpscaleMode::Xbr;
        } else if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        }
    }

    auto make_plugin = [](const std::string& id) -> std::unique_ptr<zen::GamePlugin> {
#ifdef __ANDROID__
#ifdef ZEN_HAS_ARM32
        if (id == "zenonia1") return zen::Nexus2Arm32Plugin::create_zenonia1();
        if (id == "zenonia2") return zen::Nexus2Arm32Plugin::create_zenonia2();
        if (id == "zenonia3") return zen::Nexus2Arm32Plugin::create_zenonia3();
        if (id == "zenonia4") return zen::Nexus2Arm32Plugin::create_zenonia4();
#endif
        return nullptr;
#else
#ifdef ZEN_HAS_ARM32
        if (id == "zenonia1") return zen::Nexus2Arm32Plugin::create_zenonia1();
        if (id == "zenonia2") return zen::Nexus2Arm32Plugin::create_zenonia2();
#endif
        if (id == "zenonia3") return std::make_unique<zen::Zenonia3Plugin>();
        if (id == "zenonia4") return std::make_unique<zen::Zenonia4Plugin>();
        return nullptr;
#endif
    };

    // Direct-launch mode when --apk is provided
    if (!cfg.apk_path.empty()) {
        cfg.save_dir = saves_root + "/" + direct_game;
        auto plugin = make_plugin(direct_game);
        if (!plugin) {
            std::fprintf(stderr, "[Launcher] Unknown or unsupported game: %s\n", direct_game.c_str());
            return 1;
        }
        return zen::run_host_app(*plugin, cfg);
    }

    // Unified Zenonia 1-4 Collection Launcher mode
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_HAPTIC) != 0) {
        std::fprintf(stderr, "[Launcher] SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

#ifdef __ANDROID__
    {
        std::error_code ec;
        std::filesystem::create_directories(apks_dir, ec);
        std::filesystem::create_directories(saves_root, ec);
        std::filesystem::create_directories(data_root + "/art", ec);
    }
    cfg.fullscreen = true;
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
#else
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
#endif
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

#ifdef __ANDROID__
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_SHOWN;
#else
    Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN;
    if (cfg.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#endif

    SDL_Window* window = SDL_CreateWindow(
        "Zenonia Collection (zen-revival)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        cfg.window_width, cfg.window_height,
        flags
    );
    if (!window) {
        std::fprintf(stderr, "[Launcher] SDL_CreateWindow failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_GLContext gl_ctx = SDL_GL_CreateContext(window);
    if (!gl_ctx) {
        std::fprintf(stderr, "[Launcher] SDL_GL_CreateContext failed: %s\n", SDL_GetError());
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
                std::fprintf(stderr, "[Launcher] Opened controller: %s\n", SDL_GameControllerName(controller));
                break;
            }
        }
    }

#ifdef __ANDROID__
    // On Android, keep original on-screen touch controls visible by default (toggleable in launcher)
    cfg.hide_touch_ui = false;
#endif

    while (true) {
        SDL_SetWindowTitle(window, "Zenonia Collection (zen-revival)");
        auto sel = zen::run_collection_launcher(window, controller, apks_dir, saves_root, cfg);
        if (sel.quit) break;

        auto plugin = make_plugin(sel.game_id);
        if (plugin) {
            bool keep_launcher = zen::run_plugin_in_window(window, controller, *plugin, sel.launch_cfg);
            if (!keep_launcher) break;
        }
    }

    if (controller) SDL_GameControllerClose(controller);
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
