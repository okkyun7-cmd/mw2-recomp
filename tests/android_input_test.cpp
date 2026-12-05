// The pad the title reads on Android (runtime/android/input.cpp), driven as the app drives it and read as the
// title reads it, on a host: the real file, with the log and the title's view stubbed.
//
// A press that begins and ends between two reads of the pad is a press (runtime/tap_latch.h):
//   * a tap between two reads is seen once, at the next read, and the read after is up;
//   * a button held across three reads is seen three times and not a fourth: nothing is stretched after it;
//   * a button that goes down, up and down again between two reads ends down, and two taps between two reads are one;
//   * a trigger is the same at the point where it counts as pulled; below it, nothing is seen;
//   * a physical pad goes through the same rule, user by user; one that is switched off or gone leaves no tap behind;
//   * the sticks are what they are at the read: a stick pushed and let go between two reads is not seen;
//   * with no input, nothing is reported.
// Before the latch these failed: a read gave the state at that moment, whatever came and went before it.
#include "android/android.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <thread>

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>

// What input.cpp needs and a desktop test does not have.
namespace mw2log { void AndroidWrite(char, const char*, ...) {} }
namespace mouse_look
{
    bool Taking() { return false; }
    void TurnExactly(float, float, long long) {}
    void StickIsTurn(bool) {}
    bool OwedStick(float&, float&) { return false; }
}

namespace
{
    using android::input::Pad;
    int g_checks = 0, g_failures = 0;

    void Check(bool ok, const char* what, int line)
    {
        g_checks++;
        if (ok) return;
        g_failures++;
        std::fprintf(stderr, "FAIL (line %d): %s\n", line, what);
    }
#define CHECK(x) Check((x), #x, __LINE__)

    constexpr uint16_t A = android::input::kA, B = android::input::kB, Up = android::input::kDpadUp;

    // One read of the pad as the title makes it, a frame after the last: a pause longer than the answer to a
    // second ask in the same frame (tap_latch.h's kSameRead).
    Pad Read(uint32_t user = 0)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        Pad pad;
        android::input::Poll(user, pad);
        return pad;
    }

    void Touch(uint16_t buttons, uint8_t lt = 0, uint8_t rt = 0, int16_t lx = 0, int16_t ly = 0)
    {
        Pad pad;
        pad.buttons = buttons;
        pad.leftTrigger = lt;
        pad.rightTrigger = rt;
        pad.leftX = lx;
        pad.leftY = ly;
        android::input::SetTouchPad(pad);
    }

    void HardwarePad(uint32_t user, uint16_t buttons, uint8_t rt = 0)
    {
        Pad pad;
        pad.buttons = buttons;
        pad.rightTrigger = rt;
        android::input::SetHardwarePad(user, pad);
    }

    // Nothing down and nothing owed: two reads that find the pad at rest.
    void Settle()
    {
        Touch(0);
        Read();
        Read();
    }
}

int main()
{
    // No input at all: the touch pad answers for user 0 with everything at rest, however often it is read.
    for (int i = 0; i < 3; i++)
    {
        const Pad pad = Read();
        CHECK(pad.buttons == 0 && pad.leftTrigger == 0 && pad.rightTrigger == 0);
        CHECK(pad.leftX == 0 && pad.leftY == 0 && pad.rightX == 0 && pad.rightY == 0);
    }
    Settle();
    for (int i = 0; i < 3; i++) CHECK(Read().buttons == 0);

    // A press and a release between two reads is seen once.
    Settle();
    Touch(A);
    Touch(0);
    CHECK(Read().buttons == A);
    CHECK(Read().buttons == 0);
    CHECK(Read().buttons == 0);

    // Held across three reads: seen three times, and not a fourth after the release.
    Settle();
    Touch(A);
    int seen = 0;
    for (int i = 0; i < 3; i++) seen += (Read().buttons & A) != 0;
    Touch(0);
    seen += (Read().buttons & A) != 0;
    seen += (Read().buttons & A) != 0;
    CHECK(seen == 3);

    // Released after a read that saw it held, with another state sent while it was down in between: still no
    // stretch (only a button's coming down is remembered).
    Settle();
    Touch(A);
    CHECK(Read().buttons == A);
    Touch(A, 0, 0, 100, 0);     // a finger moved on the stick while A was held
    Touch(0);
    CHECK(Read().buttons == 0);

    // Down, up and down again between two reads: it ends down, and is held until it is let go.
    Settle();
    Touch(A);
    Touch(0);
    Touch(A);
    CHECK(Read().buttons == A);
    CHECK(Read().buttons == A);
    Touch(0);
    CHECK(Read().buttons == 0);

    // Two taps between two reads are one.
    Settle();
    Touch(A);
    Touch(0);
    Touch(A);
    Touch(0);
    seen = 0;
    for (int i = 0; i < 4; i++) seen += (Read().buttons & A) != 0;
    CHECK(seen == 1);

    // Two buttons, one tapped between two reads and one held: each as it is.
    Settle();
    Touch(B);
    CHECK(Read().buttons == B);
    Touch(B | A);
    Touch(B);
    CHECK(Read().buttons == (B | A));
    CHECK(Read().buttons == B);
    Touch(0);
    CHECK(Read().buttons == 0);

    // The D-pad is buttons.
    Settle();
    Touch(Up);
    Touch(0);
    CHECK(Read().buttons == Up);
    CHECK(Read().buttons == 0);

    // The right trigger (fire): a pull and a release between two reads is seen once, at its strongest.
    Settle();
    Touch(0, 0, 255);
    Touch(0, 0, 0);
    Pad pad = Read();
    CHECK(pad.rightTrigger == 255 && pad.leftTrigger == 0);
    CHECK(Read().rightTrigger == 0);
    // The left trigger (aim) too.
    Touch(0, 255, 0);
    Touch(0, 0, 0);
    CHECK(Read().leftTrigger == 255);
    CHECK(Read().leftTrigger == 0);
    // Held across three reads: three, not four.
    Settle();
    Touch(0, 0, 255);
    seen = 0;
    for (int i = 0; i < 3; i++) seen += Read().rightTrigger == 255;
    Touch(0, 0, 0);
    seen += Read().rightTrigger != 0;
    seen += Read().rightTrigger != 0;
    CHECK(seen == 3);
    // A pull that did not reach the point where it counts is not seen; one that went through it is, at its peak.
    Settle();
    Touch(0, 0, 20);
    Touch(0, 0, 0);
    CHECK(Read().rightTrigger == 0);
    Touch(0, 0, 40);
    Touch(0, 0, 180);
    Touch(0, 0, 10);
    CHECK(Read().rightTrigger == 180);
    CHECK(Read().rightTrigger == 10);     // what it is now: below the point, but the pad's own value
    Touch(0, 0, 0);
    // Let go slowly while it was held at the last read: what it is now, no peak from before.
    Settle();
    Touch(0, 0, 255);
    CHECK(Read().rightTrigger == 255);
    Touch(0, 0, 100);
    CHECK(Read().rightTrigger == 100);
    Touch(0, 0, 0);
    CHECK(Read().rightTrigger == 0);

    // Sticks are not latched.
    Settle();
    Touch(0, 0, 0, 20000, -20000);
    Touch(0);
    pad = Read();
    CHECK(pad.leftX == 0 && pad.leftY == 0);
    Touch(0, 0, 0, 20000, -20000);
    pad = Read();
    CHECK(pad.leftX == 20000 && pad.leftY == -20000);
    Touch(0);
    CHECK(Read().leftX == 0);

    // A physical pad goes through the same rule, on its own user.
    Settle();
    android::input::SetHardwarePadConnected(1, true);
    HardwarePad(1, A);
    HardwarePad(1, 0);
    CHECK(Read(1).buttons == A);
    CHECK(Read(1).buttons == 0);
    HardwarePad(1, 0, 255);
    HardwarePad(1, 0, 0);
    CHECK(Read(1).rightTrigger == 255);
    CHECK(Read(1).rightTrigger == 0);
    // On user 0 beside the touch controls: merged, each source with its own taps.
    android::input::SetHardwarePadConnected(0, true);
    HardwarePad(0, B);
    HardwarePad(0, 0);
    Touch(A);
    Touch(0);
    CHECK(Read().buttons == (A | B));
    CHECK(Read().buttons == 0);
    // Held on the pad across three reads.
    HardwarePad(0, B);
    seen = 0;
    for (int i = 0; i < 3; i++) seen += (Read().buttons & B) != 0;
    HardwarePad(0, 0);
    seen += (Read().buttons & B) != 0;
    CHECK(seen == 3);
    // A pad that is switched off is not read, and what was pressed on it meanwhile is not found when it is back.
    android::input::SetHardwarePadEnabled(false);
    HardwarePad(0, B);
    HardwarePad(0, 0);
    android::input::SetHardwarePadEnabled(true);
    CHECK(Read().buttons == 0);
    // One that goes away with a tap waiting leaves none.
    HardwarePad(0, B);
    HardwarePad(0, 0);
    android::input::SetHardwarePadConnected(0, false);
    android::input::SetHardwarePadConnected(0, true);
    CHECK(Read().buttons == 0);
    android::input::SetHardwarePadConnected(0, false);
    android::input::SetHardwarePadConnected(1, false);
    Settle();
    CHECK(Read().buttons == 0);

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
