#pragma once

#include "zen/apk_vfs.h"
#include "zen/arm32_runtime.h"
#include "zen/audio_mixer.h"
#include "zen/host_app.h"

#include <memory>
#include <string>

namespace zen {

struct Nexus2Arm32Config {
    std::string id;
    std::string title;
    std::string so_path;
    std::string version;
    std::string player_name;
    int init_width = 800;
    int init_height = 480;
    int logical_width = 400;
    int logical_height = 240;
    int default_fps = 20;
};

// Shared ARM32 plugin for Gamevil Nexus2-engine games (Zenonia 1 & Zenonia 2).
class Nexus2Arm32Plugin : public GamePlugin {
public:
    explicit Nexus2Arm32Plugin(Nexus2Arm32Config cfg);
    ~Nexus2Arm32Plugin() override;

    const char* id() const override { return cfg_.id.c_str(); }
    const char* title() const override { return cfg_.title.c_str(); }
    int target_fps() const override { return target_fps_; }
    int touch_width() const override { return cfg_.logical_width; }
    int touch_height() const override { return cfg_.logical_height; }
    bool wants_exit() const override { return wants_exit_; }

    bool init(const LaunchConfig& config, int logical_w, int logical_h) override;
    void render_frame() override;

    void on_pointer_down(int x, int y) override;
    void on_pointer_move(int x, int y) override;
    void on_pointer_up(int x, int y) override;
    void on_key_event(SDL_Keycode key, bool down) override;
    void on_gamepad_button(SDL_GameControllerButton btn, bool down) override;

    void on_pause() override;
    void on_resume() override;
    void shutdown() override;

    static std::unique_ptr<Nexus2Arm32Plugin> create_zenonia1();
    static std::unique_ptr<Nexus2Arm32Plugin> create_zenonia2();
    static std::unique_ptr<Nexus2Arm32Plugin> create_zenonia3();
    static std::unique_ptr<Nexus2Arm32Plugin> create_zenonia4();

private:
    void register_jni_callbacks();
    void apply_touch_ui_visibility();
    void send_clet_event(int type, int p1, int p2);
    void render_z3_home_menu();
    void activate_z3_home_item(int idx);

    Nexus2Arm32Config cfg_;
    LaunchConfig config_;
    ApkVfs vfs_;
    AudioMixer audio_;
    Arm32Runtime arm_;

    uint32_t natives_cls_ = 0;

    // Exported ARM32 JNI function addresses
    uint32_t fn_init_global_ref_ = 0;
    uint32_t fn_native_init_ = 0;
    uint32_t fn_native_init_buf_ = 0;
    uint32_t fn_native_init_dev_ = 0;
    uint32_t fn_native_resize_ = 0;
    uint32_t fn_native_render_ = 0;
    uint32_t fn_handle_clet_event_ = 0;
    uint32_t fn_set_input_event_ = 0;
    uint32_t fn_pause_ = 0;
    uint32_t fn_resume_ = 0;
    uint32_t fn_destroy_ = 0;

    // Built-in touch UI visibility toggles exported by Zenonia 1 & 2!
    uint32_t fn_set_dpad_block_ = 0;
    uint32_t fn_set_show_dir_ = 0;
    uint32_t fn_set_show_select_ = 0;
    uint32_t fn_set_show_cancel_ = 0;
    uint32_t fn_set_show_back_ = 0;
    uint32_t fn_set_show_game_menu_ = 0;
    uint32_t fn_set_show_map_ = 0;
    uint32_t fn_set_show_slot_swap_ = 0;

    int target_fps_ = 20;
    int current_ui_status_ = -1;
    int pending_iap_item_ = -1;
    int home_menu_sel_ = 0;
    int pending_macro_target_ = -1;
    int pending_macro_step_ = 0;
    int pending_macro_timer_ = 0;
    uint32_t frame_count_ = 0;
    bool boot_title_skipped_ = false;
    bool wants_exit_ = false;
    bool initialized_ = false;
};

} // namespace zen
