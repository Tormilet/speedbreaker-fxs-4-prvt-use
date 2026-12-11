// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// NFSMW_TRAFFIC_LOG=1 (DIAGNOSTIC): every 10 s a [traffic] line on the cars
// drawn (traffic, cops, racers and the player's own): how fast they went and
// how much they turned, in game time sampled at 30 Hz whatever the world
// step, so a 60 fps run and a 120 fps run compare. Written for Frame Rate's
// 120 fps (game/world_step.h): FusionFix's SimRate on the PC is known to change
// traffic's behaviour above about 40 Hz (WidescreenFixesPack issue #1218).
#pragma once

#include <cstdint>

namespace game::traffic_diag
{
    bool Enabled();
    // A car's render update (sub_824E9C38, after it copied the body's matrix
    // to the render object's +816): main loop thread.
    void Note(uint8_t* base, uint32_t object);
}
