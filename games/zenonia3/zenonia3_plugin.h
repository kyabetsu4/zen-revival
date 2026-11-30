#pragma once

#include "zen/apk_vfs.h"
#include "zen/audio_mixer.h"
#include "zen/elf_loader.h"
#include "zen/host_app.h"
#include "zen/jni_env.h"

namespace zen {

class Zenonia3Plugin : public GamePlugin {
public:
    Zenonia3Plugin() = default;
    ~Zenonia3Plugin() override { shutdown(); }

    const char* id() const override { return "zenonia3"; }
    const char* title() const override { return "Zenonia 3 (zen-revival)"; }

    bool init(const LaunchConfig& cfg, int logical_w, int logical_h) override;
    void render_frame() override;
    int target_fps() const override { return target_fps_; }
    bool wants_exit() const override { return wants_exit_; }

    void on_pointer_down(int x, int y) override;
    void on_pointer_move(int x, int y) override;
    void on_pointer_up(int x, int y) override;
    void on_key_event(SDL_Keycode key, bool down) override;
    void on_gamepad_button(SDL_GameControllerButton btn, bool down) override;

    void on_pause() override;
    void on_resume() override;
    void shutdown() override;

private:
    static void* resolve_import(const char* name, void* user_data);
    void register_jni_callbacks();
    void send_clet_event(int type, int p1, int p2, int p3 = 0);
    void render_home_menu_overlay();
    void render_sys_disabled_overlay();
    void activate_home_menu_item(int idx);

    ApkVfs vfs_;
    AudioMixer audio_;
    ElfLoader elf_;
    FakeJNIEnv jni_;
    jclass natives_cls_ = nullptr;
    bool initialized_ = false;
    bool wants_exit_ = false;
    int current_ui_status_ = 0;
    int title_skip_tick_ = 0;
    bool boot_title_skipped_ = false;
    int home_menu_sel_ = 0; // 0=CONTINUE, 1=NEW GAME, 2=BACK TO COLLECTION
    int pending_macro_step_ = 0;
    int pending_macro_target_ = -1;
    int pending_macro_timer_ = 0;
    int pending_iap_item_ = -1;
    int target_fps_ = 30;

    // Resolved JNI entry points in libgameDSO.so
    using FnVoid = void (*)(JNIEnv*, jclass);
    using FnResize = void (*)(JNIEnv*, jclass, jint, jint);
    using FnEvent = void (*)(JNIEnv*, jclass, jint, jint, jint, jint);
    using FnBool = void (*)(JNIEnv*, jclass, jboolean);

    FnVoid fn_init_jni_ = nullptr;
    FnVoid fn_native_init_ = nullptr;
    FnResize fn_native_resize_ = nullptr;
    FnVoid fn_native_render_ = nullptr;
    FnEvent fn_handle_event_ = nullptr;
    FnVoid fn_pause_ = nullptr;
    FnVoid fn_resume_ = nullptr;
    FnVoid fn_destroy_ = nullptr;
    FnBool fn_is_nexus_one_ = nullptr;
    using FnGetPopup = void* (*)(void*);
    using FnGetPosY = int (*)(void*);
    void** sys_menu_singleton_ = nullptr;
    void** ui_mgr_singleton_ = nullptr;
    FnGetPopup fn_get_current_popup_ = nullptr;
    FnGetPosY fn_keymap_get_posy_ = nullptr;
};

} // namespace zen
