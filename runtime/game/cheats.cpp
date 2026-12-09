// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING). See cheats.h.
//
// Settings > Cheats: no hook of its own. Each game frame, before the frame
// runs (GameFrameTime), the rows that are on write the values they keep; the
// game reads them as if it had written them itself. Rows off: Tick returns
// after reading the settings.
//
// Money and bounty are in the player's settings block of the front end's
// database (FEDatabase, pointer at 0x82A2C684; its +0x10, as game/fixes.cpp
// and game/controller_remap.cpp read it): cash at +0xBC, the bounty's stored
// total at +0x90BC.
//
// The nitrous and Speedbreaker bars are fields of objects on the game's
// physical heap, with no global pointing at them that's known yet. They are
// found by their class: the first word of each is its vtable (nitrous:
// 0x8208DF10, and 0x8208E020 in drag races; Speedbreaker: 0x820928F0 and
// 0x82092A14), the bar a float from 0 to 1 at +0xA4 (nitrous) or +0x84
// (Speedbreaker). A scan goes through the physical heap's committed pages a
// little each frame (ScanBudget, paced by the frame's length, so the same at
// any frame rate; a block of 16 words is one vectorized compare) and keeps
// what it finds; each frame, a kept object still of its
// class with its bar still a fraction gets the bar filled, any other is
// dropped. The game reuses the objects from race to race, so after the first
// race they are found at once.
//
// Every racer's nitrous, the cops' too, is of the same class: Infinite
// Nitrous fills only the bar whose car the player drives. It asks the car as
// the game's own nitrous code does (cheats_rules.h, DriverClass): the owner
// at R + 0x48, its GetDriverClass virtual, whose small getter is read and
// followed in the game's code rather than called. Asked again whenever the
// owner changes (the game hands an object to another car between races); a
// car it can't tell is left alone.
//
// Found on the USA release (default.xex TU1). The vtables are .rdata: a PAL
// release's are the PAL tables' (region::Addr), once survey/region_map.py
// has mapped them.
#include <stdafx.h>
#include <game/cheats.h>
#include <game/cheats_rules.h>
#include <region/region.h>

#include <kernel/memory.h>
#include <kernel/vmem.h>
#include <user/settings.h>

namespace
{
    namespace rules = cheats::rules;
    using settings::Id;

    // Infinite Money, Max Money, Max Bounty.
    constexpr uint32_t kFeDatabase = 0x82A2C684;  // its +0x10: player 0 settings
    constexpr uint32_t kPlayerSettings = 0x10;
    constexpr uint32_t kCash = 0xBC;
    // The career's case file name (CareerSettings at +0xB0, its +0x26C; the
    // game makes it in sub_822C2718 when a career starts).
    constexpr uint32_t kCaseFileName = 0xB0 + 0x26C;
    constexpr uint32_t kSpecialFlags = 0xB0 + 0x4;  // CareerSettings::SpecialFlags
    constexpr uint32_t kCurrentBin = 0xB0 + 0x8;    // the Blacklist place (a byte)
    constexpr uint32_t kBounty = 0x41C + 0x8CA0;  // the bounty block's stored total

    // Infinite Nitrous, Infinite Speedbreaker: the classes and their bars.
    constexpr uint32_t kNitrousVtable = 0x8208DF10;
    constexpr uint32_t kDragNitrousVtable = 0x8208E020;
    constexpr uint32_t kNitrousBar = 0xA4;
    constexpr uint32_t kSpeedbreakerVtable = 0x820928F0;
    constexpr uint32_t kSpeedbreakerVtable2 = 0x82092A14;
    constexpr uint32_t kSpeedbreakerBar = 0x84;
    // The game's own debug switch Tweak_InfiniteRaceBreaker (a byte; named in
    // the decompilation, LocalPlayer::DoGameBreaker): while it is set the
    // charge isn't spent (checked at 0x8246C228, before the store at
    // 0x8246C240). Infinite Speedbreaker sets it, so not even a frame's
    // worth is spent; the scan fills the bar besides.
    constexpr uint32_t kInfiniteRaceBreaker = 0x82A2D1C6;

    // Physical heap scanned while a bar's row is on: 2 MB a 60 fps frame
    // (120 MB a second), in proportion at other frame rates, so a frame at
    // 120 fps scans 1 MB. A sweep of a few hundred megabytes takes a few
    // seconds; about 0.1 ms a 60 fps frame.
    constexpr uint32_t kScanBytes = 2u << 20;  // a 60 fps frame's share
    constexpr uint32_t kScanBytesMin = 256u << 10;
    constexpr uint32_t kScanBytesMax = 4u << 20;

    uint32_t ScanBudget(double frameMs)
    {
        if (!(frameMs > 0.0))  // NaN, 0 or negative: a 60 fps frame's share
            return kScanBytes;
        const double bytes = double(kScanBytes) * frameMs / (1000.0 / 60.0);
        return uint32_t(std::clamp(bytes, double(kScanBytesMin), double(kScanBytesMax))) & ~3u;
    }
    // Objects followed per bar: a race's cars, and a few to spare.
    constexpr size_t kMaxObjects = 32;

    struct Bar
    {
        const char* name;
        Id id;
        uint32_t vtables[2];  // USA addresses
        uint32_t field;       // the bar's offset in the object
        bool playerOnly = false;  // only the bar of the player's car
        bool on = false;
        uint32_t live[2]{};   // the running release's vtables (region::Addr)
        struct Followed
        {
            uint32_t object;
            uint32_t owner = 0;  // the owner the driver was read for
            int driver = -1;     // its driver class (-1: unknown)
        };
        std::vector<Followed> objects{};
        size_t reported = 0;  // the count last logged
        size_t reportedMine = 0;

        bool IsClass(uint32_t vtable) const { return vtable == live[0] || vtable == live[1]; }
    };

    Bar s_bars[] = {
        { .name = "Infinite Nitrous", .id = Id::CheatNitrous,
          .vtables = { kNitrousVtable, kDragNitrousVtable }, .field = kNitrousBar, .playerOnly = true },
        { .name = "Infinite Speedbreaker", .id = Id::CheatSpeedbreaker,
          .vtables = { kSpeedbreakerVtable, kSpeedbreakerVtable2 }, .field = kSpeedbreakerBar },
    };

    // Where the scan is: the next guest address, and the end of the run of
    // pages it is in (whether they are committed).
    uint32_t s_cursor = 0;
    uint32_t s_runEnd = 0;
    bool s_runCommitted = false;

    rules::CashKeeper s_cash;
    bool s_raceBreakerSet = false;  // Tweak_InfiniteRaceBreaker was set by us

    // Sets the game's switch while the row is on, clears it once when it goes off
    // (it is the game's, off unless we set it).
    void KeepRaceBreakerSwitch(uint8_t* base, bool on)
    {
        if (!on && !s_raceBreakerSet)
            return;
        base[region::Addr(kInfiniteRaceBreaker)] = on ? 1 : 0;
        s_raceBreakerSet = on;
    }

    uint32_t LoadU32(uint8_t* base, uint32_t at)
    {
        return PPC_LOAD_U32(at);
    }

    void StoreU32(uint8_t* base, uint32_t at, uint32_t value)
    {
        PPC_STORE_U32(at, value);
    }

    float LoadBar(uint8_t* base, uint32_t at)
    {
        return std::bit_cast<float>(LoadU32(base, at));
    }

    // The player's settings block, or 0 while there is none (boot).
    uint32_t PlayerSettings(uint8_t* base)
    {
        const uint32_t db = LoadU32(base, region::Addr(kFeDatabase));
        if (!rules::PlausiblePointer(db))
            return 0;
        const uint32_t player = LoadU32(base, db + kPlayerSettings);
        return rules::PlausiblePointer(player) ? player : 0;
    }

    void KeepMoney(uint8_t* base, bool infinite, bool maxCash, bool maxBounty)
    {
        const uint32_t player = PlayerSettings(base);
        if (!player)
            return;
        if (maxCash)
        {
            const uint32_t cash = LoadU32(base, player + kCash);
            if (rules::Raised(cash, rules::kMaxCash) != cash)
                StoreU32(base, player + kCash, rules::kMaxCash);
        }
        if (maxBounty)
        {
            const uint32_t bounty = LoadU32(base, player + kBounty);
            if (rules::Raised(bounty, rules::kMaxBounty) != bounty)
                StoreU32(base, player + kBounty, rules::kMaxBounty);
        }
        if (infinite)
        {
            // What a loaded save changes besides the cash (rules::CashKeeper).
            uint8_t name[rules::kCareerIdBytes];
            std::memcpy(name, base + player + kCaseFileName, sizeof(name));
            uint32_t save = rules::CareerId(name);
            save = rules::Mix(save, LoadU32(base, player + kBounty));
            save = rules::Mix(save, LoadU32(base, player + kSpecialFlags));
            save = rules::Mix(save, LoadU32(base, player + kCurrentBin) >> 24);  // a byte
            const int64_t back = s_cash.Step(player, save, int32_t(LoadU32(base, player + kCash)));
            if (back >= 0)
                StoreU32(base, player + kCash, uint32_t(back));
        }
    }

    bool NitrousFitted(uint8_t* base, uint32_t object)
    {
        const uint32_t info = LoadU32(base, object + rules::kNosInfoFromBarObject);
        if (!rules::PlausiblePointer(info))
            return false;
        return rules::NitrousFitted(LoadBar(base, info + rules::kNosCapacity), LoadBar(base, info + rules::kNosTorqueBoost));
    }

    // Fills the bars of the objects followed; drops those no longer of
    // their class or whose bar isn't a fraction any more (freed, reused).
    bool LoadWord(uint8_t* base, uint32_t at, uint32_t& word)
    {
        // Guest addresses only: the image and the heaps (the host maps all of them).
        if (at < 0x10000000u || at >= 0xC0000000u)
            return false;
        word = LoadU32(base, at);
        return true;
    }

    // Whether the bar's car is the player's; the driver is read again when
    // the object's owner changed.
    bool IsPlayers(uint8_t* base, Bar::Followed& f)
    {
        const uint32_t owner = LoadU32(base, f.object + rules::kOwnerFromBarObject);
        if (owner != f.owner || f.driver < 0)
        {
            const bool changed = owner != f.owner;
            f.owner = owner;
            f.driver = rules::DriverClass(owner, [&](uint32_t at, uint32_t& word) { return LoadWord(base, at, word); });
            if (changed && f.driver < 0 && owner != 0)
                fprintf(stderr, "[cheats] Infinite Nitrous: can't tell whose car the bar at %08X is (owner %08X); left alone\n",
                        f.object, owner);
        }
        return f.driver == rules::kDriverPlayer;
    }

    // Fills the bars of the objects followed; drops those no longer of
    // their class or whose bar isn't a fraction any more (freed, reused).
    void FillBars(uint8_t* base, Bar& bar)
    {
        std::erase_if(bar.objects, [&](Bar::Followed& f) {
            if (!bar.IsClass(LoadU32(base, f.object)))
                return true;
            const float now = LoadBar(base, f.object + bar.field);
            if (!rules::PlausibleBar(now))
                return true;
            if (bar.playerOnly && !IsPlayers(base, f))
                return false;  // another car's: followed, not filled
            if (bar.playerOnly && !NitrousFitted(base, f.object))
                return false;  // no nitrous fitted: shown, never used, so left alone
            if (rules::NeedsTopUp(now))
                StoreU32(base, f.object + bar.field, std::bit_cast<uint32_t>(rules::kFullBar));
            return false;
        });
    }

    void Found(uint8_t* base, uint32_t object)
    {
        for (Bar& bar : s_bars)
        {
            if (!bar.on || !bar.IsClass(LoadU32(base, object)) || bar.objects.size() >= kMaxObjects)
                continue;
            if (!rules::PlausibleBar(LoadBar(base, object + bar.field)))
                continue;
            if (std::none_of(bar.objects.begin(), bar.objects.end(),
                             [&](const Bar::Followed& f) { return f.object == object; }))
                bar.objects.push_back({ .object = object });
        }
    }

    // One sweep is done: says how many objects each row follows when that
    // changed.
    void SweepDone()
    {
        for (Bar& bar : s_bars)
        {
            if (!bar.on)
                continue;
            size_t mine = 0;
            for (const Bar::Followed& f : bar.objects)
                mine += f.driver == rules::kDriverPlayer;
            if (bar.objects.size() == bar.reported && mine == bar.reportedMine)
                continue;
            bar.reported = bar.objects.size();
            bar.reportedMine = mine;
            if (bar.playerOnly)
                fprintf(stderr, "[cheats] %s: %zu bar(s), %zu the player's\n", bar.name, bar.reported, mine);
            else
                fprintf(stderr, "[cheats] %s: %zu bar(s)\n", bar.name, bar.reported);
        }
    }

    // Scans the next `budget` bytes of the physical heap's committed pages
    // for the classes of the rows that are on.
    void Scan(uint8_t* base, uint32_t budget)
    {
        uint32_t targets[4];
        size_t count = 0;
        for (const Bar& bar : s_bars)
            if (bar.on)
                for (uint32_t vtable : bar.live)
                    targets[count++] = vtable;
        if (count == 0)
            return;
        vmem::PageHeap& heap = vmem::Physical();
        // At most one sweep's end per frame, and a bound on the runs looked
        // up (a heap of many small runs).
        bool wrapped = false;
        for (int runs = 0; budget > 0 && runs < 64;)
        {
            if (s_cursor < heap.Base() || s_cursor >= heap.End())
            {
                if (wrapped)
                    break;
                if (s_cursor != 0)
                    SweepDone();
                wrapped = true;
                s_cursor = s_runEnd = heap.Base();
            }
            if (s_cursor >= s_runEnd)
            {
                vmem::RegionInfo info{};
                runs++;
                if (!heap.Query(s_cursor, &info) || info.regionSize == 0)
                {
                    s_cursor = heap.End();
                    continue;
                }
                s_runEnd = info.baseAddress + info.regionSize;
                s_runCommitted = (info.state & vmem::X_MEM_COMMIT) != 0;
                if (!s_runCommitted)
                {
                    s_cursor = s_runEnd;
                    continue;
                }
            }
            const uint32_t bytes = std::min(budget, s_runEnd - s_cursor) & ~3u;
            if (bytes == 0)
            {
                s_cursor = s_runEnd;
                continue;
            }
            rules::FindWords(base + s_cursor, s_cursor, bytes, targets, count,
                             [&](uint32_t object) { Found(base, object); });
            s_cursor += bytes;
            budget -= bytes;
        }
    }
}

namespace cheats
{
    void Tick(double frameMs)
    {
        const bool infiniteCash = settings::GetBool(Id::CheatMoney);
        const bool maxCash = settings::GetBool(Id::CheatMaxMoney);
        const bool maxBounty = settings::GetBool(Id::CheatMaxBounty);
        bool scanning = false;
        for (Bar& bar : s_bars)
        {
            const bool on = settings::GetBool(bar.id);
            if (on && !bar.on)
            {
                bar.live[0] = region::Addr(bar.vtables[0]);
                bar.live[1] = region::Addr(bar.vtables[1]);
                bar.reported = SIZE_MAX;  // the first sweep logs its count, even 0
            }
            if (!on)
                bar.objects.clear();
            bar.on = on;
            scanning |= on;
        }
        if (!infiniteCash)
            s_cash.Reset();
        uint8_t* base = g_memory.base;
        KeepRaceBreakerSwitch(base, settings::GetBool(Id::CheatSpeedbreaker));
        if (!scanning && !infiniteCash && !maxCash && !maxBounty)
            return;
        KeepMoney(base, infiniteCash, maxCash, maxBounty);
        if (!scanning)
            return;
        Scan(base, ScanBudget(frameMs));
        for (Bar& bar : s_bars)
            if (bar.on)
                FillBars(base, bar);
    }
}
