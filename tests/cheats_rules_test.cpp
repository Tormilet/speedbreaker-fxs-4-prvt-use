// Tests for Settings > Cheats: its decisions (game/cheats_rules.h, header
// only: the bars, the cash keeper, the scan) and its rows in user/settings
// (the [cheats] table, the environment variables, each one off by default so
// a player who never opens the page gets the original game, and a saved file
// that keeps them).
// Links user/settings.cpp (toml++ from XenonRecomp's vendored copy); no SDL.
// From the repo root:
//   clang++ -std=c++20 -O2 -Iruntime -Itools/XenonRecomp/thirdparty/tomlplusplus/include \
//     tests/cheats_rules_test.cpp runtime/user/settings.cpp runtime/platform/posix/file_io.cpp \
//     -o build/cheats_rules_test && build/cheats_rules_test
#include <game/cheats_rules.h>
#include <user/settings.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <process.h>  // _getpid
#define getpid _getpid
#else
#include <unistd.h>  // getpid
#endif

static int g_failures = 0;
#define CHECK(cond, ...) do { if (!(cond)) { g_failures++; printf("  FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } while (0)

namespace
{
    using settings::Id;
    namespace rules = cheats::rules;

    void SetEnv(const char* name, const char* value)
    {
        if (!name)
            return;
#ifdef _WIN32
        _putenv_s(name, value ? value : "");
#else
        if (value)
            setenv(name, value, 1);
        else
            unsetenv(name);
#endif
    }

    void ClearEnv()
    {
        for (const settings::Option& o : settings::Options())
            SetEnv(o.env, nullptr);
    }

    std::filesystem::path Scratch()
    {
        return std::filesystem::temp_directory_path() / ("speedbreaker-cheats-" + std::to_string(getpid()));
    }

    // A bar is followed only while it reads as a fraction; it's filled below full.
    void TestBars()
    {
        for (float f : { 0.0f, 0.25f, 0.999f, 1.0f, -0.005f, 1.005f })
            CHECK(rules::PlausibleBar(f), "%g is a bar", f);
        for (float f : { -1.0f, 1.5f, 2.0f, 1e6f, -1e9f, std::numeric_limits<float>::infinity(),
                         std::numeric_limits<float>::quiet_NaN() })
            CHECK(!rules::PlausibleBar(f), "%g isn't a bar", f);
        CHECK(rules::NeedsTopUp(0.0f) && rules::NeedsTopUp(0.5f) && rules::NeedsTopUp(0.9999f), "below full: filled");
        CHECK(!rules::NeedsTopUp(1.0f) && !rules::NeedsTopUp(1.005f), "full: left alone");
        CHECK(!rules::NeedsTopUp(std::numeric_limits<float>::quiet_NaN()) && !rules::NeedsTopUp(-5.0f),
            "not a bar: never written");
    }

    // A car with no nitrous fitted: its bar is left alone.
    void TestNitrousFitted()
    {
        CHECK(rules::NitrousFitted(1.0f, 0.3f), "a bottle and a boost: fitted");
        CHECK(!rules::NitrousFitted(0.0f, 0.3f), "no capacity: not fitted");
        CHECK(!rules::NitrousFitted(1.0f, 0.0f), "no torque boost: not fitted");
        CHECK(!rules::NitrousFitted(-1.0f, -1.0f), "negative: not fitted");
        CHECK(!rules::NitrousFitted(std::numeric_limits<float>::quiet_NaN(), 0.3f), "NaN: not fitted");
    }

    void TestPointers()
    {
        CHECK(!rules::PlausiblePointer(0), "null");
        CHECK(!rules::PlausiblePointer(0x0000FFFC), "below the heaps");
        CHECK(!rules::PlausiblePointer(0xBB000002), "unaligned");
        CHECK(!rules::PlausiblePointer(0xC0000000) && !rules::PlausiblePointer(0xFFFFFFFC), "past the physical window");
        CHECK(rules::PlausiblePointer(0x40001000) && rules::PlausiblePointer(0x82A2C684 & ~3u)
            && rules::PlausiblePointer(0xBBDFE758), "the heaps and the image");
    }

    void TestRaised()
    {
        CHECK(rules::Raised(0, rules::kMaxCash) == 999999, "raised");
        CHECK(rules::Raised(123456, rules::kMaxCash) == 999999, "raised");
        CHECK(rules::Raised(999999, rules::kMaxCash) == 999999, "kept");
        CHECK(rules::Raised(1000000, rules::kMaxCash) == 1000000, "never lowered");
        CHECK(rules::kMaxBounty == 999999, "the bounty's six digits");
    }

    // Infinite Money: what was spent comes back; gains stay; another block
    // (profile) or a reset starts over.
    void TestCashKeeper()
    {
        const uint32_t c1 = 0x1111, c2 = 0x2222;
        rules::CashKeeper k;
        CHECK(k.Step(0x40000000, c1, 5000) == -1, "the first reading is taken as is");
        CHECK(k.Step(0x40000000, c1, 3000) == 5000, "spending: 5000 back");
        CHECK(k.Step(0x40000000, c1, 5000) == -1, "back to 5000: nothing to do");
        CHECK(k.Step(0x40000000, c1, 8000) == -1 && k.cash == 8000, "a race's prize is kept");
        CHECK(k.Step(0x40000000, c1, 0) == 8000, "all of it spent: 8000 back");
        // A save loaded over the same block (another career's, or an older one
        // of this career: its progress differs): its own cash, even if lower.
        CHECK(k.Step(0x40000000, c2, 1200) == -1 && k.cash == 1200, "another save: exactly its cash");
        CHECK(k.Step(0x40000000, c2, 200) == 1200, "and its spending comes back");
        CHECK(k.Step(0x40001000, c2, 200) == -1 && k.cash == 200, "another block: starts over");
        k.Reset();
        CHECK(k.settings == 0 && k.save == 0 && k.cash == -1, "reset");
        CHECK(k.Step(0x40001000, c2, 100) == -1 && k.cash == 100, "after a reset: what's there");
        CHECK(k.Step(0x40001000, c2, -5) == 100, "a negative reading is spending too");
        rules::CashKeeper n;
        CHECK(n.Step(0x40000000, c1, -5) == -1 && n.cash == 0, "a negative first reading counts as 0");
    }

    void TestSaveId()
    {
        // Purchases change only the cash, so the hash stays; a save changes the rest.
        uint8_t name[rules::kCareerIdBytes] = "MW-4711-TORM";
        const uint32_t now = rules::Mix(rules::Mix(rules::CareerId(name), 25000), 0x14);
        const uint32_t older = rules::Mix(rules::Mix(rules::CareerId(name), 18000), 0x14);
        CHECK(now != older, "an older save of the career: another bounty, another id");
        CHECK(rules::Mix(rules::Mix(rules::CareerId(name), 25000), 0x14) == now, "the same progress: the same id");
        CHECK(rules::Mix(rules::Mix(rules::CareerId(name), 25000), 0x15) != now, "another flag: another id");
        CHECK(rules::Mix(0, 1) != rules::Mix(0, 0x100), "every byte of the word counts");
    }

    void TestCareerId()
    {
        uint8_t a[rules::kCareerIdBytes] = "MW-4711-TORM";  // the game keeps 12 characters
        uint8_t b[rules::kCareerIdBytes] = "MW-4712-TORM";
        uint8_t c[rules::kCareerIdBytes] = "MW-4711-TORM";
        c[14] = 0x55;  // past the terminator: not part of the name
        uint8_t none[rules::kCareerIdBytes] = {};
        CHECK(rules::CareerId(a) != rules::CareerId(b), "two careers differ");
        CHECK(rules::CareerId(a) == rules::CareerId(c), "only the name counts");
        CHECK(rules::CareerId(none) == 2166136261u, "no career yet: one fixed id");
        uint8_t full[rules::kCareerIdBytes];
        for (uint8_t& x : full)
            x = 'A';
        CHECK(rules::CareerId(full) != rules::CareerId(none), "an unterminated name stops at 16 bytes");
    }

    void Put(std::vector<uint8_t>& mem, size_t at, uint32_t word)
    {
        mem[at] = uint8_t(word >> 24);
        mem[at + 1] = uint8_t(word >> 16);
        mem[at + 2] = uint8_t(word >> 8);
        mem[at + 3] = uint8_t(word);
    }

    // The scan: big-endian words, aligned, at any place in a block of 16 and
    // in the tail after the last whole block; near misses aren't found.
    void TestFindWords()
    {
        const uint32_t targets[4] = { 0x8208DF10, 0x8208E020, 0x820928F0, 0x82092A14 };
        std::vector<uint8_t> mem(64 * 17 + 12, 0);
        const std::vector<size_t> at = { 0, 4, 60, 64, 128 + 32, 64 * 17, 64 * 17 + 8 };
        for (size_t i = 0; i < at.size(); i++)
            Put(mem, at[i], targets[i % 4]);
        Put(mem, 200, 0x8208DF11);  // one bit off
        Put(mem, 204, 0x10DF0882);  // the bytes reversed
        Put(mem, 208, 0x8209DF10);
        mem[300] = 0x82; mem[301] = 0x08; mem[302] = 0xDF; mem[303] = 0x10;  // aligned: found
        mem[401] = 0x82; mem[402] = 0x08; mem[403] = 0xDF; mem[404] = 0x10;  // unaligned: not
        std::vector<uint32_t> found;
        rules::FindWords(mem.data(), 0xA0000000, mem.size(), targets, 4, [&](uint32_t a) { found.push_back(a); });
        std::vector<uint32_t> want;
        for (size_t a : at)
            want.push_back(0xA0000000 + uint32_t(a));
        want.insert(want.begin() + 4, 0xA0000000 + 300);
        std::sort(want.begin(), want.end());
        CHECK(found == want, "found %zu of %zu, in order", found.size(), want.size());

        // Fewer targets: only those.
        found.clear();
        rules::FindWords(mem.data(), 0xA0000000, mem.size(), targets, 1, [&](uint32_t a) { found.push_back(a); });
        const std::vector<uint32_t> firstOnly = { 0xA0000000, 0xA0000000 + 128 + 32, 0xA0000000 + 300 };
        CHECK(found == firstOnly, "the first class only: %zu", found.size());

        found.clear();
        rules::FindWords(mem.data(), 0xA0000000, mem.size(), targets, 0, [&](uint32_t a) { found.push_back(a); });
        CHECK(found.empty(), "no targets: nothing");
        rules::FindWords(mem.data(), 0xA0000000, 0, targets, 4, [&](uint32_t a) { found.push_back(a); });
        CHECK(found.empty(), "no bytes: nothing");
    }

    // Whose car: the GetDriverClass getter followed in the game's code.
    void TestDriverClass()
    {
        std::map<uint32_t, uint32_t> mem;
        auto load = [&](uint32_t at, uint32_t& word) {
            auto it = mem.find(at);
            if (it == mem.end())
                return false;
            word = it->second;
            return true;
        };
        const uint32_t owner = 0xBBE0D800, vtable = 0x8208AD18, getter = 0x823D2B48;
        mem[owner] = vtable;
        mem[vtable + rules::kDriverClassSlot] = getter;
        // The release's getter: lwz r3,0x9C(r3); blr.
        mem[getter] = 0x8063009C;
        mem[getter + 4] = 0x4E800020;
        mem[owner + 0x9C] = 0;
        CHECK(rules::DriverClass(owner, load) == rules::kDriverPlayer, "the player");
        mem[owner + 0x9C] = 3;
        CHECK(rules::DriverClass(owner, load) == 3, "a racer");
        mem[owner + 0x9C] = 2;
        CHECK(rules::DriverClass(owner, load) == 2, "a cop");

        // A this adjustment and a branch to the body (a thunk), then lbz.
        const uint32_t thunk = 0x82300000, body = 0x82300100;
        mem[vtable + rules::kDriverClassSlot] = thunk;
        mem[thunk] = 0x3863FFF8;                    // addi r3,r3,-8
        mem[thunk + 4] = 0x48000000 | 0xFC;         // b +0xFC -> body
        mem[body] = 0x88630013;                     // lbz r3,0x13(r3)
        mem[body + 4] = 0x4E800020;
        mem[(owner - 8 + 0x13) & ~3u] = 0x00000006;  // the byte at owner + 0xB (the word's last) is 6
        CHECK(rules::DriverClass(owner, load) == 6, "thunk + lbz: %d", rules::DriverClass(owner, load));

        // li r3,N; blr
        mem[vtable + rules::kDriverClassSlot] = body + 8;
        mem[body + 8] = 0x38600001;
        mem[body + 12] = 0x4E800020;
        CHECK(rules::DriverClass(owner, load) == 1, "li");

        // Not a getter, unreadable, or nonsense: unknown.
        mem[body + 8] = 0x7C0802A6;  // mflr r0: a real function
        CHECK(rules::DriverClass(owner, load) == -1, "a function that isn't a getter");
        mem[vtable + rules::kDriverClassSlot] = 0x10000000;
        CHECK(rules::DriverClass(owner, load) == -1, "a slot outside the image");
        CHECK(rules::DriverClass(0, load) == -1 && rules::DriverClass(0xBBE0D802, load) == -1, "no owner");
        CHECK(rules::DriverClass(0x40000000, load) == -1, "an owner that can't be read");
        mem[0x40000000] = 0x00001234;
        CHECK(rules::DriverClass(0x40000000, load) == -1, "an owner whose first word isn't a vtable");
        // A loop of branches ends.
        mem[vtable + rules::kDriverClassSlot] = 0x82300200;
        mem[0x82300200] = 0x48000000;  // b . (to itself)
        mem[0x82300204] = 0;
        CHECK(rules::DriverClass(owner, load) == -1, "a branch loop gives up");
    }

    // The rows: [cheats], five on/off rows on the Cheats page, live, each off
    // by default, each with its variable, and kept by a save.
    void TestRows()
    {
        struct Row
        {
            Id id;
            const char* key;
            const char* label;
            const char* env;
        };
        const Row rows[] = {
            { Id::CheatNitrous, "infinite_nitrous", "Infinite Nitrous", "NFSMW_CHEAT_NITROUS" },
            { Id::CheatSpeedbreaker, "infinite_speedbreaker", "Infinite Speedbreaker", "NFSMW_CHEAT_SPEEDBREAKER" },
            { Id::CheatMoney, "infinite_money", "Infinite Money", "NFSMW_CHEAT_MONEY" },
            { Id::CheatMaxMoney, "max_money", "Max Money", "NFSMW_CHEAT_MAX_MONEY" },
            { Id::CheatMaxBounty, "max_bounty", "Max Bounty", "NFSMW_CHEAT_MAX_BOUNTY" },
        };
        CHECK(std::string_view(settings::CategoryName(settings::Category::Cheats)) == "Cheats", "the page's name");
        int onPage = 0;
        for (const settings::Option& o : settings::Options())
            onPage += o.category == settings::Category::Cheats;
        CHECK(onPage == 5, "five rows on the page: %d", onPage);
        for (const Row& r : rows)
        {
            const settings::Option& o = settings::Info(r.id);
            CHECK(o.id == r.id && o.category == settings::Category::Cheats, "%s: on the Cheats page", r.key);
            CHECK(std::string_view(o.table) == "cheats" && std::string_view(o.key) == r.key, "[%s] %s", o.table, o.key);
            CHECK(std::string_view(o.label) == r.label, "label %s", o.label);
            CHECK(o.type == settings::Type::Bool && o.apply == settings::Apply::Live && !o.hidden, "%s: live on/off, shown", r.key);
            CHECK(o.env && std::string_view(o.env) == r.env, "%s: %s", r.key, r.env);
            CHECK(settings::DefaultValue(r.id) == 0, "%s: off by default", r.key);
            CHECK(o.description && std::string_view(o.description).size() > 20, "%s: described", r.key);
        }

        ClearEnv();
        const std::filesystem::path dir = Scratch();
        std::filesystem::remove_all(dir);
        const std::filesystem::path file = dir / "settings.toml";
        CHECK(settings::Load(file), "no file: the defaults");
        for (const Row& r : rows)
            CHECK(!settings::GetBool(r.id), "%s: off without a file", r.key);

        SetEnv("NFSMW_CHEAT_NITROUS", "1");
        CHECK(settings::Load(file) && settings::GetBool(Id::CheatNitrous), "the variable turns it on");
        ClearEnv();

        CHECK(settings::Load(file), "reload");
        settings::Set(Id::CheatSpeedbreaker, 1);
        settings::Set(Id::CheatMaxBounty, 1);
        CHECK(settings::GetBool(Id::CheatSpeedbreaker), "live: on at once");
        CHECK(settings::Save(file), "saved");
        std::ifstream in(file);
        std::stringstream text;
        text << in.rdbuf();
        const std::string saved = text.str();
        CHECK(saved.find("[cheats]") != std::string::npos, "the file has [cheats]");
        CHECK(saved.find("infinite_speedbreaker = true") != std::string::npos, "and the row that's on");
        CHECK(saved.find("[fixes]") < saved.find("[cheats]") && saved.find("[cheats]") < saved.find("[mods]"),
            "between [fixes] and [mods]");
        CHECK(settings::Load(file), "reloaded");
        CHECK(settings::GetBool(Id::CheatSpeedbreaker) && settings::GetBool(Id::CheatMaxBounty)
            && !settings::GetBool(Id::CheatNitrous) && !settings::GetBool(Id::CheatMoney) && !settings::GetBool(Id::CheatMaxMoney),
            "the save kept what was on, and only that");
        std::filesystem::remove_all(dir);
        ClearEnv();
    }
}

int main()
{
    TestBars();
    TestPointers();
    TestNitrousFitted();
    TestRaised();
    TestCashKeeper();
    TestCareerId();
    TestSaveId();
    TestFindWords();
    TestDriverClass();
    TestRows();

    if (g_failures)
    {
        printf("cheats_rules_test: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("cheats_rules_test: all passed\n");
    return 0;
}
