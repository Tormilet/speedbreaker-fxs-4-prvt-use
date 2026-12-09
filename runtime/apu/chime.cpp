// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING). See chime.h.
#include <stdafx.h>
#include "chime.h"
#include "chime_synth.h"

#include <user/settings.h>
#include <video/presenter.h>

#include <SDL3/SDL_audio.h>

#include <cstdio>
#include <vector>

namespace apu
{
    void PlayAchievementChime()
    {
        static std::vector<float> s_samples;
        static SDL_AudioStream* s_stream = nullptr;
        static bool s_failed = false;
        if (s_failed)
            return;
        const bool muted = settings::GetBool(settings::Id::Mute)
            || (!video::WindowFocused() && settings::GetBool(settings::Id::MuteInBackground));
        const float volume = float(settings::GetInt(settings::Id::MasterVolume)) / 100.0f;
        if (muted || volume <= 0.0f)
            return;
        if (!s_stream)
        {
            const SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, chime::kRate };
            s_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
            if (!s_stream)
            {
                fprintf(stderr, "[achievements] no stream for the chime: %s\n", SDL_GetError());
                s_failed = true;
                return;
            }
            s_samples = chime::Synthesize();
            SDL_ResumeAudioStreamDevice(s_stream);
        }
        SDL_SetAudioStreamGain(s_stream, volume * volume);
        SDL_ClearAudioStream(s_stream);  // a second chime starts over rather than queueing behind
        SDL_PutAudioStreamData(s_stream, s_samples.data(), int(s_samples.size() * sizeof(float)));
    }
}
