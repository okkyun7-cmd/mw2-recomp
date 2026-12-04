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
#include "blank_locked_rate.h"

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

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
