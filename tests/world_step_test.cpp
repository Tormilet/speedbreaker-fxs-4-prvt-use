// SpeedBreaker. GPL-3.0-or-later (see COPYING).
//
// game/world_step.h: Frame Rate's 120 fps (Simulation Rate) against the
// diagnostic, the displays it shows evenly on, the diagnostic's parsing, the
// runner's cap, the carried front end ticks and the [worldstep] window (path
// B of the 120 fps study).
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

    Check(StepCap(82.5) == 8 && StepCap(72) == 7, "fractional and low rates round");

    // The setting against the diagnostic.
    Check(ResolveHz(kSettingOff, 0) == 0, "Off: the console's 60");
    Check(ResolveHz(kSetting120, 0) == 120, "120 fps");
    Check(ResolveHz(kSettingOff, 90) == 90 && ResolveHz(kSetting120, 60) == 0, "the diagnostic wins, 60 too");
    Check(PowerOfTwoHz(64) && PowerOfTwoHz(128) && !PowerOfTwoHz(120) && !PowerOfTwoHz(82.5), "powers of two");

    // Refreshes a 120 Hz vblank is: even on 120, 240, 360 Hz (and their
    // 119.88 kin); 144 and 165 Hz only with variable refresh.
    Check(RefreshesPer120(120.0) == 1 && RefreshesPer120(119.88) == 1, "120 Hz: 1 refresh a frame");
    Check(RefreshesPer120(240.0) == 2 && RefreshesPer120(239.76) == 2 && RefreshesPer120(360.0) == 3, "240 and 360 Hz: 2 and 3");
    Check(RefreshesPer120(144.0) == 0 && RefreshesPer120(165.0) == 0 && RefreshesPer120(180.0) == 0, "144, 165, 180 Hz: none");
    Check(RefreshesPer120(60.0) == 0 && RefreshesPer120(0.0) == 0, "60 Hz and unknown: none");

    // Carried ticks: 1200 a second at any rate, 1000 for the memory card.
    {
        double carry = 0, ticks = 0;
        for (int i = 0; i < 144; i++)
            ticks += CarryTicks(double(float(1.0 / 144.0) * 1200.0f), carry);
        Check(std::abs(ticks - 1200.0) <= 1.0, "144 Hz: 1200 front end ticks a second, not 1152");
        carry = 0, ticks = 0;
        for (int i = 0; i < 120; i++)
            ticks += CarryTicks(double(float(30 * 0.00027777778f) * 1000.0f), carry);
        Check(std::abs(ticks - 1000.0) <= 1.0, "120 Hz: 1000 memory card ticks a second, not 960");
        carry = 0;
        Check(CarryTicks(10.000001, carry) == 10 && carry < 1e-5, "120 Hz front end: 10, as cut");
        carry = 0;
        Check(CarryTicks(-3.0, carry) == 0 && carry == 0, "no time, no ticks");
    }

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

    // Slow motion: 0.1 s down to 0.25, 1 s there, 0.1 s back, at 120 steps.
    {
        SlowMotion sm;
        SlowMotion::Summary done;
        const double step = 1.0 / 120.0;
        bool ended = false;
        auto feed = [&](double scale) { ended = sm.Feed(scale, step, done) || ended; };
        for (int i = 0; i < 10; i++) feed(1.0);
        for (int i = 1; i <= 12; i++) feed(1.0 - 0.75 * i / 12.0);  // 12 steps down
        for (int i = 0; i < 120; i++) feed(0.25);
        for (int i = 11; i >= 1; i--) feed(1.0 - 0.75 * i / 12.0);  // 11 steps up
        Check(!ended, "no end while slowed");
        feed(1.0);
        Check(ended, "ends at full speed");
        Check(done.steps == 12 + 120 + 11, "every slowed step counted");
        Check(std::abs(done.seconds - 143 * step) < 1e-9, "game time is steps * step");
        Check(std::abs(done.minScale - 0.25) < 1e-9, "the lowest scale");
        Check(std::abs(done.rampIn - 11 * step) < 1e-9, "ramp in: start to the first lowest step");
        Check(std::abs(done.rampOut - 11 * step) < 1e-9, "ramp out: the last lowest step to the end");
        ended = false;
        feed(1.0);
        Check(!ended, "full speed alone ends nothing");
    }

    if (s_failures)
        return 1;
    printf("world_step_test: ok\n");
    return 0;
}
