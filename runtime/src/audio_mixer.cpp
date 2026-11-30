#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

extern "C" int stb_vorbis_decode_memory(const unsigned char* mem, int len,
                                        int* channels, int* sample_rate,
                                        short** output);

#include "zen/audio_mixer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace zen {

bool AudioMixer::init(const ApkVfs* vfs, std::vector<std::string> id_to_zip_path) {
    shutdown();
    vfs_ = vfs;
    id_to_path_ = std::move(id_to_zip_path);

    if ((SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) == 0) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            std::fprintf(stderr, "[AudioMixer] SDL_InitSubSystem(AUDIO) failed: %s\n", SDL_GetError());
            return false;
        }
    }

    SDL_AudioSpec want{};
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = &AudioMixer::sdl_audio_callback;
    want.userdata = this;

    dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &spec_, 0);
    if (dev_ == 0) {
        std::fprintf(stderr, "[AudioMixer] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return false;
    }

    SDL_PauseAudioDevice(dev_, 0);
    std::fprintf(stderr, "[AudioMixer] Ready (%d Hz, %d ch, %zu sound IDs)\n",
                 spec_.freq, spec_.channels, id_to_path_.size());
    return true;
}

void AudioMixer::shutdown() {
    if (dev_ != 0) {
        SDL_CloseAudioDevice(dev_);
        dev_ = 0;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    bgm_ = Voice{};
    current_bgm_id_ = -1;
    for (auto& v : sfx_) v = Voice{};
    cache_.clear();
    id_to_path_.clear();
    vfs_ = nullptr;
}

const AudioMixer::DecodedClip* AudioMixer::get_or_decode(int sound_id) {
    auto it = cache_.find(sound_id);
    if (it != cache_.end()) {
        return it->second.pcm.empty() ? nullptr : &it->second;
    }

    if (!vfs_ || sound_id < 0 || static_cast<size_t>(sound_id) >= id_to_path_.size()) {
        return nullptr;
    }
    const std::string& zip_path = id_to_path_[static_cast<size_t>(sound_id)];
    if (zip_path.empty()) return nullptr;
    if (zip_path.size() >= 4 && zip_path.compare(zip_path.size() - 4, 4, ".xml") == 0) {
        cache_[sound_id] = DecodedClip{};
        return nullptr;
    }

    std::vector<uint8_t> audio_bytes;
    if (!vfs_->read_entry(zip_path, audio_bytes) || audio_bytes.empty()) {
        std::fprintf(stderr, "[AudioMixer] Failed to read %s for sound_id=%d\n", zip_path.c_str(), sound_id);
        cache_[sound_id] = DecodedClip{};
        return nullptr;
    }

    int src_channels = 0;
    int src_rate = 0;
    size_t total_frames = 0;
    int16_t* raw_pcm = nullptr;
    bool free_with_crt = false;

    const bool is_ogg = audio_bytes.size() >= 4 &&
                        audio_bytes[0] == 'O' && audio_bytes[1] == 'g' &&
                        audio_bytes[2] == 'g' && audio_bytes[3] == 'S';

    if (is_ogg) {
        short* ogg_pcm = nullptr;
        int frames = stb_vorbis_decode_memory(
            audio_bytes.data(), static_cast<int>(audio_bytes.size()),
            &src_channels, &src_rate, &ogg_pcm);
        if (frames <= 0 || !ogg_pcm) {
            std::fprintf(stderr, "[AudioMixer] stb_vorbis decode failed for %s (id=%d)\n", zip_path.c_str(), sound_id);
            if (ogg_pcm) std::free(ogg_pcm);
            cache_[sound_id] = DecodedClip{};
            return nullptr;
        }
        raw_pcm = ogg_pcm;
        total_frames = static_cast<size_t>(frames);
        free_with_crt = true;
    } else {
        drmp3_config cfg{};
        drmp3_uint64 mp3_frames = 0;
        drmp3_int16* mp3_pcm = drmp3_open_memory_and_read_pcm_frames_s16(
            audio_bytes.data(), audio_bytes.size(), &cfg, &mp3_frames, nullptr);
        if (!mp3_pcm || mp3_frames == 0) {
            std::fprintf(stderr, "[AudioMixer] dr_mp3 decode failed for %s (id=%d)\n", zip_path.c_str(), sound_id);
            if (mp3_pcm) drmp3_free(mp3_pcm, nullptr);
            cache_[sound_id] = DecodedClip{};
            return nullptr;
        }
        raw_pcm = mp3_pcm;
        src_channels = static_cast<int>(cfg.channels);
        src_rate = static_cast<int>(cfg.sampleRate);
        total_frames = static_cast<size_t>(mp3_frames);
        free_with_crt = false;
    }

    DecodedClip clip;
    const size_t src_bytes = total_frames * static_cast<size_t>(src_channels) * sizeof(int16_t);

    if (src_rate == spec_.freq && src_channels == spec_.channels) {
        clip.pcm.assign(raw_pcm, raw_pcm + total_frames * static_cast<size_t>(src_channels));
    } else {
        SDL_AudioCVT cvt{};
        if (SDL_BuildAudioCVT(&cvt,
                              AUDIO_S16SYS, static_cast<Uint8>(src_channels), src_rate,
                              spec_.format, spec_.channels, spec_.freq) >= 0) {
            cvt.len = static_cast<int>(src_bytes);
            std::vector<uint8_t> buf(static_cast<size_t>(cvt.len) * static_cast<size_t>(std::max(1, cvt.len_mult)));
            std::memcpy(buf.data(), raw_pcm, src_bytes);
            cvt.buf = buf.data();
            if (SDL_ConvertAudio(&cvt) == 0 && cvt.len_cvt > 0) {
                size_t out_samples = static_cast<size_t>(cvt.len_cvt) / sizeof(int16_t);
                clip.pcm.resize(out_samples);
                std::memcpy(clip.pcm.data(), cvt.buf, static_cast<size_t>(cvt.len_cvt));
            }
        }
    }

    if (free_with_crt) {
        std::free(raw_pcm);
    } else {
        drmp3_free(raw_pcm, nullptr);
    }
    auto [inserted, _] = cache_.emplace(sound_id, std::move(clip));
    return inserted->second.pcm.empty() ? nullptr : &inserted->second;
}

void AudioMixer::play(int sound_id, int volume, bool loop) {
    if (dev_ == 0) return;

    float gain = std::max(0.0f, std::min(1.0f, static_cast<float>(volume) / 100.0f));
    if (gain <= 0.001f) gain = 0.6f;

    // Decode outside the audio lock if not cached yet
    const DecodedClip* clip = nullptr;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (loop && current_bgm_id_ == sound_id && bgm_.active) {
            bgm_.gain = gain;
            return;
        }
        clip = get_or_decode(sound_id);
        if (!clip) return;

        if (loop) {
            bgm_.clip = clip;
            bgm_.pos = 0;
            bgm_.gain = gain;
            bgm_.loop = true;
            bgm_.active = true;
            current_bgm_id_ = sound_id;
        } else {
            // Find an inactive SFX slot (or steal slot 0)
            Voice* slot = &sfx_[0];
            for (auto& v : sfx_) {
                if (!v.active) {
                    slot = &v;
                    break;
                }
            }
            slot->clip = clip;
            slot->pos = 0;
            slot->gain = gain;
            slot->loop = false;
            slot->active = true;
        }
    }
}

void AudioMixer::stop_bgm() {
    std::lock_guard<std::mutex> lock(mutex_);
    bgm_.active = false;
    current_bgm_id_ = -1;
}

void AudioMixer::stop_all() {
    std::lock_guard<std::mutex> lock(mutex_);
    bgm_.active = false;
    current_bgm_id_ = -1;
    for (auto& v : sfx_) v.active = false;
}

void AudioMixer::sdl_audio_callback(void* userdata, Uint8* stream, int len) {
    auto* self = static_cast<AudioMixer*>(userdata);
    auto* out = reinterpret_cast<int16_t*>(stream);
    size_t count = static_cast<size_t>(len) / sizeof(int16_t);
    std::memset(stream, 0, static_cast<size_t>(len));
    if (self) {
        self->mix_audio(out, count);
    }
}

void AudioMixer::mix_audio(int16_t* out, size_t sample_count) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto mix_voice = [&](Voice& v) {
        if (!v.active || !v.clip || v.clip->pcm.empty()) return;
        const auto& pcm = v.clip->pcm;
        const size_t total = pcm.size();
        for (size_t i = 0; i < sample_count; ++i) {
            if (v.pos >= total) {
                if (v.loop) {
                    v.pos = 0;
                } else {
                    v.active = false;
                    break;
                }
            }
            int32_t mixed = static_cast<int32_t>(out[i]) +
                            static_cast<int32_t>(static_cast<float>(pcm[v.pos++]) * v.gain);
            if (mixed > 32767) mixed = 32767;
            if (mixed < -32768) mixed = -32768;
            out[i] = static_cast<int16_t>(mixed);
        }
    };

    mix_voice(bgm_);
    for (auto& v : sfx_) {
        mix_voice(v);
    }
}

} // namespace zen
