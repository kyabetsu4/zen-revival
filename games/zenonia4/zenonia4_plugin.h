#pragma once

#include "zen/apk_vfs.h"
#include "zen/audio_mixer.h"
#include "zen/elf_loader.h"
#include "zen/host_app.h"
#include "zen/jni_env.h"

namespace zen {

class Zenonia4Plugin : public GamePlugin {
public:
    Zenonia4Plugin() = default;
    ~Zenonia4Plugin() override { shutdown(); }

    const char* id() const override { return "zenonia4"; }
    const char* title() const override { return "Zenonia 4: Return of the Legend (zen-revival)"; }
    int touch_width() const override { return 800; }
    int touch_height() const override { return 480; }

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

    ApkVfs vfs_;
    AudioMixer audio_;
    ElfLoader elf_;
    FakeJNIEnv jni_;
    jclass natives_cls_ = nullptr;
    bool initialized_ = false;
    bool wants_exit_ = false;
    int current_ui_status_ = -1;
    int title_skip_tick_ = 0;
    bool boot_title_skipped_ = false;
    int pending_iap_item_ = -1;
    int target_fps_ = 30;

    // Software NexusFont rasterizer state
    bool font_initialized_ = false;
    float font_size_ = 14.0f;
    uint32_t font_color_ = 0xFFFFFFFFu;
    std::string font_text_;
    std::vector<int32_t> font_pixels_;
    int font_tex_w_ = 64;
    int font_tex_h_ = 64;
    int font_bmp_w_ = 16;
    int font_bmp_h_ = 16;

    // Resolved JNI entry points in Zenonia 4's libgameDSO.so
    using FnVoid = void (*)(JNIEnv*, jclass);
    using FnResize = void (*)(JNIEnv*, jclass, jint, jint);
    using FnEvent = void (*)(JNIEnv*, jclass, jint, jint, jint, jint);

    FnVoid fn_init_global_ref_ = nullptr;
    FnResize fn_native_init_buf_ = nullptr;
    FnResize fn_native_resize_ = nullptr;
    FnVoid fn_native_render_ = nullptr;
    FnEvent fn_handle_clet_event_ = nullptr;
    FnVoid fn_pause_ = nullptr;
    FnVoid fn_resume_ = nullptr;
    FnVoid fn_destroy_ = nullptr;
};

} // namespace zen
