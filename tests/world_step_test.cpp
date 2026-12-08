// SpeedBreaker. GPL-3.0-or-later (see COPYING).
//
// game/world_step.h: NFSMW_WORLD_STEP_HZ's parsing, the runner's cap and the
// [worldstep] window (path B of the 120 fps study, stage 1).
#include <game/world_step.h>

#include <cmath>
#include <cstdio>

namespace
{
    int s_failures = 0;
    void Check(bool ok, const char* what)
    {
        if (!ok)
        {
            fprintf(stderr, "FAIL: %s\n", what);
            s_failures++;
        }
    }
}

int main()
{
    using namespace game::world_step;
    Check(ParseHz(nullptr) == 0, "unset is off");
    Check(ParseHz("") == 0, "empty is off");
    Check(ParseHz("120") == 120, "120");
    Check(ParseHz("60") == 60, "60 parses (the log alone)");
    Check(ParseHz("29") == 0 && ParseHz("241") == 0, "out of range is off");
    Check(ParseHz("120x") == 0 && ParseHz("x") == 0, "not a number is off");

    Check(StepCap(60) == 6, "60 Hz keeps the game's 6");
    Check(StepCap(120) == 12, "120 Hz: 12 steps, 0.1 s");
    Check(StepCap(30) == 3, "30 Hz: 3");
    Check(StepCap(144) == 14, "144 Hz rounds");

    // 10 s at 120 steps a second, 1/120 s each: full speed.
    Window w;
    for (int i = 0; i < 1200; i++)
        w.Add(1.0 / 120.0);
    Check(std::abs(w.Speed(10.0) - 1.0) < 1e-9, "full speed is x1");
    Check(std::abs(w.StepsPerSecond(10.0) - 120.0) < 1e-9, "120 steps a second");
    // Slow motion halves some steps: slower, and the range shows it.
    w.Add(0.5 / 120.0);
    Check(w.minDt < w.maxDt && w.Speed(10.0) > 1.0, "a slow-motion step shows in the range");
    Check(Window{}.Speed(10.0) == 0 && w.Speed(0) == 0, "no steps or no time is 0");

    if (s_failures)
        return 1;
    printf("world_step_test: ok\n");
    return 0;
}
