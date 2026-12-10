// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// NFSMW_PURSUIT_LOG=1 (DIAGNOSTIC): [pursuit] lines on a pursuit's cool-down,
// so its speed can be read off the log instead of a stopwatch. Written for
// Frame Rate's 120 fps (game/world_step.h): is the cool-down still one second
// a second of game time, and a hiding spot's extra (HiddenZoneTimeMultiplier,
// 3 by default) the same?
//
// AIPursuit::OnTask (sub_82117950; the decomp's AI/Common/AIPursuit.cpp,
// dbalatoni13/nfsmw) runs as a Sim task every 4th world step (rate 0.25,
// TASK_FRAME_VARIABLE), with dT the time those steps took. In it:
//   mTimeSinceAnyCopSawPerp (+0x168) += dT;
//   in a hiding spot and unseen: mHiddenZoneTime (+0x164) += dT * multiplier;
//   seen: mHiddenZoneTime = 0;
//   sum = the two; over 7 s unseen: mEvadeLevel (+0x13C) = sum / required,
//     after 2.5 s more the cool-down meter shows (+0x16C, status 2), and at 1
//     the pursuit is evaded (status 4);
//   seen again during the cool-down: mEvadeLevel *= 0.93 each call;
//   mCoolDownTimeRemaining (+0x140) = max(0, mCoolDownTimeRequired (+0x144) - sum).
// The HUD's cool-down bar (PursuitBoard) is 1 - remaining / required.
// The hook (PursuitCooldownLog, at 0x82118E18 after those sums) reads only.
#include <stdafx.h>
#include "world_step_rate.h"
#include <region/region.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace
{
    constexpr uint32_t kSimClock = 0x82A153B8;  // the world's clock, s (float)
    constexpr uint32_t kRequired = 0x144, kRemaining = 0x140, kEvadeLevel = 0x13C;
    constexpr uint32_t kHiddenTime = 0x164, kUnseenTime = 0x168, kMeterShown = 0x16C, kStatus = 0x258;
    constexpr double kReportEvery = 2.0;  // game time between cool-down lines, s

    bool Enabled()
    {
        static const bool on = [] {
            const char* v = std::getenv("NFSMW_PURSUIT_LOG");
            const bool on = v && *v && *v != '0';
            if (on)
                fprintf(stderr, "[pursuit] NFSMW_PURSUIT_LOG: the cool-down's progress in game time (DIAGNOSTIC)\n");
            return on;
        }();
        return on;
    }

    float F(uint32_t address)
    {
        const uint32_t bits = *static_cast<const be<uint32_t>*>(g_memory.Translate(address));
        float f;
        memcpy(&f, &bits, 4);
        return f;
    }

    const char* StatusName(uint32_t s)
    {
        switch (s)
        {
        case 0: return "chase";
        case 1: return "backup requested";
        case 2: return "cool down";
        case 3: return "busted";
        case 4: return "evaded";
        default: return "?";
        }
    }

    struct Pursuit
    {
        bool have = false;
        uint32_t status = 0;
        double clock = 0;                           // at the last line
        double lastUnseen = 0, lastHidden = 0;      // at the last call
        double addUnseen = 0, addHidden = 0;        // added since the last line
        double dTSum = 0;                           // since the last line
        uint32_t calls = 0;
        double coolStartClock = -1, coolDTSum = 0;  // since the cool-down began
        double coolHidden = 0;                      // hiding time added in it
    };
    std::unordered_map<uint32_t, Pursuit> s_pursuits;  // AI's thread only
}

void PursuitCooldownLog(PPCRegister& r31, PPCRegister& f25)
{
    if (!Enabled())
        return;
    const uint32_t p = r31.u32;
    const double dT = f25.f64;
    const double clock = F(region::Addr(kSimClock));
    const uint32_t status = *static_cast<const be<uint32_t>*>(g_memory.Translate(p + kStatus));
    const double unseen = F(p + kUnseenTime), hidden = F(p + kHiddenTime);
    const double required = F(p + kRequired), remaining = F(p + kRemaining), evade = F(p + kEvadeLevel);
    const bool meter = *static_cast<const uint8_t*>(g_memory.Translate(p + kMeterShown)) != 0;

    Pursuit& s = s_pursuits[p];
    if (!s.have || clock < s.clock || clock - s.clock > 30.0)
    {
        s = Pursuit{};
        s.have = true;
        s.status = status;
        s.clock = clock;
        s.lastUnseen = unseen;
        s.lastHidden = hidden;
        fprintf(stderr, "[pursuit] %08X at %.1f s of game time: %s; cool-down needs %.1f s (%d Hz steps)\n", p, clock,
            StatusName(status), required, game::world_step::Hz() > 0 ? int(std::lround(game::world_step::Hz())) : 60);
        return;
    }
    // Time added this call (a sum that went down was reset: seen again).
    const double addUnseen = unseen >= s.lastUnseen ? unseen - s.lastUnseen : unseen;
    const double addHidden = hidden >= s.lastHidden ? hidden - s.lastHidden : hidden;
    s.lastUnseen = unseen;
    s.lastHidden = hidden;
    s.addUnseen += addUnseen;
    s.addHidden += addHidden;
    s.dTSum += dT;
    s.calls++;
    if (s.coolStartClock >= 0)
    {
        s.coolDTSum += dT;
        s.coolHidden += addHidden;
    }

    const double span = clock - s.clock;
    const bool changed = status != s.status;
    if (!changed && !(status == 2 && span >= kReportEvery))
        return;

    // Progress over the span: unseen and hiding time added, per second of the
    // world's clock (1.00 driving unseen; 1 + the multiplier hiding).
    const double rate = span > 0 ? (s.addUnseen + s.addHidden) / span : 0.0;
    fprintf(stderr,
        "[pursuit] %.1f s: %s%s%s; cool-down %.1f of %.1f s (%.0f%%), %.1f s left, meter %s, evade level %.2f | last %.1f s of game time: "
        "unseen +%.2f s, hiding +%.2f s: x%.2f | %u updates (%.1f a second), their dT %.2f s\n",
        clock, changed ? StatusName(s.status) : "", changed ? " -> " : "", StatusName(status), required - remaining, required,
        required > 0 ? 100.0 * (required - remaining) / required : 0.0, remaining, meter ? "shown" : "hidden", evade, span,
        s.addUnseen, s.addHidden, rate, s.calls, span > 0 ? s.calls / span : 0.0, s.dTSum);
    if (changed && s.status == 2 && s.coolStartClock >= 0)
    {
        fprintf(stderr, "[pursuit] the cool-down lasted %.1f s of game time (its dT %.1f s), %.1f s of it added by hiding: %s\n",
            clock - s.coolStartClock, s.coolDTSum, s.coolHidden, StatusName(status));
        s.coolStartClock = -1;
    }
    if (changed && status == 2)
    {
        s.coolStartClock = clock;
        s.coolDTSum = 0;
        s.coolHidden = 0;
    }
    s.status = status;
    s.clock = clock;
    s.addUnseen = s.addHidden = 0;
    s.dTSum = 0;
    s.calls = 0;
}
