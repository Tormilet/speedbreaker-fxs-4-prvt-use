// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// Settings > Cheats (game/cheats.cpp): the decisions of its rows, kept apart
// from the game's memory so tests/cheats_rules_test.cpp can check them.
// Header only, no guest addresses (those stay in cheats.cpp, where
// runtime/region/hook_addresses.py finds them for the PAL tables).
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace cheats::rules
{
    // The most cash and bounty the game shows (six digits).
    constexpr uint32_t kMaxCash = 999999;
    constexpr uint32_t kMaxBounty = 999999;

    // The nitrous and Speedbreaker bars: a fraction, 1 when full.
    constexpr float kFullBar = 1.0f;

    // A bar of a class the scan found. Its object's first word is the
    // class's vtable, which a stray word elsewhere (a pointer to the vtable,
    // freed memory) can be too: the bar's word next to it must read as a
    // fraction as well, or the object isn't followed. NaN fails both sides.
    constexpr bool PlausibleBar(float bar)
    {
        return bar >= -0.01f && bar <= 1.01f;
    }

    // Each frame, a followed bar below full is filled.
    constexpr bool NeedsTopUp(float bar)
    {
        return PlausibleBar(bar) && bar < kFullBar;
    }

    // A guest pointer the cheats follow (the front end's database and the
    // player's settings in it): word-aligned, in the virtual or physical
    // heaps or the image; never null.
    constexpr bool PlausiblePointer(uint32_t p)
    {
        return p >= 0x10000000u && p < 0xC0000000u && (p & 3) == 0;
    }

    // Max Money, Max Bounty: raised to the maximum, never lowered (a value
    // above it, from another tool, stays).
    constexpr uint32_t Raised(uint32_t value, uint32_t max)
    {
        return value < max ? max : value;
    }

    // Infinite Money: spending gives the cash back. The keeper follows one
    // player's settings block; a new block (another profile) or a cash
    // reading taken while the row was off starts it over at what is there.
    struct CashKeeper
    {
        uint32_t settings = 0;  // guest address of the block followed (0: none)
        int64_t cash = -1;      // the most cash seen in it (-1: none yet)

        void Reset()
        {
            settings = 0;
            cash = -1;
        }

        // The cash to write back, or -1 to leave it: the cash lost since the
        // last frame comes back; a gain is kept.
        int64_t Step(uint32_t block, int32_t now)
        {
            if (block != settings || cash < 0)
            {
                settings = block;
                cash = now < 0 ? 0 : now;
                return -1;
            }
            if (now < cash)
                return cash;
            cash = now;
            return -1;
        }
    };

    // The scan: guest memory holds big-endian words. Calls found(guest
    // address) for each aligned word in [host, host + bytes) equal to one of
    // the `count` `targets` (1 to 4). `guest` is host's guest address,
    // `bytes` a multiple of 4. A block of 16 words is first checked without a
    // branch per word (the compiler vectorizes it); only a block holding a
    // target is gone through word by word.
    template<typename Found>
    void FindWords(const uint8_t* host, uint32_t guest, size_t bytes, const uint32_t* targets, size_t count,
                   Found&& found)
    {
        if (count == 0)
            return;
        uint32_t want[4];
        for (size_t i = 0; i < 4; i++)
        {
            const uint32_t t = targets[i < count ? i : 0];
            // As the host reads the guest's bytes in a native load.
            if constexpr (std::endian::native == std::endian::little)
                want[i] = (t >> 24) | ((t >> 8) & 0xFF00u) | ((t << 8) & 0xFF0000u) | (t << 24);
            else
                want[i] = t;
        }
        constexpr size_t kBlock = 16;
        const size_t words = bytes / 4;
        size_t w = 0;
        auto check = [&](size_t from, size_t to) {
            for (size_t j = from; j < to; j++)
            {
                uint32_t word;
                std::memcpy(&word, host + j * 4, 4);
                if (word == want[0] || word == want[1] || word == want[2] || word == want[3])
                    found(guest + uint32_t(j * 4));
            }
        };
        for (; w + kBlock <= words; w += kBlock)
        {
            uint32_t block[kBlock];
            std::memcpy(block, host + w * 4, sizeof(block));
            uint32_t hit = 0;
            for (size_t j = 0; j < kBlock; j++)
                hit |= uint32_t(block[j] == want[0]) | uint32_t(block[j] == want[1]) |
                       uint32_t(block[j] == want[2]) | uint32_t(block[j] == want[3]);
            if (hit)
                check(w, w + kBlock);
        }
        check(w, words);
    }
}
