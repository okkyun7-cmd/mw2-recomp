#pragma once
// Where a title's busy waits sleep unless a switch says otherwise.
//
// A console's title waits awake: it yields in a loop, polls an event that
// is not set, goes round Sleep(0) for the graphics chip's answer, pops a
// job it cannot finish yet and puts it back. Each of its threads has a
// hardware thread, so nothing is lost there. On a phone whose threads
// outnumber its fast cores the spin holds a core the threads with work
// stand ready for, and heats a chip whose clock is held down by the heat;
// the runtime can answer such a wait with a short sleep (kernel::Yield and
// kernel::Wait in kernel/objects.cpp, KeDelayExecutionThread in
// kernel/misc.cpp, jq_wait.cpp).
//
// A sleep is not the wait it stands in for. The spin sees what it waits for
// the moment it comes; the sleeper sees it when it wakes, up to the sleep's
// length and the system's lateness (its timer slack, 50 us for a foreground
// thread, and a busy core) afterwards. That is a gain where cores are short
// and a loss where they are not: Black Ops III's multiplayer came at 92.5
// frames a second on Windows with its yields sleeping against 101.7 without
// (title.h). So a title's waits sleep by default only on the class of
// device they were measured on, and are left awake on every other until it
// has been measured too:
//
//   T_POLL_YIELD, T_YIELD_SLEEP_US, T_JQ_WAIT_US        every device
//   T_SMALL_POLL_YIELD, T_SMALL_YIELD_SLEEP_US,
//   T_SMALL_JQ_WAIT_US                                  SmallDevice() alone
//
// A switch decides on any device: MW2_POLL_YIELD, MW2_YIELD_SLEEP_US,
// MW2_SLEEP0_YIELD, MW2_JQ_WAIT_US (docs/switches.md).
#include <cstdint>
#include <cstdlib>

namespace waits
{
    // What a switch's text says, or unset (null or empty) the title's own:
    // `onSmall` on a device of the class its waits were measured on,
    // `elsewhere` on every other. "0" is a value: the wait stays awake.
    inline uint64_t Pick(const char* asked, bool small, uint64_t onSmall, uint64_t elsewhere)
    {
        if (asked && *asked) return std::strtoull(asked, nullptr, 10);
        return small ? onSmall : elsewhere;
    }

    // The class of device the K56 contest's waits were measured on, in
    // December 2026: Android on a Mali of one or two shader cores by the
    // kernel's count (the K56: a Mali-G57 of one, beside two Cortex-A75 and
    // six Cortex-A55). The chip's own name, not MW2_SMALL_GPU, which the
    // app's Small graphics chip mode sets on any phone.
    bool SmallDevice();

    // This run's, each decided once and said in the log with the others.
    uint32_t YieldSleepUs();    // kernel::Yield: 0 yields every time
    uint32_t PollYield();       // kernel::Wait: 0, 1 or 2
    bool Sleep0Yields();        // KeDelayExecutionThread for no time
    uint32_t JqWaitUs();        // jq_wait.cpp: 0 never sleeps
}
