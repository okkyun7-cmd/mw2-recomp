// Black Ops' job workers sleep where they go round batches nothing is done for.
//
// The title's job system keeps a batch that is not finished in its queue: a
// worker pops it, runs its module's function (or, for a batch that waits for
// a counter, looks at the counter at most once a millisecond), puts it back
// and pops again, with no system call between (T_JQ_Run in runtime/title.h).
// The console gives each worker a hardware thread. On a K56 (Unisoc T620: two
// fast cores and six slow ones, the graphics chip the limit) the two workers
// took 85 to 89% of a core each all through Operation 40, three quarters of
// it in the queue's own functions (simpleperf, 8 s): cores the renderer's
// threads and the graphics driver's stood ready for, and heat in a phone
// whose chip's clock is held down by it.
//
// A worker that keeps popping the batches it has just had, as they were and
// within microseconds, is going round: after MW2_JQ_LAPS such pops in a row
// it sleeps MW2_JQ_WAIT_US once a lap round them (jq_laps.h has the rule and
// what it bounds: a batch queued while the worker goes round is popped after
// one sleep at most, however many batches the worker goes round). The batch
// is put back before the sleep, so it is in the queue for whoever comes
// while the worker sleeps. A batch that is another, or changed, or that took
// time, ends the row. Only in a worker's own loop (T_JQ_Run called with
// `once` 0): a thread that helps with batches while it waits for some of
// them is left as it is, and waits by the title's own yields (kernel::Yield).
//
// A game that is held (runtime/away.h: the screen off, the app in the background) holds its workers at the
// first line of the pop, before the sleeping wait and before anything else. A worker that pops batches it
// cannot finish -- one that waits for a counter, one whose function answers not done -- puts each back and
// pops again with no system call between, so it never reaches the gate's other places (a wait, a sleep, a
// yield, VdSwap): with the screen off Black Ops' two workers went round at 100% of a core each in its menu
// and one of them in a level (AYN Thor, 6 December 2026), the batches waiting for what the held threads
// would have done. The pop is the one place such a worker can be stopped, and the title holds none of its
// locks there. In front it goes straight on; kept for the others (a match with players in it) it sleeps once a lap
// as the measured class of device does, on every device: nobody sees a frame of a game that is away (busy_waits.h).
// MW2_TRACE_JQ_HELD says, once a second, what a worker that goes on popping while the game is away pops
// (the module, the counter it waits for) and how many of the gate's other places were called meanwhile.
//
// Off unless the device is of the class it was measured on, or the game is away (above), or MW2_JQ_WAIT_US says so
// (busy_waits.h).
#include <ppc_recomp_shared.h>
#include "title.h"
#include "away.h"
#include "busy_waits.h"
#include "crash.h"
#include "env.h"
#include "guest.h"
#include "jq_laps.h"
#include "log.h"
#include "kernel/objects.h"
#include "spin_counts.h"

#ifdef T_JQ_PopBatch
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

namespace
{
    using Clock = std::chrono::steady_clock;

    uint64_t Now()
    {
        return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
    }

    struct Settings
    {
        jq::Rule rule;
        // MW2_JQ_TRACE: what the workers popped, by module, at the run's end.
        bool trace = false;
        // MW2_TRACE_JQ_HELD: what a worker that goes on popping while the game is away says, once a second.
        bool heldTrace = false;
    };

    void Report();

    const Settings& TheSettings()
    {
        static const Settings settings = [] {
            Settings made;
            made.rule.laps = uint32_t(std::max<uint64_t>(1, env::Number("MW2_JQ_LAPS", 4)));
            made.rule.gapNs = env::Number("MW2_JQ_GAP_US", 20) * 1000;
            made.trace = env::Flag("MW2_JQ_TRACE");
            made.heldTrace = env::Flag("MW2_TRACE_JQ_HELD");
            if (made.trace) spins::g_report = Report;
            if (const uint32_t waitUs = waits::JqWaitUs())
                LOGI("jobs: a worker that pops the batches it has just had %u times in a row, each within %llu us,"
                     " sleeps %u us once a lap round them", made.rule.laps,
                     (unsigned long long)(made.rule.gapNs / 1000), waitUs);
            return made;
        }();
        return settings;
    }

    // MW2_JQ_TRACE: the modules the workers' batches were of.
    struct Module
    {
        std::atomic<uint32_t> address{ 0 };
        std::atomic<uint64_t> pops{ 0 }, again{ 0 }, waiting{ 0 }, short_{ 0 };
    };
    Module g_modules[32];

    Module* ModuleOf(uint32_t address)
    {
        for (Module& module : g_modules)
        {
            uint32_t had = module.address.load(std::memory_order_relaxed);
            if (had == address) return &module;
            if (!had && module.address.compare_exchange_strong(had, address, std::memory_order_relaxed)) return &module;
            if (had == address) return &module;
        }
        return nullptr;
    }

    // MW2_TRACE_JQ_HELD: a worker's pops while the pause gate is closed and the hold did not stop it, summed over
    // a second.
    struct HeldRow
    {
        uint64_t since = 0, pops = 0, took = 0;
        uint64_t yields = 0, delays = 0, polls = 0;     // the process's counts of the gate's other places at `since`
        uint32_t batch = 0;                             // the last batch it took
    };

    // What a worker thread has of its last pops.
    struct Worker
    {
        bool own = false;               // in a worker's own loop
        jq::Laps laps;
        HeldRow held;
    };
    thread_local Worker t_worker;

    uint64_t BytesOf(uint32_t batch)
    {
        // The batch as the queue holds it (sub_82546628 copies 0x7C bytes).
        const uint8_t* const bytes = GuestPtr<uint8_t>(batch);
        uint64_t hash = 0x9E3779B97F4A7C15ull;
        for (uint32_t at = 0; at + 8 <= 0x7C; at += 8)
        {
            uint64_t word;
            std::memcpy(&word, bytes + at, 8);
            hash = (hash ^ word) * 0xFF51AFD7ED558CCDull;
            hash ^= hash >> 32;
        }
        uint32_t tail;
        std::memcpy(&tail, bytes + 0x78, 4);
        hash = (hash ^ tail) * 0xC4CEB9FE1A85EC53ull;
        hash ^= hash >> 29;
        // Never 0, which is a place in jq::Laps with no batch.
        return hash ? hash : 1;
    }

    // The module's name: a string the title keeps at the module's first word.
    void ModuleName(uint32_t module, char (&name)[40])
    {
        const uint32_t text = *GuestPtr<be32>(module);
        if (text >= 0x82000000u && text < 0x86000000u)
            for (uint32_t i = 0; i + 1 < sizeof name; i++)
            {
                const char c = char(*GuestPtr<uint8_t>(text + i));
                if (c < 32 || c > 126) break;
                name[i] = c;
            }
    }

    // MW2_TRACE_JQ_HELD: after a pop made while the pause gate is closed by a worker the hold did not stop. One line a
    // second: the pops, those that took a batch, the last batch (its module, its function, the counter it waits for and
    // that counter's value) and what the whole process called of the gate's other places in the same time. A worker
    // that takes batches it cannot finish calls none of them, which is why nothing else stopped it.
    void TraceHeld(HeldRow& row, uint32_t batch, bool took)
    {
        const uint64_t now = Now();
        if (!row.since)
        {
            row.since = now;
            row.yields = spins::Count(spins::kYield);
            row.delays = spins::Count(spins::kNoSleep);
            row.polls = spins::Count(spins::kPoll);
        }
        row.pops++;
        if (took) { row.took++; row.batch = batch; }
        if (now - row.since < 1'000'000'000ull) return;
        char name[40]{};
        char waits[96]{};
        uint32_t module = 0, function = 0;
        if (row.batch)
        {
            module = *GuestPtr<be32>(row.batch + T_JQ_BATCH_MODULE);
            function = *GuestPtr<be32>(module + 8);
            ModuleName(module, name);
            const uint32_t counter = *GuestPtr<be32>(row.batch + T_JQ_BATCH_COUNTER);
            if (counter)
                std::snprintf(waits, sizeof waits, "waits for the counter at %08X to reach %u, which is %u", counter,
                              uint32_t(*GuestPtr<be32>(row.batch + T_JQ_BATCH_VALUE)), uint32_t(*GuestPtr<be32>(counter)));
            else
                std::snprintf(waits, sizeof waits, "waits for no counter (its function answered not done)");
        }
        const char* const who = crash::CurrentThreadName();
        LOGI("jobs: held: %s popped %llu times in %.2f s, %llu took a batch; the last batch is of %s (%08X, its function %08X) and %s;"
             " the process called %llu yields, %llu Sleep(0)s and %llu waits for no time in that second",
             who ? who : "a worker", (unsigned long long)row.pops, double(now - row.since) / 1e9, (unsigned long long)row.took,
             name[0] ? name : "a module without a name", module, function, waits[0] ? waits : "took no batch",
             (unsigned long long)(spins::Count(spins::kYield) - row.yields), (unsigned long long)(spins::Count(spins::kNoSleep) - row.delays),
             (unsigned long long)(spins::Count(spins::kPoll) - row.polls));
        row = {};
    }

    void Report()
    {
        for (const Module& module : g_modules)
        {
            const uint32_t address = module.address.load();
            if (!address || !module.pops.load()) continue;
            char name[40]{};
            ModuleName(address, name);
            LOGI("jobs: the workers popped %llu batches of %s (%08X, its function %08X): %llu of them a batch just"
                 " had, %llu within the gap of the pop before, %llu waiting for a counter",
                 (unsigned long long)module.pops.load(), name[0] ? name : "a module without a name", address,
                 uint32_t(*GuestPtr<be32>(address + 8)), (unsigned long long)module.again.load(),
                 (unsigned long long)module.short_.load(), (unsigned long long)module.waiting.load());
        }
    }
}

GUEST_HOOK(T_JQ_Run)
{
    Worker& worker = t_worker;
    const bool was = worker.own;
    worker.own = (ctx.r5.u32 & 0xFF) == 0;
    GUEST_ORIG(T_JQ_Run)(ctx, base);
    worker.own = was;
}

GUEST_HOOK(T_JQ_PopBatch)
{
    Worker& worker = t_worker;
    // A held game stops its workers here, between two pops, before anything else (see the top of this file): the loop
    // that calls this pops, runs and puts back with no wait, sleep or yield, so a pop is the one place a worker can be
    // stopped, and it holds no lock of the title's then. A game in front, or kept for the others, goes straight on. Only
    // a worker's own loop: a thread that helps with batches while it waits for some of them is left as it is.
    if (worker.own) kernel::HoldWhileAway();
    const Settings& settings = TheSettings();
    // Asked at each pop: the sleep is the device's in front and every device's while the game is away (busy_waits.h).
    jq::Rule rule = settings.rule;
    rule.waitNs = uint64_t(waits::JqWaitUs()) * 1000;
    if ((rule.waitNs == 0 && !settings.trace && !settings.heldTrace) || !worker.own)
    {
        GUEST_ORIG(T_JQ_PopBatch)(ctx, base);
        return;
    }
    if (worker.laps.SleepDue(rule))
    {
        spins::Note(spins::kBatchSlept);
        const uint64_t before = Now();
        std::this_thread::sleep_for(std::chrono::nanoseconds(rule.waitNs));
        const uint64_t after = Now();
        worker.laps.Slept(after);
        spins::NoteSleep(after - before, [] { return std::string(crash::CurrentThreadName()) + " (its job batches)"; });
    }
    const uint32_t batch = ctx.r5.u32;
    GUEST_ORIG(T_JQ_PopBatch)(ctx, base);
    const bool took = (ctx.r3.u32 & 0xFF) != 0 && batch != 0;
    if (settings.heldTrace)
    {
        if (away::Paused()) TraceHeld(worker.held, batch, took);
        else worker.held = {};
    }
    // Nothing popped: the title's own wait follows, and says nothing of the batches.
    if (!took) return;
    const jq::Laps::Popped popped = worker.laps.Took(rule, BytesOf(batch), Now());
    if (popped.again && popped.soon) spins::Note(spins::kBatchWaits);
    if (settings.trace)
        if (Module* const module = ModuleOf(*GuestPtr<be32>(batch + T_JQ_BATCH_MODULE)))
        {
            module->pops.fetch_add(1, std::memory_order_relaxed);
            if (popped.again) module->again.fetch_add(1, std::memory_order_relaxed);
            if (popped.soon) module->short_.fetch_add(1, std::memory_order_relaxed);
            if (uint32_t(*GuestPtr<be32>(batch + T_JQ_BATCH_COUNTER))) module->waiting.fetch_add(1, std::memory_order_relaxed);
        }
}

#endif
