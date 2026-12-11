// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// NFSMW_PROFILE (DIAGNOSTIC): a sampling profile of named threads, in the log.
// Written to see where the command processor's time goes on a player's own PC
// (docs/WORLD_STEP_120.md, "Ускорение перевода графики"), with nothing to
// install.
//
//   NFSMW_PROFILE=1                 the command processor (nfsmw-cp)
//   NFSMW_PROFILE=nfsmw-cp,g1-      registered threads whose names contain these
//   NFSMW_PROFILE_SECS=20           seconds between reports (default 20)
//   NFSMW_PROFILE_US=1000           microseconds between samples (default 1000)
//
// Each sample suspends the thread for a moment and copies its registers and
// the top of its stack (platform::stack::Capture, as a hang report does),
// then unwinds the copy (Unwind: the unwind tables, no DbgHelp). Counted per
// function: "self", the samples it was running in, and "total", the samples
// it was anywhere on the stack. Names (SpeedBreaker.pdb, the system DLLs'
// exports) are looked up when a report is written. About 10-20 us a sample:
// 1-2% of the thread at the default rate.
#include <report/report.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <string>
#include <thread>

#ifdef _WIN32
#include <platform/stack.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <unordered_map>
#include <vector>
#endif

namespace report
{
#ifdef _WIN32
    namespace
    {
        constexpr int kMaxFrames = 48;
        constexpr size_t kStackCopy = 48 * 1024;

        struct PairHash
        {
            size_t operator()(unsigned __int128 k) const
            {
                return size_t(uint64_t(k >> 64) * 0x9E3779B97F4A7C15ull ^ uint64_t(k));
            }
        };

        struct Counts
        {
            uint32_t self = 0, total = 0;
        };

        struct Target
        {
            std::string part;           // what NFSMW_PROFILE named
            std::string name;           // the registered thread's full name
            HANDLE handle = nullptr;
            uintptr_t stackHigh = 0;
            std::unordered_map<uintptr_t, Counts> functions;
            // Calls seen on the stacks: callee's start << 64 | caller's (a pair per sample once).
            std::unordered_map<unsigned __int128, uint32_t, PairHash> calls;
            uint32_t samples = 0, missed = 0;
        };

        // The function `pc` is in, by the unwind tables (any module); `pc`
        // itself for code without them.
        uintptr_t FunctionStart(uintptr_t pc)
        {
            DWORD64 imageBase = 0;
            if (const RUNTIME_FUNCTION* f = RtlLookupFunctionEntry(DWORD64(pc), &imageBase, nullptr))
                return uintptr_t(imageBase + f->BeginAddress);
            return pc;
        }

        std::string NameOf(uintptr_t start)
        {
            char name[256] = "";
            uintptr_t symStart = 0;
            uint32_t length = 0;
            if (platform::stack::Name(reinterpret_cast<const void*>(start), name, sizeof(name), symStart, length))
            {
                std::string n = name;
                if (symStart && symStart != start)
                    n += std::format("+0x{:x}", start - symStart);
                if (n.size() > 110)
                    n = n.substr(0, 107) + "...";
                return n;
            }
            HMODULE module = nullptr;
            if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(start), &module) && module)
            {
                wchar_t path[MAX_PATH] = L"";
                GetModuleFileNameW(module, path, MAX_PATH);
                const wchar_t* file = wcsrchr(path, L'\\');
                char narrow[MAX_PATH] = "";
                WideCharToMultiByte(CP_UTF8, 0, file ? file + 1 : path, -1, narrow, sizeof(narrow), nullptr, nullptr);
                return std::format("{}+0x{:x}", narrow, start - uintptr_t(module));
            }
            return std::format("0x{:x}", start);
        }

        // A name that waits rather than works.
        bool Waiting(const std::string& n)
        {
            static const char* kWaits[] = { "WaitFor", "WaitOnAddress", "Sleep", "NtDelayExecution", "ZwDelayExecution",
                "SwitchToThread", "NtYield", "ZwYield", "NtWait", "ZwWait", "RtlWait", "KeWait", "condition_variable" };
            for (const char* w : kWaits)
                if (n.find(w) != std::string::npos)
                    return true;
            return false;
        }

        void Report(Target& t, double seconds)
        {
            if (t.samples == 0)
                return;
            struct Row
            {
                uintptr_t start;
                Counts c;
                std::string name;
            };
            std::vector<Row> rows;
            rows.reserve(t.functions.size());
            for (const auto& [start, c] : t.functions)
                rows.push_back({ start, c, {} });
            auto pct = [&](uint32_t n) { return 100.0 * n / t.samples; };

            // Waiting: samples whose running function waits.
            uint32_t waiting = 0;
            std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.c.self > b.c.self; });
            for (Row& r : rows)
            {
                if (r.c.self == 0)
                    break;
                r.name = NameOf(r.start);
                if (Waiting(r.name))
                    waiting += r.c.self;
            }
            fprintf(stderr,
                "[profile] %s: %.1f s, %u samples (%.2f ms apart; %u not taken); waiting %.1f%%, working %.1f%%\n",
                t.name.c_str(), seconds, t.samples, t.samples ? seconds * 1000.0 / (t.samples + t.missed) : 0.0, t.missed,
                pct(waiting), 100.0 - pct(waiting));
            fprintf(stderr, "[profile] %s, self (running in it; %% of all samples):\n", t.name.c_str());
            for (size_t i = 0; i < rows.size() && i < 30 && rows[i].c.self > 0; i++)
                fprintf(stderr, "[profile]   %5.1f%%  %s\n", pct(rows[i].c.self), rows[i].name.c_str());

            std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.c.total > b.c.total; });
            fprintf(stderr, "[profile] %s, total (anywhere on the stack):\n", t.name.c_str());
            for (size_t i = 0; i < rows.size() && i < 40; i++)
            {
                if (pct(rows[i].c.total) < 0.5)
                    break;
                if (rows[i].name.empty())
                    rows[i].name = NameOf(rows[i].start);
                fprintf(stderr, "[profile]   %5.1f%%  (self %4.1f%%)  %s\n", pct(rows[i].c.total), pct(rows[i].c.self),
                    rows[i].name.c_str());
            }
            // Who calls the busiest functions (total over 3%): their callers,
            // the share of all samples each call accounts for.
            std::unordered_map<uintptr_t, std::vector<std::pair<uint32_t, uintptr_t>>> callers;
            for (const auto& [key, n] : t.calls)
                callers[uintptr_t(key >> 64)].push_back({ n, uintptr_t(key) });
            fprintf(stderr, "[profile] %s, callers (of the functions over 3%% in total):\n", t.name.c_str());
            int shown = 0;
            for (size_t i = 0; i < rows.size() && shown < 25; i++)
            {
                if (pct(rows[i].c.total) < 3.0)
                    break;
                auto it = callers.find(rows[i].start);
                if (it == callers.end())
                    continue;
                auto& list = it->second;
                std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
                std::string line;
                for (size_t k = 0; k < list.size() && k < 4; k++)
                {
                    if (pct(list[k].first) < 0.3)
                        break;
                    line += std::format("{}{:.1f}% {}", k ? "; " : "", pct(list[k].first), NameOf(list[k].second));
                }
                if (line.empty())
                    continue;
                shown++;
                fprintf(stderr, "[profile]   %s <- %s\n", rows[i].name.c_str(), line.c_str());
            }
            t.functions.clear();
            t.calls.clear();
            t.samples = t.missed = 0;
        }

        void Run(std::vector<std::string> parts, double reportSecs, unsigned intervalUs)
        {
            std::vector<Target> targets;
            for (auto& p : parts)
                targets.push_back(Target{ p });
            auto buffer = std::make_unique<uint8_t[]>(kStackCopy);
            platform::stack::Snapshot snapshot;
            snapshot.buffer = buffer.get();
            snapshot.capacity = kStackCopy;
            void* frames[kMaxFrames];
            uintptr_t seen[kMaxFrames];

            // A high-resolution timer (Windows 10 1803+), else a plain one.
            HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                TIMER_ALL_ACCESS);
            if (!timer)
                timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
            LARGE_INTEGER due;
            due.QuadPart = -LONGLONG(intervalUs) * 10;
            SetWaitableTimer(timer, &due, std::max(1u, intervalUs / 1000), nullptr, nullptr, FALSE);

            auto windowStart = std::chrono::steady_clock::now();
            auto lastLookup = windowStart - std::chrono::seconds(10);
            while (true)
            {
                WaitForSingleObject(timer, 100);
                const auto now = std::chrono::steady_clock::now();
                if (now - lastLookup >= std::chrono::seconds(1))
                {
                    lastLookup = now;
                    for (Target& t : targets)
                        if (!t.handle)
                        {
                            char name[64] = "";
                            void* h = nullptr;
                            if (OpenRegisteredThread(t.part.c_str(), h, t.stackHigh, name, sizeof(name)))
                            {
                                t.handle = static_cast<HANDLE>(h);
                                t.name = name;
                                fprintf(stderr, "[profile] sampling %s every %u us; a report every %.0f s\n", name, intervalUs,
                                    reportSecs);
                            }
                        }
                }
                for (Target& t : targets)
                {
                    if (!t.handle)
                        continue;
                    if (!platform::stack::Capture(t.handle, t.stackHigh, snapshot))
                    {
                        t.missed++;
                        DWORD code = 0;
                        if (GetExitCodeThread(t.handle, &code) && code != STILL_ACTIVE)
                        {
                            fprintf(stderr, "[profile] %s has ended\n", t.name.c_str());
                            CloseHandle(t.handle);
                            t.handle = nullptr;
                        }
                        continue;
                    }
                    const int n = platform::stack::Unwind(snapshot, frames, kMaxFrames);
                    if (n <= 0)
                    {
                        t.missed++;
                        continue;
                    }
                    t.samples++;
                    int distinct = 0, pairs = 0;
                    unsigned __int128 seenPairs[kMaxFrames];
                    uintptr_t previous = 0;
                    for (int i = 0; i < n; i++)
                    {
                        // A return address points past its call: look it up a byte back.
                        const uintptr_t pc = reinterpret_cast<uintptr_t>(frames[i]) - (i > 0 ? 1 : 0);
                        const uintptr_t start = FunctionStart(pc);
                        Counts& c = t.functions[start];
                        if (i == 0)
                            c.self++;
                        if (std::find(seen, seen + distinct, start) == seen + distinct)
                        {
                            seen[distinct++] = start;
                            c.total++;
                        }
                        if (i > 0 && previous != start)
                        {
                            const unsigned __int128 key = (unsigned __int128)previous << 64 | start;
                            if (std::find(seenPairs, seenPairs + pairs, key) == seenPairs + pairs)
                            {
                                seenPairs[pairs++] = key;
                                t.calls[key]++;
                            }
                        }
                        previous = start;
                    }
                }
                const double seconds = std::chrono::duration<double>(now - windowStart).count();
                if (seconds >= reportSecs)
                {
                    for (Target& t : targets)
                        Report(t, seconds);
                    windowStart = now;
                }
            }
        }
    }
#endif

    void StartProfiler()
    {
        const char* v = std::getenv("NFSMW_PROFILE");
        if (!v || !*v || strcmp(v, "0") == 0)
            return;
#ifdef _WIN32
        std::vector<std::string> parts;
        if (strcmp(v, "1") == 0)
            parts.push_back("nfsmw-cp");
        else
            for (const char* p = v; *p;)
            {
                const char* comma = strchr(p, ',');
                std::string part = comma ? std::string(p, comma) : std::string(p);
                if (!part.empty())
                    parts.push_back(part);
                if (!comma)
                    break;
                p = comma + 1;
            }
        double secs = 20.0;
        unsigned us = 1000;
        if (const char* s = std::getenv("NFSMW_PROFILE_SECS"))
            secs = std::max(2.0, std::atof(s));
        if (const char* s = std::getenv("NFSMW_PROFILE_US"))
            us = std::clamp(unsigned(std::atoi(s)), 250u, 100000u);
        std::string list;
        for (auto& p : parts)
            list += (list.empty() ? "" : ", ") + p;
        fprintf(stderr, "[profile] NFSMW_PROFILE: sampling the threads named %s every %u us, a report every %.0f s (DIAGNOSTIC)\n",
            list.c_str(), us, secs);
        std::thread(Run, std::move(parts), secs, us).detach();
#else
        fprintf(stderr, "[profile] NFSMW_PROFILE: Windows only for now\n");
#endif
    }
}
