// World at War's job workers while the game is held (runtime/waw_job_wait.cpp, the lap's first line).
//
// Both executables have a worker thread that calls the lap for ever (T_Job_WorkerLap: it clears an event and
// takes what the queues hold, and never waits, sleeps or yields). The pause gate (runtime/away.h) holds a
// title's threads where they wait, sleep or yield, so a worker that only goes round was never held: an AYN
// Thor with the screen off, in a match of the multiplayer or in the menu after it, had both workers at 99%
// of a core for as long as the game was held. The campaign's executable has its lap hooked for an idle wait
// that ends in the hold, which a lap longer than kEmptyLap, or a queue that still counts an entry, never
// reaches.
//
// Here the real hook is compiled against a fake guest and its worker is a thread that goes round: held,
// it stops where the table says Hold (and starts again when the game is back); in front, and kept for the
// others, it goes on. Built once for each executable, and run with the idle wait off (as the multiplayer's
// is) and on (as the campaign's is on a phone), with laps that take no time and laps that take longer than
// the idle wait looks at, with a queue that counts an entry and with none.
//
// The threads that wait for jobs they need done go round the title's wait (T_Job_Help) in the same way, and are
// held at its first line: with a worker stopped inside a job the main thread waited for, nothing else stops them.
// That part is also run with a job held in a yield, and a thread that waits for it.
#include "tests/fake_guest.h"
#include "tests/fake_crash.h"
#include "runtime/away.h"
#include "runtime/title.h"
#include "runtime/kernel/objects.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifndef T_Job_WorkerLap
#error "this executable's table names no job worker lap (runtime/title.h)"
#endif

namespace
{
    using Clock = std::chrono::steady_clock;

    std::atomic<uint64_t> g_laps{ 0 }, g_adds{ 0 }, g_helps{ 0 };
    std::atomic<int64_t> g_lapNs{ 0 };     // how long the title's own lap takes (it did a job, or lost its core)
    // The job a worker has in hand when the game is held, for the wait for jobs: it is reached (In), may go on to its
    // yield (Go) and ends there (Done). `g_never` is the predicate of a wait that nothing ends.
    std::atomic<bool> g_jobIn{ false }, g_jobGo{ false }, g_jobDone{ false }, g_never{ false };
}

// The title's own lap and its function that puts an entry in a queue, which the hooks call as the originals.
PPC_FUNC_IMPL(GUEST_ORIG(T_Job_WorkerLap))
{
    g_laps.fetch_add(1);
    const int64_t ns = g_lapNs.load();
    if (ns > 0)
    {
        const auto until = Clock::now() + std::chrono::nanoseconds(ns);
        while (Clock::now() < until) {}
    }
}

PPC_FUNC_IMPL(GUEST_ORIG(T_Job_Add)) { g_adds.fetch_add(1); }

// The title's own wait for jobs: one round of looking and helping, which its wait loop calls for ever.
PPC_FUNC_IMPL(GUEST_ORIG(T_Job_Help)) { g_helps.fetch_add(1); }

// The hooks, as the runtime defines them.
PPC_FUNC(GUEST_FUNC(T_Job_WorkerLap));
PPC_FUNC(GUEST_FUNC(T_Job_Add));
PPC_FUNC(GUEST_FUNC(T_Job_Help));

namespace
{
    template <class Condition>
    bool Within(Condition condition, int milliseconds = 3000)
    {
        const auto end = Clock::now() + std::chrono::milliseconds(milliseconds);
        while (Clock::now() < end)
        {
            if (condition()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return condition();
    }

    // One worker: the title's loop, which calls the lap for ever.
    class Worker
    {
    public:
        Worker() : m_thread([this] {
            PPCContext ctx{};
            while (!m_stop.load()) GUEST_FUNC(T_Job_WorkerLap)(ctx, guest::Base());
        }) {}
        ~Worker() { Stop(); }
        void Stop()
        {
            m_stop.store(true);
            away::Enter(false, false, 0);       // whoever is held goes
            if (m_thread.joinable()) m_thread.join();
        }
    private:
        std::atomic<bool> m_stop{ false };
        std::thread m_thread;
    };

    // One thread that waits for jobs: the title's wait loop (sub_8242CDC8) calls the help function for ever until its
    // predicate says yes (`done`), with no wait, sleep or yield of its own between two calls.
    class Waiter
    {
    public:
        explicit Waiter(const std::atomic<bool>& done) : m_thread([this, &done] {
            PPCContext ctx{};
            while (!m_stop.load() && !done.load()) GUEST_FUNC(T_Job_Help)(ctx, guest::Base());
        }) {}
        ~Waiter() { Stop(); }
        void Stop()
        {
            m_stop.store(true);
            away::Enter(false, false, 0);       // whoever is held goes
            if (m_thread.joinable()) m_thread.join();
        }
    private:
        std::atomic<bool> m_stop{ false };
        std::thread m_thread;
    };

    void Front()
    {
        away::Enter(false, false, 0);
        away::detail::othersHeardNs.store(0);
        away::NoteHosting(false);
        away::NoteSessions(false);
    }

    // The count of laps over this long.
    uint64_t LapsIn(int milliseconds)
    {
        const uint64_t before = g_laps.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
        return g_laps.load() - before;
    }

    void SetQueued(bool queued)
    {
        // The queue's count of entries ready: what the lap's own check refused for now.
        *GuestPtr<be32>(T_JOB_QUEUES + 3 * T_JOB_QUEUE_BYTES + T_JOB_QUEUE_READY) = queued ? 2u : 0u;
    }
}

int main(int argc, char** argv)
{
    const bool idleWait = argc > 1 && std::strcmp(argv[1], "idle") == 0;
    // Decided once, at the first lap: this executable's idle wait on a phone (100 us), or none.
#ifdef _WIN32
    _putenv_s("MW2_JOB_IDLE_WAIT_US", idleWait ? "100" : "0");
#else
    setenv("MW2_JOB_IDLE_WAIT_US", idleWait ? "100" : "0", 1);
#endif
#ifdef _WIN32
    VirtualAlloc(guest::Base() + (T_JOB_QUEUES & ~0xFFFFu), 0x10000, MEM_COMMIT, PAGE_READWRITE);
#endif
    std::printf("job worker lap %08X, queues at %08X, the idle wait %s\n", unsigned(GUEST_ADDR(T_Job_WorkerLap)), unsigned(T_JOB_QUEUES),
                idleWait ? "100 us" : "off");

    // Laps of no time and laps of 20 us (a lap the title spent on a job, longer than the idle wait looks at),
    // with no queue counting an entry and with one that does: the cases in which the idle wait never ends in the hold.
    struct Case { const char* what; int64_t lapNs; bool queued; };
    const Case cases[] = {
        { "empty laps, no entry queued", 0, false },
        { "laps of 20 us", 20'000, false },
        { "empty laps, an entry that stays queued", 0, true },
        { "laps of 20 us, an entry that stays queued", 20'000, true },
    };
    for (const Case& c : cases)
    {
        std::printf("-- %s\n", c.what);
        Front();
        g_lapNs.store(c.lapNs);
        SetQueued(c.queued);
        {
            // In front the worker goes round, and nothing waits at the gate.
            Worker worker;
            assert(Within([] { return g_laps.load() > 100; }) && "a worker goes round in front");
            assert(away::detail::gate.Waiting() == 0);

            // Held (the screen off, nobody else in the game): the worker stops at its next lap and stays.
            away::Enter(true, true, away::detail::SteadyNs());
            assert(away::Current() == away::Action::Hold);
            assert(Within([] { return away::detail::gate.Waiting() == 1; }) && "a held game holds its worker");
            const uint64_t at = g_laps.load();
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            assert(g_laps.load() == at && "a held worker goes round no more");
            assert(away::detail::gate.Waiting() == 1);

            // Back: it goes round again.
            away::Enter(false, false, 0);
            assert(Within([at] { return g_laps.load() > at + 100; }) && "a worker goes round again when the game is back");
            assert(away::detail::gate.Waiting() == 0);

            // The same held game, with an entry added meanwhile: the add is the title's and is not held here.
            PPCContext ctx{};
            GUEST_FUNC(T_Job_Add)(ctx, guest::Base());
            assert(g_adds.load() >= 1);
        }

        // Kept for the others (a match with players in it, the screen off): the worker is what the match needs, and goes on.
        Front();
        away::NoteHosting(true);
        away::NoteSessions(true);
        away::NoteOthersHeard();
        {
            Worker worker;
            assert(Within([] { return g_laps.load() > 100; }));
            away::Enter(true, true, away::detail::SteadyNs());
            assert(away::Current() == away::Action::Keep);
            const uint64_t at = g_laps.load();
            for (int i = 0; i < 6; i++)
            {
                away::NoteOthersHeard();
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            assert(g_laps.load() > at + 100 && "a kept game's worker goes round");
            assert(away::detail::gate.Waiting() == 0 && "nothing of a kept game waits at the gate");
        }
        Front();
    }

    // The wait for jobs (T_Job_Help). The title's wait loop, sub_8242CDC8, calls it for ever until its predicate says
    // yes, and nothing between two calls waits, sleeps or yields. A game that is held stops a thread of the title's
    // wherever it happens to be, and that can be inside a job (on the Thor a worker was found stopped in a yield in
    // the middle of one, and the main thread, which waited for that job, went round at 100% of a core for the whole
    // hold): the thread that waits must stop too.
    for (int round = 0; round < 2; round++)
    {
        std::printf("-- the wait for jobs%s\n", round ? ", for a job in hand held in a yield" : "");
        Front();
        g_jobGo.store(false);
        g_jobIn.store(false);
        g_jobDone.store(false);
        {
            std::thread job;
            if (round)
                job = std::thread([] {
                    g_jobIn.store(true);
                    while (!g_jobGo.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    kernel::HoldWhileAway();            // a yield inside the job: held here with the game
                    g_jobDone.store(true);
                });
            // Without a job to wait for, the waiter goes round until it is stopped (Stop).
            Waiter waiter(round ? g_jobDone : g_never);
            assert(Within([] { return g_helps.load() > 100; }) && "a thread that waits for jobs goes round in front");
            assert(away::detail::gate.Waiting() == 0);
            if (round) assert(Within([] { return g_jobIn.load(); }));

            // Held: the job (when there is one) is stopped in its yield, and the waiter at its next call.
            away::Enter(true, true, away::detail::SteadyNs());
            assert(away::Current() == away::Action::Hold);
            g_jobGo.store(true);
            assert(Within([round] { return away::detail::gate.Waiting() == (round ? 2 : 1); }) &&
                   "a held game holds the thread that waits for jobs");
            const uint64_t at = g_helps.load();
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            assert(g_helps.load() == at && "a held thread that waits for jobs goes round no more");
            assert(!g_jobDone.load());

            // Back: the job ends and the wait with it, or the waiter goes round again.
            away::Enter(false, false, 0);
            if (round)
            {
                assert(Within([] { return g_jobDone.load(); }) && "the job ends when the game is back");
                job.join();
            }
            else
                assert(Within([at] { return g_helps.load() > at + 100; }) && "a waiter goes round again when the game is back");
            assert(Within([] { return away::detail::gate.Waiting() == 0; }));

            // Kept for the others: nobody is held, the waiter goes on.
            if (!round)
            {
                away::NoteHosting(true);
                away::NoteSessions(true);
                away::NoteOthersHeard();
                away::Enter(true, true, away::detail::SteadyNs());
                assert(away::Current() == away::Action::Keep);
                const uint64_t kept = g_helps.load();
                for (int i = 0; i < 6; i++)
                {
                    away::NoteOthersHeard();
                    std::this_thread::sleep_for(std::chrono::milliseconds(25));
                }
                assert(g_helps.load() > kept + 100 && "a kept game's waiter goes round");
                assert(away::detail::gate.Waiting() == 0 && "nothing of a kept game waits at the gate");
            }
        }
        Front();
    }
    SetQueued(false);
    std::printf("job worker lap: ok\n");
    return 0;
}
