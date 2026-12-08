// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// The world step's length (path B of the 120 fps study, stage 1: DIAGNOSTIC).
// NFSMW_WORLD_STEP_HZ=<hz> runs the world in steps of 1/hz s instead of the
// console's 1/60 s, at any frame rate: at 60 fps and 120 a frame runs two
// steps. The game time a frame is given doesn't change, so the world should
// run at the same speed, only in finer steps; the [worldstep] lines show
// whether it does (frame_time.cpp).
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
    inline uint32_t StepCap(int hz)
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
