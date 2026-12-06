// What paces a limit (runtime/frame_rate.h): the console's blank at 60, at its
// half (30) and at its third (20), the display at its own rate, the limiter
// for the rest; and how many of the display's blanks a frame is shown for.
#include "frame_rate.h"

#include <cstdio>
#include <string>
#include <vector>

namespace
{
    int g_failures = 0;

    void Check(bool ok, const std::string& what)
    {
        if (ok) return;
        g_failures++;
        std::printf("FAILED: %s\n", what.c_str());
    }

    struct Case
    {
        uint32_t limit;
        double hz;
        uint32_t consoleBlanks;
        frame_rate::Pacing pacing;
        uint32_t blanksAFrame;
    };
}

int main()
{
    const Case cases[] = {
        { 60, 60.0, 1, frame_rate::kByConsole, 1 },
        { 30, 60.0, 2, frame_rate::kByConsole, 2 },
        { 20, 60.0, 3, frame_rate::kByConsole, 3 },
        // A K56's panel: 60.35 Hz by its blanks.
        { 20, 60.35, 3, frame_rate::kByConsole, 3 },
        { 30, 120.0, 2, frame_rate::kByConsole, 4 },
        { 20, 120.0, 3, frame_rate::kByConsole, 6 },
        // Neither a half nor a third of the console's 60: the limiter's.
        { 15, 60.0, 0, frame_rate::kByLimiter, 4 },
        { 25, 60.0, 0, frame_rate::kByLimiter, 2 },
        { 45, 60.0, 0, frame_rate::kByLimiter, 1 },
        { 120, 120.0, 0, frame_rate::kByDisplay, 1 },
        { 0, 60.0, 0, frame_rate::kByLimiter, 1 },
    };
    for (const Case& c : cases)
    {
        frame_rate::SetLimit(c.limit);
        frame_rate::SetDisplay(c.hz, 1e9 / c.hz);
        const std::string at = "limit " + std::to_string(c.limit) + " at " + std::to_string(c.hz) + " Hz: ";
        Check(frame_rate::ConsoleBlanks() == c.consoleBlanks,
              at + "console blanks " + std::to_string(frame_rate::ConsoleBlanks()));
        Check(frame_rate::Console() == (c.consoleBlanks != 0), at + "whether the console paces it");
#if !defined(AW_TITLE)
        Check(frame_rate::Mode() == c.pacing, at + "pacing " + std::to_string(int(frame_rate::Mode())));
#endif
        Check(frame_rate::BlanksAFrame() == c.blanksAFrame,
              at + "blanks a frame " + std::to_string(frame_rate::BlanksAFrame()));
    }
    // With no display the limit alone says how long a frame is shown.
    frame_rate::SetLimit(20);
    frame_rate::SetDisplay(0.0, 0.0);
    Check(frame_rate::BlanksAFrame() == 1, "no display: one blank a frame");
    Check(frame_rate::ConsoleBlanks() == 3, "no display: the console's third all the same");

    // The mode a limit is shown at (ModeRate), as the app asks the system for it (FrameRatesTest.kt): the surface
    // votes for this and not for the limit. 90 is the one that matters: on 60 and 120 Hz modes it is scored alike
    // by both (and a tie goes to the slower), where 120 is not.
    const std::vector<uint32_t> thor = { 60, 120 }, k56 = { 60 }, three = { 60, 90, 120 }, near = { 60, 118 };
    struct Mode { const std::vector<uint32_t>* modes; uint32_t asked, mode; };
    const Mode modes[] = {
        { &thor, 120, 120 }, { &thor, 90, 120 }, { &thor, 60, 60 }, { &thor, 45, 60 }, { &thor, 30, 60 },
        { &thor, 25, 60 }, { &thor, 20, 60 }, { &thor, 144, 144 }, { &thor, 0, 0 },
        { &k56, 60, 60 }, { &k56, 45, 60 }, { &k56, 30, 60 }, { &k56, 90, 90 }, { &k56, 120, 120 },
        { &three, 90, 90 }, { &three, 120, 120 }, { &three, 45, 90 }, { &three, 60, 60 }, { &three, 30, 60 },
        // A panel that calls itself 120 and runs at 118.4 (the rounded 118): 3% under counts, as Mode() does.
        { &near, 120, 118 }, { &near, 90, 118 }, { &near, 60, 60 },
    };
    for (const Mode& m : modes)
        Check(frame_rate::ModeRate(m.asked, *m.modes) == m.mode,
              "mode for a limit of " + std::to_string(m.asked) + " among " + std::to_string(m.modes->size()) + " modes: "
                  + std::to_string(frame_rate::ModeRate(m.asked, *m.modes)));
    // No modes given: the limit is its own mode.
    Check(frame_rate::ModeRate(90, {}) == 90, "no modes: the limit");

    if (g_failures) std::printf("%d checks failed\n", g_failures);
    else std::printf("frame-rate: ok\n");
    return g_failures ? 1 : 0;
}
