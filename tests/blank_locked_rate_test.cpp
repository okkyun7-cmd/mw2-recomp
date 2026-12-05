// D3D's frames-a-second counter in whole blanks (runtime/blank_locked_rate.h):
//
//   * the times a title measured between its swaps at a steady 60, 15 to
//     19 ms, all read 60, so "under 59?" is answered the same in every frame;
//   * a frame a quarter of a blank past its blank is still that blank's, one
//     later than that is a blank late: 30, then 20;
//   * a frame that missed one blank of a 120 Hz display (16.7 ms) is a frame
//     of the console's 60, one that missed two (25 ms) is late;
//   * a steady 30 (a player's cap, a phone that draws no more) reads 30 in
//     every frame, and a phone at 12 to 25 frames a second reads 30, 20, 15,
//     12 or 10 and never 59 or more: the title's answer to "under 59?" is the
//     same in every frame there too, as on a console that dropped to 30;
//   * 60 and above is left as measured, and so is a counter that has no
//     frame yet (0).
//   * the frame before: a frame is read a blank earlier than the one before
//     it only within a tenth of a blank. A run held to 45 frames a second
//     (22.2 ms, with the wake-up's error a steady 60 was measured with) reads
//     30 in every frame, where the quarter alone reads 60 in the short ones;
//     a steady 60 never leaves 60; a frame that missed its blank reads 30 in
//     that frame, and the frames after it 60 again from the first of
//     18.33 ms or under (within four frames in every case here); a 120 Hz
//     display's frames and a limit of 90 read as measured whatever came
//     before.
#include "blank_locked_rate.h"

#include <cstdint>
#include <cstdio>
#include <string>

namespace
{
    int g_failures = 0;
    int g_checks = 0;

    void Check(bool ok, const std::string& what)
    {
        g_checks++;
        if (ok) return;
        g_failures++;
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    }

    // The rate a title's counter reads for a frame that took so many milliseconds.
    double Measured(double milliseconds) { return 1000.0 / milliseconds; }

    void Reads(double milliseconds, double rate)
    {
        const double given = blank_locked::Rate(Measured(milliseconds));
        char what[96];
        std::snprintf(what, sizeof what, "a frame of %.2f ms reads %.2f, not %.2f", milliseconds, rate, given);
        Check(given == rate, what);
    }

    // The same with what the frame before it read.
    void ReadsAfter(double before, double milliseconds, double rate)
    {
        const double given = blank_locked::Rate(Measured(milliseconds), before);
        char what[112];
        std::snprintf(what, sizeof what, "after %.2f a frame of %.2f ms reads %.2f, not %.2f", before, milliseconds,
                      rate, given);
        Check(given == rate, what);
    }

    // A wake-up's error: the frames of a steady 60 a title measured on
    // Windows were 14.9 to 18.6 ms, from 1.8 ms short of the blank's 16.7 to
    // 1.9 ms long. The same numbers from the same seed.
    struct Spread
    {
        uint32_t state;
        double Next()
        {
            state = state * 1664525u + 1013904223u;
            return -1.8 + 3.7 * double(state >> 8) / 16777216.0;
        }
    };

    // Frames of `period` ms each with that error, read one after the other
    // from `before`; and each with no frame before it, as the quarter alone
    // reads (`plain`).
    struct Read
    {
        int at60 = 0, at30 = 0, others = 0, changes = 0;
        int plainAt60 = 0, plainChanges = 0;
    };
    Read Run(double period, int frames, double before, uint32_t seed)
    {
        Spread spread{ seed };
        Read read;
        bool have = false, under = false, plainUnder = false;
        for (int i = 0; i < frames; i++)
        {
            const double measured = Measured(period + spread.Next());
            const double given = blank_locked::Rate(measured, before), plain = blank_locked::Rate(measured);
            read.at60 += given >= 59.0;
            read.at30 += given == 30.0;
            read.others += given < 59.0 && given != 30.0;
            read.plainAt60 += plain >= 59.0;
            if (have)
            {
                read.changes += (given < 59.0) != under;
                read.plainChanges += (plain < 59.0) != plainUnder;
            }
            have = true;
            under = given < 59.0;
            plainUnder = plain < 59.0;
            before = given;
        }
        return read;
    }
}

int main()
{
    // A steady 60 as the title measured it on Windows: 14.9 ms to 18.6 ms.
    for (double ms = 14.9; ms <= 18.6; ms += 0.1)
        Check(blank_locked::Rate(Measured(ms)) >= 59.0, "a frame of " + std::to_string(ms) + " ms keeps 60");
    Reads(16.95, 60.0);     // 58.997 as measured: the title's "under 59"
    Reads(18.7, 60.0);
    // A quarter of a blank past the blank (20.83 ms) and no further.
    Reads(20.8, 60.0);
    Reads(20.9, 30.0);
    Reads(33.3, 30.0);
    Reads(37.4, 30.0);
    Reads(37.6, 20.0);
    Reads(50.0, 20.0);
    Reads(100.0, 10.0);
    // A 120 Hz display: its blanks are 8.33 ms apart.
    Reads(16.67 + 0.7, 60.0);
    Reads(25.0, 30.0);
    // A steady 30 as a title measures it, two blanks with the same wake-up
    // error either way: 30 in every frame.
    for (double ms = 31.3; ms <= 35.4; ms += 0.1)
        Check(blank_locked::Rate(Measured(ms)) == 30.0, "a frame of " + std::to_string(ms) + " ms reads 30");
    // A phone at 12 to 25 frames a second (40 to 83 ms): whole blanks, and
    // under 59 in every frame.
    for (double ms = 40.0; ms <= 83.4; ms += 0.1)
    {
        const double given = blank_locked::Rate(Measured(ms));
        Check(given < 59.0 && given <= 30.0 && given >= 10.0, "a frame of " + std::to_string(ms) + " ms is under 59");
    }
    Reads(41.0, 20.0);
    Reads(66.7, 15.0);
    Reads(83.3, 12.0);
    // Left as measured.
    Check(blank_locked::Rate(60.0) == 60.0, "60 is 60");
    Check(blank_locked::Rate(Measured(8.3)) == Measured(8.3), "a frame of a 120 Hz display reads as measured");
    Check(blank_locked::Rate(62.9) == 62.9, "a short frame at 60 reads as measured");
    Check(blank_locked::Rate(0.0) == 0.0, "no frame yet reads 0");
    // Every rate under 60: a whole number of blanks, the one the frame's
    // time is no more than a quarter of a blank past and more than a quarter
    // past the one before.
    for (double rate = 1.0; rate < 60.0; rate += 0.25)
    {
        const double given = blank_locked::Rate(rate);
        const double blanks = 60.0 / given, took = 60.0 / rate;
        Check(std::fabs(blanks - std::round(blanks)) < 1e-9, "a whole number of blanks at " + std::to_string(rate));
        Check(took <= blanks + 0.25 + 1e-9 && took > blanks - 0.75 - 1e-9,
              "the blank the frame belongs to at " + std::to_string(rate));
    }

    // The frame before. A run held to 45 frames a second, 22.2 ms a frame
    // with a wake-up's error: 30 in every one of 600 frames, where the
    // quarter alone reads 60 in the short ones and changes its answer.
    for (uint32_t seed = 1; seed <= 8; seed++)
    {
        const std::string of = ", seed " + std::to_string(seed);
        const Read read = Run(1000.0 / 45.0, 600, 30.0, seed);
        Check(read.at30 == 600 && read.changes == 0, "a limit of 45 reads 30 in each of 600 frames" + of);
        Check(read.plainAt60 > 0 && read.plainChanges > 0, "which the quarter alone does not" + of);
        // From no frame at all: 60 until the first frame over 20.83 ms, and
        // 30 from there on.
        const Read cold = Run(1000.0 / 45.0, 600, 0.0, seed);
        Check(cold.changes <= 1 && cold.others == 0 && cold.at30 >= 590, "a limit of 45 settles at 30 from its start" + of);
    }
    // Long and short in turn, the worst of it.
    {
        double before = 30.0;
        bool steady = true;
        for (int i = 0; i < 600; i++)
        {
            before = blank_locked::Rate(Measured(i % 2 ? 20.4 : 24.1), before);
            steady = steady && before == 30.0;
        }
        Check(steady, "frames of 24.1 ms and 20.4 ms in turn read 30 throughout");
    }
    // A steady 60 never leaves 60, and neither does a faster run: a limit of
    // 90 and a 120 Hz display, whose frames read as measured.
    for (uint32_t seed = 1; seed <= 8; seed++)
        for (const double rate : { 60.0, 90.0, 120.0 })
        {
            const Read read = Run(1000.0 / rate, 600, 0.0, seed);
            Check(read.at60 == 600 && read.changes == 0,
                  "a steady " + std::to_string(int(rate)) + " keeps 60 in each of 600 frames, seed " + std::to_string(seed));
        }
    for (const double before : { 0.0, 60.0, 30.0, 20.0 })
    {
        Check(blank_locked::Rate(Measured(8.33), before) == Measured(8.33),
              "a frame of a 120 Hz display reads as measured after " + std::to_string(before));
        Check(blank_locked::Rate(90.0, before) == 90.0, "a limit of 90 reads 90 after " + std::to_string(before));
    }
    // A frame that missed its blank reads 30 in that frame; the one after it
    // reads 60 again at 18.33 ms and under, and 30 still over that.
    ReadsAfter(60.0, 33.3, 30.0);
    ReadsAfter(30.0, 16.7, 60.0);
    ReadsAfter(30.0, 18.3, 60.0);
    ReadsAfter(30.0, 18.4, 30.0);
    ReadsAfter(30.0, 20.8, 30.0);
    ReadsAfter(60.0, 20.8, 60.0);
    ReadsAfter(60.0, 18.4, 60.0);
    // Three blanks of a 120 Hz display are a blank of the console's late,
    // and two of them its 60 again.
    ReadsAfter(120.0, 25.0, 30.0);
    ReadsAfter(30.0, 16.67, 60.0);
    // From 20: 30 within a tenth of the second blank, 60 within a tenth of
    // the first, and a frame of 50 a second is 30 and not 60.
    ReadsAfter(30.0, 50.0, 20.0);
    ReadsAfter(20.0, 34.9, 30.0);
    ReadsAfter(20.0, 36.0, 20.0);
    ReadsAfter(20.0, 20.0, 30.0);
    ReadsAfter(20.0, 16.7, 60.0);
    // A fall to 30 and the way back with the wake-up's error: the fall in
    // its first frame, the return within four (the first frame of 18.33 ms
    // or under, which fifteen in sixteen are).
    {
        int longest = 0, atOnce = 0;
        for (uint32_t seed = 1; seed <= 200; seed++)
        {
            Spread spread{ seed * 7919u };
            double before = blank_locked::Rate(Measured(33.3 + spread.Next()), 60.0);
            Check(before == 30.0, "a fall to 30 is read in its first frame, seed " + std::to_string(seed));
            int frames = 0;
            do before = blank_locked::Rate(Measured(1000.0 / 60.0 + spread.Next()), before);
            while (++frames < 16 && before < 59.0);
            longest = frames > longest ? frames : longest;
            atOnce += frames == 1;
        }
        Check(longest <= 4, "the return to 60 is read within four frames: " + std::to_string(longest));
        Check(atOnce >= 170, "and in the first frame in most: " + std::to_string(atOnce) + " of 200");
    }
    // Whatever the frame before read: a whole number of blanks, the
    // quarter's or the next, the next only where the quarter's is earlier
    // than the frame before and the frame is over a tenth past it; and the
    // same answer when it is asked again in the frame.
    for (const double before : { 0.0, 120.0, 60.0, 30.0, 20.0, 15.0, 12.0, 10.0 })
        for (double rate = 1.0; rate < 60.0; rate += 0.25)
        {
            const double given = blank_locked::Rate(rate, before);
            const double blanks = 60.0 / given, quarter = 60.0 / blank_locked::Rate(rate), took = 60.0 / rate;
            const std::string at = " at " + std::to_string(rate) + " after " + std::to_string(before);
            Check(std::fabs(blanks - std::round(blanks)) < 1e-9, "a whole number of blanks" + at);
            const bool held = quarter < blank_locked::Blanks(before) && took > quarter + 0.1;
            Check(std::fabs(blanks - (held ? quarter + 1.0 : quarter)) < 1e-9, "the quarter's blank or the next" + at);
            Check(blank_locked::Rate(rate, given) == given, "asked again in the frame, the same" + at);
        }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
