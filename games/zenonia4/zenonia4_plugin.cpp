#include "zenonia4_plugin.h"

#include "zen/bionic_shim.h"
#include "zen/gles1_bridge.h"
#include "zen/pixel_font.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace zen {

namespace {

constexpr const char* kNativesClass = "com/gamevil/nexus2/Natives";

// Nexus2 / WIPI event types
constexpr int kEventKeyDown     = 2;
constexpr int kEventKeyUp       = 3;
constexpr int kEventPointerDown = 0x17; // 23
constexpr int kEventPointerUp   = 0x18; // 24
constexpr int kEventPointerMove = 0x19; // 25
constexpr int kEventJavaSignal  = 0x1f; // 31

// Nexus2 / WIPI GxKey codes
constexpr int kKeyUp     = -1;
constexpr int kKeyDown   = -2;
constexpr int kKeyLeft   = -3;
constexpr int kKeyRight  = -4;
constexpr int kKeyAction = -5;
constexpr int kKeyMenu   = -6;
constexpr int kKeyBack   = -16;
constexpr int kKeySkill1 = 49; // '1'
constexpr int kKeySkill2 = 51; // '3'
constexpr int kKeySkill3 = 55; // '7'
constexpr int kKeySkill4 = 57; // '9'

} // namespace

void* Zenonia4Plugin::resolve_import(const char* name, void* /*user_data*/) {
    if (void* p = gles1_resolve_symbol(name)) return p;
    if (void* p = bionic_resolve_symbol(name)) return p;
    return nullptr;
}

void Zenonia4Plugin::register_jni_callbacks() {
    auto reg = [this](const char* name, const char* sig, JniMethodHandler fn) {
        jni_.register_method(kNativesClass, name, sig, std::move(fn));
    };

    // Asset access (exact uncompressed byte size!)
    reg("isAssetExist", "(Ljava/lang/String;)I", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        jvalue r{};
        std::string p = args.empty() ? "" : env.get_string_utf(args[0].l);
        r.i = static_cast<jint>(vfs_.asset_size(p));
        return r;
    });

    reg("readAssete", "(Ljava/lang/String;)[B", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        jvalue r{};
        std::string p = args.empty() ? "" : env.get_string_utf(args[0].l);
        std::vector<uint8_t> data;
        if (vfs_.read_asset(p, data)) {
            r.l = env.new_byte_array(data);
        } else {
            std::fprintf(stderr, "[Zenonia4] Missing asset: '%s'\n", p.c_str());
            r.l = nullptr;
        }
        return r;
    });

    // Save file helpers
    reg("getAbsolueFilePath", "()Ljava/lang/String;", [this](FakeJNIEnv& env, const std::vector<jvalue>&) {
        jvalue r{};
        std::string dir = vfs_.save_dir();
        if (!dir.empty() && dir.back() != '/') dir.push_back('/');
        r.l = env.new_string_utf(dir);
        return r;
    });

    reg("isFileExist", "(Ljava/lang/String;)I", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        jvalue r{};
        std::string p = args.empty() ? "" : env.get_string_utf(args[0].l);
        r.i = vfs_.save_file_exists(p) ? 1 : 0;
        return r;
    });

    reg("loadFile", "(Ljava/lang/String;)[B", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        jvalue r{};
        std::string p = args.empty() ? "" : env.get_string_utf(args[0].l);
        std::vector<uint8_t> data;
        if (vfs_.read_save_file(p, data)) {
            r.l = env.new_byte_array(data);
        } else {
            r.l = nullptr;
        }
        return r;
    });

    reg("saveFile", "(Ljava/lang/String;[B)I", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        jvalue r{};
        if (args.size() >= 2) {
            std::string p = env.get_string_utf(args[0].l);
            auto bytes = env.get_byte_array(args[1].l);
            r.i = vfs_.write_save_file(p, bytes.data(), bytes.size()) ? 1 : 0;
        }
        return r;
    });

    reg("deleteFile", "(Ljava/lang/String;)I", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        jvalue r{};
        if (!args.empty()) {
            std::string p = vfs_.save_dir() + "/" + env.get_string_utf(args[0].l);
            std::error_code ec;
            r.i = std::filesystem::remove(p, ec) ? 1 : 0;
        }
        return r;
    });

    // Metadata / Device / Locale
    auto ret_str = [](const char* s) -> JniMethodHandler {
        std::string val(s);
        return [val](FakeJNIEnv& env, const std::vector<jvalue>&) {
            jvalue r{};
            r.l = env.new_string_utf(val);
            return r;
        };
    };
    auto ret_bytes = [](const char* s) -> JniMethodHandler {
        std::string val(s);
        return [val](FakeJNIEnv& env, const std::vector<jvalue>&) {
            jvalue r{};
            r.l = env.new_byte_array(reinterpret_cast<const uint8_t*>(val.data()), val.size());
            return r;
        };
    };
    auto ret_int = [](jint v) -> JniMethodHandler {
        return [v](FakeJNIEnv&, const std::vector<jvalue>&) {
            jvalue r{};
            r.i = v;
            return r;
        };
    };
    auto ret_long = [](jlong v) -> JniMethodHandler {
        return [v](FakeJNIEnv&, const std::vector<jvalue>&) {
            jvalue r{};
            r.j = v;
            return r;
        };
    };

    reg("getLocaleID", "()I", ret_int(0)); // English
    reg("getVersion", "()Ljava/lang/String;", ret_str("1.2.5"));
    reg("getLanguage", "()Ljava/lang/String;", ret_str("en"));
    reg("getOsVersion", "()Ljava/lang/String;", ret_str("4.4.4"));
    reg("getDeviceType", "()Ljava/lang/String;", ret_str("SteamDeck"));
    reg("getDeviceID", "()Ljava/lang/String;", ret_str("000000000000000"));
    reg("getAndroidID", "()Ljava/lang/String;", ret_str("0000000000000000"));
    reg("getMacAddress", "()Ljava/lang/String;", ret_str("00:00:00:00:00:00"));
    reg("getSimSerialNumber", "()Ljava/lang/String;", ret_str("0000000000"));
    reg("getCarrierName", "()Ljava/lang/String;", ret_str("Offline"));
    reg("getCompany", "()Ljava/lang/String;", ret_str("Valve"));
    reg("getPhoneModel", "()Ljava/lang/String;", ret_str("SteamDeck"));
    reg("getPhoneNumber", "()Ljava/lang/String;", ret_str("0000000000"));
    reg("getOldPhoneNumber", "()Ljava/lang/String;", ret_str("0000000000"));
    reg("getInetHostAddress", "()Ljava/lang/String;", ret_str("127.0.0.1"));

    reg("getPhoneModel", "()[B", ret_bytes("SteamDeck"));
    reg("getPhoneNumber", "()[B", ret_bytes("0000000000"));
    reg("getPlayerNameByte", "()[B", ret_bytes("Regret"));
    reg("getPlayerNumberByte", "()[B", ret_bytes("0000000000"));

    reg("getTotalMemory", "()J", ret_long(512LL * 1024 * 1024));
    reg("getMaxMemory", "()J", ret_long(512LL * 1024 * 1024));
    reg("getFreeMemory", "()J", ret_long(256LL * 1024 * 1024));
    reg("getUsedMemory", "()J", ret_long(64LL * 1024 * 1024));

    // Display & offline stubs
    reg("getGLOptionLinear", "()I", ret_int(0));
    reg("isNetAvailable", "()I", ret_int(0));
    reg("netConnect", "()I", ret_int(0));
    // Offline Zen IAP success callback (prevents late-game bag/skill-reset soft-locks)
    reg("requestIAP", "(ILjava/lang/String;)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            pending_iap_item_ = args[0].i;
            std::fprintf(stderr, "[Zenonia4] Offline IAP granted for item %d\n", pending_iap_item_);
        }
        return jvalue{};
    });
    reg("requestIAP", "(I)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            pending_iap_item_ = args[0].i;
            std::fprintf(stderr, "[Zenonia4] Offline IAP granted for item %d\n", pending_iap_item_);
        }
        return jvalue{};
    });

    // Audio
    reg("OnSoundPlay", "(IIZ)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (args.size() >= 3) {
            audio_.play(args[0].i, args[1].i, args[2].z != 0);
        }
        return jvalue{};
    });
    reg("OnStopSound", "()V", [this](FakeJNIEnv&, const std::vector<jvalue>&) {
        audio_.stop_bgm();
        return jvalue{};
    });
    reg("OnStopAllSound", "()V", [this](FakeJNIEnv&, const std::vector<jvalue>&) {
        audio_.stop_all();
        return jvalue{};
    });

    // Timing & UI status
    reg("SetSpeed", "(I)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty() && args[0].i > 0) {
            int fps = args[0].i;
            target_fps_ = std::max(10, std::min(60, fps));
            std::fprintf(stderr, "[Zenonia4] SetSpeed(%d) -> %d fps\n", fps, target_fps_);
        }
        return jvalue{};
    });

    reg("OnUIStatusChange", "(I)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            int st = args[0].i;
            if (st != current_ui_status_) {
                std::fprintf(stderr, "[Zenonia4] OnUIStatusChange(%d)\n", st);
                current_ui_status_ = st;
            }
        }
        return jvalue{};
    });

    reg("OnEvent", "(I)V", [](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            std::fprintf(stderr, "[Zenonia4] OnEvent(%d)\n", args[0].i);
        }
        return jvalue{};
    });

    // com/gamevil/nexus2/NexusFont (software 5x7 bitmap text rasterizer!)
    auto reg_font = [this](const char* name, const char* sig, JniMethodHandler fn) {
        jni_.register_method("com/gamevil/nexus2/NexusFont", name, sig, std::move(fn));
    };
    reg_font("GFA_IsInitialized", "()Z", [this](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{}; r.z = font_initialized_ ? 1 : 0; return r;
    });
    reg_font("GFA_Init", "(IIIIZI)Z", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        font_initialized_ = true;
        if (args.size() >= 2 && args[0].i > 0 && args[1].i > 0) {
            font_tex_w_ = args[0].i;
            font_tex_h_ = args[1].i;
            std::fprintf(stderr, "[Zenonia4/Font] GFA_Init(%d, %d, %d, %d, %d, %d)\n",
                         args[0].i, args[1].i,
                         args.size() > 2 ? args[2].i : 0,
                         args.size() > 3 ? args[3].i : 0,
                         args.size() > 4 ? static_cast<int>(args[4].z) : 0,
                         args.size() > 5 ? args[5].i : 0);
        }
        jvalue r{}; r.z = 1; return r;
    });
    reg_font("GFA_SetTextSize", "(F)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty() && args[0].f > 4.0f && args[0].f < 128.0f) font_size_ = args[0].f;
        return jvalue{};
    });
    reg_font("GFA_SetColor", "(I)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) font_color_ = static_cast<uint32_t>(args[0].i) | 0xFF000000u;
        return jvalue{};
    });
    reg_font("GFA_CreateFont", "(Ljava/lang/String;I)I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{}; r.i = 1; return r;
    });
    reg_font("GFA_SetFont", "(I)I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{}; r.i = 1; return r;
    });
    reg_font("GFA_CharWidth", "()I", [this](FakeJNIEnv&, const std::vector<jvalue>&) {
        int scale = std::max(1, static_cast<int>(std::round(font_size_ / 10.0f)));
        jvalue r{}; r.i = 6 * scale; return r;
    });
    reg_font("GFA_CharHeight", "()I", [this](FakeJNIEnv&, const std::vector<jvalue>&) {
        int scale = std::max(1, static_cast<int>(std::round(font_size_ / 10.0f)));
        jvalue r{}; r.i = 8 * scale; return r;
    });
    reg_font("GFA_SetString", "(Ljava/lang/String;I)V", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        font_text_ = args.empty() ? "" : env.get_string_utf(args[0].l);
        if (std::getenv("ZEN_DUMP_GL") && !font_text_.empty()) {
            static int cnt = 0;
            if (cnt++ < 15) std::fprintf(stderr, "[Zenonia4/Font] '%s'\n", font_text_.c_str());
        }
        return jvalue{};
    });
    reg_font("GFA_GetWordwrapPositionEx", "(F[I)I", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        jvalue r{};
        if (args.size() >= 2 && !font_text_.empty()) {
            int scale = std::max(1, static_cast<int>(std::round(font_size_ / 10.0f)));
            int max_chars = std::max(1, static_cast<int>(args[0].f) / (6 * scale));
            jint* out = env.get_int_array_elements(args[1].l);
            int lines = 0;
            int len = static_cast<int>(font_text_.size());
            int pos = 0;
            while (pos < len && lines < 32) {
                int end = std::min(len, pos + max_chars);
                if (end < len) {
                    int sp = end;
                    while (sp > pos && font_text_[sp] != ' ') --sp;
                    if (sp > pos) end = sp + 1;
                }
                if (out) out[lines] = end;
                ++lines;
                pos = end;
            }
            r.i = lines;
        }
        return r;
    });
    reg_font("GFA_GetCurrentFont", "()I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{}; r.i = 1; return r;
    });
    reg_font("GFA_GetTextSize", "()F", [this](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{}; r.f = font_size_; return r;
    });
    reg_font("GFA_DrawFont", "()[F", [this](FakeJNIEnv& env, const std::vector<jvalue>&) {
        int scale = std::max(1, static_cast<int>(std::round(font_size_ / 10.0f)));
        int n = static_cast<int>(font_text_.size());
        int stride_w = std::max(2, font_tex_w_);
        int stride_h = std::max(2, font_tex_h_);
        font_bmp_w_ = std::max(2, std::min(stride_w, n * 6 * scale + 2));
        font_bmp_h_ = std::max(2, std::min(stride_h, 8 * scale + 2));
        font_pixels_.assign(static_cast<size_t>(stride_w) * static_cast<size_t>(stride_h), 0);

        int cx = 1;
        for (int i = 0; i < n && cx + 5 * scale <= stride_w; ++i) {
            uint8_t rows[7];
            PixelFont::glyph_rows(static_cast<char>(std::toupper(static_cast<unsigned char>(font_text_[i]))), rows);
            for (int ry = 0; ry < 7; ++ry) {
                for (int rx = 0; rx < 5; ++rx) {
                    if (rows[ry] & (1u << (4 - rx))) {
                        for (int sy = 0; sy < scale; ++sy) {
                            int py = 1 + ry * scale + sy;
                            if (py >= stride_h) continue;
                            for (int sx = 0; sx < scale; ++sx) {
                                int px = cx + rx * scale + sx;
                                if (px < stride_w) {
                                    font_pixels_[static_cast<size_t>(py) * stride_w + px] =
                                        static_cast<int32_t>(font_color_);
                                }
                            }
                        }
                    }
                }
            }
            cx += 6 * scale;
        }
        float dims[4] = {
            static_cast<float>(font_bmp_w_),
            static_cast<float>(font_bmp_h_),
            static_cast<float>(font_bmp_w_),
            static_cast<float>(font_bmp_h_)
        };
        jvalue r{};
        r.l = env.new_float_array(dims, 4);
        return r;
    });
    reg_font("GFA_GetPixels32", "()[I", [this](FakeJNIEnv& env, const std::vector<jvalue>&) {
        jvalue r{};
        r.l = env.new_int_array(font_pixels_.data(), font_pixels_.size());
        return r;
    });

    // Package / Signature stubs (offline)
    reg("getCompany", "()I", ret_int(0));
    jni_.register_method("com/gamevil/nexus2/NexusGLActivity", "getPackageManager",
                         "()Landroid/content/pm/PackageManager;", [](FakeJNIEnv& env, const std::vector<jvalue>&) {
        jvalue r{}; r.l = env.find_class("android/content/pm/PackageManager"); return r;
    });
    jni_.register_method("com/gamevil/nexus2/NexusGLActivity", "getPackageName",
                         "()Ljava/lang/String;", [](FakeJNIEnv& env, const std::vector<jvalue>&) {
        jvalue r{}; r.l = env.new_string_utf("com.gamevil.zenonia4.global"); return r;
    });
    jni_.register_method("android/content/pm/PackageManager", "getPackageInfo",
                         "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;", [](FakeJNIEnv& env, const std::vector<jvalue>&) {
        jvalue r{}; r.l = env.find_class("android/content/pm/PackageInfo"); return r;
    });
    jni_.register_method("android/content/pm/Signature", "hashCode", "()I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{}; r.i = 1; return r;
    });
}

bool Zenonia4Plugin::init(const LaunchConfig& cfg, int logical_w, int logical_h) {
    vfs_.set_save_dir(cfg.save_dir);
    bionic_set_save_dir(cfg.save_dir);

    std::error_code ec;
    std::filesystem::create_directories(cfg.save_dir, ec);

    if (!vfs_.open_apk(cfg.apk_path)) {
        std::fprintf(stderr, "[Zenonia4] Failed to open APK: %s\n", cfg.apk_path.c_str());
        return false;
    }

    // Load 109 OGG sound tracks from resources.arsc
    auto raw_sounds = vfs_.parse_raw_resource_paths();
    audio_.init(&vfs_, std::move(raw_sounds));

    std::vector<uint8_t> so_bytes;
    if (!vfs_.read_entry("lib/x86/libgameDSO.so", so_bytes)) {
        std::fprintf(stderr, "[Zenonia4] APK does not contain lib/x86/libgameDSO.so\n");
        return false;
    }

    if (!elf_.load_from_memory(so_bytes.data(), so_bytes.size(), &Zenonia4Plugin::resolve_import, this)) {
        std::fprintf(stderr, "[Zenonia4] Failed to load native x86 libgameDSO.so\n");
        return false;
    }

    // Hide in-game touch controls (D-pad + virtual buttons) while keeping menus intact
    if (cfg.hide_touch_ui) {
        if (elf_.patch_return_void("_ZN20GVUIPlayerController4DrawEv")) {
            std::fprintf(stderr, "[Zenonia4] Patched GVUIPlayerController::Draw -> touch controls hidden\n");
        }
    }

    register_jni_callbacks();

    using FnJniOnLoad = jint (*)(JavaVM*, void*);
    if (auto fn_onload = reinterpret_cast<FnJniOnLoad>(elf_.find_symbol("JNI_OnLoad"))) {
        std::fprintf(stderr, "[Zenonia4] Calling JNI_OnLoad...\n");
        fn_onload(jni_.vm_ptr(), nullptr);
    }

    fn_init_global_ref_   = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_InitializeJNIGlobalRef"));
    fn_native_init_buf_   = reinterpret_cast<FnResize>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeInitWithBufferSize"));
    fn_native_resize_     = reinterpret_cast<FnResize>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeResize"));
    fn_native_render_     = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeRender"));
    fn_handle_clet_event_ = reinterpret_cast<FnEvent>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_handleCletEvent"));
    fn_pause_             = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativePauseClet"));
    fn_resume_            = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeResumeClet"));
    fn_destroy_           = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeDestroyClet"));

    if (!fn_native_init_buf_ || !fn_native_render_) {
        std::fprintf(stderr, "[Zenonia4] Missing required JNI exports\n");
        return false;
    }

    natives_cls_ = jni_.find_class(kNativesClass);
    JNIEnv* env = jni_.env_ptr();

    if (fn_init_global_ref_) {
        std::fprintf(stderr, "[Zenonia4] Calling InitializeJNIGlobalRef...\n");
        fn_init_global_ref_(env, natives_cls_);
    }

    std::fprintf(stderr, "[Zenonia4] Calling NativeInitWithBufferSize(800, 480)...\n");
    fn_native_init_buf_(env, natives_cls_, 800, 480);

    auto fn_init_device_info = reinterpret_cast<FnResize>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeInitDeviceInfo"));
    if (fn_init_device_info) {
        std::fprintf(stderr, "[Zenonia4] Calling NativeInitDeviceInfo(800, 480)...\n");
        fn_init_device_info(env, natives_cls_, 800, 480);
    }

    if (fn_native_resize_) {
        std::fprintf(stderr, "[Zenonia4] Calling NativeResize(%d, %d)...\n", logical_w, logical_h);
        fn_native_resize_(env, natives_cls_, logical_w, logical_h);
    }

    initialized_ = true;
    std::fprintf(stderr, "[Zenonia4] Initialized (native x86)! Touch UI: %s\n",
                 cfg.hide_touch_ui ? "HIDDEN" : "ON");
    return true;
}

void Zenonia4Plugin::render_frame() {
    if (!initialized_ || !fn_native_render_) return;

    if (pending_iap_item_ >= 0) {
        int item = pending_iap_item_;
        pending_iap_item_ = -1;
        send_clet_event(0x20, 1, item);
    }

    if (!boot_title_skipped_ && current_ui_status_ == 1) {
        ++title_skip_tick_;
        if (title_skip_tick_ == 25) {
            send_clet_event(kEventJavaSignal, kKeyAction, 0);
            boot_title_skipped_ = true;
        }
    }

    fn_native_render_(jni_.env_ptr(), natives_cls_);

    static const bool dump_gl = (std::getenv("ZEN_DUMP_GL") != nullptr);
    static int z4_frame = 0;
    ++z4_frame;
    if (dump_gl && (z4_frame == 90 || z4_frame == 150)) {
        GLint vp[4] = {0, 0, 0, 0};
        glGetIntegerv(GL_VIEWPORT, vp);
        int w = vp[2], h = vp[3];
        if (w > 0 && h > 0) {
            std::vector<uint8_t> rgb(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
            glReadPixels(vp[0], vp[1], w, h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
            char path[64];
            std::snprintf(path, sizeof(path), "/tmp/z4_gl_%d.ppm", z4_frame);
            if (FILE* f = std::fopen(path, "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (int y = h - 1; y >= 0; --y) {
                    std::fwrite(&rgb[static_cast<size_t>(y) * w * 3], 1, static_cast<size_t>(w) * 3, f);
                }
                std::fclose(f);
                std::fprintf(stderr, "[Zenonia4] Dumped GL viewport %s (%dx%d)\n", path, w, h);
            }
        }
    }
}

void Zenonia4Plugin::send_clet_event(int type, int p1, int p2, int p3) {
    if (!initialized_ || !fn_handle_clet_event_) return;
    fn_handle_clet_event_(jni_.env_ptr(), natives_cls_, type, p1, p2, p3);
}

void Zenonia4Plugin::on_pointer_down(int x, int y) {
    send_clet_event(kEventPointerDown, x, y);
}

void Zenonia4Plugin::on_pointer_move(int x, int y) {
    send_clet_event(kEventPointerMove, x, y);
}

void Zenonia4Plugin::on_pointer_up(int x, int y) {
    send_clet_event(kEventPointerUp, x, y);
}

void Zenonia4Plugin::on_key_event(SDL_Keycode key, bool down) {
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

void Zenonia4Plugin::on_gamepad_button(SDL_GameControllerButton btn, bool down) {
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

void Zenonia4Plugin::on_pause() {
    if (initialized_ && fn_pause_) fn_pause_(jni_.env_ptr(), natives_cls_);
}

void Zenonia4Plugin::on_resume() {
    if (initialized_ && fn_resume_) fn_resume_(jni_.env_ptr(), natives_cls_);
}

void Zenonia4Plugin::shutdown() {
    audio_.shutdown();
    if (initialized_) {
        if (fn_destroy_) fn_destroy_(jni_.env_ptr(), natives_cls_);
        initialized_ = false;
    }
    elf_.unload();
}

} // namespace zen
