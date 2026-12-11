// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING). See traffic_diag.h.
#include <stdafx.h>
#include "traffic_diag.h"
#include "world_step_rate.h"
#include <region/region.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr uint32_t kSimClock = 0x82A153B8;   // the world's clock, s (float)
    constexpr uint32_t kCarMatrix = 816;         // render object: the body's matrix as drawn
    constexpr double kSample = 1.0 / 30.0;       // game time between samples
    constexpr double kWindowS = 10.0;            // real time between lines
    constexpr double kMinSeenS = 2.0;            // game time a car needs in a window
    constexpr double kJumpM = 60.0;              // a sample further than this: a reset, not driving

    struct Car
    {
        float pos[3]{}, rot[9]{};
        double t = 0, omega = 0;
        bool have = false, haveOmega = false;
        double dist = 0, time = 0, angle = 0, wobble = 0, wobbleTime = 0;
        std::chrono::steady_clock::time_point seen;
    };
    std::unordered_map<uint32_t, Car> s_cars;  // main loop thread
    std::chrono::steady_clock::time_point s_windowStart{};

    float LoadF(uint8_t* base, uint32_t a)
    {
        const uint32_t bits = PPC_LOAD_U32(a);
        float f;
        memcpy(&f, &bits, 4);
        return f;
    }

    // The rotation between two orientations, radians.
    double Angle(const float a[9], const float b[9])
    {
        double trace = 0;
        for (int i = 0; i < 9; i++)
            trace += double(a[i]) * double(b[i]);  // trace(A^T B): rows against rows
        return std::acos(std::clamp((trace - 1.0) / 2.0, -1.0, 1.0));
    }

    void Report(double windowS)
    {
        std::vector<double> speeds;
        double turning = 0, wobble = 0;
        int moving = 0, stopped = 0, fast = 0;
        for (auto& [object, c] : s_cars)
        {
            if (c.time >= kMinSeenS)
            {
                const double kmh = c.dist / c.time * 3.6;
                if (kmh < 3.0)
                    stopped++;
                else if (kmh > 140.0)
                    fast++;
                else
                {
                    moving++;
                    speeds.push_back(kmh);
                    turning += c.angle / c.time * 180.0 / M_PI;
                    if (c.wobbleTime > 0)
                        wobble += c.wobble / c.wobbleTime * 180.0 / M_PI;
                }
            }
            c.dist = c.time = c.angle = c.wobble = c.wobbleTime = 0;
        }
        if (speeds.empty() && !stopped && !fast)
            return;
        std::sort(speeds.begin(), speeds.end());
        const double median = speeds.empty() ? 0 : speeds[speeds.size() / 2];
        const double p90 = speeds.empty() ? 0 : speeds[std::min(speeds.size() - 1, speeds.size() * 9 / 10)];
        fprintf(stderr,
            "[traffic] %.1f s at %d Hz steps: %d cars drawn moving (3-140 km/h, %.0f s+ of game time each): median %.1f km/h, 90%% %.1f; "
            "turning %.2f deg/s, wobble %.1f deg/s2 (a car's mean; 30 Hz samples of game time); %d stopped, %d over 140\n",
            windowS, game::world_step::Hz() > 0 ? int(std::lround(game::world_step::Hz())) : 60, moving, kMinSeenS, median, p90,
            moving ? turning / moving : 0.0, moving ? wobble / moving : 0.0, stopped, fast);
    }
}

namespace game::traffic_diag
{
    bool Enabled()
    {
        static const bool on = [] {
            const char* v = std::getenv("NFSMW_TRAFFIC_LOG");
            const bool on = v && *v && *v != '0';
            if (on)
                fprintf(stderr, "[traffic] NFSMW_TRAFFIC_LOG: a [traffic] line every %.0f s on the cars drawn (DIAGNOSTIC)\n", kWindowS);
            return on;
        }();
        return on;
    }

    void Note(uint8_t* base, uint32_t object)
    {
        const auto now = std::chrono::steady_clock::now();
        if (s_windowStart == std::chrono::steady_clock::time_point{})
            s_windowStart = now;
        const double windowS = std::chrono::duration<double>(now - s_windowStart).count();
        if (windowS >= kWindowS)
        {
            Report(windowS);
            std::erase_if(s_cars, [&](const auto& kv) { return now - kv.second.seen > std::chrono::seconds(5); });
            s_windowStart = now;
        }

        const double t = LoadF(base, region::Addr(kSimClock));
        float m[16];
        for (int i = 0; i < 16; i++)
            m[i] = LoadF(base, object + kCarMatrix + i * 4);
        const float pos[3] = { m[12], m[13], m[14] };
        const float rot[9] = { m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10] };

        Car& c = s_cars[object];
        c.seen = now;
        const double dt = t - c.t;
        if (c.have && dt >= 0 && dt < kSample - 1e-3)
            return;  // not yet a sample's time on
        bool reset = !c.have || dt < 0 || dt > 1.0;
        double d = 0;
        if (!reset)
        {
            for (int i = 0; i < 3; i++)
                d += double(pos[i] - c.pos[i]) * double(pos[i] - c.pos[i]);
            d = std::sqrt(d);
            reset = d > kJumpM;
        }
        if (!reset)
        {
            const double angle = Angle(c.rot, rot);
            const double omega = angle / dt;
            c.dist += d;
            c.time += dt;
            c.angle += angle;
            if (c.haveOmega)
            {
                c.wobble += std::fabs(omega - c.omega);
                c.wobbleTime += dt;
            }
            c.omega = omega;
            c.haveOmega = true;
        }
        else
            c.haveOmega = false;
        memcpy(c.pos, pos, sizeof pos);
        memcpy(c.rot, rot, sizeof rot);
        c.t = t;
        c.have = true;
    }
}
