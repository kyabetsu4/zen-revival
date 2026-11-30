#pragma once

#include "zen/host_app.h"
#include <SDL2/SDL.h>
#include <string>
#include <vector>

namespace zen {

struct GameEntry {
    std::string id;
    std::string title;
    std::string subtitle;
    std::string year;
    std::string arch_label;
    std::string apk_path;
    bool apk_found = false;
    bool playable = false;
    float accent_r = 0.2f;
    float accent_g = 0.7f;
    float accent_b = 1.0f;
};

struct LauncherSelection {
    bool quit = false;
    std::string game_id;
    LaunchConfig launch_cfg;
};

// Runs the Steam Deck / controller-friendly Zenonia 1-4 Collection UI inside an existing SDL2+GL window.
LauncherSelection run_collection_launcher(SDL_Window* window,
                                          SDL_GameController* controller,
                                          const std::string& apks_dir,
                                          const std::string& saves_root,
                                          LaunchConfig& shared_cfg);

} // namespace zen
