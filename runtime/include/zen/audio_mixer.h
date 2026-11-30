#pragma once

#include "zen/apk_vfs.h"
#include <SDL2/SDL.h>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace zen {

// Reusable SDL2 + dr_mp3 audio mixer for classic Android games (1 BGM + polyphonic SFX).
class AudioMixer {
public:
    AudioMixer() = default;
    ~AudioMixer() { shutdown(); }

    AudioMixer(const AudioMixer&) = delete;
    AudioMixer& operator=(const AudioMixer&) = delete;

    // Initialize SDL2 audio device and bind to an ApkVfs + sound_id -> apk zip_path table.
    bool init(const ApkVfs* vfs, std::vector<std::string> id_to_zip_path);

    // Play a sound by numeric ID. `volume` is 0..100. If `loop` is true, plays on the BGM channel.
    void play(int sound_id, int volume, bool loop);

    // Stop BGM and/or all active sounds.
    void stop_bgm();
    void stop_all();

    void shutdown();

private:
    struct DecodedClip {
        std::vector<int16_t> pcm; // 44100 Hz stereo S16 interleaved
    };

    struct Voice {
        const DecodedClip* clip = nullptr;
        size_t pos = 0; // sample index (interleaved L/R)
        float gain = 1.0f;
        bool loop = false;
        bool active = false;
    };

    static void sdl_audio_callback(void* userdata, Uint8* stream, int len);
    void mix_audio(int16_t* out, size_t sample_count);
    const DecodedClip* get_or_decode(int sound_id);

    const ApkVfs* vfs_ = nullptr;
    std::vector<std::string> id_to_path_;
    SDL_AudioDeviceID dev_ = 0;
    SDL_AudioSpec spec_{};

    std::mutex mutex_;
    std::unordered_map<int, DecodedClip> cache_;
    Voice bgm_;
    int current_bgm_id_ = -1;
    static constexpr size_t kMaxSfxVoices = 16;
    Voice sfx_[kMaxSfxVoices];
};

} // namespace zen
