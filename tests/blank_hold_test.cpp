// The blank timer's rule while the game is away (runtime/gpu/blank_hold.h,
// gpu.cpp's VBlankWorker): it stops only once every swap the title made has
// had the blanks that flip it. Black Ops III's render thread (2_Backend) waits
// for its last swap's flip by polling D3D's pending-swap count in guest code,
// which no kernel call holds: with the blanks stopped at once it spun at a
// whole core in the background. Here a render thread that spins the same way
// and a blank timer that retires its swaps as D3D's interrupt handler does
// are both held at the gate (runtime/away.h) once it closes, go on when it
// opens, and with other players heard neither is held.
#include "away.h"
#include "gpu/blank_hold.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <chrono>
#include <thread>

namespace
{
    using Clock = std::chrono::steady_clock;

    // Until `test` holds, or two seconds have passed.
    template <typename Test>
    bool Within(Test test)
    {
        const auto deadline = Clock::now() + std::chrono::seconds(2);
        while (!test())
        {
            if (Clock::now() > deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    // A title's render thread and the runtime's blank timer.
    struct Title
    {
        std::atomic<uint64_t> issued{ 0 }, retired{ 0 };   // D3D's swaps made and flipped
        std::atomic<uint64_t> swaps{ 0 };                  // the runtime's VdSwap count
        std::atomic<uint64_t> spins{ 0 }, frames{ 0 }, blanks{ 0 };
        std::atomic<bool> running{ true };
        std::thread render, timer;

        Title()
        {
            render = std::thread([this] {
                while (running)
                {
                    // sub_82478270: no new frame while a swap waits for its flip,
                    // and nothing in the wait the gate could hold.
                    while (running && retired.load() != issued.load()) spins++;
                    issued++;
                    swaps++;          // VdSwap ...
                    frames++;
                    away::WaitWhilePaused();   // ... and the frame loop held there
                    if (away::Paused()) away::PaceWhileAway();
                }
            });
            timer = std::thread([this] {
                BlankHold hold;
                uint64_t executed = 0;   // swaps whose packet the ring consumer ran
                while (running)
                {
                    if (hold.Flipped(swaps.load())) away::WaitWhilePaused();
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    const uint64_t made = swaps.load();
                    const bool ringRead = executed == issued.load();
                    // D3D's handler flips what was executed before the blank;
                    // the consumer runs what came since after it.
                    retired.store(executed);
                    executed = issued.load();
                    blanks++;
                    hold.Raised(made, ringRead);
                }
            });
        }

        void Stop()
        {
            running = false;
            away::Release();
            render.join();
            timer.join();
        }
    };
}

int main()
{
    // The rule alone: four blanks after the last swap, with its packet
    // executed, and none counted before it or with the ring unread.
    {
        BlankHold hold;
        assert(!hold.Flipped(0));
        for (uint32_t i = 0; i < BlankHold::kBlanks; i++)
        {
            assert(!hold.Flipped(0));
            hold.Raised(0, true);
        }
        assert(hold.Flipped(0));
        // A swap since the last blank: not flipped. The blank that first sees
        // it may have come before its packet was executed, so the count
        // starts at the one after.
        assert(!hold.Flipped(1));
        hold.Raised(1, true);
        assert(!hold.Flipped(1));
        for (uint32_t i = 0; i < BlankHold::kBlanks; i++)
        {
            assert(!hold.Flipped(1));
            hold.Raised(1, true);
        }
        assert(hold.Flipped(1));
        // The ring not read to its end: the count starts again.
        hold.Raised(1, false);
        assert(!hold.Flipped(1));
        for (uint32_t i = 0; i < BlankHold::kBlanks; i++) hold.Raised(1, true);
        assert(hold.Flipped(1));
    }

    // Away: the render thread gets its flip, makes its next frame and is held
    // at VdSwap, and then the timer stops; neither spins. Back: both go on.
    {
        Title title;
        assert(Within([&] { return title.frames > 20; }));
        // While the render thread polls for its last swap's flip, as Black
        // Ops III's was when the app left the front.
        const uint64_t before = title.frames;
        assert(Within([&] { return title.frames > before; }));
        const uint64_t polled = title.spins;
        assert(Within([&] { return title.spins > polled; }));
        away::detail::gate.Close();
        assert(Within([&] { return away::detail::gate.Waiting() == 2; }));
        const uint64_t spins = title.spins, frames = title.frames, blanks = title.blanks;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        assert(title.spins == spins && title.frames == frames && title.blanks == blanks);
        assert(title.retired == title.issued);   // the last frame's swap flipped before the timer stopped
        away::detail::gate.Open();
        assert(Within([&] { return title.frames > frames + 20; }));

        // Other players heard, in a session (the kernel's say, xam.cpp): the gate holds nobody, and
        // the frames go on ten a second (PaceWhileAway) with the blanks under them.
        away::NoteSessions(true);
        away::NoteOthersHeard();
        assert(away::OnlineWithOthers());
        away::detail::gate.Close();
        const uint64_t online = title.frames;
        std::this_thread::sleep_for(std::chrono::milliseconds(450));
        assert(away::detail::gate.Waiting() == 0);
        assert(title.frames > online && title.frames <= online + 6);
        away::detail::gate.Open();
        title.Stop();
    }
    return 0;
}
