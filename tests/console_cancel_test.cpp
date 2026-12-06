// console::Cancel (runtime/console_queue.cpp): the leave the away bound queues is `disconnect`
// through console::RunNow, and the title takes it up at its next input poll. A title that is
// loading a level or playing a movie polls none, so the command can still be waiting when the
// player comes back; away.h's Enter then takes it back. What Cancel must not do: touch a command
// of another text, one the pump already took, or one of MW2_CONSOLE's script.
#include "runtime/console.h"
#include "runtime/console_queue.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <string>

int main()
{
    std::string text;
    bool placed = true;

    // Nothing queued: nothing to take back, and nothing comes out.
    assert(console::Cancel("disconnect") == 0);
    assert(!console::Take(text, placed));

    // One waiting, taken back: the pump never sees it (the stale command that dropped a player who was back).
    console::RunNow("disconnect");
    assert(console::Cancel("disconnect") == 1);
    assert(!console::Take(text, placed));

    // Two of the text and another one between: only the text goes, the other is still taken, in its turn.
    console::RunNow("disconnect");
    console::RunNow("viewpos");
    console::RunNow("disconnect");
    assert(console::Cancel("disconnect") == 2);
    assert(console::Take(text, placed) && text == "viewpos" && !placed);
    assert(!console::Take(text, placed));

    // A text that is only part of another one is another one.
    console::RunNow("disconnect now");
    assert(console::Cancel("disconnect") == 0);
    assert(console::Take(text, placed) && text == "disconnect now");

    // One the pump already took is run: it cannot be taken back, and a second Cancel finds nothing.
    console::RunNow("disconnect");
    assert(console::Take(text, placed) && text == "disconnect");
    assert(console::Cancel("disconnect") == 0);

    // The next spell queues its own, and it is taken as ever.
    console::RunNow("disconnect");
    assert(console::Take(text, placed) && text == "disconnect" && !placed);
    assert(!console::Take(text, placed));

    std::puts("console-cancel-test ok");
    return 0;
}
