// A title's thread that waits for something that is signalled over and over, while the game is held.
//
// The pause gate (runtime/away.h) held a title's thread where its wait ran out of time, where it slept or yielded.
// A thread whose wait is signalled before any time runs out never reached it: Modern Warfare 2's `guest thread 4`
// (sub_82378378, the title's audio update) makes a waitable timer of 10 ms (due -100000, period 10) and waits on it
// for ever, and an AYN Thor with the screen off had it at 9% of a core in the menus and in a level (the runtime's
// timer thread signals the timer every 10 ms whatever the gate does). The wait imports (runtime/kernel/
// sync_objects.cpp) now hold their thread after every wait while the game is held.
//
// Here the real imports run against a fake guest: a thread that makes the timer as the title does and waits on it
// (for ever, and together with a stop event as XAudio2's mixer does), a thread that waits for an event another
// thread sets every millisecond, and a thread whose wait runs out of time every 5 ms (what the gate held before).
// Each goes through front (it goes on), held (it stops, and the gate counts it), back (it goes on) and kept for the
// others (a match with players in it, the screen off: it goes on, nothing waits at the gate).
// sync_objects.cpp defines the watchdog's listing of blocked threads, which the fake guest stubs out: the stub is renamed here.
#define ReportWaits FakeReportWaits
#include "tests/fake_guest.h"
#undef ReportWaits
#include "tests/fake_crash.h"
#include "runtime/away.h"
#include "runtime/pacing_trace.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <thread>

PPC_FUNC(__imp__NtCreateTimer);
PPC_FUNC(__imp__NtSetTimerEx);
PPC_FUNC(__imp__NtCancelTimer);
PPC_FUNC(__imp__NtCreateEvent);
PPC_FUNC(__imp__NtSetEvent);
PPC_FUNC(__imp__NtWaitForSingleObjectEx);
PPC_FUNC(__imp__NtWaitForMultipleObjectsEx);

using namespace kernel;
using Clock = std::chrono::steady_clock;

// What sync_objects.cpp takes from the rest of the kernel: no APC is ever queued here.
bool kernel::DeliverUserApcs(const PPCContext&) { return false; }

#if MW2_DIAGNOSTICS
namespace pacing
{
    bool On() { return false; }
    void Note(Event, uint32_t) {}
    void NoteCallers(uint32_t) {}
}
#endif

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

    void Front()
    {
        away::Enter(false, false, 0);
        away::detail::othersHeardNs.store(0);
        away::NoteHosting(false);
        away::NoteSessions(false);
    }

    struct Wakes
    {
        std::atomic<uint64_t> wakes{ 0 };          // waits that came back and went on to their work
        std::atomic<bool> stop{ false };
    };

    // The imports as a guest thread calls them: arguments in the context's registers, the rest in guest memory.
    uint32_t Create(PPCContext& ctx, uint32_t scratch, bool timer, bool synchronization)
    {
        ctx.r3.u32 = scratch;
        ctx.r4.u32 = 0;
        ctx.r5.u32 = synchronization ? 1 : 0;
        ctx.r6.u32 = 0;
        (timer ? __imp__NtCreateTimer : __imp__NtCreateEvent)(ctx, guest::Base());
        return *GuestPtr<be32>(scratch);
    }

    void SignalEvent(uint32_t handle)
    {
        PPCContext ctx{};
        ctx.r3.u32 = handle;
        ctx.r4.u32 = 0;
        __imp__NtSetEvent(ctx, guest::Base());
    }

    // The title's audio update: a timer of 10 ms, then wait and work for ever. `withStop` waits on the timer and a
    // stop event together (wait for any), as XAudio2's mixer waits for "done" or "stop".
    void TimerLoop(Wakes& c, uint32_t stopEvent, bool withStop)
    {
        PPCContext ctx{};
        const uint32_t scratch = AllocateGuest(64, 16);
        const uint32_t timer = Create(ctx, scratch, true, true);
        *GuestPtr<be64>(scratch + 8) = uint64_t(int64_t(-100000));       // due: 10 ms from now (relative, in 100 ns)
        ctx.r3.u32 = timer;
        ctx.r4.u32 = scratch + 8;
        ctx.r5.u32 = 0;
        ctx.r6.u32 = 0;
        ctx.r7.u32 = 0;
        ctx.r8.u32 = 0;
        ctx.r9.u32 = 10;                                                  // period: 10 ms
        __imp__NtSetTimerEx(ctx, guest::Base());
        *GuestPtr<be32>(scratch + 16) = timer;
        *GuestPtr<be32>(scratch + 20) = stopEvent;
        while (!c.stop.load())
        {
            if (withStop)
            {
                ctx.r3.u32 = 2;
                ctx.r4.u32 = scratch + 16;
                ctx.r5.u32 = 1;                                           // for any
                ctx.r6.u32 = 0;
                ctx.r7.u32 = 0;
                ctx.r8.u32 = 0;                                           // no timeout: for ever
                __imp__NtWaitForMultipleObjectsEx(ctx, guest::Base());
                if (ctx.r3.u32 == 1) break;
            }
            else
            {
                ctx.r3.u32 = timer;
                ctx.r4.u32 = 0;
                ctx.r5.u32 = 0;
                ctx.r6.u32 = 0;                                           // no timeout: for ever
                __imp__NtWaitForSingleObjectEx(ctx, guest::Base());
            }
            c.wakes.fetch_add(1);
        }
        ctx.r3.u32 = timer;
        ctx.r4.u32 = 0;
        __imp__NtCancelTimer(ctx, guest::Base());
    }

    // A consumer of an event that another thread sets every millisecond (a job queue's "work" event, say), or
    // one that waits on an event nothing sets for 5 ms at a time and finds it unsignalled.
    void EventLoop(Wakes& c, uint32_t event, bool timedOut)
    {
        PPCContext ctx{};
        const uint32_t scratch = AllocateGuest(16, 16);
        *GuestPtr<be64>(scratch) = uint64_t(int64_t(-50000));             // 5 ms
        while (!c.stop.load())
        {
            ctx.r3.u32 = event;
            ctx.r4.u32 = 0;
            ctx.r5.u32 = 0;
            ctx.r6.u32 = timedOut ? scratch : 0;
            __imp__NtWaitForSingleObjectEx(ctx, guest::Base());
            c.wakes.fetch_add(1);
        }
    }

    // One thread through front, held, back and kept.
    void Case(const char* what, Wakes& c, std::thread& thread)
    {
        std::printf("-- %s\n", what);
        assert(Within([&] { return c.wakes.load() > 20; }) && "in front the thread goes on");
        assert(away::detail::gate.Waiting() == 0);

        // Held (the screen off, nobody else in the game): the thread stops after the wait it was in, and stays.
        away::Enter(true, true, away::detail::SteadyNs());
        assert(away::Current() == away::Action::Hold);
        assert(Within([] { return away::detail::gate.Waiting() == 1; }) && "a held game holds the thread");
        const uint64_t at = c.wakes.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        assert(c.wakes.load() == at && "a held thread goes on no more");
        assert(away::detail::gate.Waiting() == 1);

        // Back: it goes on.
        away::Enter(false, false, 0);
        assert(Within([&] { return c.wakes.load() > at + 20; }) && "the thread goes on when the game is back");
        assert(away::detail::gate.Waiting() == 0);

        // Kept for the others (a match with players in it, the screen off): what the match needs goes on.
        Front();
        away::NoteHosting(true);
        away::NoteSessions(true);
        away::NoteOthersHeard();
        away::Enter(true, true, away::detail::SteadyNs());
        assert(away::Current() == away::Action::Keep);
        const uint64_t kept = c.wakes.load();
        for (int i = 0; i < 12; i++)
        {
            away::NoteOthersHeard();
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        assert(c.wakes.load() > kept + 10 && "a kept game's thread goes on");
        assert(away::detail::gate.Waiting() == 0 && "nothing of a kept game waits at the gate");

        Front();
        c.stop.store(true);
        away::Enter(false, false, 0);                                      // whoever is held goes
        thread.join();
    }
}

int main()
{
    PPCContext ctx{};
    const uint32_t scratch = AllocateGuest(16, 16);

    {
        Front();
        Wakes c;
        std::thread t([&] { TimerLoop(c, 0, false); });
        Case("a waitable timer of 10 ms, waited on for ever (Modern Warfare 2's audio update)", c, t);
    }
    {
        Front();
        Wakes c;
        const uint32_t stop = Create(ctx, scratch, false, false);          // a notification event: the stop
        std::thread t([&] { TimerLoop(c, stop, true); });
        Case("the same timer and a stop event, wait for any (XAudio2's mixer)", c, t);
    }
    {
        Front();
        Wakes c;
        const uint32_t event = Create(ctx, scratch, false, true);          // a synchronization event
        std::atomic<bool> setting{ true };
        std::thread setter([&] { while (setting.load()) { SignalEvent(event); std::this_thread::sleep_for(std::chrono::milliseconds(1)); } });
        std::thread t([&] { EventLoop(c, event, false); });
        Case("an event another thread sets every millisecond, waited on for ever", c, t);
        setting.store(false);
        setter.join();
    }
    {
        Front();
        Wakes c;
        const uint32_t event = Create(ctx, scratch, false, true);          // nothing sets it
        std::thread t([&] { EventLoop(c, event, true); });
        Case("an event nothing sets, waited on for 5 ms at a time (what the gate held before)", c, t);
    }
    Front();
    std::printf("kernel wait hold: ok\n");
    return 0;
}
