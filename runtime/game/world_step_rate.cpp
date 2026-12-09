// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING). See world_step_rate.h.
#include <stdafx.h>
#include "world_step_rate.h"
#include "world_step.h"

#include <region/region.h>
#include <user/settings.h>
#include <video/presenter.h>
#include <video/refresh_fit.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <mutex>

namespace
{
    std::once_flag s_once;
    std::atomic<double> s_hz{ 0.0 };
    std::atomic<bool> s_decided{ false };
    double s_displayHz = 0.0;
    int32_t s_setting = game::world_step::kSettingOff;

    const char* const s_env = std::getenv("NFSMW_WORLD_STEP_HZ");

    const char* SettingName(int32_t setting)
    {
        return setting == game::world_step::kSetting120 ? "120 fps" : "off";
    }

    void Decide()
    {
        using namespace game::world_step;
        s_setting = settings::GetInt(settings::Id::WorldStep);
        s_displayHz = video::WindowDisplayHz();
        const int envHz = ParseHz(s_env);
        if (s_env && !envHz)
            fprintf(stderr, "[worldstep] NFSMW_WORLD_STEP_HZ=%s ignored (%d-%d)\n", s_env, kMinHz, kMaxHz);
        double hz = ResolveHz(s_setting, envHz);
        // The step's hooks are placed in the USA image only (config/nfsmw.toml):
        // on a PAL disc the guest vblank alone would run the game fast.
        if (hz > 0 && region::IsPal())
        {
            fprintf(stderr, "[worldstep] Frame Rate %s: not on this (PAL) release yet, only on the USA disc: 60 fps\n",
                SettingName(s_setting));
            hz = 0;
        }
        s_hz.store(hz, std::memory_order_release);
        const std::string display = s_displayHz > 0 ? std::format("{:.2f} Hz", s_displayHz) : std::string("an unknown rate");
        if (envHz)
            fprintf(stderr, "[worldstep] NFSMW_WORLD_STEP_HZ=%d (DIAGNOSTIC; Frame Rate's world step %s set aside): %s\n", envHz,
                SettingName(s_setting), hz > 0 ? std::format("world step 1/{} s, at most {} a frame", hz, StepCap(hz)).c_str()
                                                : "the console's 1/60 s, [worldstep] lines on");
        else if (hz > 0)
        {
            const int refreshes = RefreshesPer120(s_displayHz);
            fprintf(stderr, "[worldstep] Frame Rate 120 fps: the world in 1/120 s steps, at most %u a frame; the guest vblank at 120 "
                            "Hz on a %s display (%s); Fix Timebug on with it; Smooth Motion off\n",
                StepCap(hz), display.c_str(),
                refreshes ? std::format("{} refresh{} a frame: even", refreshes, refreshes == 1 ? "" : "es").c_str()
                          : "no whole number of refreshes a frame: even only with variable refresh");
        }
        if (hz > 0 && PowerOfTwoHz(hz))
            fprintf(stderr, "[worldstep] warning: %g Hz is a power of two: the game moment camera can freeze the world there\n", hz);
        // The guest vblank's rate: the display's refreshes a vblank is
        // counted against it (refresh multiples, the lock's range).
        video::RefreshFit::SetGuestHz(hz > 0 ? hz : 60.0);
        video::NoteGuestRate();
        s_decided.store(true, std::memory_order_release);
    }
}

namespace game::world_step
{
    void Init()
    {
        std::call_once(s_once, Decide);
    }

    double Hz()
    {
        // 0 until the main thread has decided (Init): the present waits and
        // the menu may ask before, and only the main thread may ask SDL.
        return s_decided.load(std::memory_order_acquire) ? s_hz.load(std::memory_order_acquire) : 0.0;
    }

    bool Active()
    {
        return Hz() > 0.0;
    }

    bool Requested()
    {
        if (s_env)
            return ParseHz(s_env) > 60;
        return settings::GetInt(settings::Id::WorldStep) != kSettingOff;
    }

    bool Diagnostic()
    {
        return s_env != nullptr;
    }

    std::string Describe()
    {
        const double hz = Hz();
        if (hz <= 0)
            return "60 steps a second, as on the Xbox 360";
        if (hz != 120.0)
            return std::format("{:.4g} steps and frames a second (NFSMW_WORLD_STEP_HZ)", hz);
        const int refreshes = RefreshesPer120(s_displayHz);
        if (refreshes)
            return std::format("120 steps and frames a second; this {:.0f} Hz display shows each for {} refresh{}", s_displayHz,
                refreshes, refreshes == 1 ? "" : "es");
        if (s_displayHz > 0)
            return std::format("120 steps and frames a second; on this {:.0f} Hz display evenly only with variable refresh "
                               "(G-SYNC, FreeSync, HDMI VRR)", s_displayHz);
        return "120 steps and frames a second";
    }
}
