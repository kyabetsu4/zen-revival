#include "nexus2_arm32_plugin.h"

#include "zen/gl_ui.h"
#include "zen/gles1_bridge.h"
#include "zen/pixel_font.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace zen {

namespace {
// Nexus2 Clet event IDs (shared across Zenonia 1, 2, 3)
constexpr int kEventKeyDown     = 2;
constexpr int kEventKeyUp       = 3;
constexpr int kEventPointerDown = 0x17; // 23
constexpr int kEventPointerUp   = 0x18; // 24
constexpr int kEventPointerMove = 0x19; // 25
constexpr int kEventJavaSignal  = 0x1f; // 31 (Java UI -> C++ advance/action signal)

// Nexus2 GxKey codes
constexpr int kKeyUp     = -1;
constexpr int kKeyDown   = -2;
constexpr int kKeyLeft   = -3;
constexpr int kKeyRight  = -4;
constexpr int kKeyAction = -5;
constexpr int kKeyMenu   = -6;
constexpr int kKeyBack   = -16;
constexpr int kKeySkill1 = '1';
constexpr int kKeySkill2 = '3';
constexpr int kKeySkill3 = '7';
constexpr int kKeySkill4 = '9';
} // namespace

Nexus2Arm32Plugin::Nexus2Arm32Plugin(Nexus2Arm32Config cfg)
    : cfg_(std::move(cfg)), target_fps_(cfg_.default_fps) {}

Nexus2Arm32Plugin::~Nexus2Arm32Plugin() {
    shutdown();
}

std::unique_ptr<Nexus2Arm32Plugin> Nexus2Arm32Plugin::create_zenonia1() {
    Nexus2Arm32Config cfg;
    cfg.id = "zenonia1";
    cfg.title = "ZENONIA 1";
    cfg.so_path = "lib/armeabi/libmerkava.so";
    cfg.version = "1.6.1";
    cfg.player_name = "Regret";
    cfg.init_width = 800;
    cfg.init_height = 480;
    cfg.logical_width = 320;
    cfg.logical_height = 240;
    cfg.default_fps = 20;
    return std::make_unique<Nexus2Arm32Plugin>(std::move(cfg));
}

std::unique_ptr<Nexus2Arm32Plugin> Nexus2Arm32Plugin::create_zenonia2() {
    Nexus2Arm32Config cfg;
    cfg.id = "zenonia2";
    cfg.title = "ZENONIA 2: The Lost Memories";
    cfg.so_path = "lib/armeabi/libzenonia2.so";
    cfg.version = "1.0.5";
    cfg.player_name = "Lu";
    cfg.init_width = 800;
    cfg.init_height = 480;
    cfg.logical_width = 400;
    cfg.logical_height = 240;
    cfg.default_fps = 20;
    return std::make_unique<Nexus2Arm32Plugin>(std::move(cfg));
}

std::unique_ptr<Nexus2Arm32Plugin> Nexus2Arm32Plugin::create_zenonia3() {
    Nexus2Arm32Config cfg;
    cfg.id = "zenonia3";
    cfg.title = "Zenonia 3: The Midgard Story (zen-revival)";
    cfg.so_path = "lib/armeabi-v7a/libgameDSO.so";
    cfg.version = "1.0.7";
    cfg.player_name = "Chael";
    cfg.init_width = 800;
    cfg.init_height = 480;
    cfg.logical_width = 400;
    cfg.logical_height = 240;
    cfg.default_fps = 22;
    return std::make_unique<Nexus2Arm32Plugin>(std::move(cfg));
}

std::unique_ptr<Nexus2Arm32Plugin> Nexus2Arm32Plugin::create_zenonia4() {
    Nexus2Arm32Config cfg;
    cfg.id = "zenonia4";
    cfg.title = "Zenonia 4: Return of the Legend (zen-revival)";
    cfg.so_path = "lib/armeabi-v7a/libgameDSO.so";
    cfg.version = "1.2.4";
    cfg.player_name = "Regret";
    cfg.init_width = 800;
    cfg.init_height = 480;
    cfg.logical_width = 800;
    cfg.logical_height = 480;
    cfg.default_fps = 22;
    return std::make_unique<Nexus2Arm32Plugin>(std::move(cfg));
}

void Nexus2Arm32Plugin::register_jni_callbacks() {
    constexpr const char* kCls = "com/gamevil/nexus2/Natives";
    auto reg = [this](const char* name, const char* sig, Arm32Runtime::JniCallback cb) {
        arm_.register_jni_method(kCls, name, sig, std::move(cb));
    };

    // Asset access (exact uncompressed byte size for isAssetExist!)
    reg("isAssetExist", "(Ljava/lang/String;)I", [this](Arm32Runtime& rt, const std::vector<uint32_t>& args) -> uint32_t {
        std::string p = args.empty() ? "" : rt.jni_get_string_utf(args[0]);
        int sz = vfs_.asset_size(p);
        if (std::getenv("ZEN_VERBOSE_LOG")) {
            std::fprintf(stderr, "[%s] isAssetExist('%s') -> %d\n", cfg_.id.c_str(), p.c_str(), sz);
        }
        return static_cast<uint32_t>(sz);
    });

    reg("readAssete", "(Ljava/lang/String;)[B", [this](Arm32Runtime& rt, const std::vector<uint32_t>& args) -> uint32_t {
        std::string p = args.empty() ? "" : rt.jni_get_string_utf(args[0]);
        std::vector<uint8_t> data;
        if (vfs_.read_asset(p, data)) {
            if (std::getenv("ZEN_VERBOSE_LOG")) {
                std::fprintf(stderr, "[%s] readAssete('%s') -> %zu bytes\n", cfg_.id.c_str(), p.c_str(), data.size());
            }
            return rt.jni_new_byte_array(data);
        }
        std::fprintf(stderr, "[%s] Missing asset: '%s'\n", cfg_.id.c_str(), p.c_str());
        return 0;
    });

    // Save file helpers
    reg("getAbsolueFilePath", "()Ljava/lang/String;", [this](Arm32Runtime& rt, const std::vector<uint32_t>&) -> uint32_t {
        std::string dir = vfs_.save_dir();
        if (!dir.empty() && dir.back() != '/') dir.push_back('/');
        return rt.jni_new_string_utf(dir);
    });

    reg("isFileExist", "(Ljava/lang/String;)I", [this](Arm32Runtime& rt, const std::vector<uint32_t>& args) -> uint32_t {
        std::string p = args.empty() ? "" : rt.jni_get_string_utf(args[0]);
        return vfs_.save_file_exists(p) ? 1u : 0u;
    });

    // Display options
    reg("getGLOptionLinear", "()I", [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t {
        return 0; // Crisp pixel art
    });
    reg("saveGLOptionLinear", "(I)V", [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t {
        return 0;
    });

    // Device / Player metadata (used by Zenonia 2)
    auto return_ascii_bytes = [](const std::string& val) -> Arm32Runtime::JniCallback {
        return [val](Arm32Runtime& rt, const std::vector<uint32_t>&) -> uint32_t {
            return rt.jni_new_byte_array(reinterpret_cast<const uint8_t*>(val.data()), val.size());
        };
    };

    reg("getVersion", "()Ljava/lang/String;", [this](Arm32Runtime& rt, const std::vector<uint32_t>&) -> uint32_t {
        return rt.jni_new_string_utf(cfg_.version);
    });
    reg("getPhoneModel", "()[B", return_ascii_bytes("SteamDeck"));
    reg("getPhoneNumber", "()[B", return_ascii_bytes("0000000000"));
    reg("getPlayerNameByte", "()[B", return_ascii_bytes(cfg_.player_name));
    reg("getIDByte", "()[B", return_ascii_bytes("SteamDeck"));
    reg("getPWByte", "()[B", return_ascii_bytes("0000"));
    reg("getRePWByte", "()[B", return_ascii_bytes("0000"));
    reg("getNumberByte", "()[B", return_ascii_bytes("0000"));
    reg("getMsgByte", "()[B", return_ascii_bytes(""));
    reg("getIDFromData", "()Ljava/lang/String;", [](Arm32Runtime& rt, const std::vector<uint32_t>&) -> uint32_t {
        return rt.jni_new_string_utf("SteamDeck");
    });
    reg("getPWFromData", "()Ljava/lang/String;", [](Arm32Runtime& rt, const std::vector<uint32_t>&) -> uint32_t {
        return rt.jni_new_string_utf("0000");
    });
    reg("getPasswordHash", "(Ljava/lang/String;)Ljava/lang/String;", [](Arm32Runtime& rt, const std::vector<uint32_t>&) -> uint32_t {
        return rt.jni_new_string_utf("0000");
    });

    // Offline stubs
    reg("isNetAvailable", "()I", [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t { return 0; });
    reg("requestIAP", "(ILjava/lang/String;)V", [this](Arm32Runtime&, const std::vector<uint32_t>& args) -> uint32_t {
        if (!args.empty()) {
            pending_iap_item_ = static_cast<int>(args[0]);
            std::fprintf(stderr, "[%s] Offline IAP granted for item %d\n", cfg_.id.c_str(), pending_iap_item_);
        }
        return 0;
    });
    reg("requestIAP", "(I)V", [this](Arm32Runtime&, const std::vector<uint32_t>& args) -> uint32_t {
        if (!args.empty()) {
            pending_iap_item_ = static_cast<int>(args[0]);
            std::fprintf(stderr, "[%s] Offline IAP granted for item %d\n", cfg_.id.c_str(), pending_iap_item_);
        }
        return 0;
    });
    reg("openStoreWithProductId", "(Ljava/lang/String;)V", [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t { return 0; });
    reg("TrackEventDispatch", "(Ljava/lang/String;I)V", [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t { return 0; });
    reg("TrackPageViewDispatch", "(Ljava/lang/String;)V", [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t { return 0; });

    // Audio
    reg("OnSoundPlay", "(IIZ)V", [this](Arm32Runtime&, const std::vector<uint32_t>& args) -> uint32_t {
        if (args.size() >= 3) {
            int sid = static_cast<int>(args[0]);
            int vol = static_cast<int>(args[1]);
            bool loop = (args[2] != 0);
            audio_.play(sid, vol, loop);
        }
        return 0;
    });

    reg("OnStopSound", "()V", [this](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t {
        audio_.stop_bgm();
        return 0;
    });

    reg("OnVibrate", "(I)V", [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t {
        return 0;
    });

    // Timing & UI state
    reg("SetSpeed", "(I)V", [this](Arm32Runtime&, const std::vector<uint32_t>& args) -> uint32_t {
        if (!args.empty()) {
            int fps = static_cast<int>(args[0]);
            if (fps > 0) {
                target_fps_ = std::max(10, std::min(60, fps));
                std::fprintf(stderr, "[%s] SetSpeed(%d) -> %d fps\n", cfg_.id.c_str(), fps, target_fps_);
            }
        }
        return 0;
    });

    reg("OnUIStatusChange", "(I)V", [this](Arm32Runtime&, const std::vector<uint32_t>& args) -> uint32_t {
        if (!args.empty()) {
            int st = static_cast<int>(args[0]);
            if (st != current_ui_status_) {
                std::fprintf(stderr, "[%s] OnUIStatusChange(%d)\n", cfg_.id.c_str(), st);
                current_ui_status_ = st;
            }
        }
        return 0;
    });

    reg("OnEvent", "(I)V", [this](Arm32Runtime&, const std::vector<uint32_t>& args) -> uint32_t {
        if (!args.empty()) {
            std::fprintf(stderr, "[%s] OnEvent(%d)\n", cfg_.id.c_str(), static_cast<int>(args[0]));
        }
        return 0;
    });

    // Misc Zenonia 2 UI / keyboard / dialog no-ops
    auto noop = [](Arm32Runtime&, const std::vector<uint32_t>&) -> uint32_t { return 0; };
    reg("OnShowSaveButton", "(Z)V", noop);
    reg("OnOpenMiniMap", "(Z)V", noop);
    reg("hideEditView", "()V", noop);
    reg("hideLoadingDialog", "()V", noop);
    reg("showLoadingDialog", "()V", noop);
    reg("showKeyboardForNumber", "()V", noop);
    reg("showKeyboardForMsg", "()V", noop);
    reg("showKeyboardForID", "()V", noop);
    reg("showKeyboardForPassword", "()V", noop);
    reg("showKeyboardForRePassword", "()V", noop);
    reg("saveIDData", "(Ljava/lang/String;)V", noop);
    reg("savePWData", "(Ljava/lang/String;)V", noop);
    reg("clearPlayerName", "()V", noop);
    reg("setReplyID", "(Ljava/lang/String;)V", noop);
}

void Nexus2Arm32Plugin::apply_touch_ui_visibility() {
    // Only force-hide touch controls when hide_touch_ui is enabled!
    // When touch UI is ON, let the game's own state machine show/hide buttons per screen.
    if (!config_.hide_touch_ui) return;

    const uint32_t env = arm_.jni_env_addr();
    if (fn_set_dpad_block_)     arm_.call(fn_set_dpad_block_, env, natives_cls_, 1u);
    if (fn_set_show_dir_)       arm_.call(fn_set_show_dir_, env, natives_cls_, 0u);
    if (fn_set_show_select_)    arm_.call(fn_set_show_select_, env, natives_cls_, 0u);
    if (fn_set_show_cancel_)    arm_.call(fn_set_show_cancel_, env, natives_cls_, 0u);
    if (fn_set_show_back_)      arm_.call(fn_set_show_back_, env, natives_cls_, 0u);
    if (fn_set_show_game_menu_) arm_.call(fn_set_show_game_menu_, env, natives_cls_, 0u);
    if (fn_set_show_map_)       arm_.call(fn_set_show_map_, env, natives_cls_, 0u);
    if (fn_set_show_slot_swap_) arm_.call(fn_set_show_slot_swap_, env, natives_cls_, 0u);
}

bool Nexus2Arm32Plugin::init(const LaunchConfig& config, int logical_w, int logical_h) {
    (void)logical_w;
    (void)logical_h;
    config_ = config;

    std::error_code ec;
    std::filesystem::create_directories(config.save_dir, ec);

    vfs_.set_save_dir(config.save_dir);
    if (!vfs_.open_apk(config.apk_path)) {
        std::fprintf(stderr, "[%s] Failed to open APK: %s\n", cfg_.id.c_str(), config.apk_path.c_str());
        return false;
    }

    // Initialize audio mixer from resources.arsc R.raw table
    auto raw_sounds = vfs_.parse_raw_resource_paths();
    // Zenonia 1 passes the literal numeric suffix of res/raw/snd_NNN.{mp3,ogg}
    // (0..41 = SFX, 100..108 = BGM), which has a gap between 41 and 100!
    if (cfg_.id == "zenonia1") {
        std::vector<std::string> by_num;
        for (const auto& p : raw_sounds) {
            auto pos = p.find("snd_");
            if (pos != std::string::npos) {
                int num = std::atoi(p.c_str() + pos + 4);
                if (num >= 0 && num < 512) {
                    if (static_cast<size_t>(num) >= by_num.size()) {
                        by_num.resize(static_cast<size_t>(num) + 1);
                    }
                    by_num[static_cast<size_t>(num)] = p;
                }
            }
        }
        if (!by_num.empty()) {
            raw_sounds = std::move(by_num);
        }
    }
    audio_.init(&vfs_, std::move(raw_sounds));

    if (!arm_.init(config.save_dir)) {
        std::fprintf(stderr, "[%s] Failed to initialize ARM32 runtime\n", cfg_.id.c_str());
        return false;
    }

    register_jni_callbacks();

    std::vector<uint8_t> so_bytes;
    if (!vfs_.read_entry(cfg_.so_path, so_bytes)) {
        std::fprintf(stderr, "[%s] APK does not contain %s\n", cfg_.id.c_str(), cfg_.so_path.c_str());
        return false;
    }

    if (!arm_.load_elf(so_bytes.data(), so_bytes.size())) {
        std::fprintf(stderr, "[%s] Failed to load ARM32 ELF %s\n", cfg_.id.c_str(), cfg_.so_path.c_str());
        return false;
    }

    // Resolve exported JNI entry points
    fn_init_global_ref_  = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_InitializeJNIGlobalRef");
    fn_native_init_      = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeInit");
    fn_native_init_buf_  = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeInitWithBufferSize");
    fn_native_init_dev_  = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeInitDeviceInfo");
    fn_native_resize_    = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeResize");
    fn_native_render_    = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeRender");
    fn_handle_clet_event_= arm_.find_symbol("Java_com_gamevil_nexus2_Natives_handleCletEvent");
    fn_set_input_event_  = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_setInputEvent");
    fn_pause_            = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativePauseClet");
    fn_resume_           = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeResumeClet");
    fn_destroy_          = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeDestroyClet");

    fn_set_dpad_block_     = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetDpadDrawingBlock");
    fn_set_show_dir_       = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetShowDirectionButton");
    fn_set_show_select_    = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetShowSelectButton");
    fn_set_show_cancel_    = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetShowCancelButton");
    fn_set_show_back_      = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetShowBackButton");
    fn_set_show_game_menu_ = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetShowGameMenuButton");
    fn_set_show_map_       = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetShowMapButton");
    fn_set_show_slot_swap_ = arm_.find_symbol("Java_com_gamevil_nexus2_Natives_SetShowSlotSwapButton");

    // Patch out GVUIPlayerController::Draw() on Z3/Z4 when touch UI is hidden
    if (config_.hide_touch_ui) {
        if (uint32_t fn_ui_draw = arm_.find_symbol("_ZN20GVUIPlayerController4DrawEv")) {
            if (void* host_p = arm_.guest_to_host(fn_ui_draw & ~1u)) {
                if (fn_ui_draw & 1u) {
                    uint16_t thumb_ret = 0x4770; // bx lr (Thumb)
                    std::memcpy(host_p, &thumb_ret, sizeof(thumb_ret));
                } else {
                    uint32_t arm_ret = 0xE12FFF1Eu; // bx lr (ARM)
                    std::memcpy(host_p, &arm_ret, sizeof(arm_ret));
                }
                std::fprintf(stderr, "[%s] Patched GVUIPlayerController::Draw() (touch UI hidden)\n", cfg_.id.c_str());
            }
        }
    }

    if ((!fn_native_init_ && !fn_native_init_buf_) || !fn_native_render_) {
        std::fprintf(stderr, "[%s] Missing required JNI symbols (init=0x%x init_buf=0x%x render=0x%x)\n",
                     cfg_.id.c_str(), fn_native_init_, fn_native_init_buf_, fn_native_render_);
        return false;
    }

    // Call JNI_OnLoad if exported
    if (uint32_t fn_onload = arm_.find_symbol("JNI_OnLoad")) {
        std::fprintf(stderr, "[%s] Calling JNI_OnLoad...\n", cfg_.id.c_str());
        arm_.call(fn_onload, arm_.java_vm_addr(), 0);
    }

    natives_cls_ = arm_.jni_find_class("com/gamevil/nexus2/Natives");
    const uint32_t env = arm_.jni_env_addr();

    if (fn_init_global_ref_) {
        std::fprintf(stderr, "[%s] Calling InitializeJNIGlobalRef...\n", cfg_.id.c_str());
        arm_.call(fn_init_global_ref_, env, natives_cls_);
    }

    std::fprintf(stderr, "[%s] Calling NativeInit...\n", cfg_.id.c_str());
    if (fn_native_init_buf_) {
        arm_.call(fn_native_init_buf_, env, natives_cls_,
                  static_cast<uint32_t>(cfg_.init_width), static_cast<uint32_t>(cfg_.init_height));
        if (fn_native_init_dev_) {
            arm_.call(fn_native_init_dev_, env, natives_cls_,
                      static_cast<uint32_t>(cfg_.init_width), static_cast<uint32_t>(cfg_.init_height));
        }
    } else {
        arm_.call(fn_native_init_, env, natives_cls_);
    }

    if (fn_native_resize_) {
        std::fprintf(stderr, "[%s] Calling NativeResize(%d, %d)...\n",
                     cfg_.id.c_str(), cfg_.init_width, cfg_.init_height);
        arm_.call(fn_native_resize_, env, natives_cls_,
                  static_cast<uint32_t>(cfg_.init_width),
                  static_cast<uint32_t>(cfg_.init_height));
    }

    apply_touch_ui_visibility();

    initialized_ = true;
    std::fprintf(stderr, "[%s] Initialized via ARM32 JIT! Touch UI: %s\n",
                 cfg_.id.c_str(), config_.hide_touch_ui ? "HIDDEN" : "ON");
    return true;
}

void Nexus2Arm32Plugin::render_frame() {
    if (!initialized_ || !fn_native_render_) return;

    if (pending_iap_item_ >= 0) {
        int item = pending_iap_item_;
        pending_iap_item_ = -1;
        send_clet_event(0x20, 1, item);
    }

    // Step through queued Zenonia 3 Home Menu key press (hold 2 frames so KeyProcMenu latches)
    if (pending_macro_target_ >= 0) {
        if (pending_macro_timer_ > 0) {
            --pending_macro_timer_;
        } else {
            int gx_key = (pending_macro_target_ == 0) ? 49 : kKeyAction;
            if (pending_macro_step_ == 0) {
                send_clet_event(kEventKeyDown, gx_key, 0);
                pending_macro_step_ = 1;
                pending_macro_timer_ = 2;
            } else {
                send_clet_event(kEventKeyUp, gx_key, 0);
                pending_macro_target_ = -1;
                pending_macro_step_ = 0;
            }
        }
    }

    // Zenonia 2 & 3's initial status 1 is a Java splash/title wait; send Java signal once
    if ((cfg_.id == "zenonia2" || cfg_.id == "zenonia3") && !boot_title_skipped_ && current_ui_status_ == 1) {
        if (cfg_.id == "zenonia3") {
            if ((frame_count_ % 15) == 5) {
                send_clet_event(kEventJavaSignal, kKeyAction, 0);
            }
        } else if (frame_count_ == 25 || frame_count_ == 40) {
            send_clet_event(kEventJavaSignal, kKeyAction, 0);
        } else if (frame_count_ == 45) {
            boot_title_skipped_ = true;
        }
    }
    if (cfg_.id == "zenonia3" && current_ui_status_ > 1) {
        boot_title_skipped_ = true;
    }

    arm_.call(fn_native_render_, arm_.jni_env_addr(), natives_cls_);
    ++frame_count_;

    // Zenonia 3 Home Menu (status 2): Android renders Java buttons over a blank/green C++ canvas
    if (cfg_.id == "zenonia3" && current_ui_status_ == 2) {
        render_z3_home_menu();
    }

    // Re-apply touch UI hiding on early frames in case game resets visibility on state transitions
    if (config_.hide_touch_ui && (frame_count_ == 1 || (frame_count_ % 30) == 0)) {
        apply_touch_ui_visibility();
    }
}

void Nexus2Arm32Plugin::render_z3_home_menu() {
    GLint vp[4] = {0, 0, 800, 480};
    glGetIntegerv(GL_VIEWPORT, vp);
    ui_begin_frame(vp[2], vp[3], 400.0f, 240.0f);
    glViewport(vp[0], vp[1], vp[2], vp[3]);

    PixelFont::draw_rect(0, 0, 400, 240, 0.05f, 0.08f, 0.14f, 1.0f);
    PixelFont::draw_rect(0, 0, 400, 68, 0.09f, 0.14f, 0.24f, 1.0f);
    PixelFont::draw_rect(0, 67, 400, 2, 0.25f, 0.72f, 1.00f, 0.9f);

    PixelFont::draw_text_centered("ZENONIA 3", 200, 16, 3.2f, 0.96f, 0.98f, 1.0f);
    PixelFont::draw_text_centered("THE MIDGARD STORY", 200, 46, 1.4f, 0.45f, 0.78f, 1.0f);

    const char* items[3] = {"CONTINUE", "NEW GAME", "BACK TO COLLECTION"};
    for (int i = 0; i < 3; ++i) {
        float y = 92.0f + i * 40.0f;
        bool sel = (i == home_menu_sel_);
        PixelFont::draw_rect(86, y, 228, 30, sel ? 0.14f : 0.08f, sel ? 0.26f : 0.12f, sel ? 0.44f : 0.20f, 0.96f);
        PixelFont::draw_border(86, y, 228, 30, sel ? 2.0f : 1.0f,
                               sel ? 0.35f : 0.22f, sel ? 0.82f : 0.30f, sel ? 1.0f : 0.44f, 0.95f);
        PixelFont::draw_text_centered(items[i], 200, y + 9.0f, 1.7f,
                                      sel ? 1.0f : 0.78f, sel ? 1.0f : 0.84f, sel ? 1.0f : 0.92f);
    }
    ui_end_frame();
}

void Nexus2Arm32Plugin::activate_z3_home_item(int idx) {
    if (idx == 2) {
        wants_exit_ = true;
    } else {
        pending_macro_target_ = idx;
        pending_macro_step_ = 0;
        pending_macro_timer_ = 0;
    }
}

void Nexus2Arm32Plugin::send_clet_event(int type, int p1, int p2) {
    if (!initialized_ || !fn_handle_clet_event_) return;
    arm_.call(fn_handle_clet_event_, arm_.jni_env_addr(), natives_cls_,
              static_cast<uint32_t>(type),
              static_cast<uint32_t>(p1),
              static_cast<uint32_t>(p2));
}

void Nexus2Arm32Plugin::on_pointer_down(int x, int y) {
    if (cfg_.id == "zenonia3" && current_ui_status_ == 2) {
        for (int i = 0; i < 3; ++i) {
            float by = 92.0f + i * 40.0f;
            if (x >= 86 && x <= 314 && y >= by && y <= by + 30.0f) {
                home_menu_sel_ = i;
                activate_z3_home_item(i);
                return;
            }
        }
        return;
    }
    send_clet_event(kEventPointerDown, x, y);
}

void Nexus2Arm32Plugin::on_pointer_move(int x, int y) {
    send_clet_event(kEventPointerMove, x, y);
}

void Nexus2Arm32Plugin::on_pointer_up(int x, int y) {
    send_clet_event(kEventPointerUp, x, y);
}

void Nexus2Arm32Plugin::on_key_event(SDL_Keycode key, bool down) {
    int ev = down ? kEventKeyDown : kEventKeyUp;
    switch (key) {
        case SDLK_UP:
        case SDLK_w: send_clet_event(ev, kKeyUp, 0); break;
        case SDLK_DOWN:
        case SDLK_s: send_clet_event(ev, kKeyDown, 0); break;
        case SDLK_LEFT:
        case SDLK_a: send_clet_event(ev, kKeyLeft, 0); break;
        case SDLK_RIGHT:
        case SDLK_d: send_clet_event(ev, kKeyRight, 0); break;
        case SDLK_RETURN:
        case SDLK_SPACE:
        case SDLK_z: send_clet_event(ev, kKeyAction, 0); break;
        case SDLK_1: send_clet_event(ev, kKeySkill1, 0); break;
        case SDLK_2: send_clet_event(ev, kKeySkill2, 0); break;
        case SDLK_3: send_clet_event(ev, kKeySkill3, 0); break;
        case SDLK_4: send_clet_event(ev, kKeySkill4, 0); break;
        case SDLK_TAB: send_clet_event(ev, kKeyMenu, 0); break;
        case SDLK_ESCAPE:
        case SDLK_BACKSPACE:
        case SDLK_x: send_clet_event(ev, kKeyBack, 0); break;
        default: break;
    }
}

void Nexus2Arm32Plugin::on_gamepad_button(SDL_GameControllerButton btn, bool down) {
    if (cfg_.id == "zenonia3" && current_ui_status_ == 2) {
        if (!down) return;
        if (btn == SDL_CONTROLLER_BUTTON_DPAD_UP) home_menu_sel_ = (home_menu_sel_ + 2) % 3;
        else if (btn == SDL_CONTROLLER_BUTTON_DPAD_DOWN) home_menu_sel_ = (home_menu_sel_ + 1) % 3;
        else if (btn == SDL_CONTROLLER_BUTTON_A) activate_z3_home_item(home_menu_sel_);
        else if (btn == SDL_CONTROLLER_BUTTON_B) wants_exit_ = true;
        return;
    }
    int ev = down ? kEventKeyDown : kEventKeyUp;
    switch (btn) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP:       send_clet_event(ev, kKeyUp, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:     send_clet_event(ev, kKeyDown, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:     send_clet_event(ev, kKeyLeft, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:    send_clet_event(ev, kKeyRight, 0); break;
        case SDL_CONTROLLER_BUTTON_A:             send_clet_event(ev, kKeyAction, 0); break;
        case SDL_CONTROLLER_BUTTON_B:             send_clet_event(ev, kKeyBack, 0); break;
        case SDL_CONTROLLER_BUTTON_X:             send_clet_event(ev, kKeySkill3, 0); break;
        case SDL_CONTROLLER_BUTTON_Y:             send_clet_event(ev, kKeySkill4, 0); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  send_clet_event(ev, kKeySkill1, 0); break;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: send_clet_event(ev, kKeySkill2, 0); break;
        case SDL_CONTROLLER_BUTTON_START:         send_clet_event(ev, kKeyMenu, 0); break;
        default: break;
    }
}

void Nexus2Arm32Plugin::on_pause() {
    if (initialized_ && fn_pause_) {
        arm_.call(fn_pause_, arm_.jni_env_addr(), natives_cls_);
    }
}

void Nexus2Arm32Plugin::on_resume() {
    if (initialized_ && fn_resume_) {
        arm_.call(fn_resume_, arm_.jni_env_addr(), natives_cls_);
    }
}

void Nexus2Arm32Plugin::shutdown() {
    audio_.shutdown();
    if (initialized_) {
        if (fn_destroy_) {
            arm_.call(fn_destroy_, arm_.jni_env_addr(), natives_cls_);
        }
        initialized_ = false;
    }
    arm_.shutdown();
}

} // namespace zen
