// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// The world step's length: Settings > Display > Frame Rate's 120 fps (path B
// of the 120 fps study, docs/WORLD_STEP_120.md). The console runs the world
// in steps of 1/60 s and shows a frame a step; 120 fps runs it in steps of
// 1/120 s and the guest vblank at 120 Hz, so the game draws 120 frames a
// second, each one step, at the same speed. Header only: tests/
// world_step_test.cpp checks it.
//
// The menu shows one Frame Rate row (Auto / 120 fps / 60 fps / 30 fps); 120
// is stored apart, as [video] world_step = "120" ("Simulation Rate",
// NFSMW_WORLD_STEP), so frame_rate keeps its own values. 120 only: a 29.97
// fps movie frame is then a whole 4 vblanks (game/movie_pacing.cpp), the
// front end's 1/1200 s ticks a whole 10 a frame, and the vblank locks to
// 120, 240 and 360 Hz displays (and any with variable refresh follows it).
// Rates between 60 and 120 (a 144 Hz display's 72, 90...) would leave movies
// uneven; above 120 the CPU sets the limit (on a Ryzen 7 5800X3D 120 holds
// in about 90% of race seconds: the command processor needs about 6 ms a
// frame of 8.3). NFSMW_WORLD_STEP_HZ=<30-240> (DIAGNOSTIC) tries any rate.
//
// What sets the step (USA TU1):
//   - Sim::Init (sub_823A1F60, at boot from sub_823AF408) builds the stepper
//     (sub_823A1A40), [0x82A2CB6C]; its +0x20 is the step, the float 1/60 at
//     0x820AFDD0 (a pooled constant 21 other places read: frames to seconds,
//     not the step). Nothing writes +0x20 again;
//   - the stepper's service (sub_823A2348) turns the elapsed time into
//     floor(elapsed / step + remainder) steps; the runner (sub_823A20C0) caps
//     them at 6 a frame and runs each step's 8 priorities of the activities
//     listed at +0x10;
//   - the world (vtable 0x820928E8, built in sub_82467760 when a world loads)
//     copies the step to its +0x18 and steps with step * its time scale
//     (+0x24, the Speedbreaker's slow motion): the sim clock [0x82A153B8]
//     moves by that (sub_82468148, the SimClockStepped hook).
// So the step is set where the stepper stores it (WorldStepLength hook), and
// every later copy takes it; the cap is scaled so a frame can still catch up
// 0.1 s (WorldStepCap hook).
#pragma once
#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <cmath>

namespace game::world_step
{
    // The rates the diagnostic accepts: 0 (off) for anything else.
    inline constexpr int kMinHz = 30;
    inline constexpr int kMaxHz = 240;

    // Simulation Rate's values (settings.toml's [video] world_step; Frame
    // Rate's 120 fps in the menu).
    inline constexpr int32_t kSettingOff = 0;
    inline constexpr int32_t kSetting120 = 120;

    // The rate this run uses, 0 for the console's 1/60: the diagnostic's
    // `envHz` (ParseHz, 60 included: 0) wins over the setting's value.
    inline double ResolveHz(int32_t setting, int envHz)
    {
        if (envHz)
            return envHz == 60 ? 0.0 : double(envHz);
        return setting == kSetting120 ? 120.0 : 0.0;
    }

    // The refreshes a 120 Hz vblank is on a display of `displayHz` (SDL's
    // mode rate: 119.88, 239.76), within 2.5% as the vblank lock takes them
    // (video/refresh_fit.h): 1 at 120, 2 at 240, 3 at 360; 0 where it is no
    // whole number (144, 165 Hz: even only with variable refresh).
    inline int RefreshesPer120(double displayHz)
    {
        const long k = std::lround(displayHz / 120.0);
        if (k < 1 || k > 4)
            return 0;
        return std::abs(displayHz - 120.0 * double(k)) <= 3.0 * double(k) ? int(k) : 0;
    }

    // At 32, 64 and 128 Hz the camera director's game moment timers (counted
    // down by the frame time) can stop at exactly 0 and the world freezes
    // (FusionFix, the PC version's fix, WidescreenFixesPack issue #2494): the
    // diagnostic warns there.
    // Whether `hz` is a power of two (32, 64, 128).
    inline bool PowerOfTwoHz(double hz)
    {
        if (!(hz >= 1.0) || hz != std::floor(hz))
            return false;
        const uint64_t n = uint64_t(hz);
        return (n & (n - 1)) == 0;
    }

    // Whole ticks for a frame from `ticks` (frame time * ticks a second) with
    // the part a whole one short carried to the next frame: the front end
    // (1/1200 s) and the memory card screens (1/1000 s) cut each frame's off
    // (fctiwz): 8 of 8.33 at 120 Hz for the memory card (as 16 of 16.67 at
    // 60); the front end gets 10 of 10 at 120, but would lose 4% at 144 (the
    // diagnostic). As FusionFix.
    inline double CarryTicks(double ticks, double& carry)
    {
        double t = ticks + carry;
        if (!(t > 0.0))
            t = 0.0;
        const double whole = std::floor(t);
        carry = t - whole;
        return whole;
    }

    inline int ParseHz(const char* v)
    {
        if (!v || !*v)
            return 0;
        char* end = nullptr;
        const long hz = std::strtol(v, &end, 10);
        if (end == v || *end || hz < kMinHz || hz > kMaxHz)
            return 0;
        return int(hz);
    }

    // The runner's cap (6 steps a frame at 60 Hz: 0.1 s), in steps of 1/hz s.
    inline uint32_t StepCap(double hz)
    {
        return uint32_t(std::max(1L, std::lround(6.0 * hz / 60.0)));
    }

    // One [worldstep] window: the steps the world took and the sim time they
    // added, against the game time the frames were given.
    struct Window
    {
        uint64_t steps = 0;
        double simSeconds = 0;  // the sim clock's advance (step * time scale)
        double minDt = 0, maxDt = 0;

        void Add(double dt)
        {
            if (steps == 0 || dt < minDt)
                minDt = dt;
            if (steps == 0 || dt > maxDt)
                maxDt = dt;
            steps++;
            simSeconds += dt;
        }

        // The sim time per second of game time: 1 when the world keeps up and
        // runs at full speed, less in slow motion (minDt < maxDt shows it).
        double Speed(double gameSeconds) const
        {
            return gameSeconds > 0 ? simSeconds / gameSeconds : 0;
        }

        double StepsPerSecond(double gameSeconds) const
        {
            return gameSeconds > 0 ? double(steps) / gameSeconds : 0;
        }
    };

    // One stretch of slow motion (the Speedbreaker, a crash's or a pursuit's
    // slow motion), told from each world step's sim time: its time scale is
    // dt / step. Timed in game time (steps * step), so a run at 60 and one at
    // 120 compare exactly, without a stopwatch.
    struct SlowMotion
    {
        static constexpr double kSlow = 0.999;  // below this, the world is slowed

        struct Summary
        {
            double seconds = 0;      // game time it lasted
            double simSeconds = 0;   // the sim time it added
            double minScale = 1;
            double rampIn = 0;       // game time from its start to its lowest scale
            double rampOut = 0;      // from the last step at its lowest to its end
            uint64_t steps = 0;
        };

        bool active = false;
        Summary cur;
        uint64_t lastMinStep = 0;

        // Each step's scale and length; true (and `done`) when a stretch ends.
        bool Feed(double scale, double step, Summary& done)
        {
            if (scale < kSlow)
            {
                if (!active)
                {
                    active = true;
                    cur = {};
                    lastMinStep = 0;
                }
                cur.steps++;
                cur.seconds += step;
                cur.simSeconds += scale * step;
                if (scale < cur.minScale - 1e-6)
                {
                    cur.minScale = scale;
                    cur.rampIn = cur.seconds - step;
                }
                if (scale <= cur.minScale + 1e-6)
                    lastMinStep = cur.steps;
                return false;
            }
            if (!active)
                return false;
            active = false;
            cur.rampOut = double(cur.steps - lastMinStep) * step;
            done = cur;
            return true;
        }
    };
}
