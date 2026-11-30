#include "zenonia3_plugin.h"

#include "zen/bionic_shim.h"
#include "zen/gles1_bridge.h"
#include "zen/pixel_font.h"

#include <GL/gl.h>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>

namespace zen {

namespace {

constexpr const char* kNativesClass = "com/gamevil/nexus2/Natives";

// Nexus2 / WIPI event types
constexpr int kEventKeyDown = 2;
constexpr int kEventKeyUp = 3;
constexpr int kEventPointerDown = 0x17; // 23
constexpr int kEventPointerUp = 0x18;   // 24
constexpr int kEventPointerMove = 0x19; // 25

// Nexus2 / WIPI GxKey codes (verified from CGsInputKey::GxKey2GsKey)
constexpr int kKeyUp = -1;      // GsKey 12 (UP)
constexpr int kKeyDown = -2;    // GsKey 13 (DOWN)
constexpr int kKeyLeft = -3;    // GsKey 14 (LEFT)
constexpr int kKeyRight = -4;   // GsKey 15 (RIGHT)
constexpr int kKeyAction = -5;  // GsKey 16 (FIRE / OK / Attack)
constexpr int kKeyMenu = -6;    // GsKey 17 (SOFT1 / Menu)
constexpr int kKeySoft2 = -7;   // GsKey 18 (SOFT2)
constexpr int kKeyClr = -8;     // GsKey 19 (CLR)
constexpr int kKeyBack = -16;   // GsKey 23 (Android Hardware BACK / Cancel)
constexpr int kKeySkill1 = 49;  // '1'
constexpr int kKeySkill2 = 51;  // '3'
constexpr int kKeySkill3 = 55;  // '7'
constexpr int kKeySkill4 = 57;  // '9'

} // namespace

void* Zenonia3Plugin::resolve_import(const char* name, void* /*user_data*/) {
    if (void* p = gles1_resolve_symbol(name)) return p;
    if (void* p = bionic_resolve_symbol(name)) return p;
    return nullptr;
}

void Zenonia3Plugin::register_jni_callbacks() {
    auto reg = [&](const char* name, const char* sig, JniMethodHandler h) {
        jni_.register_method(kNativesClass, name, sig, std::move(h));
    };

    // Asset reading directly from APK (isAssetExist returns uncompressed byte size, or 0 if missing)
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
            std::fprintf(stderr, "[Zenonia3] Missing asset: '%s'\n", p.c_str());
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

    reg("saveFile", "(Ljava/lang/String;[B)V", [this](FakeJNIEnv& env, const std::vector<jvalue>& args) {
        if (args.size() >= 2) {
            std::string p = env.get_string_utf(args[0].l);
            auto bytes = env.get_byte_array(args[1].l);
            vfs_.write_save_file(p, bytes.data(), bytes.size());
        }
        return jvalue{};
    });

    // Device / Player / Locale metadata
    reg("getLocaleID", "()I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{};
        r.i = 0; // English
        return r;
    });

    reg("getVersion", "()Ljava/lang/String;", [](FakeJNIEnv& env, const std::vector<jvalue>&) {
        jvalue r{};
        r.l = env.new_string_utf("1.0.7");
        return r;
    });

    auto return_ascii_bytes = [](const char* s) -> JniMethodHandler {
        std::string val(s);
        return [val](FakeJNIEnv& env, const std::vector<jvalue>&) {
            jvalue r{};
            r.l = env.new_byte_array(reinterpret_cast<const uint8_t*>(val.data()), val.size());
            return r;
        };
    };

    reg("getPhoneModel", "()[B", return_ascii_bytes("SteamDeck"));
    reg("getPhoneNumber", "()[B", return_ascii_bytes("0000000000"));
    reg("getPlayerNameByte", "()[B", return_ascii_bytes("Chael"));
    reg("getPlayerNumberByte", "()[B", return_ascii_bytes("0000000000"));

    // Display options
    reg("getGLOptionLinear", "()I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{};
        r.i = 0; // Crisp nearest-neighbor pixel art by default
        return r;
    });

    // Offline network / IAP stubs
    reg("isNetAvailable", "()I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{};
        r.i = 0;
        return r;
    });
    reg("netConnect", "()I", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        jvalue r{};
        r.i = 0;
        return r;
    });
    // Offline Zen IAP success callback (prevents late-game bag/skill-reset soft-locks)
    reg("requestIAP", "(ILjava/lang/String;)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            pending_iap_item_ = args[0].i;
            std::fprintf(stderr, "[Zenonia3] Offline IAP granted for item %d\n", pending_iap_item_);
        }
        return jvalue{};
    });
    reg("requestIAP", "(I)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            pending_iap_item_ = args[0].i;
            std::fprintf(stderr, "[Zenonia3] Offline IAP granted for item %d\n", pending_iap_item_);
        }
        return jvalue{};
    });

    // Audio & haptics (real SDL2 + dr_mp3 playback!)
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
    reg("stopAndroidSound", "()V", [this](FakeJNIEnv&, const std::vector<jvalue>&) {
        audio_.stop_all();
        return jvalue{};
    });
    reg("OnVibrate", "(I)V", [](FakeJNIEnv&, const std::vector<jvalue>&) {
        return jvalue{};
    });
    reg("OnEvent", "(I)V", [](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            std::fprintf(stderr, "[Zenonia3] OnEvent(%d)\n", args[0].i);
        }
        return jvalue{};
    });
    reg("OnUIStatusChange", "(I)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty()) {
            current_ui_status_ = args[0].i;
            title_skip_tick_ = 0;
            if (current_ui_status_ == 2) {
                boot_title_skipped_ = true;
            }
            std::fprintf(stderr, "[Zenonia3] OnUIStatusChange(%d)\n", current_ui_status_);
        }
        return jvalue{};
    });
    reg("SetSpeed", "(I)V", [this](FakeJNIEnv&, const std::vector<jvalue>& args) {
        if (!args.empty() && args[0].i > 0) {
            target_fps_ = args[0].i;
            std::fprintf(stderr, "[Zenonia3] SetSpeed(%d)\n", target_fps_);
        }
        return jvalue{};
    });
}

bool Zenonia3Plugin::init(const LaunchConfig& cfg, int logical_w, int logical_h) {
    if (!vfs_.open_apk(cfg.apk_path)) {
        return false;
    }
    vfs_.set_save_dir(cfg.save_dir);
    bionic_set_save_dir(cfg.save_dir);
    audio_.init(&vfs_, vfs_.parse_raw_resource_paths());

    std::vector<uint8_t> so_bytes;
    if (!vfs_.read_entry("lib/x86/libgameDSO.so", so_bytes)) {
        std::fprintf(stderr, "[Zenonia3] APK does not contain lib/x86/libgameDSO.so\n");
        return false;
    }

    if (!elf_.load_from_memory(so_bytes.data(), so_bytes.size(), &Zenonia3Plugin::resolve_import, this)) {
        return false;
    }

    // Hide only the in-game touch controller (D-pad & virtual buttons) while keeping
    // the title screen, menus, and HUD (HP/SP bars, minimap, quickslots) intact!
    if (cfg.hide_touch_ui) {
        elf_.patch_return_void("_ZN20GVUIPlayerController4DrawEv");
    }

    // Disable broken Java-overlay SYS menu items (OPTION, HELP, UI CUSTOMIZING) that freeze
    // without Android Java activities, keeping SAVE (0) and MAIN MENU (4) fully functional.
    if (void* fn_sys_ok = elf_.find_symbol("_ZN13CMvSystemMenu9OnPressOKEv")) {
        auto* jt = reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(fn_sys_ok) + (0x2f05f8u - 0x1a2080u));
        if (jt[1] == -1797039 && jt[2] == -1796874 && jt[3] == -1796624) {
            uintptr_t page = reinterpret_cast<uintptr_t>(jt) & ~uintptr_t(0xFFF);
            if (mprotect(reinterpret_cast<void*>(page), 4096, PROT_READ | PROT_WRITE) == 0) {
                constexpr int32_t kEpilogueRel = -1796281; // 0x1a241b (clean return)
                jt[1] = kEpilogueRel; // OPTION
                jt[2] = kEpilogueRel; // HELP
                jt[3] = kEpilogueRel; // UI CUSTOMIZING
                std::fprintf(stderr, "[Zenonia3] Disabled SYS menu OPTION/HELP/UI CUSTOMIZING (prevents freeze)\n");
            }
        }
    }

    register_jni_callbacks();
    natives_cls_ = jni_.find_class(kNativesClass);

    fn_init_jni_ = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_InitializeJNIGlobalRef"));
    fn_native_init_ = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeInit"));
    fn_native_resize_ = reinterpret_cast<FnResize>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeResize"));
    fn_native_render_ = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeRender"));
    fn_handle_event_ = reinterpret_cast<FnEvent>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_handleCletEvent"));
    fn_pause_ = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativePauseClet"));
    fn_resume_ = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeResumeClet"));
    fn_destroy_ = reinterpret_cast<FnVoid>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeDestroyClet"));
    fn_is_nexus_one_ = reinterpret_cast<FnBool>(elf_.find_symbol("Java_com_gamevil_nexus2_Natives_NativeIsNexusOne"));
    sys_menu_singleton_ = reinterpret_cast<void**>(elf_.find_symbol("_ZN12CGsSingletonI13CMvSystemMenuE13ms_pSingletonE"));
    ui_mgr_singleton_ = reinterpret_cast<void**>(elf_.find_symbol("_ZN12CGsSingletonI8CGsUIMgrE13ms_pSingletonE"));
    fn_get_current_popup_ = reinterpret_cast<FnGetPopup>(elf_.find_symbol("_ZN8CGsUIMgr15GetCurrentPopupEv"));
    fn_keymap_get_posy_ = reinterpret_cast<FnGetPosY>(elf_.find_symbol("_ZNK9CGsKeymap7GetPosYEv"));

    if (!fn_init_jni_ || !fn_native_init_ || !fn_native_resize_ || !fn_native_render_) {
        std::fprintf(stderr, "[Zenonia3] Missing required JNI exports in libgameDSO.so\n");
        return false;
    }

    JNIEnv* env = jni_.env_ptr();
    using FnOnLoad = jint (*)(JavaVM*, void*);
    if (auto fn_onload = reinterpret_cast<FnOnLoad>(elf_.find_symbol("JNI_OnLoad"))) {
        std::fprintf(stderr, "[Zenonia3] Calling JNI_OnLoad...\n");
        fn_onload(jni_.vm_ptr(), nullptr);
    }

    std::fprintf(stderr, "[Zenonia3] Calling InitializeJNIGlobalRef...\n");
    fn_init_jni_(env, natives_cls_);

    if (fn_is_nexus_one_) {
        fn_is_nexus_one_(env, natives_cls_, 0);
    }

    std::fprintf(stderr, "[Zenonia3] Calling NativeInit...\n");
    fn_native_init_(env, natives_cls_);

    std::fprintf(stderr, "[Zenonia3] Calling NativeResize(%d, %d)...\n", logical_w, logical_h);
    fn_native_resize_(env, natives_cls_, logical_w, logical_h);

    initialized_ = true;
    return true;
}

void Zenonia3Plugin::render_frame() {
    if (!initialized_ || !fn_native_render_) return;

    if (pending_iap_item_ >= 0) {
        int item = pending_iap_item_;
        pending_iap_item_ = -1;
        send_clet_event(0x20, 1, item);
    }

    // Step through queued Home Menu key press (hold for 2 frames so KeyProcMenu latches it)
    if (pending_macro_target_ >= 0) {
        if (pending_macro_timer_ > 0) {
            --pending_macro_timer_;
        } else {
            // Verified direct shortcut keys in CMvMenuState::KeyProcMenu:
            //   GxKey 49 ('1') -> GsKey 1  -> menu_idx 0 (CONTINUE / LOAD GAME)
            //   GxKey -5       -> GsKey 16 -> menu_idx 1 (NEW GAME)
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

    // On initial boot only, auto-advance past Android's Java-side Title overlay (status 1)
    // straight into our native Zenonia 3 Home Menu (status 2). Never trigger during cutscenes!
    if (!boot_title_skipped_ && current_ui_status_ == 1) {
        ++title_skip_tick_;
        if ((title_skip_tick_ % 15) == 5) {
            send_clet_event(0x1f, kKeyAction, 0);
        }
    }
    fn_native_render_(jni_.env_ptr(), natives_cls_);

    // When Zenonia 3 is on its Home Menu (status 2, where Android renders Java buttons over a
    // blank C++ canvas), render our native Steam Deck Home Menu.
    if (current_ui_status_ == 2) {
        render_home_menu_overlay();
    } else if (sys_menu_singleton_ && *sys_menu_singleton_) {
        // CMvMenuBase::GetActive() is bit 0 at offset +0x0c; hide overlay whenever a dialog popup is open!
        const auto* sys_bytes = static_cast<const uint8_t*>(*sys_menu_singleton_);
        bool popup_open = (ui_mgr_singleton_ && *ui_mgr_singleton_ && fn_get_current_popup_ &&
                           fn_get_current_popup_(*ui_mgr_singleton_) != nullptr);
        if ((sys_bytes[0x0c] & 1u) && !popup_open) {
            render_sys_disabled_overlay();
        }
    }
}

void Zenonia3Plugin::render_sys_disabled_overlay() {
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, 400, 240, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Dim and label the 3 disabled SYS menu buttons (OPTION, HELP, UI CUSTOMIZING)
    const float all_row_y[5] = {37.0f, 79.0f, 121.0f, 163.0f, 205.0f};
    for (int i = 1; i <= 3; ++i) {
        float y = all_row_y[i];
        PixelFont::draw_rect(116.0f, y, 168.0f, 22.0f, 0.05f, 0.05f, 0.08f, 0.88f);
        PixelFont::draw_border(116.0f, y, 168.0f, 22.0f, 1.0f, 0.85f, 0.28f, 0.28f, 0.85f);
        PixelFont::draw_text_centered("NOT AVAILABLE", 200.0f, y + 6.5f, 1.35f, 0.95f, 0.45f, 0.45f, 0.98f);
    }

    // Draw a crisp D-pad navigation cursor around the currently selected SYS row (0..4)
    if (sys_menu_singleton_ && *sys_menu_singleton_ && fn_keymap_get_posy_) {
        void* keymap = *reinterpret_cast<void**>(static_cast<uint8_t*>(*sys_menu_singleton_) + 0x704);
        if (keymap) {
            int sel = fn_keymap_get_posy_(keymap);
            if (sel >= 0 && sel < 5) {
                float y = all_row_y[sel];
                bool disabled = (sel >= 1 && sel <= 3);
                float cr = disabled ? 1.0f : 1.0f;
                float cg = disabled ? 0.55f : 0.86f;
                float cb = disabled ? 0.25f : 0.20f;
                PixelFont::draw_border(112.0f, y - 3.0f, 176.0f, 28.0f, 2.5f, cr, cg, cb, 1.0f);
                PixelFont::draw_text(">", 96.0f, y + 4.0f, 2.0f, cr, cg, cb, 1.0f);
                PixelFont::draw_text("<", 294.0f, y + 4.0f, 2.0f, cr, cg, cb, 1.0f);
            }
        }
    }

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glPopClientAttrib();
    glPopAttrib();
}

void Zenonia3Plugin::render_home_menu_overlay() {
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glPushClientAttrib(GL_CLIENT_ALL_ATTRIB_BITS);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0, 400, 240, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // Rich midnight RPG backdrop
    PixelFont::draw_rect(0, 0, 400, 240, 0.05f, 0.08f, 0.14f, 1.0f);
    PixelFont::draw_rect(0, 0, 400, 68, 0.09f, 0.14f, 0.24f, 1.0f);
    PixelFont::draw_rect(0, 67, 400, 2, 0.25f, 0.72f, 1.00f, 0.9f);

    PixelFont::draw_text_centered("ZENONIA 3", 200, 16, 3.2f, 0.96f, 0.98f, 1.0f);
    PixelFont::draw_text_centered("THE MIDGARD STORY", 200, 46, 1.4f, 0.45f, 0.78f, 1.0f);

    const char* items[3] = {
        "CONTINUE",
        "NEW GAME",
        "BACK TO COLLECTION"
    };

    const float btn_w = 210.0f;
    const float btn_h = 28.0f;
    const float btn_x = (400.0f - btn_w) * 0.5f;
    const float start_y = 92.0f;
    const float step_y = 38.0f;

    for (int i = 0; i < 3; ++i) {
        float by = start_y + i * step_y;
        bool sel = (i == home_menu_sel_);
        if (sel) {
            PixelFont::draw_rect(btn_x, by, btn_w, btn_h, 0.16f, 0.36f, 0.58f, 1.0f);
            PixelFont::draw_border(btn_x, by, btn_w, btn_h, 1.5f, 0.35f, 0.82f, 1.0f, 1.0f);
            PixelFont::draw_text_centered(items[i], 200, by + 9, 1.6f, 1.0f, 1.0f, 1.0f);
        } else {
            PixelFont::draw_rect(btn_x, by, btn_w, btn_h, 0.09f, 0.12f, 0.19f, 1.0f);
            PixelFont::draw_border(btn_x, by, btn_w, btn_h, 1.0f, 0.20f, 0.26f, 0.36f, 1.0f);
            PixelFont::draw_text_centered(items[i], 200, by + 9, 1.6f, 0.70f, 0.76f, 0.85f);
        }
    }

    PixelFont::draw_text_centered("[D-PAD] SELECT   [A] CONFIRM", 200, 224, 1.1f, 0.50f, 0.60f, 0.72f);

    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glPopClientAttrib();
    glPopAttrib();
}

void Zenonia3Plugin::activate_home_menu_item(int idx) {
    if (idx == 2) {
        wants_exit_ = true;
        return;
    }
    pending_macro_target_ = idx;
    pending_macro_step_ = 0;
    pending_macro_timer_ = 0;
}

void Zenonia3Plugin::send_clet_event(int type, int p1, int p2, int p3) {
    if (!initialized_ || !fn_handle_event_) return;
    fn_handle_event_(jni_.env_ptr(), natives_cls_, type, p1, p2, p3);
}

void Zenonia3Plugin::on_pointer_down(int x, int y) {
    if (current_ui_status_ == 2) {
        const float btn_w = 210.0f;
        const float btn_h = 28.0f;
        const float btn_x = (400.0f - btn_w) * 0.5f;
        const float start_y = 92.0f;
        const float step_y = 38.0f;
        for (int i = 0; i < 3; ++i) {
            float by = start_y + i * step_y;
            if (x >= btn_x && x <= btn_x + btn_w && y >= by && y <= by + btn_h) {
                home_menu_sel_ = i;
                activate_home_menu_item(i);
                return;
            }
        }
        return;
    }
    send_clet_event(kEventPointerDown, x, y);
}

void Zenonia3Plugin::on_pointer_move(int x, int y) {
    if (current_ui_status_ == 2) return;
    send_clet_event(kEventPointerMove, x, y);
}

void Zenonia3Plugin::on_pointer_up(int x, int y) {
    if (current_ui_status_ == 2) return;
    send_clet_event(kEventPointerUp, x, y);
}

void Zenonia3Plugin::on_key_event(SDL_Keycode key, bool down) {
    if (current_ui_status_ == 2) {
        if (!down) return;
        switch (key) {
            case SDLK_UP:
            case SDLK_w:
                home_menu_sel_ = (home_menu_sel_ + 2) % 3;
                break;
            case SDLK_DOWN:
            case SDLK_s:
                home_menu_sel_ = (home_menu_sel_ + 1) % 3;
                break;
            case SDLK_RETURN:
            case SDLK_SPACE:
            case SDLK_z:
                activate_home_menu_item(home_menu_sel_);
                break;
            case SDLK_ESCAPE:
            case SDLK_BACKSPACE:
                wants_exit_ = true;
                break;
            default:
                break;
        }
        return;
    }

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

void Zenonia3Plugin::on_gamepad_button(SDL_GameControllerButton btn, bool down) {
    if (current_ui_status_ == 2) {
        if (!down) return;
        switch (btn) {
            case SDL_CONTROLLER_BUTTON_DPAD_UP:
                home_menu_sel_ = (home_menu_sel_ + 2) % 3;
                break;
            case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
                home_menu_sel_ = (home_menu_sel_ + 1) % 3;
                break;
            case SDL_CONTROLLER_BUTTON_A:
                activate_home_menu_item(home_menu_sel_);
                break;
            case SDL_CONTROLLER_BUTTON_B:
                wants_exit_ = true;
                break;
            default:
                break;
        }
        return;
    }

    int ev = down ? kEventKeyDown : kEventKeyUp;
    switch (btn) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP:    send_clet_event(ev, kKeyUp, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:  send_clet_event(ev, kKeyDown, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT:  send_clet_event(ev, kKeyLeft, 0); break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: send_clet_event(ev, kKeyRight, 0); break;
        case SDL_CONTROLLER_BUTTON_A:             send_clet_event(ev, kKeyAction, 0); break;
        case SDL_CONTROLLER_BUTTON_B:             send_clet_event(ev, kKeyBack, 0); break;
        case SDL_CONTROLLER_BUTTON_X:             send_clet_event(ev, kKeySkill3, 0); break;
        case SDL_CONTROLLER_BUTTON_Y:             send_clet_event(ev, kKeySkill4, 0); break;
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:  send_clet_event(ev, kKeySkill1, 0); break; // Left Tab / Quickslot
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: send_clet_event(ev, kKeySkill2, 0); break; // Right Tab / Quickslot
        case SDL_CONTROLLER_BUTTON_START:         send_clet_event(ev, kKeyMenu, 0); break;
        default: break;
    }
}

void Zenonia3Plugin::on_pause() {
    if (initialized_ && fn_pause_) fn_pause_(jni_.env_ptr(), natives_cls_);
}

void Zenonia3Plugin::on_resume() {
    if (initialized_ && fn_resume_) fn_resume_(jni_.env_ptr(), natives_cls_);
}

void Zenonia3Plugin::shutdown() {
    audio_.shutdown();
    if (initialized_) {
        if (fn_destroy_) fn_destroy_(jni_.env_ptr(), natives_cls_);
        initialized_ = false;
    }
    elf_.unload();
}

} // namespace zen
