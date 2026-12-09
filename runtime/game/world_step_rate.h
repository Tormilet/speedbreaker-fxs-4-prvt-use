// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// This run's Simulation Rate (game/world_step.h): chosen once, at launch,
// from the setting (or NFSMW_WORLD_STEP_HZ) and the display the window opens
// on. The world step, the guest vblank and the fixes that go with them
// (frame_time.cpp, video/presenter.cpp's GuestVblank, fixes.cpp's Timebug)
// all read it here.
#pragma once
#include <string>

namespace game::world_step
{
    // Main thread, after video::Initialize (the window's display is known)
    // and the release is (region::Select), before the guest runs: decides the
    // rate, tells the guest vblank, and says so in the log.
    void Init();

    // The world's step rate this run, 0 for the console's 1/60 s (and before
    // Init: the game's own threads only ask after it).
    double Hz();

    // A rate other than the console's: the world in steps of 1/Hz() s and
    // the guest vblank at Hz() (video::GuestVblank). Fix Timebug goes with it.
    bool Active();

    // Simulation Rate isn't Off (or the diagnostic is set): Smooth Motion is
    // off for the run, decided before the display is known (hfr::Init).
    bool Requested();

    // NFSMW_WORLD_STEP_HZ is set (the [worldstep] lines, and the rate if
    // valid).
    bool Diagnostic();

    // For the menu: what this run does, e.g. "120 steps a second (this
    // display: 120 Hz)" or "60 steps a second, as on the Xbox 360".
    std::string Describe();
}
