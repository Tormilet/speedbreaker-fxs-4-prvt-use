// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING). See frame_time.h.
//
// NFSMW times itself with mftb. The main loop (sub_823B0008) measures each
// frame and hands it, in milliseconds as 16.16 fixed point, to the frame
// (sub_823AFE20). That quantises it to 1/3600 s (sub_823C6500; the frame's
// time for its real-time users, [0x82A39660]), advances RealTimeFrames and a
// 4000 Hz tick counter at 0x82A399AC (AdvanceRealTime, 0x823C66C8), and runs
// the world simulation in fixed 1/60 s steps from an accumulator over those
// ticks (sub_823A2348: floor(elapsed / step) steps, the remainder kept; the
// step is stored once, at boot, and tasks copy it). There is no interpolation:
// a frame's world state is its steps'.
//
// So a frame that isn't 1/60 s long shows it. With the vblank locked to the
// player's 59.9726 Hz monitor, a frame lasts 16.674 ms and every 36.6 s one
// runs two steps: the car jumps, where the presenter used to drop a frame.
// And at any rate a frame's measured length jitters (the main thread's
// wake-up, the 250 us ticks), so while the accumulator's remainder sits near
// a step boundary, frames alternate between no step and two.
//
// Each guest vblank is made one step instead (NFSMW_GAME_TIME=0 turns this
// off). A frame is given whole vblanks of 1/60 s, as the console's 60 Hz
// vblank would have given it; the stepper's elapsed time, then k steps give
// or take a tick, is rounded to k. The main loop runs ahead of the display:
// the game's render thread swaps (VdSwap) during the loop's next frame, and
// the command processor lets each swap go at a vblank about two frames after
// that, so the loop's frames drift against the vblanks (counted from one
// frame's start to the next) while the display shows one frame a vblank from
// the queue: a frame the loop is slow with counts 2 or 3, the next ones none.
// Each is given one vblank while game time stays within a few vblanks of the
// vblanks that fired (game/whole_vblanks.h; given their counts, the world
// ran 2-3 steps in one displayed frame and none in the next: GitHub issue
// #9). Further behind, the queue ran dry and the display waited, and the
// frame gets the rest; a frame slower than the vblank (GPU-bound) gets its
// count, its length rounded either way. Game time adds up to the vblanks
// that fired, to within those few. It runs at the display's rate over 60
// (over 120, 180 or 240 on such a display, whose refreshes a vblank is 2-4
// of: video/vblank_lock.h): 0.044% slow on a 59.97 Hz monitor, at most 2.5%
// (the lock's range). Frames
// of more than 6 vblanks (a hitch, loading) keep their measured time; below
// 20 fps, where they are the frame rate's own, only those over half a second
// do, the rest get 6 (the stepper's own cap) and later frames give back what
// that leaves owed, so game time keeps up down to 10 fps. At Frame Rate 30
// (video::GuestVblankDivider) a guest vblank comes every other refresh and is
// given 2/60 s: two steps a frame, the game at its speed.
#include <stdafx.h>
#include "frame_time.h"
#include "whole_vblanks.h"
#include "world_step.h"
#include "world_step_rate.h"

#include <kernel/function.h>

#include <chrono>
#include <cstdlib>
#include <video/presenter.h>
#include <video/vblank_lock.h>

namespace
{
    const bool s_enabled = [] {
        const char* v = std::getenv("NFSMW_GAME_TIME");
        bool on = !v || v[0] != '0';
        if (!on)
            fprintf(stderr, "[game] game time as measured (NFSMW_GAME_TIME=0)\n");
        return on;
    }();
    std::atomic<uint64_t> s_frames{ 0 }, s_snapped{ 0 }, s_noStep{ 0 }, s_multiStep{ 0 };
    // Game time handed to the frames so far (game::FrameClockMs), ms in 16.16.
    std::atomic<uint64_t> s_clock{ 0 };
    // The last frame's share of it (game::CurrentFrameMs), ms in 16.16.
    std::atomic<uint32_t> s_frameTime{ 0 };
    // NFSMW_GAME_TIME_LOG=<file>: one line per frame, written when the next
    // one starts: its measured ms, guest vblanks, whether it was given whole
    // vblanks, the world steps it ran (-1: no world), how long after the last
    // vblank it started (us), and the guest vblanks it was given (0: its
    // measured time).
    FILE* const s_log = [] {
        const char* path = std::getenv("NFSMW_GAME_TIME_LOG");
        FILE* f = path ? fopen(path, "w") : nullptr;
        if (f)
            fprintf(f, "measured_ms,vblanks,snapped,steps,after_vblank_us,given\n");
        return f;
    }();
    struct LogLine
    {
        double measuredMs = 0, afterVblankUs = 0;
        uint64_t vblanks = 0, given = 0;
        int steps = -1;
        bool snapped = false, pending = false;
    } s_line;  // main thread only
    game::WholeVblanks s_whole;  // main thread only

    // Simulation Rate (world_step.h, world_step_rate.h): the world's step,
    // 1/hz s; 0 keeps the console's 1/60. Read on the game's threads, after
    // the main thread decided it at launch. With the setting on (or
    // NFSMW_WORLD_STEP_HZ set at all, 60 too) a [worldstep] line every 10 s
    // of game time.
    double StepHz()
    {
        static const double hz = game::world_step::Hz();
        return hz;
    }
    bool StepLog()
    {
        static const bool on = game::world_step::Active() || game::world_step::Diagnostic();
        return on;
    }
    game::world_step::Window s_stepWindow;  // main thread only
    game::world_step::SlowMotion s_slowMotion;  // main thread only
    double s_stepLength = 0;  // the stepper's step, as built (WorldStepLength)
    double s_stepWindowStartMs = -1;
    // The steps a frame may run: the runner's cap.
    uint32_t StepCap()
    {
        return StepHz() > 0 ? game::world_step::StepCap(StepHz()) : 6;
    }
    // The front end's and the memory card screens' ticks (FrontEndTicks,
    // MemcardTicks): the part of a tick each frame cut off, carried.
    double s_frontEndCarry = 0, s_memcardCarry = 0;

    // Whole vblanks are game time only at the lock's rates: NFSMW_VBLANK_HZ
    // far from 60 keeps game time as measured, in the stepper too.
    bool NearSixty(double vblankMs)
    {
        return vblankMs >= 1000.0 / video::RefreshFit::kMaxHz && vblankMs <= 1000.0 / video::RefreshFit::kMinHz;
    }

    // The game time a guest vblank stands for, ms (0: frames keep their
    // measured time): 1/60 s near 60 Hz, as on the console; with the world
    // step at 1/hz s (NFSMW_WORLD_STEP_HZ) and the guest vblank at about that
    // rate too (NFSMW_VBLANK_HZ=<hz>: 120 fps, path B's stage 2), one step.
    double NominalVblankMs(double vblankMs)
    {
        if (StepHz() > 60)
        {
            const double stepMs = 1000.0 / StepHz();
            if (std::abs(vblankMs - stepMs) <= stepMs * 0.025)  // the lock's 2.5%, as near 60
                return stepMs;
        }
        return NearSixty(vblankMs) ? 1000.0 / 60.0 : 0.0;
    }
}

namespace game
{
    FrameTimeStats GetFrameTimeStats()
    {
        return { s_frames.load(std::memory_order_relaxed), s_noStep.load(std::memory_order_relaxed),
            s_multiStep.load(std::memory_order_relaxed), s_snapped.load(std::memory_order_relaxed) };
    }

    double FrameClockMs()
    {
        return double(s_clock.load(std::memory_order_relaxed)) / 65536.0;
    }

    double CurrentFrameMs()
    {
        return double(s_frameTime.load(std::memory_order_relaxed)) / 65536.0;
    }

    void WorldStepTaken(double dt)
    {
        if (!StepLog())
            return;
        s_stepWindow.Add(dt);
        // Each stretch of slow motion, timed in game time (world_step.h).
        game::world_step::SlowMotion::Summary done;
        if (s_stepLength > 0 && s_slowMotion.Feed(dt / s_stepLength, s_stepLength, done) && done.seconds >= 0.1)
            fprintf(stderr,
                "[worldstep] slow motion: %.3f s of game time (%llu steps), scale down to %.3f in %.3f s, back up in "
                "%.3f s, %.3f s of sim time\n",
                done.seconds, (unsigned long long)done.steps, done.minScale, done.rampIn, done.rampOut, done.simSeconds);
    }
}

namespace
{
    // The [worldstep] line, at a frame's start: the last 10 s of game time.
    void LogWorldSteps()
    {
        if (!StepLog())
            return;
        const double now = game::FrameClockMs();
        if (s_stepWindowStartMs < 0)
            s_stepWindowStartMs = now;
        const double seconds = (now - s_stepWindowStartMs) / 1000.0;
        if (seconds < 10.0)
            return;
        const auto& w = s_stepWindow;
        if (w.steps)
            fprintf(stderr, "[worldstep] %.1f s: %llu steps (%.1f/s), sim time x%.4f, step %.6f-%.6f s\n", seconds,
                (unsigned long long)w.steps, w.StepsPerSecond(seconds), w.Speed(seconds), w.minDt, w.maxDt);
        else
            fprintf(stderr, "[worldstep] %.1f s: no world steps\n", seconds);
        s_stepWindow = {};
        s_stepWindowStartMs = now;
    }
}

// GameFrameTime, before `bl 0x823AFE20` at 0x823B0148 in the main loop: r3 is
// the frame's measured time, milliseconds in 16.16 fixed point.
void GameFrameTime(PPCRegister& r3)
{
    // Whatever the frame is given below (or its measured time), on every path.
    struct AddToClock
    {
        PPCRegister& r3;
        ~AddToClock()
        {
            const uint32_t ms = uint32_t(std::max(int32_t(r3.u32), 0));
            s_clock.fetch_add(ms, std::memory_order_relaxed);
            s_frameTime.store(ms, std::memory_order_relaxed);
        }
    } addToClock{ r3 };
    LogWorldSteps();
    static uint64_t last = 0;
    uint64_t now = video::GuestVblanks(), vblanks = now - last;
    last = now;
    s_frames.fetch_add(1, std::memory_order_relaxed);
    double measuredMs = double(int32_t(r3.u32)) / 65536.0;
    if (s_log)
    {
        if (s_line.pending)
            fprintf(s_log, "%.3f,%llu,%d,%d,%.0f,%llu\n", s_line.measuredMs, (unsigned long long)s_line.vblanks, s_line.snapped,
                s_line.steps, s_line.afterVblankUs, (unsigned long long)s_line.given);
        int64_t since = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count() -
            video::LastGuestVblank();
        s_line = { measuredMs, double(since) / 1e3, vblanks, 0, -1, false, true };
    }
    if (!s_enabled)
        return;
    double refreshMs = video::GuestVblank().PeriodNs() / 1e6;
    const double nominalMs = NominalVblankMs(refreshMs);
    if (nominalMs <= 0)
    {
        s_whole.Reset();
        return;
    }
    // At Frame Rate 30 a guest vblank is two refreshes, and two 1/60 s steps.
    int divider = video::GuestVblankDivider();
    uint64_t given = s_whole.Give(measuredMs, vblanks, refreshMs * divider);
    if (!given)
        return;
    r3.u64 = uint32_t(std::llround(double(given * divider) * nominalMs * 65536.0));
    s_snapped.fetch_add(1, std::memory_order_relaxed);
    s_line.snapped = true;
    s_line.given = given;
}

// WorldStepTime, before `fadds f0,f10,f9` at 0x823A23E8 in the stepper: f10 is
// the elapsed time in steps (f9 the remainder it joins).
void WorldStepTime(PPCRegister& f10)
{
    if (!s_enabled || NominalVblankMs(video::GuestVblank().PeriodNs() / 1e6) <= 0)
        return;
    double k = std::round(f10.f64);
    if (k >= 1 && k <= StepCap() && std::abs(f10.f64 - k) <= 0.05)
        f10.f64 = k;
}

// WorldSteps, at `mr r4,r30` (0x823A2424) in the stepper: r30 is the number of
// steps this frame runs, before the step runner's cap.
void WorldSteps(PPCRegister& r30)
{
    s_line.steps = int(r30.u32);
    if (r30.u32 == 0)
        s_noStep.fetch_add(1, std::memory_order_relaxed);
    else if (r30.u32 >= 2)
        s_multiStep.fetch_add(1, std::memory_order_relaxed);
}

// WorldStepLength, before `stfs f13,0x20(r31)` at 0x823A1A98 in the stepper's
// constructor (sub_823A1A40, from Sim::Init at boot): f13 is the step, 1/60 s.
// Simulation Rate (world_step.h) sets it; the world copies it later.
void WorldStepLength(PPCRegister& f13)
{
    if (StepHz() > 0)
        f13.f64 = double(float(1.0 / StepHz()));
    s_stepLength = double(float(f13.f64));
    if (StepLog())
        fprintf(stderr, "[worldstep] stepper built: step %.6f s\n", f13.f64);
}

// WorldStepCap, after `li r11,6` at 0x823A20FC in the step runner
// (sub_823A20C0): r11 is the most steps a frame runs, 0.1 s of 1/60 s steps.
// Scaled to the step (with the debug flag at [0x82A2CB61] the runner takes 1
// and skips this).
void WorldStepCap(PPCRegister& r11)
{
    if (StepHz() > 0)
        r11.u64 = StepCap();
}

// RealTimeFramesAtLeastOne, before `li r8,1` at 0x823C6724 in AdvanceRealTime
// (0x823C66C8): a frame that adds no whole 1/60 s to the real-time frame
// counter [0x828FD86C] (animated textures, shader time, the streamer) adds 1
// anyway, so above 60 fps it runs fast (2x at 120). With the world step
// shorter than 1/60 s (Simulation Rate over 60) it adds 0, the time kept for
// the next frame (true: past the li); as FusionFix on the PC.
bool RealTimeFramesAtLeastOne()
{
    return StepHz() > 60;
}

// The frames AdvanceRealTime counts, as the console's RealTimeFrames would
// (at least 1 a frame): RealTimeFramesShadow, before `add r10,r10,r8` at
// 0x823C673C, r8 the frames it adds (0 at a frame under 1/60 s with
// Simulation Rate over 60, see above).
namespace
{
    std::atomic<uint32_t> s_shadowFrames{ 0 };
}

void RealTimeFramesShadow(PPCRegister& r8)
{
    s_shadowFrames.fetch_add(std::max<uint32_t>(r8.u32, 1), std::memory_order_relaxed);
}

// The particles' per-frame gate: the dynamic vertex buffer manager at
// 0x82909730 fills the emitters' particles once a RealTimeFrames value (+0x58
// keeps the value filled for: sub_8243B0B0 from the emitter render
// sub_8222ADC0, which then draws them, and the ends sub_8243B100,
// sub_82447450 and the render's own at 0x8222B0A4). With Simulation Rate over
// 60, RealTimeFrames counts real 1/60 s, so every other frame at 120 found its
// value filled already and drew no particles: smoke, dust and sparks flickered
// (2026-12-09, test6: the main menu's and the start's tyre smoke). The gate
// keys on the frames counted as at 60 instead: each frame fills its own.
// ParticleGateFrame{R9,R10}, after each of the four `lwz rN,-0x2794(...)` of
// RealTimeFrames there (0x8243B0C8 r9; 0x8243B110, 0x82447460, 0x8222B0B4 r10).
void ParticleGateFrameR9(PPCRegister& r9)
{
    if (StepHz() > 60)
        r9.u64 = s_shadowFrames.load(std::memory_order_relaxed);
}

void ParticleGateFrameR10(PPCRegister& r10)
{
    if (StepHz() > 60)
        r10.u64 = s_shadowFrames.load(std::memory_order_relaxed);
}

// The sky dome's turn (the overcast and reflected cloud layers; sub_824465B0,
// the Xbox 360's StuffSkyLayer): each call turns a 16-bit angle at 0x82C5E714
// by the frame's time (0x82A2CD28) times 300, cut to a whole unit
// (`fctidz`): 5 units a 1/60 s frame, 300 a second. At 1/120 s it was 2.5,
// cut to 2: the clouds turned 240 a second, a fifth slower (2026-12-10: the
// player saw the clouds slower at 120). SkyTurnStep, before `subf r4,r7,r10`
// at 0x82446758 (r7 the units, as -n in 16 bits; f9 the frame's time): with
// Simulation Rate over 60, the console's 5 a 1/60 s, the fraction carried to
// the next call. The decomp's SkyRender.cpp (dbalatoni13/nfsmw, GameCube):
// `matAng += (unsigned short)(time * MoveCloudsStep)`, MoveCloudsStep 300.
namespace
{
    constexpr double kSkyUnitsPerConsoleFrame = 5.0;  // trunc(300 / 60)
    double s_skyCarry = 0.0;                          // the render thread's
}

namespace
{
    // NFSMW_SKY_LOG=1 (DIAGNOSTIC): how far the dome turns a second, at 60
    // and at 120, every 10 s.
    void NoteSkyTurn(uint32_t units, double frameTime)
    {
        static const bool on = [] {
            const char* v = std::getenv("NFSMW_SKY_LOG");
            return v && *v && *v != '0';
        }();
        if (!on)
            return;
        static uint64_t calls = 0, total = 0;
        static double time = 0;
        static auto start = std::chrono::steady_clock::now();
        calls++;
        total += units;
        time += frameTime;
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (secs >= 10.0)
        {
            fprintf(stderr,
                "[sky] %.1f s: the dome turned %llu units in %llu calls (%.1f units a second of real time, %.2f a call; the console: 300 a second a layer)\n",
                secs, (unsigned long long)total, (unsigned long long)calls, total / secs, calls ? double(total) / calls : 0.0);
            calls = total = 0;
            time = 0;
            start = std::chrono::steady_clock::now();
        }
    }
}

void SkyTurnStep(PPCRegister& r7, PPCRegister& f9)
{
    if (StepHz() > 60 && f9.f64 > 0.0 && f9.f64 <= 0.25)
    {
        const double units = game::world_step::CarryTicks(kSkyUnitsPerConsoleFrame * f9.f64 * 60.0, s_skyCarry);
        r7.u64 = uint16_t(-int32_t(units));
    }
    NoteSkyTurn(uint16_t(-int32_t(r7.u32)), f9.f64);
}

// FrontEndTicks, before `fctiwz f13,f0` at 0x82284B50 (sub_82284AE0, from the
// front end's service sub_82285F60 each frame): f0 is the frame's time
// ([0x82A39660], s) times 1200, the front end's (menus, HUD animations) ticks,
// cut to whole ones. At 120 Hz that's 10 exactly; at 144 it would be 8 of
// 8.33, 4% slow. With Simulation Rate on, the cut part is carried to the next
// frame (world_step.h's CarryTicks; FusionFix's FrontEndTime on the PC).
void FrontEndTicks(PPCRegister& f0)
{
    if (StepHz() > 0)
        f0.f64 = game::world_step::CarryTicks(f0.f64, s_frontEndCarry);
}

// MemcardTicks, before `fctiwz f13,f0` at 0x82285F98 in the same service: f0
// is the frame's time times 1000, the memory card screens' ticks. 16 of 16.67
// at 60 (as on the console: left so), 8 of 8.33 at 120; carried with
// Simulation Rate on.
void MemcardTicks(PPCRegister& f0)
{
    if (StepHz() > 0)
        f0.f64 = game::world_step::CarryTicks(f0.f64, s_memcardCarry);
}
