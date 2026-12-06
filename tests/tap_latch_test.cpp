// The rule that keeps a press shorter than a frame (runtime/tap_latch.h), on a clock the test sets: the pad's state is
// written as the app writes it and read as the title reads it, frame by frame.
//
//   * a button down and up between two reads is seen at the next read, once;
//   * held across three reads it is seen three times, and not a fourth;
//   * down, up, down between two reads ends down (one press); two taps between two reads are one;
//   * a trigger that crossed the point where it counts as pulled and fell back is seen once, at its peak;
//   * two reads within kSameRead (the title asking twice for one frame) are answered alike: the second does not
//     find the tap gone, and does not take the next one;
//   * Clear forgets a tap that was waiting; a source nothing reads (Write with remember false) leaves none;
//   * nothing is reported with no input.
#include "tap_latch.h"

#include <chrono>
#include <cstdio>

namespace
{
    using namespace std::chrono_literals;
    int g_checks = 0, g_failures = 0;

    void Check(bool ok, const char* what, int line)
    {
        g_checks++;
        if (ok) return;
        g_failures++;
        std::fprintf(stderr, "FAIL (line %d): %s\n", line, what);
    }
#define CHECK(x) Check((x), #x, __LINE__)

    // A pad and its clock; each Frame is a read 33 ms after the last (30 frames a second).
    struct Pad
    {
        tap_latch::Latch latch;
        tap_latch::Latch::Time now{ 1000s };

        void Set(uint16_t buttons, uint8_t lt = 0, uint8_t rt = 0) { latch.Write({ buttons, lt, rt }); }
        tap_latch::State Frame()
        {
            now += 33ms;
            return latch.Read(now);
        }
        tap_latch::State Again(std::chrono::microseconds later)
        {
            now += later;
            return latch.Read(now);
        }
    };
    constexpr uint16_t A = 0x1000, B = 0x2000;
}

int main()
{
    // Nothing in, nothing out.
    {
        Pad pad;
        for (int i = 0; i < 4; i++)
        {
            const auto state = pad.Frame();
            CHECK(state.buttons == 0 && state.leftTrigger == 0 && state.rightTrigger == 0);
        }
        pad.Set(0);
        CHECK(pad.Frame().buttons == 0);
    }
    // A press and a release between two reads: seen once.
    {
        Pad pad;
        pad.Set(A);
        pad.Set(0);
        CHECK(pad.Frame().buttons == A);
        CHECK(pad.Frame().buttons == 0);
        CHECK(pad.Frame().buttons == 0);
    }
    // Held across three reads: three, and not a fourth.
    {
        Pad pad;
        pad.Set(A);
        int seen = 0;
        for (int i = 0; i < 3; i++) seen += (pad.Frame().buttons & A) != 0;
        pad.Set(0);
        seen += (pad.Frame().buttons & A) != 0;
        seen += (pad.Frame().buttons & A) != 0;
        CHECK(seen == 3);
    }
    // Held, then let go between the third and fourth read after more state arrived while it was down: no stretch.
    {
        Pad pad;
        pad.Set(A);
        CHECK(pad.Frame().buttons == A);
        pad.Set(A, 0, 255);
        pad.Set(A, 0, 0);
        pad.Set(0);
        CHECK(pad.Frame().buttons == 0);
    }
    // Down, up, down: ends down and is one press; two taps between two reads are one.
    {
        Pad pad;
        pad.Set(A);
        pad.Set(0);
        pad.Set(A);
        CHECK(pad.Frame().buttons == A);
        CHECK(pad.Frame().buttons == A);
        pad.Set(0);
        CHECK(pad.Frame().buttons == 0);

        pad.Set(A);
        pad.Set(0);
        pad.Set(A);
        pad.Set(0);
        int seen = 0;
        for (int i = 0; i < 4; i++) seen += (pad.Frame().buttons & A) != 0;
        CHECK(seen == 1);
    }
    // Two buttons: one tapped, one held.
    {
        Pad pad;
        pad.Set(B);
        pad.Set(B | A);
        pad.Set(B);
        CHECK(pad.Frame().buttons == (A | B));
        CHECK(pad.Frame().buttons == B);
    }
    // Triggers.
    {
        Pad pad;
        pad.Set(0, 0, 255);
        pad.Set(0, 0, 0);
        auto state = pad.Frame();
        CHECK(state.rightTrigger == 255 && state.leftTrigger == 0);
        CHECK(pad.Frame().rightTrigger == 0);

        pad.Set(0, 255, 0);
        pad.Set(0, 0, 0);
        CHECK(pad.Frame().leftTrigger == 255);
        CHECK(pad.Frame().leftTrigger == 0);

        // Held across three reads: three.
        pad.Set(0, 0, 255);
        int seen = 0;
        for (int i = 0; i < 3; i++) seen += pad.Frame().rightTrigger == 255;
        pad.Set(0, 0, 0);
        seen += pad.Frame().rightTrigger != 0;
        CHECK(seen == 3);

        // Under the point: not a press. Through it and back: the peak, once.
        pad.Set(0, 0, tap_latch::kPulled);
        pad.Set(0, 0, 0);
        CHECK(pad.Frame().rightTrigger == 0);
        pad.Set(0, 0, 40);
        pad.Set(0, 0, 200);
        pad.Set(0, 0, 0);
        CHECK(pad.Frame().rightTrigger == 200);
        CHECK(pad.Frame().rightTrigger == 0);
        // Above the point at the read: as it is, with no peak from before the last read.
        pad.Set(0, 0, 255);
        CHECK(pad.Frame().rightTrigger == 255);
        pad.Set(0, 0, 100);
        CHECK(pad.Frame().rightTrigger == 100);
    }
    // Two reads in one frame: alike, and the next frame's tap is not taken by the second.
    {
        Pad pad;
        pad.Set(A);
        pad.Set(0);
        CHECK(pad.Frame().buttons == A);
        CHECK(pad.Again(300us).buttons == A);       // the second reader, in the same frame
        pad.Set(B);
        pad.Set(0);
        CHECK(pad.Again(300us).buttons == A);       // still the same frame's answer; B waits
        CHECK(pad.Frame().buttons == B);            // the next frame has it
        CHECK(pad.Again(300us).buttons == B);
        CHECK(pad.Frame().buttons == 0);
    }
    // A source that went away takes its waiting tap with it; one nothing was reading leaves none.
    {
        Pad pad;
        pad.Set(A);
        pad.Set(0);
        pad.latch.Clear();
        CHECK(pad.Frame().buttons == 0);
        pad.latch.Write({ A, 0, 255 }, false);
        pad.latch.Write({ 0, 0, 0 }, false);
        CHECK(pad.Frame().buttons == 0 && pad.Frame().rightTrigger == 0);
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
