#pragma once
// A press shorter than the time between two reads of the pad is still a press.
//
// The touch controls and a physical pad send their state when it changes, and
// the title reads it once a frame. A finger that comes down and goes up again
// between two reads left no trace: the state at the second read is the state
// at the first. At 60 frames a second that is a press of under 17 ms, which a
// finger does not make; at 30 it is 33 ms and at 12 it is 80, which a quick
// tap is (C0293: on a phone held to 12 to 30 frames a second the buttons "do
// not answer").
//
// The rule, per source (the touch controls, each physical pad):
//
//   * A button that went down and came up again since the last read is
//     reported down at this read, and up at the next.
//   * A button that is down at a read is reported as it is. Nothing is held
//     back and nothing is stretched: one that was already down at the last
//     read and came up since is up now, because only a button's coming down
//     is remembered, not its being down.
//   * Two taps between two reads are one tap. The title is handed a state, not
//     a count, and a gap between the two would need a read to put it in.
//     A button that comes down, up and down again ends down: one press.
//   * A trigger is the same at the point where it counts as pulled
//     (kPulled, the title's own button dead zone): one that crossed it and
//     fell back below it is reported at the strongest it reached, for one
//     read. One that is above it at the read is reported as it is.
//   * Sticks are not touched: their value at the read is the stick's.
//
// The title may ask twice for one frame (once for each of two readers) and
// the second ask must not find the tap gone: reads within kSameRead of the
// one that took it are answered as that one was.
//
// Not thread-safe by itself: the caller holds the lock that guards the
// source's state (android/input.cpp), which the poll takes as it always did.
#include <algorithm>
#include <chrono>
#include <cstdint>

namespace tap_latch
{
    // The title's gpad_button_deadzone is 0.13 of the trigger's 255.
    inline constexpr uint8_t kPulled = 33;
    inline constexpr std::chrono::milliseconds kSameRead{ 2 };

    struct State
    {
        uint16_t buttons = 0;
        uint8_t leftTrigger = 0, rightTrigger = 0;
    };

    class Latch
    {
    public:
        using Time = std::chrono::steady_clock::time_point;

        // The source's new state, from its own thread. `remember` is false for
        // a source nothing is reading (a physical pad switched off), whose
        // presses would otherwise be found at the first read after it is back.
        void Write(const State& now, bool remember = true)
        {
            if (remember)
            {
                rose_ |= uint16_t(now.buttons & ~current_.buttons);
                Cross(now.leftTrigger, current_.leftTrigger, leftCrossed_, leftPeak_);
                Cross(now.rightTrigger, current_.rightTrigger, rightCrossed_, rightPeak_);
            }
            current_ = now;
        }

        // Nothing is down and nothing is waiting: the source went away.
        void Clear()
        {
            *this = Latch{};
        }

        // The read, at time `at`: the source's state now, with the taps that
        // came and went since the last read. What the title is handed.
        State Read(Time at)
        {
            State out = current_;
            if (!read_ || at - at_ >= kSameRead)
            {
                // A new read: what came down and is up is this read's, and the
                // taps are not owed again.
                tapped_.buttons = uint16_t(rose_ & ~current_.buttons);
                tapped_.leftTrigger = Tapped(leftCrossed_, current_.leftTrigger, leftPeak_);
                tapped_.rightTrigger = Tapped(rightCrossed_, current_.rightTrigger, rightPeak_);
                rose_ = 0;
                leftCrossed_ = rightCrossed_ = false;
                leftPeak_ = rightPeak_ = 0;
                read_ = true;
                at_ = at;
            }
            out.buttons |= tapped_.buttons;
            out.leftTrigger = std::max(out.leftTrigger, tapped_.leftTrigger);
            out.rightTrigger = std::max(out.rightTrigger, tapped_.rightTrigger);
            return out;
        }

        const State& Current() const { return current_; }

    private:
        // A trigger that went from not pulled to pulled starts a peak; it ends
        // at the next read.
        static void Cross(uint8_t now, uint8_t was, bool& crossed, uint8_t& peak)
        {
            if (now > kPulled && was <= kPulled) crossed = true;
            if (crossed) peak = std::max(peak, now);
        }
        static uint8_t Tapped(bool crossed, uint8_t now, uint8_t peak)
        {
            return crossed && now <= kPulled ? peak : uint8_t(0);
        }

        State current_;
        uint16_t rose_ = 0;                     // buttons that came down since the last read
        bool leftCrossed_ = false, rightCrossed_ = false;
        uint8_t leftPeak_ = 0, rightPeak_ = 0;
        State tapped_;                          // what the last read added: the taps it found
        bool read_ = false;
        Time at_{};
    };
}
