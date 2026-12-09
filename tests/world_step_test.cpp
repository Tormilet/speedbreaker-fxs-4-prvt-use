// SpeedBreaker. GPL-3.0-or-later (see COPYING).
//
// game/world_step.h: Simulation Rate's choice of rate (Match Display), the
// diagnostic's parsing, the runner's cap, the carried front end ticks and the
// [worldstep] window (path B of the 120 fps study).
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

    // Match Display: the display's rate over the smallest whole number that
    // brings it to 120 or below, if 72 or more.
    Check(AutoHz(120.0) == 120 && AutoHz(119.88) == 120, "120 Hz (and 119.88): 120");
    Check(AutoHz(240.0) == 120 && AutoHz(360.0) == 120 && AutoHz(480.0) == 120, "240, 360, 480 Hz: 120, 2-4 refreshes a frame");
    Check(AutoHz(143.86) == 72 && AutoHz(144.0) == 72, "144 Hz: 72, 2 refreshes a frame");
    Check(AutoHz(165.0) == 82.5, "165 Hz: 82.5");
    Check(AutoHz(180.0) == 90 && AutoHz(90.0) == 90, "90 and 180 Hz: 90");
    Check(AutoHz(100.0) == 100 && AutoHz(75.0) == 75, "100 and 75 Hz: themselves");
    Check(AutoHz(60.0) == 0 && AutoHz(59.94) == 0 && AutoHz(50.0) == 0, "60 Hz and below: the console's 60");
    Check(AutoHz(0.0) == 0 && AutoHz(-1.0) == 0, "an unknown rate: the console's 60");
    for (double hz = 61.0; hz <= 600.0; hz += 0.5)
    {
        const double r = AutoHz(hz);
        Check(r == 0 || (r >= kMinAutoHz && r <= kMaxAutoHz && !PowerOfTwoHz(r)), "Match Display stays in 72-120 and off powers of two");
    }
    Check(PowerOfTwoHz(64) && PowerOfTwoHz(128) && !PowerOfTwoHz(120) && !PowerOfTwoHz(82.5), "powers of two");

    // The setting against the diagnostic and the display.
    Check(ResolveHz(kSettingOff, 0, 144.0) == 0, "Off: the console's 60 on any display");
    Check(ResolveHz(kSetting120, 0, 60.0) == 120, "120: 120 whatever the display (variable refresh)");
    Check(ResolveHz(kSettingMatchDisplay, 0, 144.0) == 72, "Match Display: the display's");
    Check(ResolveHz(kSettingOff, 90, 60.0) == 90 && ResolveHz(kSetting120, 60, 120.0) == 0, "the diagnostic wins, 60 too");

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
