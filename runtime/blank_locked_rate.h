// D3D's frames-a-second counter as the console reads it.
//
// The console's D3D times each swap from the one before it and answers
// D3DCOUNTER_FRAMESPERSECOND with one over that time. A swap there waits for
// the display's blank, so the time is a whole number of blanks and the
// counter reads 60, 30 or 20: a title that asks "below 59?" is asking whether
// the last frame missed its blank. World at War and Black Ops ask just that
// before they thin their effects out (runtime/effect_limit.cpp).
//
// Here the title's swaps come when the host's scheduler lets its thread run:
// at a steady 60 the times it measures lie between 15 and 19 ms, and the
// counter read under 59 in two frames of five (Windows, an RTX 5080), on in
// one frame and off in the next. So the time is taken in whole blanks, as
// the console has it: a frame that comes within a quarter of a blank after a
// blank belongs to that blank. A frame of 25 ms, three blanks of a 120 Hz
// display, is a blank late, as it would be on the console.
//
// A rate of 60 and above is left as measured: no console frame is that
// short, and a display faster than the console's shows more frames than 60.
#pragma once

#include <cmath>

namespace blank_locked
{
    // The console's blanks a second (59.94 on NTSC; the titles' own
    // thresholds are whole numbers below it).
    constexpr double kBlanksASecond = 60.0;
    // How far past a blank, in blanks, a frame may come and still be that
    // blank's.
    constexpr double kLate = 0.25;
    // And how far where that reads it a blank earlier than the frame before
    // it was read: a tenth. A run held to 45 frames a second (22.2 ms) has
    // frames of 20.4 ms among its 24.1 ms ones, a wake-up's error apart as
    // the frames of a steady 60 are, and by the quarter alone the short ones
    // read 60 among the 30s: the title's "under 59?" answered no in one
    // frame and yes in the next, which is what this header is there to stop.
    // So 60 gives way to 30 over 20.83 ms and comes back at 18.33 ms and
    // under: a run at 45 reads a steady 30, a steady 60 never leaves 60, and
    // a frame that missed a blank costs that frame.
    constexpr double kEarlier = 0.1;

    // The blanks of a frame the counter read `rate` for: one for 60 and
    // above, and where there was no frame.
    inline double Blanks(double rate)
    {
        return rate > 0.0 && rate < kBlanksASecond ? std::round(kBlanksASecond / rate) : 1.0;
    }

    // The frames a second the console's counter reads for a frame the title
    // measured at `measured` a second, where it read `before` for the frame
    // before it (0: there was none).
    inline double Rate(double measured, double before = 0.0)
    {
        if (!(measured > 0.0) || measured >= kBlanksASecond) return measured;
        const double took = kBlanksASecond / measured;
        double blanks = std::ceil(took - kLate);
        if (blanks < Blanks(before)) blanks = std::ceil(took - kEarlier);
        return kBlanksASecond / (blanks < 1.0 ? 1.0 : blanks);
    }
}
