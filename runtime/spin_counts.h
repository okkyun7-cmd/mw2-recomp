#pragma once
// How often the title's threads asked to give the processor away, and what
// was made of it, for the report's lines: a thread that asks in a loop holds
// a core the console's hardware thread would have shared (kernel::Yield in
// kernel/objects.cpp), and which call it loops on says which answer frees
// the core.
//
// And the sleeps given in place of a spin (busy_waits.h), by the thread that
// slept: how many, how long in all and the longest. A sleep is asked for by
// its length, and what the system adds to it -- its timer slack, a busy
// core -- is the lateness the title's wait is given; the report says it as
// measured, and which threads it was, so that a run shows whether a thread
// that may not be late (the sound mixer's) is among them.

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace spins
{
    enum Kind : uint32_t
    {
        kYield,     // NtYieldExecution
        kNoSleep,   // KeDelayExecutionThread for no time
        kPoll,      // a wait for no time
        kPollMiss,  // ... that found nothing signalled
        kSlept,     // a yield answered with a sleep (T_YIELD_SLEEP_US)
        kBatchWaits,    // a job worker popped a batch it had just had, as it was (jq_wait.cpp)
        kBatchSlept,    // ... and slept before it popped the next
        kKinds
    };
    inline std::atomic<uint64_t> g_counts[kKinds];
    inline void Note(Kind kind) { g_counts[kind].fetch_add(1, std::memory_order_relaxed); }
    inline uint64_t Count(Kind kind) { return g_counts[kind].load(std::memory_order_relaxed); }

    // A thread that slept in place of a spin. Written by that thread alone,
    // read by the report.
    struct Sleeper
    {
        std::string name;
        std::atomic<uint64_t> sleeps{ 0 }, nanoseconds{ 0 }, longest{ 0 };
    };
    inline std::mutex g_sleepersLock;
    inline std::vector<std::unique_ptr<Sleeper>> g_sleepers;

    // A sleep of this thread's took `nanoseconds` by the clock. `name()` is
    // asked once a thread, at its first.
    template <class Name> inline void NoteSleep(uint64_t nanoseconds, Name&& name)
    {
        thread_local Sleeper* mine = nullptr;
        if (!mine)
        {
            auto made = std::make_unique<Sleeper>();
            made->name = name();
            std::lock_guard lock(g_sleepersLock);
            mine = g_sleepers.emplace_back(std::move(made)).get();
        }
        mine->sleeps.fetch_add(1, std::memory_order_relaxed);
        mine->nanoseconds.fetch_add(nanoseconds, std::memory_order_relaxed);
        if (nanoseconds > mine->longest.load(std::memory_order_relaxed))
            mine->longest.store(nanoseconds, std::memory_order_relaxed);
    }

    // More for the report, where a title's own waits keep a table (jq_wait.cpp).
    inline void (*g_report)() = nullptr;
}
