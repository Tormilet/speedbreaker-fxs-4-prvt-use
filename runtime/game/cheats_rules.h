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

    // The career a save belongs to: its case file name ("MW-1234-NAMEXXX",
    // random, made when the career starts, saved and loaded with it), hashed.
    // Loading a save writes it over the same player settings block, so the
    // block alone doesn't tell one career from another.
    constexpr size_t kCareerIdBytes = 16;

    constexpr uint32_t CareerId(const uint8_t* name)
    {
        uint32_t h = 2166136261u;  // FNV-1a
        for (size_t i = 0; i < kCareerIdBytes && name[i]; i++)
            h = (h ^ name[i]) * 16777619u;
        return h;
    }

    // Adds a word to a SaveId (FNV-1a over its four bytes).
    constexpr uint32_t Mix(uint32_t h, uint32_t word)
    {
        for (int i = 0; i < 4; i++)
            h = (h ^ ((word >> (8 * i)) & 0xFF)) * 16777619u;
        return h;
    }

    // Infinite Money: spending gives the cash back, and nothing else. A
    // purchase changes the cash alone; loading a save changes the career's
    // progress with it (its case file name, bounty, Blacklist place, special
    // flags: cheats.cpp hashes them into `save`). When `save` changes, the
    // cash there is taken as it is, so a loaded save, older ones of the same
    // career included, keeps exactly its own cash. Another block, or a reading
    // taken while the row was off, starts over the same way.
    struct CashKeeper
    {
        uint32_t settings = 0;  // guest address of the block followed (0: none)
        uint32_t save = 0;      // the progress hash of the save followed
        int64_t cash = -1;      // the most cash seen in it (-1: none yet)

        void Reset()
        {
            settings = 0;
            save = 0;
            cash = -1;
        }

        // The cash to write back, or -1 to leave it: the cash lost since the
        // last frame comes back; a gain is kept.
        int64_t Step(uint32_t block, uint32_t saveId, int32_t now)
        {
            if (block != settings || saveId != save || cash < 0)
            {
                settings = block;
                save = saveId;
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

    // Infinite Nitrous fills the player's bar only. The game's own nitrous
    // code (0x82424B8C) asks whose car it is the same way: the bar's object
    // (the scan finds it at R + 0x58) has its owner at R + 0x48, and the
    // owner's virtual at +0x58 is GetDriverClass: 0 the player, 1 traffic,
    // 2 a cop, 3 a racer, 6 a remote car.
    constexpr uint32_t kOwnerFromBarObject = 0x48 - 0x58;  // object + this = &owner
    constexpr uint32_t kDriverClassSlot = 0x58;
    constexpr int kDriverPlayer = 0;

    // Whether the car has nitrous fitted, as the game's IEngine::HasNOS asks it
    // (0x824225A8, shared by both classes): the nos attributes' layout at bar
    // object + 0xD0, their NOS_CAPACITY (+0x10) and TORQUE_BOOST (+0x4) both
    // above 0. Without it the game spends none and gives no boost, so a full
    // bar would only be shown, never used: the bar is left alone.
    constexpr uint32_t kNosInfoFromBarObject = 0xD0;
    constexpr uint32_t kNosCapacity = 0x10;
    constexpr uint32_t kNosTorqueBoost = 0x4;

    constexpr bool NitrousFitted(float capacity, float torqueBoost)
    {
        return capacity > 0.0f && torqueBoost > 0.0f;  // NaN: not fitted
    }

    // The getter's code, followed as far as a getter goes: `addi r3,r3,d`
    // (a this adjustment), `b` (to the body), then `lwz/lhz/lbz r3,d(r3)` or
    // `li r3,N` before `blr`. `load(address, word)` reads a guest word (false:
    // not readable). -1 when it isn't such a getter, or can't be read.
    template<typename Load>
    int DriverClass(uint32_t owner, Load&& load)
    {
        auto inImage = [](uint32_t a) { return a >= 0x82000000u && a < 0x84000000u && (a & 3) == 0; };
        uint32_t vtable = 0, fn = 0;
        if (!PlausiblePointer(owner) || !load(owner, vtable) || !inImage(vtable))
            return -1;
        if (!load(vtable + kDriverClassSlot, fn) || !inImage(fn))
            return -1;
        uint32_t self = owner, pc = fn;
        for (int step = 0; step < 8; step++)
        {
            uint32_t ins = 0, next = 0;
            if (!load(pc, ins))
                return -1;
            const uint32_t op = ins & 0xFFFF0000u;
            const int32_t d = int16_t(ins & 0xFFFF);
            if (op == 0x38630000u)  // addi r3,r3,d
            {
                self = uint32_t(self + d);
                pc += 4;
                continue;
            }
            if ((ins & 0xFC000003u) == 0x48000000u)  // b
            {
                int32_t disp = int32_t(ins & 0x03FFFFFCu);
                if (disp & 0x02000000)
                    disp -= 0x04000000;
                pc = uint32_t(pc + disp);
                continue;
            }
            if (!load(pc + 4, next) || next != 0x4E800020u)  // then blr
                return -1;
            if (op == 0x38600000u)  // li r3,N
                return d;
            const uint32_t at = uint32_t(self + d);
            uint32_t word = 0;
            if (op == 0x80630000u)  // lwz
                return (at & 3) == 0 && load(at, word) ? int(word) : -1;
            if (op == 0xA0630000u)  // lhz
                return (at & 1) == 0 && load(at & ~3u, word) ? int((word >> ((at & 2) ? 0 : 16)) & 0xFFFF) : -1;
            if (op == 0x88630000u)  // lbz
                return load(at & ~3u, word) ? int((word >> (8 * (3 - (at & 3)))) & 0xFF) : -1;
            return -1;
        }
        return -1;
    }
}
