// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// Settings > Cheats (game/cheats.cpp, the [cheats] table): Infinite Nitrous,
// Infinite Speedbreaker, Infinite Money, Max Money and Max Bounty. Each starts
// off, and with all of them off nothing here touches the game.
#pragma once

namespace cheats
{
    // Once per game frame, on the game's main thread before the frame runs
    // (game/frame_time.cpp's GameFrameTime): applies the rows that are on.
    void Tick();
}
