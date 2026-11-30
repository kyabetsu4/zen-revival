#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "stb_image.h"

#include "collection_ui.h"
#include "zen/apk_vfs.h"
#include "zen/gl_ui.h"
#include "zen/pixel_font.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>

namespace zen {

namespace {

bool file_exists(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return f.good();
}

std::string find_apk(const std::string& dir, const std::vector<std::string>& candidates) {
    for (const auto& name : candidates) {
        std::string full = dir + "/" + name;
        if (file_exists(full)) return full;
    }
    return {};
}

struct SliceArt {
    GLuint tex = 0;
    int w = 0;
    int h = 0;
    bool is_icon = false; // True for small square icons (centered emblem over gradient)
};

SliceArt load_art_from_file(const std::string& path) {
    SliceArt art{};
    if (!file_exists(path)) return art;
    int w = 0, h = 0, ch = 0;
    stbi_uc* rgba = stbi_load(path.c_str(), &w, &h, &ch, 4);
    if (!rgba || w <= 0 || h <= 0) {
        if (rgba) stbi_image_free(rgba);
        return art;
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    stbi_image_free(rgba);
    art.tex = tex;
    art.w = w;
    art.h = h;
    art.is_icon = false;
    return art;
}

SliceArt load_art_from_apk(const std::string& apk_path,
                           const std::vector<std::string>& entries,
                           bool is_icon) {
    SliceArt art{};
    art.is_icon = is_icon;
    if (apk_path.empty()) return art;

    ApkVfs vfs;
    if (!vfs.open_apk(apk_path)) return art;

    for (const auto& entry : entries) {
        std::vector<uint8_t> bytes;
        if (!vfs.read_entry(entry, bytes) || bytes.empty()) continue;
        int w = 0, h = 0, ch = 0;
        stbi_uc* rgba = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &ch, 4);
        if (!rgba || w <= 0 || h <= 0) {
            if (rgba) stbi_image_free(rgba);
            continue;
        }
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        stbi_image_free(rgba);
        art.tex = tex;
        art.w = w;
        art.h = h;
        return art;
    }
    return art;
}

std::vector<GameEntry> discover_games(const std::string& apks_dir) {
    std::vector<GameEntry> games;

    GameEntry z1;
    z1.id = "zenonia1";
    z1.title = "ZENONIA I";
    z1.subtitle = "REGRET";
    z1.year = "2008";
    z1.arch_label = "ARM32";
    z1.apk_path = find_apk(apks_dir, {"Zenonia 1.apk", "zenonia1.apk", "ZENONIA 1.apk"});
    z1.apk_found = !z1.apk_path.empty();
#ifdef ZEN_HAS_ARM32
    z1.playable = z1.apk_found;
#else
    z1.playable = false;
#endif
    z1.accent_r = 0.30f; z1.accent_g = 0.80f; z1.accent_b = 1.00f;
    games.push_back(z1);

    GameEntry z2;
    z2.id = "zenonia2";
    z2.title = "ZENONIA II";
    z2.subtitle = "LOST MEMORIES";
    z2.year = "2010";
    z2.arch_label = "ARM32";
    z2.apk_path = find_apk(apks_dir, {"Zenonia 2.apk", "zenonia2.apk", "zenonia2-1-0-5.apk"});
    z2.apk_found = !z2.apk_path.empty();
#ifdef ZEN_HAS_ARM32
    z2.playable = z2.apk_found;
#else
    z2.playable = false;
#endif
    z2.accent_r = 0.96f; z2.accent_g = 0.45f; z2.accent_b = 0.25f;
    games.push_back(z2);

    GameEntry z3;
    z3.id = "zenonia3";
    z3.title = "ZENONIA III";
    z3.subtitle = "MIDGARD STORY";
    z3.year = "2011";
    z3.arch_label = "X86";
    z3.apk_path = find_apk(apks_dir, {"Zenonia 3.apk", "zenonia3.apk", "ZENONIA 3.apk"});
    z3.apk_found = !z3.apk_path.empty();
    z3.playable = z3.apk_found;
    z3.accent_r = 0.30f; z3.accent_g = 0.78f; z3.accent_b = 0.98f;
    games.push_back(z3);

    GameEntry z4;
    z4.id = "zenonia4";
    z4.title = "ZENONIA IV";
    z4.subtitle = "RETURN OF LEGEND";
    z4.year = "2011";
    z4.arch_label = "X86 HD";
    z4.apk_path = find_apk(apks_dir, {"Zenonia 4.apk", "zenonia4.apk", "ZENONIA 4.apk"});
    z4.apk_found = !z4.apk_path.empty();
    z4.playable = z4.apk_found;
    z4.accent_r = 0.45f; z4.accent_g = 0.92f; z4.accent_b = 0.35f;
    games.push_back(z4);

    return games;
}

// Draws a textured diagonal parallelogram slice clipped cleanly with geometry!
void draw_diagonal_slice(float x_top_l, float x_top_r, float x_bot_l, float x_bot_r,
                         float h, const SliceArt& art,
                         float accent_r, float accent_g, float accent_b,
                         float focus, bool is_selected) {
    // 1. Background rich vertical gradient inside the parallelogram
    float bg_mul = 0.22f + 0.28f * focus;
    float tr = accent_r * bg_mul * 0.45f;
    float tg = accent_g * bg_mul * 0.45f;
    float tb = accent_b * bg_mul * 0.55f;
    {
        UiVertex v[4] = {
            {x_top_l, 0.0f, 0, 0, tr,    tg,    tb,    1.0f},
            {x_top_r, 0.0f, 0, 0, tr,    tg,    tb,    1.0f},
            {x_bot_r, h,    0, 0, 0.04f, 0.05f, 0.08f, 1.0f},
            {x_bot_l, h,    0, 0, 0.04f, 0.05f, 0.08f, 1.0f},
        };
        ui_draw_quad(v, 0);
    }

    // 2. Full-bleed key artwork mapped cleanly onto the diagonal slice
    if (art.tex != 0 && art.w > 0 && art.h > 0 && !art.is_icon) {
        float img_aspect = static_cast<float>(art.w) / static_cast<float>(art.h);
        float cx_top = 0.5f * (x_top_l + x_top_r);
        float cx_bot = 0.5f * (x_bot_l + x_bot_r);
        float slice_cx = 0.5f * (cx_top + cx_bot);
        float zoom = 1.0f + 0.06f * focus;
        float full_w = h * img_aspect * zoom;

        auto x_to_u = [&](float x) -> float {
            float u = 0.5f + (x - slice_cx) / full_w;
            return std::max(0.0f, std::min(1.0f, u));
        };
        float v_pad = (1.0f - 1.0f / zoom) * 0.5f;
        float v_top = v_pad;
        float v_bot = 1.0f - v_pad;
        float bright = 0.44f + 0.56f * focus;

        UiVertex v[4] = {
            {x_top_l, 0.0f, x_to_u(x_top_l), v_top, bright, bright, bright, 1.0f},
            {x_top_r, 0.0f, x_to_u(x_top_r), v_top, bright, bright, bright, 1.0f},
            {x_bot_r, h,    x_to_u(x_bot_r), v_bot, bright, bright, bright, 1.0f},
            {x_bot_l, h,    x_to_u(x_bot_l), v_bot, bright, bright, bright, 1.0f},
        };
        ui_draw_quad(v, art.tex);
    } else if (art.tex != 0 && art.is_icon) {
        float cx = 0.25f * (x_top_l + x_top_r + x_bot_l + x_bot_r);
        float cy = h * 0.44f;
        float sz = (170.0f + 44.0f * focus);
        float bright = 0.55f + 0.45f * focus;

        float gl_l = x_top_l + (x_bot_l - x_top_l) * 0.65f;
        float gl_r = x_top_r + (x_bot_r - x_top_r) * 0.65f;
        {
            UiVertex v[4] = {
                {x_top_l, 0.0f,     0, 0, accent_r * 0.35f * bright, accent_g * 0.35f * bright, accent_b * 0.35f * bright, 0.0f},
                {x_top_r, 0.0f,     0, 0, accent_r * 0.35f * bright, accent_g * 0.35f * bright, accent_b * 0.35f * bright, 0.0f},
                {gl_r,    h * 0.65f, 0, 0, accent_r * 0.25f * bright, accent_g * 0.25f * bright, accent_b * 0.25f * bright, 0.55f},
                {gl_l,    h * 0.65f, 0, 0, accent_r * 0.25f * bright, accent_g * 0.25f * bright, accent_b * 0.25f * bright, 0.55f},
            };
            ui_draw_quad(v, 0);
        }
        {
            UiVertex v[4] = {
                {cx - sz * 0.5f, cy - sz * 0.5f, 0.0f, 0.0f, bright, bright, bright, 1.0f},
                {cx + sz * 0.5f, cy - sz * 0.5f, 1.0f, 0.0f, bright, bright, bright, 1.0f},
                {cx + sz * 0.5f, cy + sz * 0.5f, 1.0f, 1.0f, bright, bright, bright, 1.0f},
                {cx - sz * 0.5f, cy + sz * 0.5f, 0.0f, 1.0f, bright, bright, bright, 1.0f},
            };
            ui_draw_quad(v, art.tex);
        }
    }

    // 3. Smooth bottom dark vignette so title text pops cleanly
    float vig_y = h * 0.58f;
    auto lerp_x = [&](float xt, float xb, float t) { return xt + (xb - xt) * t; };
    float vl = lerp_x(x_top_l, x_bot_l, 0.58f);
    float vr = lerp_x(x_top_r, x_bot_r, 0.58f);
    {
        UiVertex v[4] = {
            {vl,      vig_y, 0, 0, 0.02f, 0.03f, 0.05f, 0.0f},
            {vr,      vig_y, 0, 0, 0.02f, 0.03f, 0.05f, 0.0f},
            {x_bot_r, h,     0, 0, 0.02f, 0.03f, 0.05f, 0.92f},
            {x_bot_l, h,     0, 0, 0.02f, 0.03f, 0.05f, 0.92f},
        };
        ui_draw_quad(v, 0);
    }

    // 4. Subtle top edge accent glow on the selected slice
    if (is_selected) {
        UiVertex v[4] = {
            {x_top_l,                        0.0f,      0, 0, accent_r, accent_g, accent_b, 0.85f},
            {x_top_r,                        0.0f,      0, 0, accent_r, accent_g, accent_b, 0.85f},
            {lerp_x(x_top_r, x_bot_r, 0.025f), h * 0.025f, 0, 0, accent_r, accent_g, accent_b, 0.0f},
            {lerp_x(x_top_l, x_bot_l, 0.025f), h * 0.025f, 0, 0, accent_r, accent_g, accent_b, 0.0f},
        };
        ui_draw_quad(v, 0);
    }
}

void draw_diagonal_divider(float x_top, float x_bot, float h, float half_w,
                           float r, float g, float b, float a) {
    UiVertex v[4] = {
        {x_top - half_w, 0.0f, 0, 0, r, g, b, a},
        {x_top + half_w, 0.0f, 0, 0, r, g, b, a},
        {x_bot + half_w, h,    0, 0, r, g, b, a},
        {x_bot - half_w, h,    0, 0, r, g, b, a},
    };
    ui_draw_quad(v, 0);
}

} // namespace

LauncherSelection run_collection_launcher(SDL_Window* window,
                                          SDL_GameController* /*controller*/,
                                          const std::string& apks_dir,
                                          const std::string& saves_root,
                                          LaunchConfig& shared_cfg) {
    auto games = discover_games(apks_dir);

    // Load artwork: prefer user-supplied clean textless art in <data_root>/art/zenonia{1..4}.{png,jpg},
    // otherwise extract directly from the player's local APKs at runtime.
    std::string art_dir = apks_dir;
    auto slash = art_dir.find_last_of('/');
    if (slash != std::string::npos) art_dir = art_dir.substr(0, slash) + "/art";
    else art_dir = "art";

    auto load_slice_art = [&](int idx, const std::vector<std::string>& apk_entries, bool is_icon) -> SliceArt {
        for (const char* ext : {".png", ".jpg", ".jpeg"}) {
            SliceArt a = load_art_from_file(art_dir + "/" + games[idx].id + ext);
            if (a.tex) return a;
        }
        return load_art_from_apk(games[idx].apk_path, apk_entries, is_icon);
    };

    std::vector<SliceArt> arts(4);
    arts[0] = load_slice_art(0, {"res/drawable/title.png", "res/drawable/title_m.png"}, false);
    arts[1] = load_slice_art(1, {"res/drawable/title.png"}, false);
    arts[2] = load_slice_art(2, {"res/4K.png", "res/Cm.png", "res/UU.png"}, false);
    arts[3] = load_slice_art(3, {"res/4d.png", "res/nf.png"}, true);

    // Load official transparent game logos from <data_root>/art/zenonia{1..4}_logo.png (or APK)
    auto load_slice_logo = [&](int idx, const std::vector<std::string>& apk_entries) -> SliceArt {
        for (const char* ext : {".png", ".jpg"}) {
            SliceArt a = load_art_from_file(art_dir + "/" + games[idx].id + "_logo" + ext);
            if (a.tex) return a;
        }
        if (!apk_entries.empty()) {
            return load_art_from_apk(games[idx].apk_path, apk_entries, false);
        }
        return SliceArt{};
    };

    std::vector<SliceArt> logos(4);
    logos[0] = load_slice_logo(0, {});
    logos[1] = load_slice_logo(1, {});
    logos[2] = load_slice_logo(2, {"res/MG.png"});
    logos[3] = load_slice_logo(3, {});

    auto cleanup_arts = [&]() {
        for (auto& a : arts) {
            if (a.tex) { glDeleteTextures(1, &a.tex); a.tex = 0; }
        }
        for (auto& l : logos) {
            if (l.tex) { glDeleteTextures(1, &l.tex); l.tex = 0; }
        }
    };

    int selected = 0;
    for (int i = 0; i < 4; ++i) {
        if (games[i].playable) { selected = i; break; }
    }

    // Smooth animation weights for each slice's width & focus
    float weights[4] = {0.25f, 0.25f, 0.25f, 0.25f};
    float focus[4]   = {0.0f, 0.0f, 0.0f, 0.0f};
    focus[selected] = 1.0f;

    shared_cfg.fps_override = 0;

    auto try_launch = [&](int idx) -> bool {
        return idx >= 0 && idx < 4 && games[idx].apk_found && games[idx].playable;
    };

    const float H = 800.0f;
    float W = 1280.0f;
    const float kSkew = 84.0f; // Diagonal slant across full screen height
    int frame_idx = 0;
    const bool dump_ui = (std::getenv("ZEN_DUMP_LAUNCHER") != nullptr);

    bool running = true;
    while (running) {
        int win_w = 1280, win_h = 800;
        SDL_GL_GetDrawableSize(window, &win_w, &win_h);
        W = H * static_cast<float>(std::max(1, win_w)) / static_cast<float>(std::max(1, win_h));
        // Animate slice widths & focus smoothly
        float target_w[4];
        for (int i = 0; i < 4; ++i) {
            target_w[i] = (i == selected) ? 0.34f : 0.22f;
            float tf = (i == selected) ? 1.0f : 0.0f;
            weights[i] += (target_w[i] - weights[i]) * 0.22f;
            focus[i]   += (tf - focus[i]) * 0.22f;
        }
        // Normalize weights
        float wsum = weights[0] + weights[1] + weights[2] + weights[3];
        for (int i = 0; i < 4; ++i) weights[i] /= wsum;

        // Compute top & bottom X boundaries for the 4 diagonal slices (padded by kSkew so corners stay full-bleed)
        float total_span = W + kSkew;
        float top_x[5], bot_x[5];
        top_x[0] = 0.0f;
        bot_x[0] = -kSkew;
        float acc = 0.0f;
        for (int i = 0; i < 4; ++i) {
            acc += weights[i];
            top_x[i + 1] = acc * total_span;
            bot_x[i + 1] = top_x[i + 1] - kSkew;
        }

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                cleanup_arts();
                return LauncherSelection{true, {}, shared_cfg};
            }
            if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
                switch (ev.key.keysym.sym) {
                    case SDLK_LEFT:
                    case SDLK_a:
                        selected = (selected + 3) % 4;
                        break;
                    case SDLK_RIGHT:
                    case SDLK_d:
                        selected = (selected + 1) % 4;
                        break;
                    case SDLK_RETURN:
                    case SDLK_SPACE:
                        if (try_launch(selected)) {
                            LaunchConfig cfg = shared_cfg;
                            cfg.apk_path = games[selected].apk_path;
                            cfg.save_dir = saves_root + "/" + games[selected].id;
                            cleanup_arts();
                            return LauncherSelection{false, games[selected].id, cfg};
                        }
                        break;
                    case SDLK_x:
                        shared_cfg.hide_touch_ui = !shared_cfg.hide_touch_ui;
                        break;
                    case SDLK_y:
                        shared_cfg.target_aspect = (shared_cfg.target_aspect > 0.0f) ? 0.0f : (5.0f / 3.0f);
                        break;
                    case SDLK_ESCAPE:
                        cleanup_arts();
                        return LauncherSelection{true, {}, shared_cfg};
                    default:
                        break;
                }
            } else if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
                switch (ev.cbutton.button) {
                    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
                        selected = (selected + 3) % 4;
                        break;
                    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
                        selected = (selected + 1) % 4;
                        break;
                    case SDL_CONTROLLER_BUTTON_A:
                        if (try_launch(selected)) {
                            LaunchConfig cfg = shared_cfg;
                            cfg.apk_path = games[selected].apk_path;
                            cfg.save_dir = saves_root + "/" + games[selected].id;
                            cleanup_arts();
                            return LauncherSelection{false, games[selected].id, cfg};
                        }
                        break;
                    case SDL_CONTROLLER_BUTTON_B:
                        cleanup_arts();
                        return LauncherSelection{true, {}, shared_cfg};
                    case SDL_CONTROLLER_BUTTON_X:
                        shared_cfg.hide_touch_ui = !shared_cfg.hide_touch_ui;
                        break;
                    case SDL_CONTROLLER_BUTTON_Y:
                        shared_cfg.target_aspect = (shared_cfg.target_aspect > 0.0f) ? 0.0f : (5.0f / 3.0f);
                        break;
                    default:
                        break;
                }
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                int ww = 1, wh = 1;
                SDL_GetWindowSize(window, &ww, &wh);
                float mx = static_cast<float>(ev.button.x) * W / static_cast<float>(std::max(1, ww));
                float my = static_cast<float>(ev.button.y) * H / static_cast<float>(std::max(1, wh));
                // Diagonal hit-test: project point back up to y=0 along the slice slant
                float mx_top = mx + (my / H) * kSkew;
                for (int i = 0; i < 4; ++i) {
                    if (mx_top >= top_x[i] && mx_top < top_x[i + 1]) {
                        if (selected == i && try_launch(i)) {
                            LaunchConfig cfg = shared_cfg;
                            cfg.apk_path = games[i].apk_path;
                            cfg.save_dir = saves_root + "/" + games[i].id;
                            cleanup_arts();
                            return LauncherSelection{false, games[i].id, cfg};
                        }
                        selected = i;
                        break;
                    }
                }
            } else if (ev.type == SDL_FINGERDOWN) {
                float mx = ev.tfinger.x * W;
                float my = ev.tfinger.y * H;
#ifdef __ANDROID__
                // Tappable Android bottom control bar (TOUCH UI & ASPECT toggles)
                if (my >= H - 56.0f) {
                    if (mx >= W * 0.42f && mx < W * 0.70f) {
                        shared_cfg.hide_touch_ui = !shared_cfg.hide_touch_ui;
                    } else if (mx >= W * 0.70f) {
                        shared_cfg.target_aspect = (shared_cfg.target_aspect > 0.0f) ? 0.0f : (5.0f / 3.0f);
                    }
                    continue;
                }
#endif
                float mx_top = mx + (my / H) * kSkew;
                for (int i = 0; i < 4; ++i) {
                    if (mx_top >= top_x[i] && mx_top < top_x[i + 1]) {
                        if (selected == i && try_launch(i)) {
                            LaunchConfig cfg = shared_cfg;
                            cfg.apk_path = games[i].apk_path;
                            cfg.save_dir = saves_root + "/" + games[i].id;
                            cleanup_arts();
                            return LauncherSelection{false, games[i].id, cfg};
                        }
                        selected = i;
                        break;
                    }
                }
            }
        }

        ui_begin_frame(win_w, win_h, W, H);

        // Draw all 4 full-bleed diagonal slices
        for (int i = 0; i < 4; ++i) {
            draw_diagonal_slice(top_x[i], top_x[i + 1], bot_x[i], bot_x[i + 1],
                                H, arts[i],
                                games[i].accent_r, games[i].accent_g, games[i].accent_b,
                                focus[i], i == selected);
        }

        // Crisp dark diagonal slash dividers between slices
        for (int i = 1; i <= 3; ++i) {
            draw_diagonal_divider(top_x[i], bot_x[i], H, 4.5f, 0.02f, 0.03f, 0.05f, 1.0f);
        }

        // Bright glowing accent edges framing the active slice
        {
            const auto& g = games[selected];
            if (selected > 0) {
                draw_diagonal_divider(top_x[selected], bot_x[selected], H, 2.2f,
                                      g.accent_r, g.accent_g, g.accent_b, 0.95f);
            }
            if (selected < 3) {
                draw_diagonal_divider(top_x[selected + 1], bot_x[selected + 1], H, 2.2f,
                                      g.accent_r, g.accent_g, g.accent_b, 0.95f);
            }
        }

        // Official game logo (or fallback Roman numeral) near the bottom of each diagonal slice
        const char* roman[4] = {"I", "II", "III", "IV"};
        for (int i = 0; i < 4; ++i) {
            const auto& g = games[i];
            float y_label = H - 135.0f;
            float t = y_label / H;
            float xl = top_x[i] + (bot_x[i] - top_x[i]) * t;
            float xr = top_x[i + 1] + (bot_x[i + 1] - top_x[i + 1]) * t;
            float slice_w = std::max(140.0f, xr - xl);
            float cx = std::max(95.0f, std::min(W - 95.0f, 0.5f * (xl + xr)));

            float b = 0.58f + 0.42f * focus[i];
            if (logos[i].tex != 0 && logos[i].w > 0 && logos[i].h > 0) {
                float aspect = static_cast<float>(logos[i].w) / static_cast<float>(logos[i].h);
                float max_w = std::min(slice_w * (0.76f + 0.08f * focus[i]), 310.0f);
                float max_h = 110.0f + 22.0f * focus[i];
                float lw = max_w;
                float lh = lw / aspect;
                if (lh > max_h) {
                    lh = max_h;
                    lw = lh * aspect;
                }
                float x0 = cx - lw * 0.5f;
                float y0 = y_label - lh * 0.5f;

                // Soft dark drop shadow behind logo for crisp readability
                {
                    UiVertex sv[4] = {
                        {x0 + 3.0f,      y0 + 4.0f,      0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.65f},
                        {x0 + lw + 3.0f, y0 + 4.0f,      1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.65f},
                        {x0 + lw + 3.0f, y0 + lh + 4.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.65f},
                        {x0 + 3.0f,      y0 + lh + 4.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.65f},
                    };
                    ui_draw_quad(sv, logos[i].tex);
                }
                {
                    UiVertex lv[4] = {
                        {x0,      y0,      0.0f, 0.0f, b, b, b, 1.0f},
                        {x0 + lw, y0,      1.0f, 0.0f, b, b, b, 1.0f},
                        {x0 + lw, y0 + lh, 1.0f, 1.0f, b, b, b, 1.0f},
                        {x0,      y0 + lh, 0.0f, 1.0f, b, b, b, 1.0f},
                    };
                    ui_draw_quad(lv, logos[i].tex);
                }
            } else {
                float num_scale = 4.2f + 1.0f * focus[i];
                PixelFont::draw_text_centered(roman[i], cx + 2.0f, y_label - 34.0f + 2.0f, num_scale, 0.0f, 0.0f, 0.0f, 0.85f);
                PixelFont::draw_text_centered(roman[i], cx, y_label - 34.0f, num_scale,
                                              i == selected ? g.accent_r : b,
                                              i == selected ? g.accent_g : b,
                                              i == selected ? g.accent_b : b);
                float title_scale = 2.0f + 0.35f * focus[i];
                PixelFont::draw_text_centered(g.title.c_str(), cx + 1.5f, y_label + 14.0f + 1.5f, title_scale, 0.0f, 0.0f, 0.0f, 0.85f);
                PixelFont::draw_text_centered(g.title.c_str(), cx, y_label + 14.0f, title_scale, b, b, b);
            }

            if (!g.apk_found) {
                PixelFont::draw_text_centered("NO APK", cx, y_label + 62.0f, 1.5f, 0.95f, 0.40f, 0.40f);
            }
        }

        // Ultra-minimal translucent bottom control strip
#ifdef __ANDROID__
        PixelFont::draw_rect(0.0f, H - 52.0f, W, 52.0f, 0.03f, 0.04f, 0.07f, 0.82f);
        PixelFont::draw_text_centered("TAP SLICE TO PLAY", W * 0.21f, H - 33.0f, 1.85f, 0.78f, 0.85f, 0.95f);

        // Tappable TOUCH UI pill
        PixelFont::draw_rect(W * 0.43f, H - 44.0f, W * 0.25f, 36.0f, 0.10f, 0.14f, 0.22f, 0.92f);
        PixelFont::draw_border(W * 0.43f, H - 44.0f, W * 0.25f, 36.0f, 1.5f, 0.30f, 0.72f, 0.98f, 0.75f);
        char touch_btn[64];
        std::snprintf(touch_btn, sizeof(touch_btn), "TOUCH UI: %s", shared_cfg.hide_touch_ui ? "OFF" : "ON");
        PixelFont::draw_text_centered(touch_btn, W * 0.555f, H - 33.0f, 1.8f, 0.92f, 0.96f, 1.0f);

        // Tappable ASPECT pill
        PixelFont::draw_rect(W * 0.71f, H - 44.0f, W * 0.26f, 36.0f, 0.10f, 0.14f, 0.22f, 0.92f);
        PixelFont::draw_border(W * 0.71f, H - 44.0f, W * 0.26f, 36.0f, 1.5f, 0.30f, 0.72f, 0.98f, 0.75f);
        char aspect_btn[64];
        std::snprintf(aspect_btn, sizeof(aspect_btn), "ASPECT: %s", shared_cfg.target_aspect > 0.0f ? "NATIVE" : "FULL");
        PixelFont::draw_text_centered(aspect_btn, W * 0.84f, H - 33.0f, 1.8f, 0.92f, 0.96f, 1.0f);
#else
        PixelFont::draw_rect(0.0f, H - 44.0f, W, 44.0f, 0.03f, 0.04f, 0.07f, 0.78f);
        char bar[256];
        std::snprintf(bar, sizeof(bar),
                      "[A] PLAY   [X] TOUCH: %s   [Y] ASPECT: %s   [B] QUIT",
                      shared_cfg.hide_touch_ui ? "OFF" : "ON",
                      shared_cfg.target_aspect > 0.0f ? "NATIVE" : "FULL");
        PixelFont::draw_text_centered(bar, W * 0.5f, H - 29.0f, 1.75f, 0.78f, 0.85f, 0.95f);
#endif

        if (dump_ui && frame_idx == 20) {
            std::vector<uint8_t> rgb(static_cast<size_t>(win_w) * static_cast<size_t>(win_h) * 3);
            glReadPixels(0, 0, win_w, win_h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
            if (FILE* f = std::fopen("/tmp/zen_launcher.ppm", "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", win_w, win_h);
                for (int y = win_h - 1; y >= 0; --y) {
                    std::fwrite(&rgb[static_cast<size_t>(y) * win_w * 3], 1, static_cast<size_t>(win_w) * 3, f);
                }
                std::fclose(f);
            }
        }
        ++frame_idx;

        ui_end_frame();
        SDL_GL_SwapWindow(window);
        SDL_Delay(16);
    }

    cleanup_arts();
    return LauncherSelection{true, {}, shared_cfg};
}

} // namespace zen
