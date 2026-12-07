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
//   T_SMALL_JQ_WAIT_US                                  SmallDevice() alone,
//                                                       and every device while
//                                                       the game is away
//
// A game that is away is the other case. With the screen off or another app
// in front and other players in the game (away.h: kept), the title is paced
// to ten frames a second and nothing it draws is drawn: there is no frame
// rate for a sleep to cost, and a spin holds its core for the whole of every
// hundred milliseconds between two frames, for as long as the match is kept
// (600 s unless MW2_AWAY_KEEP says less). Black Ops' main thread, server
// and two job workers each took 95 to 98% of a core while it was kept dark
// on an AYN Thor, 397 to 401% in all, against 18 to 30% for the three other
// titles that were looked at (D:\recomp\ThorQueue21\report.md): the waits the
// title spins in are the ones measured on the K56 to sleep without a cost. So
// while the game is away every device is of the measured class for them, and
// in front each is as it was. A held game stops at the pause gate, which
// no wait of its gets past (kernel::HoldWhileAway), so this is the kept state.
//
// A switch decides on any device and in either state: MW2_POLL_YIELD,
// MW2_YIELD_SLEEP_US, MW2_SLEEP0_YIELD, MW2_JQ_WAIT_US (docs/switches.md).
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

    // What a title's waits do, all four answers.
    struct Set
    {
        uint32_t yieldSleepUs = 0;  // kernel::Yield: 0 yields every time
        uint32_t pollYield = 0;     // kernel::Wait: 0, 1 or 2
        bool sleep0 = false;        // KeDelayExecutionThread for no time
        uint32_t jqWaitUs = 0;      // jq_wait.cpp: 0 never sleeps
    };

    // The four switches' texts: null or empty is unset.
    struct Asked
    {
        const char* yieldSleepUs = nullptr;     // MW2_YIELD_SLEEP_US
        const char* pollYield = nullptr;        // MW2_POLL_YIELD
        const char* sleep0 = nullptr;           // MW2_SLEEP0_YIELD
        const char* jqWaitUs = nullptr;         // MW2_JQ_WAIT_US
    };

    // A title's own constants: its waits on the class of device they were
    // measured on (T_SMALL_*) and on every other (T_*).
    struct Title
    {
        Set measured;
        Set elsewhere;
    };

    // What a run's waits are, on a device of the measured class or not
    // (`small`), and while the game is away or in front (`away`): the
    // measured class's answers where the device is of it or the game is
    // away, the others' elsewhere, and a switch's number in every case.
    inline Set Choose(const Asked& asked, const Title& title, bool small, bool away)
    {
        const bool sleeps = small || away;
        Set made;
        made.yieldSleepUs = uint32_t(Pick(asked.yieldSleepUs, sleeps, title.measured.yieldSleepUs, title.elsewhere.yieldSleepUs));
        made.pollYield = uint32_t(Pick(asked.pollYield, sleeps, title.measured.pollYield, title.elsewhere.pollYield));
        made.sleep0 = Pick(asked.sleep0, sleeps, title.measured.sleep0, title.elsewhere.sleep0) != 0;
        made.jqWaitUs = uint32_t(Pick(asked.jqWaitUs, sleeps, title.measured.jqWaitUs, title.elsewhere.jqWaitUs));
        return made;
    }

    // The class of device the K56 contest's waits were measured on, in
    // December 2026: Android on a Mali of one or two shader cores by the
    // kernel's count (the K56: a Mali-G57 of one, beside two Cortex-A75 and
    // six Cortex-A55). The chip's own name, not MW2_SMALL_GPU, which the
    // app's Small graphics chip mode sets on any phone.
    bool SmallDevice();

    // This run's, each decided once for each of the two states (in front,
    // away: away.h) and said in the log with the others; the one asked for is
    // the state of the pause gate at the call.
    uint32_t YieldSleepUs();    // kernel::Yield: 0 yields every time
    uint32_t PollYield();       // kernel::Wait: 0, 1 or 2
    bool Sleep0Yields();        // KeDelayExecutionThread for no time
    uint32_t JqWaitUs();        // jq_wait.cpp: 0 never sleeps
}
