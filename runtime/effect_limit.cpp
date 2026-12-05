// The effects' budget of Treyarch's two titles, World at War and Black Ops,
// and the frame rate it asks D3D for (four executables; runtime/title.h).
//
// r_effectLimit ("Set to 1 to dynamically scale back particles based on the
// amount onscreen", on unless the screen is split) is the renderer's own: the
// back end puts an occlusion query around the effects' draw list, and in the
// next frame turns the count into a share of the effects' elements to leave
// out -- none up to r_effectLimitMin million counted (3), all of them from
// r_effectLimitMax (6) -- but only "if the console is not keeping 60": when
// D3DDevice_GetCounter(D3DCOUNTER_FRAMESPERSECOND) answers 59 or more the
// share asked for is 0. A tenth of what is asked goes into the share kept
// each frame, and an element is drawn when its own number, random from its
// seed and raised by its effect's priority, is not under that share.
//
// The counter is one over the time between the last two swaps. Under 59 in
// one frame and over it in the next, the share kept goes up and down every
// frame and the elements around it are drawn in one frame and left out of
// the next: in World at War's Dome the smoke plumes and the haze and light
// shafts under the dome blinked, in a view that counts more than three
// million. That is what the title measured here at a steady 60
// (runtime/blank_locked_rate.h), and at 120 on a phone for every frame that
// came a display's blank late, which is still a frame of the console's 60.
// The title is given the rate the console's counter reads, in whole blanks;
// what it does with a frame that really missed a blank, or with a steady 30,
// is its own, here as there. Only these four executables ask D3D for the
// counter: in the others the function has no caller but D3D's own.
#include <ppc_recomp_shared.h>
#include "title.h"
#include "blank_locked_rate.h"
#include "env.h"
#include "guest.h"
#include "log.h"

#ifdef T_D3D_GetCounter
#include <algorithm>
#include <bit>
#include <chrono>

namespace
{
    constexpr uint32_t kFramesPerSecond = 1;     // D3DCOUNTER_FRAMESPERSECOND
    // What the title compares the counter with: a float of 59.0 in each of
    // the four executables.
    constexpr double kKeeping60 = 59.0;

    // MW2_FRAME_COUNTER_RAW=1: the counter as the title measured it.
    bool AsMeasured()
    {
        static const bool on = env::Flag("MW2_FRAME_COUNTER_RAW");
        return on;
    }

    // MW2_TRACE_EFFECT_LIMIT=1: a line for every second in which the back end
    // asked, with what the counter read and what the title did with it.
    struct Second
    {
        uint32_t frames = 0, measuredUnder = 0, givenUnder = 0, asked = 0, leftOut = 0;
        // How often "under 59?" was answered otherwise than in the frame
        // before: as given, and as the quarter of a blank alone has it
        // (blank_locked_rate.h, kEarlier).
        uint32_t changes = 0, plainChanges = 0;
        float share = 0.0f;
        int32_t pixels = 0;
    };
    struct Trace
    {
        std::chrono::steady_clock::time_point since = std::chrono::steady_clock::now();
        Second second;
        uint64_t frames = 0, measuredUnder = 0, givenUnder = 0, asked = 0, leftOut = 0;
        uint64_t changes = 0, plainChanges = 0;
        bool any = false, lastGiven = false, lastPlain = false;
    };

    bool Tracing()
    {
        static const bool on = env::Flag("MW2_TRACE_EFFECT_LIMIT");
        return on;
    }

    // The last reading on this thread: the back end's, when the share is set.
    // `t_plain`: what the frame reads with no frame before it.
    thread_local double t_measured = 0.0, t_given = 0.0, t_plain = 0.0;

    float GuestFloat(uint32_t address)
    {
        return std::bit_cast<float>(uint32_t(*GuestPtr<be32>(address)));
    }

    void Note(double asked)
    {
        static Trace trace;     // the back end's thread alone sets the share
        Second& s = trace.second;
        const float share = GuestFloat(T_DATA_EffectLimitShare);
        s.frames++;
        s.measuredUnder += t_measured < kKeeping60;
        s.givenUnder += t_given < kKeeping60;
        {
            const bool given = t_given < kKeeping60, plain = t_plain < kKeeping60;
            if (trace.any)
            {
                s.changes += given != trace.lastGiven;
                s.plainChanges += plain != trace.lastPlain;
            }
            trace.any = true;
            trace.lastGiven = given;
            trace.lastPlain = plain;
        }
        s.asked += asked > 0.0;
        // A hundredth: an element in a hundred, and what a share once asked
        // for has fallen to after some twenty frames.
        s.leftOut += share > 0.01f;
        s.share = std::max(s.share, share);
        s.pixels = std::max(s.pixels, int32_t(uint32_t(*GuestPtr<be32>(T_DATA_EffectLimitPixels))));
        const auto now = std::chrono::steady_clock::now();
        if (now - trace.since < std::chrono::seconds(1)) return;
        trace.frames += s.frames;
        trace.measuredUnder += s.measuredUnder;
        trace.givenUnder += s.givenUnder;
        trace.asked += s.asked;
        trace.leftOut += s.leftOut;
        trace.changes += s.changes;
        trace.plainChanges += s.plainChanges;
        LOGI("effect-limit: %u frames, the counter under 59 in %u as measured and %u as given, a share asked for in %u,"
             " elements left out in %u (share at most %.3f), %.2f million counted at most;"
             " so far %llu frames, %llu and %llu under 59, %llu asked, %llu with elements left out;"
             " the answer changed %u times as given and %u by the quarter alone, so far %llu and %llu",
             s.frames, s.measuredUnder, s.givenUnder, s.asked, s.leftOut, s.share, s.pixels / 1e6,
             (unsigned long long)trace.frames, (unsigned long long)trace.measuredUnder,
             (unsigned long long)trace.givenUnder, (unsigned long long)trace.asked,
             (unsigned long long)trace.leftOut, s.changes, s.plainChanges,
             (unsigned long long)trace.changes, (unsigned long long)trace.plainChanges);
        s = {};
        trace.since = now;
    }
}

GUEST_HOOK(T_D3D_GetCounter)
{
    const uint32_t counter = ctx.r4.u32;
    GUEST_ORIG(T_D3D_GetCounter)(ctx, base);
    if (counter != kFramesPerSecond) return;
    t_measured = ctx.f1.f64;
    t_plain = blank_locked::Rate(t_measured);
    // The frame before is this thread's last reading: the back end asks
    // once a frame.
    if (!AsMeasured()) ctx.f1.f64 = double(float(blank_locked::Rate(t_measured, t_given)));
    t_given = ctx.f1.f64;
}

GUEST_HOOK(T_R_SetEffectLimit)
{
    const double asked = ctx.f1.f64;
    GUEST_ORIG(T_R_SetEffectLimit)(ctx, base);
    if (Tracing()) Note(asked);
}
#endif
