// Black Ops' job workers while the game is held (runtime/jq_wait.cpp, the pop's first line).
//
// A worker of the title's job system (T_JQ_Run called with `once` 0) pops a batch with T_JQ_PopBatch, runs it, and puts
// back the ones it cannot finish -- a batch that waits for a counter, one whose function answers not done -- to pop them
// again at once: no wait, sleep or yield between two pops while some batch is queued. The pause gate (runtime/away.h)
// holds a title's threads where they wait, sleep or yield, so a worker that only goes round was never held: an AYN Thor
// with the screen off had Black Ops' two workers at 100% of a core each in its menu and one of them in a level, for as
// long as the game was held (Call of Duty 4, which has no such queue, held at 0.3%).
//
// Here the real hook is compiled against a fake guest and the title's loop is a thread that pops a batch for ever and
// calls no gate site: held, the worker stops at its next pop (and starts again when the game is back); in front, and kept
// for the others, it goes on. A thread that helps with batches while it waits (`once` 1) is left as it is. Built once for
// each executable, and run with the sleeping wait off (as the Thor has it), on (as a K56 does: the sleep is not a gate
// site either) and with MW2_TRACE_JQ_HELD on, for pops that take a batch and pops that find nothing.
#include "tests/fake_guest.h"
#include "runtime/away.h"
#include "runtime/title.h"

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

#ifndef T_JQ_PopBatch
#error "this executable's table names no job queue (runtime/title.h)"
#endif

// The thread label the hook's trace and its sleeps record: a worker of the title's.
namespace crash
{
    const char* CurrentThreadName() { return "JQ Worker 1"; }
}

namespace
{
    using Clock = std::chrono::steady_clock;

    std::atomic<uint64_t> g_pops{ 0 };
    std::atomic<bool> g_stop{ false };
    std::atomic<int> g_takes{ 1 };                  // the pop takes a batch (1) or finds none (0)

    // In the fake guest's first 16 MiB: the batch the pop fills (the title's out buffer), its module and a counter it waits for.
    constexpr uint32_t kBatch = 0x00F80000, kModule = 0x00F81000, kCounter = 0x00F82000, kName = 0x00F83000;
}

// The hooks, as the runtime defines them.
PPC_FUNC(GUEST_FUNC(T_JQ_Run));
PPC_FUNC(GUEST_FUNC(T_JQ_PopBatch));

// The title's own pop: a batch it cannot finish, taken again every time, or nothing.
PPC_FUNC_IMPL(GUEST_ORIG(T_JQ_PopBatch))
{
    g_pops.fetch_add(1);
    ctx.r3.u64 = g_takes.load() ? 1 : 0;
}

// The title's own loop (T_JQ_Run: worker, group, once, counter): pops, finds the batch cannot be finished, puts it back
// and pops again, with no system call between; `once` is a thread that helps while it waits, for a single pop.
PPC_FUNC_IMPL(GUEST_ORIG(T_JQ_Run))
{
    const bool once = (ctx.r5.u32 & 0xFF) != 0;
    do
    {
        PPCContext pop{};
        pop.r5.u32 = kBatch;
        GUEST_FUNC(T_JQ_PopBatch)(pop, base);
    } while (!once && !g_stop.load());
}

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

    // One worker: the title's thread that calls the job loop with `once` 0.
    class Worker
    {
    public:
        Worker() : m_thread([] {
            PPCContext ctx{};
            GUEST_FUNC(T_JQ_Run)(ctx, guest::Base());
        }) {}
        ~Worker() { Stop(); }
        void Stop()
        {
            g_stop.store(true);
            away::Enter(false, false, 0);       // whoever is held goes
            if (m_thread.joinable()) m_thread.join();
        }
    private:
        std::thread m_thread;
    };

    void Front()
    {
        g_stop.store(false);
        away::Enter(false, false, 0);
        away::detail::othersHeardNs.store(0);
        away::NoteHosting(false);
        away::NoteSessions(false);
    }

    // The count of pops over this long.
    uint64_t PopsIn(int milliseconds)
    {
        const uint64_t before = g_pops.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
        return g_pops.load() - before;
    }

    // The batch as the title's queue holds it: its module (a name, a word, a function) and the counter it waits for.
    void MakeBatch()
    {
        const char text[] = "jq_test_module";
        std::memcpy(guest::Base() + kName, text, sizeof text);
        *GuestPtr<be32>(kModule) = kName;
        *GuestPtr<be32>(kModule + 8) = 0x82500000u;
        *GuestPtr<be32>(kBatch + T_JQ_BATCH_MODULE) = kModule;
        *GuestPtr<be32>(kBatch + T_JQ_BATCH_COUNTER) = kCounter;
        *GuestPtr<be32>(kBatch + T_JQ_BATCH_VALUE) = 3;
        *GuestPtr<be32>(kCounter) = 1;
    }
}

int main(int argc, char** argv)
{
    const char* const mode = argc > 1 ? argv[1] : "off";
    const bool sleeping = std::strcmp(mode, "sleeping") == 0, traced = std::strcmp(mode, "traced") == 0;
    // Decided once, at the first pop: the sleeping wait (200 us, as a K56's) or none, the trace or none.
    const auto set = [](const char* name, const char* value) {
#ifdef _WIN32
        _putenv_s(name, value);
#else
        setenv(name, value, 1);
#endif
    };
    set("MW2_JQ_WAIT_US", sleeping ? "200" : "0");
    set("MW2_TRACE_JQ_HELD", traced ? "1" : "0");
    set("MW2_JQ_TRACE", traced ? "1" : "0");
#ifdef _WIN32
    VirtualAlloc(guest::Base() + 0x00F80000u, 0x10000, MEM_COMMIT, PAGE_READWRITE);
#endif
    MakeBatch();
    std::printf("job queue pop %08X, run %08X, the sleeping wait %s, the trace %s\n", unsigned(GUEST_ADDR(T_JQ_PopBatch)),
                unsigned(GUEST_ADDR(T_JQ_Run)), sleeping ? "200 us" : "off", traced ? "on" : "off");

    // Pops that take a batch (the title's loop never leaves it) and pops that find nothing.
    for (const int takes : { 1, 0 })
    {
        std::printf("-- the pop %s\n", takes ? "takes a batch it cannot finish" : "finds nothing");
        Front();
        g_takes.store(takes);
        {
            // In front the worker goes round, and nothing waits at the gate.
            Worker worker;
            assert(Within([] { return g_pops.load() > 100; }) && "a worker pops in front");
            assert(away::detail::gate.Waiting() == 0);

            // Held (the screen off, nobody else in the game): the worker stops at its next pop and stays.
            away::Enter(true, true, away::detail::SteadyNs());
            assert(away::Current() == away::Action::Hold);
            assert(Within([] { return away::detail::gate.Waiting() == 1; }) && "a held game holds its worker");
            const uint64_t at = g_pops.load();
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            assert(g_pops.load() == at && "a held worker pops no more");
            assert(away::detail::gate.Waiting() == 1);

            // A thread that helps with batches while it waits (once 1) is not held by the pop: one pop, and it returns.
            {
                PPCContext ctx{};
                ctx.r5.u32 = 1;
                GUEST_FUNC(T_JQ_Run)(ctx, guest::Base());
                assert(g_pops.load() == at + 1 && "a helper pops once, held or not");
                assert(away::detail::gate.Waiting() == 1 && "a helper does not wait at the gate");
            }

            // Back: it pops again.
            away::Enter(false, false, 0);
            assert(Within([at] { return g_pops.load() > at + 100; }) && "a worker pops again when the game is back");
            assert(away::detail::gate.Waiting() == 0);
        }

        // Held a second time, and the worker started while the game is held: it stops at its first pop.
        Front();
        away::Enter(true, true, away::detail::SteadyNs());
        {
            Worker worker;
            assert(Within([] { return away::detail::gate.Waiting() == 1; }) && "a worker started in a held game holds at once");
        }
        Front();

        // Kept for the others (a match with players in it, the screen off): the worker is what the match needs, and goes on.
        away::NoteHosting(true);
        away::NoteSessions(true);
        away::NoteOthersHeard();
        {
            Worker worker;
            assert(Within([] { return g_pops.load() > 100; }));
            away::Enter(true, true, away::detail::SteadyNs());
            assert(away::Current() == away::Action::Keep);
            const uint64_t at = g_pops.load();
            for (int i = 0; i < 6; i++)
            {
                away::NoteOthersHeard();
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
            }
            assert(g_pops.load() > at + 100 && "a kept game's worker pops");
            assert(away::detail::gate.Waiting() == 0 && "nothing of a kept game waits at the gate");
        }
        Front();
    }
    std::printf("job queue pop: ok\n");
    return 0;
}
