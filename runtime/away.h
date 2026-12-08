#pragma once
// The game is away: nobody sees or hears it. On Android the app's activity is
// not in front or the screen is not showing it (window.cpp closes the gate in
// nativeSetPaused and opens it on resume); a desktop diagnostics build closes
// it on a schedule for tests (MW2_PAUSE_AT, away.cpp). Every part of the
// runtime that runs the title stops at the gate while it is closed (Wait), so
// a game left in the background uses no processor: the frame loop once a
// frame (VdSwap), the mixer once a mixer frame, the ring consumer and the
// blank timer when idle, and every thread of the title's that comes back from
// a wait, sleeps or yields (kernel::HoldWhileAway). Modern Warfare 3's
// multiplayer took 240% of an AYN Thor's behind another app, rendering frames
// nobody saw.
//
// A game with other players in it (OnlineWithOthers) is not held, so their
// match goes on: its frames are paced to ten a second (PaceWhileAway) and not
// drawn (the renderer skips them while the gate is closed, gpu/command_processor
// .cpp), for kKeepSeconds at most from when the screen was lost; then it leaves
// the match (the leave action, away.cpp) and is held. What is decided is
// away_policy.h's table; this file applies it to the live inputs.
//
// Inline, so the kernel's sources that hold here link without the rest of the
// runtime (the unit tests compile them on their own).

#include "away_policy.h"
#include "pause_gate.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <thread>

namespace away
{
    namespace detail
    {
        inline PauseGate gate;
        // When the title last took a datagram from another copy (NoteOthersHeard).
        inline std::atomic<int64_t> othersHeardNs{ 0 };
        // The kernel's say that this copy hosts a session (NoteHosting).
        inline std::atomic<bool> hosting{ false };
        // The gate is closed because nobody can see the screen, and since when
        // (Set); false and 0 under the controls' editor and while open.
        inline std::atomic<bool> hidden{ false };
        inline std::atomic<int64_t> hiddenSinceNs{ 0 };
        // The leave action has been taken for this spell (LeaveOnce); Set clears it.
        inline std::atomic<bool> leaveIssued{ false };
        // How long the others are kept (Configure; MW2_AWAY_KEEP).
        inline std::atomic<double> keepSeconds{ kKeepSeconds };
        // How long the title has to leave once the time is over: kLeaveSeconds,
        // or longer for a leave that is an End Game (LeaveTakes); Enter puts it
        // back when the spell is over.
        inline std::atomic<double> leaveSeconds{ kLeaveSeconds };
        // The kernel's say that this copy hosts a System Link match that is on (NoteSystemLinkMatch).
        inline std::atomic<bool> systemLinkMatch{ false };
        // What leaving the match is, which the runtime sets (away.cpp).
        inline std::atomic<void (*)()> leaveAction{ nullptr };
        // The kernel's say that this copy is in a session at all, made or joined (NoteSessions).
        inline std::atomic<bool> inSession{ false };
        // What drops a leave the title has not run yet (away.cpp); Enter calls it when the spell is over.
        inline std::atomic<void (*)()> cancelAction{ nullptr };

        inline int64_t SteadyNs()
        {
            return std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now().time_since_epoch()).count();
        }
    }

    // The title took a datagram from another copy of the game: through the
    // online service (relay, LAN or Steam), whoever hosts (net.cpp's recvfrom
    // and a lobby stream's recv). A match or a lobby with other players sends
    // several a second; bots, the campaign and a game alone send none to this
    // copy, and with no service (MW2_NETWORK=none) nothing else can reach it.
    // A copy that is only looking at the list of games sends one now and then
    // too: it counts as a player only where it has a session (HasSession), and
    // the policy holds a copy with none whatever it hears (away_policy.h).
    inline void NoteOthersHeard()
    {
        detail::othersHeardNs.store(detail::SteadyNs(), std::memory_order_relaxed);
    }
    // Whether it took one in the last `seconds`, at `nowNs`.
    inline bool OthersHeardAt(int64_t nowNs, double seconds)
    {
        const int64_t heard = detail::othersHeardNs.load(std::memory_order_relaxed);
        return heard && double(nowNs - heard) < seconds * 1e9;
    }
    inline bool OthersHeard(double seconds) { return OthersHeardAt(detail::SteadyNs(), seconds); }

    // The kernel's say whether this copy hosts a session now (kernel/xam.cpp):
    // a system-link game or a Live party or lobby it made.
    inline void NoteHosting(bool hosting) { detail::hosting.store(hosting, std::memory_order_relaxed); }
    inline bool Hosting() { return detail::hosting.load(std::memory_order_relaxed); }

    // Away: nothing is presented, the sound stream is paused (Android), and
    // the title is held (WaitWhilePaused) or kept (Keep).
    inline bool Paused() { return detail::gate.Closed(); }

    // Nothing the title asks the graphics chip to draw is drawn while the gate
    // is closed: a frame nobody sees is let through the command stream with
    // its fences and queries answered, and its draws skipped.
    inline bool Dark() { return Paused(); }

    // How many times the game has gone away (the gate closed) since the run
    // began. A clock that runs across frames, such as the governor's window
    // of play, reads it at each frame: a change says an interval between two
    // frames held a spell away, which is not what the device sustains.
    inline unsigned Spells() { return detail::gate.Closes(); }

    // The kernel's say whether this copy is in any session now: one it made
    // (hosting or not) or one it joined (kernel/xam.cpp). Without one the copy
    // is in no match, whatever datagrams reach it: it is held, not kept.
    inline void NoteSessions(bool any) { detail::inSession.store(any, std::memory_order_relaxed); }
    // Hosting is a session too, whatever order the kernel tells them in.
    inline bool HasSession() { return detail::inSession.load(std::memory_order_relaxed) || Hosting(); }

    // The kernel's say whether this copy hosts a System Link match that is on:
    // the session the game made when its server spawned a map, until the
    // server shut down (kernel/xam.cpp). A lobby is not one, and neither is a
    // Live party's or private match's session.
    inline void NoteSystemLinkMatch(bool on) { detail::systemLinkMatch.store(on, std::memory_order_relaxed); }
    inline bool SystemLinkMatch() { return detail::systemLinkMatch.load(std::memory_order_relaxed); }

    // The leave the title is told takes this long, at most, to be done: the
    // Leave stays this long from the time being over (a leave that is an End
    // Game, away_policy.h's LeavingAs). Enter puts it back when the spell is over.
    inline void LeaveTakes(double seconds) { detail::leaveSeconds.store(seconds, std::memory_order_relaxed); }

    // Other players are in this game with the player: a game held while they
    // play is a host gone or a player timed out, and their match ends with
    // it. Five seconds is many of a match's or a lobby's packets.
    inline bool OnlineWithOthers() { return HasSession() && OthersHeard(kHeardSeconds); }

    // What the table says at `nowNs`, from the live inputs.
    inline Action Resolve(int64_t nowNs)
    {
        if (!detail::gate.Closed()) return Action::Run;
        Inputs in;
        in.paused = true;
        in.hidden = detail::hidden.load(std::memory_order_acquire);
        in.humans = OthersHeardAt(nowNs, kHeardSeconds);
        in.mode = ModeOf(Hosting(), HasSession());
        if (in.hidden)
            in.hiddenFor = double(nowNs - detail::hiddenSinceNs.load(std::memory_order_relaxed)) / 1e9;
        return Decide(in, Limits{ detail::keepSeconds.load(std::memory_order_relaxed),
                                  detail::leaveSeconds.load(std::memory_order_relaxed) });
    }
    inline Action Current() { return Resolve(detail::SteadyNs()); }

    // What the app is told of it (nativeAway): where the run stands, in what
    // role, and the seconds left of the time the others are kept.
    struct State
    {
        enum Where : int { Playing = 0, Held = 1, Kept = 2, Ended = 3 };
        enum Role : int { None = 0, Hosts = 1, Joined = 2 };
        int where = Playing;
        int role = None;
        int secondsLeft = -1;   // while Kept and hidden; -1 when it has no end
    };
    inline State Describe(int64_t nowNs)
    {
        State state;
        const bool humans = OthersHeardAt(nowNs, kHeardSeconds);
        state.role = Hosting() ? State::Hosts : (HasSession() && humans) ? State::Joined : State::None;
        switch (Resolve(nowNs))
        {
        case Action::Run: break;
        case Action::Hold: state.where = detail::leaveIssued.load(std::memory_order_relaxed) ? State::Ended : State::Held; break;
        case Action::Leave: state.where = State::Ended; break;
        case Action::Keep:
            state.where = State::Kept;
            if (detail::hidden.load(std::memory_order_acquire))
            {
                const double hiddenFor =
                    double(nowNs - detail::hiddenSinceNs.load(std::memory_order_relaxed)) / 1e9;
                const double left = detail::keepSeconds.load(std::memory_order_relaxed) - hiddenFor;
                state.secondsLeft = left > 0 ? int(std::ceil(left)) : 0;
            }
            break;
        }
        return state;
    }

    // Leave the match once for this spell away (the app's End match, or the
    // bound being over): the title is told by the runtime's leave action, which
    // goes through the title's own console, so it is for the game's own frame
    // to take it up -- it is not held for the seconds in which it does.
    inline void LeaveOnce()
    {
        if (detail::leaveIssued.exchange(true, std::memory_order_relaxed)) return;
        if (auto* leave = detail::leaveAction.load(std::memory_order_relaxed)) leave();
    }

    // The bound is over now: the end of the match the player asked for.
    inline void LeaveNow()
    {
        if (!detail::gate.Closed() || !detail::hidden.load(std::memory_order_acquire)) return;
        const int64_t kept = int64_t(detail::keepSeconds.load(std::memory_order_relaxed) * 1e9);
        const int64_t earliest = detail::SteadyNs() - kept;
        // Only ever brings the end nearer.
        int64_t since = detail::hiddenSinceNs.load(std::memory_order_relaxed);
        while (since > earliest && !detail::hiddenSinceNs.compare_exchange_weak(since, earliest, std::memory_order_relaxed)) {}
    }

    // Blocks while away, until back or the run ends; true when it waited.
    // With other players in the game it returns at once, unless `evenOnline`
    // (the mixer and the voice capture: nobody hears them): the frame loop is
    // then only slowed (PaceWhileAway).
    inline bool WaitWhilePaused(bool evenOnline = false)
    {
        if (!detail::gate.Closed()) return false;
        if (!evenOnline)
        {
            const Action action = Current();
            if (action == Action::Keep || action == Action::Leave) return false;
        }
        return detail::gate.Wait();
    }

    // The sound mixer's wait: it stops with the title and goes on with it. A
    // game kept for the others (Keep, Leave) goes on, so its mixer does: the
    // title's sound engine gives a sound's voice state back only by being
    // mixed (Black Ops: the mixing thread mixes six blocks ahead, then waits for
    // the callback to take one, and retires finished sounds between blocks), and
    // a mixer held while the title started sounds ran the pool of 222 dry 13 s
    // into a kept match (Com_Error "ran out of voice states"). Nobody hears
    // those frames: the sink drops them (apu/audio.cpp). The voice capture is
    // another matter (kernel/voice.cpp): it asks for evenOnline.
    inline bool MixerWaitWhilePaused() { return WaitWhilePaused(); }

    // Away and not held (Keep, Leave): a game kept running for the others has
    // nobody to draw for, and ten frames a second keep its simulation and its
    // packets going with a fraction of the work of play. The first frame of
    // the Leave is where the title is told to leave.
    inline void PaceWhileAway()
    {
        constexpr auto kFrame = std::chrono::milliseconds(100);
        static thread_local std::chrono::steady_clock::time_point next{};
        if (!detail::gate.Closed()) return;
        if (Current() == Action::Leave) LeaveOnce();
        const auto now = std::chrono::steady_clock::now();
        if (now < next) std::this_thread::sleep_until(next);
        next = std::max(now, next) + kFrame;
    }

    // Closes (`paused`) or opens the gate with what the readers of it decide by
    // (Resolve). `hidden`: nobody can see the screen (not in front, off,
    // dozing), as against the app having paused the game under a player's eyes
    // (the controls' editor): only the first starts the time the others are
    // kept for, and each new spell has its own time and its own leaving.
    inline void Enter(bool paused, bool hidden, int64_t nowNs)
    {
        // What the gate's readers decide by is put down before the gate
        // closes, so whoever finds it closed finds that too.
        if (paused && hidden)
        {
            if (!detail::hidden.load(std::memory_order_relaxed))
            {
                detail::hiddenSinceNs.store(nowNs, std::memory_order_relaxed);
                detail::hidden.store(true, std::memory_order_release);
            }
        }
        else
        {
            detail::hidden.store(false, std::memory_order_release);
            detail::hiddenSinceNs.store(0, std::memory_order_relaxed);
            // A leave the title has not run yet is taken from the console's queue by its
            // next input poll, which a title in a level load or a movie may not make for
            // a while: with the player back, that command would drop him from the match
            // he came back to. It goes with the spell it was meant for.
            if (detail::leaveIssued.exchange(false, std::memory_order_relaxed))
                if (auto* cancel = detail::cancelAction.load(std::memory_order_relaxed)) cancel();
            detail::leaveSeconds.store(kLeaveSeconds, std::memory_order_relaxed);
        }
        if (paused) detail::gate.Close();
        else detail::gate.Open();
    }
    // The same, and the stall watchdog and the pulse told, which must not read
    // the pause as a hang (away.cpp).
    void Set(bool paused, bool hidden);
    // The switches that tune it (MW2_AWAY_KEEP) and what leaving the match is.
    void Configure();
    // The run is ending: nothing is held from now on, so its shutdown can
    // join the runtime's threads.
    inline void Release() { detail::gate.Release(); }

    // MW2_PAUSE_AT=<s>:<s>[,<s>:<s>...] (desktop diagnostics builds): the run
    // goes away at each first time, in seconds from the start, and comes back
    // at the second, as an Android app's onPause and onResume do it. For
    // measuring what a title does in the background on a PC.
    void StartSchedule();
}
