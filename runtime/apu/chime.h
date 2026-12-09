// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// Plays the achievement notification's chime (apu/chime_synth.h) on a
// stream of its own, which SDL mixes with the game's: at the Master Volume
// (squared, as the game's sound), none while muted or muted in the
// background. The stream opens on the first chime.
#pragma once

namespace apu
{
    // Main thread.
    void PlayAchievementChime();
}
