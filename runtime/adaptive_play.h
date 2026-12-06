#pragma once
// Which interval between two frames the governor's window counts as play
// (runtime/adaptive.cpp), kept apart so that a test holds it
// (tests/adaptive_test.cpp).
//
// Play is one world frame after another. A game that was away between two of
// them (the app in the background, the screen off: the gate of away.h closed
// and the frame loop held in it, a minute or an hour) did not play at one frame
// in that time, and an interval that holds the spell counted as play says the
// device sustains a frame a minute: the governor gave up the frame rate to
// 30 a second on the first frame back, and took a minute of room to raise it
// again (an AYN Thor, Advanced Warfare, screen off for 60 s: "held to 30 frames
// a second, not 120: 10 s at 0 frames a second"). A game kept for other
// players while it is away runs ten frames a second that nobody draws, which
// say as little of what the device sustains.
//
// The frame loop is held in the gate, but the frames already on their way when
// it closes are finished after it has, and a frame taken while the game is
// away starts an interval like any other: the first frame back ends it with
// the gate open and the closings counted alike (an AYN Thor, Advanced Warfare's
// campaign, a 64 s screen-off: "held to 30 frames a second, not 120: 10 s at 2
// frames a second" 19 ms after the wake). An interval whose first frame was
// taken away is not play either.

#include <cstdint>

namespace adaptive
{
    // `spellsThen` and `spellsNow`: away::Spells() at the frame before and at
    // this one; `awayThen` and `awayNow`: away::Paused() at each of them.
    constexpr bool IntervalIsPlay(bool world, bool lastWasWorld, unsigned spellsThen, unsigned spellsNow, bool awayThen,
                                  bool awayNow)
    {
        return world && lastWasWorld && spellsThen == spellsNow && !awayThen && !awayNow;
    }
}
