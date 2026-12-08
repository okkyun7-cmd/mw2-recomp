// What a game does while it is not in front (runtime/away_policy.h, the table,
// and runtime/away.h, which applies it to the live inputs). A Retroid Pocket
// Flip 2 was found with a hosted Advanced Warfare match that had gone on for
// fifteen hours behind a screen that was off, at two cores and four fifths of
// the graphics chip: the game with other players in it was never held, never
// bounded and still drawn. Here the table is read off row by row, with the
// times at both ends of each bound; then a run that is away is put through it
// with the clock in the test's hand, and the gate is shown to hold a thread of
// the title exactly when the table says Hold.
#include "away.h"

#ifdef NDEBUG
#undef NDEBUG
#endif
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>

namespace
{
    using away::Action;
    using away::Mode;
    using away::State;

    constexpr int64_t kSecond = 1'000'000'000;
    constexpr double kKeep = away::kKeepSeconds;
    constexpr double kLeave = away::kLeaveSeconds;

    // The bound is a decision of the owner's, made once: a change to it is a
    // change to this line, with the docs and the string that says it.
    static_assert(away::kKeepSeconds == 600.0 && away::kLeaveSeconds == 5.0 && away::kHeardSeconds == 5.0,
                  "the bound of a kept game is ten minutes, with five seconds to leave the match");
    // What nativeAway hands the app (AwayNotice.kt names the same numbers).
    static_assert(State::Playing == 0 && State::Held == 1 && State::Kept == 2 && State::Ended == 3,
                  "AwayNotice.PLAYING, HELD, KEPT and ENDED");
    static_assert(State::None == 0 && State::Hosts == 1 && State::Joined == 2,
                  "AwayNotice.NOBODY, HOSTS and JOINED");

    away::Inputs In(bool paused, bool hidden, Mode mode, bool humans, double hiddenFor = 0)
    {
        away::Inputs in;
        in.paused = paused;
        in.hidden = hidden;
        in.mode = mode;
        in.humans = humans;
        in.hiddenFor = hiddenFor;
        return in;
    }

    // The test's own clock, in seconds from a start the run is put at.
    int64_t At(int64_t start, double seconds) { return start + int64_t(seconds * double(kSecond)); }

    // Every live case begins with the game in front, nobody heard, nothing hosted, no session.
    std::atomic<int> g_left{ 0 }, g_cancelled{ 0 };
    void CountLeave() { g_left++; }
    void CountCancel() { g_cancelled++; }
    void Reset()
    {
        away::Enter(false, false, 0);
        away::detail::othersHeardNs.store(0);
        away::NoteHosting(false);
        away::NoteSessions(false);
        away::detail::keepSeconds.store(away::kKeepSeconds);
        away::detail::leaveSeconds.store(away::kLeaveSeconds);
        away::NoteSystemLinkMatch(false);
        away::detail::leaveAction.store(&CountLeave);
        away::detail::cancelAction.store(&CountCancel);
        g_left = 0;
        g_cancelled = 0;
    }
    // Another copy's datagram came in at `ns` (the run's clock, not the test's).
    void Heard(int64_t ns) { away::detail::othersHeardNs.store(ns); }

    template <typename Test>
    bool Within(Test test)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!test())
        {
            if (std::chrono::steady_clock::now() > deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return true;
    }

    // ---- the table -------------------------------------------------------------
    void InFrontNothingApplies()
    {
        for (Mode mode : { Mode::Alone, Mode::Host, Mode::Joined })
            for (bool humans : { false, true })
                for (bool hidden : { false, true })
                    for (double t : { 0.0, kKeep, 1e6 })
                        assert(away::Decide(In(false, hidden, mode, humans, t)) == Action::Run);
    }

    void NobodyElseIsHeldWhateverTheMode()
    {
        // Single player and a menu (Alone), a match of bots (Host, nobody heard),
        // and a copy that heard somebody once and has gone quiet: held at once,
        // and for good, however long, whichever way the screen was lost.
        for (bool hidden : { true, false })
            for (double t : { 0.0, 1.0, kKeep - 1, kKeep, kKeep + kLeave, 54000.0, 1e9 })
            {
                assert(away::Decide(In(true, hidden, Mode::Alone, false, t)) == Action::Hold);
                assert(away::Decide(In(true, hidden, Mode::Host, false, t)) == Action::Hold);
                assert(away::Decide(In(true, hidden, Mode::Joined, false, t)) == Action::Hold);
                // A copy that is in no session is not made one by a stranger's datagram (Resolve builds this
                // row: a menu with no session that takes a search or a reply; AMenuThatHearsStrangersIsHeld).
                assert(away::Decide(In(true, hidden, Mode::Alone, true, t)) == Action::Hold);
            }
    }

    void OthersAreKeptForTheBoundAndThenLeft()
    {
        // A host with players in its match, and a player in somebody else's.
        for (Mode mode : { Mode::Host, Mode::Joined })
        {
            auto decide = [&](double t) { return away::Decide(In(true, true, mode, true, t)); };
            assert(decide(0) == Action::Keep);
            assert(decide(1) == Action::Keep);
            assert(decide(kKeep / 2) == Action::Keep);
            assert(decide(kKeep - 0.001) == Action::Keep);
            assert(decide(kKeep) == Action::Leave);
            assert(decide(kKeep + 1) == Action::Leave);
            assert(decide(kKeep + kLeave - 0.001) == Action::Leave);
            assert(decide(kKeep + kLeave) == Action::Hold);
            assert(decide(kKeep + kLeave + 1) == Action::Hold);
            assert(decide(15.5 * 3600) == Action::Hold);      // what the Flip's match had been given
        }
    }

    void UnderTheEditorTheOthersAreKeptWithNoEnd()
    {
        // A player is looking at the screen: the app paused the game, the screen is not lost.
        for (Mode mode : { Mode::Host, Mode::Joined })
            for (double t : { 0.0, kKeep, kKeep + kLeave, 1e9 })
                assert(away::Decide(In(true, false, mode, true, t)) == Action::Keep);
        // ... and with nobody else in it, it is held as ever.
        assert(away::Decide(In(true, false, Mode::Host, false, 0)) == Action::Hold);
    }

    void TheLimitsAreTheCallers()
    {
        const away::Limits shorter{ 30.0, 2.0 };
        auto decide = [&](double t) { return away::Decide(In(true, true, Mode::Host, true, t), shorter); };
        assert(decide(29.999) == Action::Keep);
        assert(decide(30.0) == Action::Leave);
        assert(decide(31.999) == Action::Leave);
        assert(decide(32.0) == Action::Hold);
        // No time at all to keep them: left at once.
        const away::Limits none{ 0.0, 5.0 };
        assert(away::Decide(In(true, true, Mode::Joined, true, 0), none) == Action::Leave);
    }

    void TheModeFollowsWhatTheKernelAndTheNetworkSay()
    {
        // The second is whether the copy is in a session at all (the kernel's say, xam.cpp), not whether
        // anything was heard: what is heard is the table's other input.
        assert(away::ModeOf(false, false) == Mode::Alone);
        assert(away::ModeOf(true, false) == Mode::Host);
        assert(away::ModeOf(true, true) == Mode::Host);
        assert(away::ModeOf(false, true) == Mode::Joined);
    }

    // ---- the run -----------------------------------------------------------------
    void TheFlipsHostedMatchWithBots()
    {
        // A system link match, bots only, the screen went off: held from the
        // first moment, and still held fifteen and a half hours later.
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        away::Enter(true, true, t0);
        assert(away::Paused() && away::Dark());
        for (double s : { 0.0, 1.0, 60.0, kKeep, 3600.0, 15.5 * 3600 })
        {
            assert(away::Resolve(At(t0, s)) == Action::Hold);
            const State state = away::Describe(At(t0, s));
            assert(state.where == State::Held && state.role == State::Hosts && state.secondsLeft == -1);
        }
        assert(g_left == 0);                    // nothing to leave: there is nobody in it

        // The gate holds a thread of the title there: not a spin, a wait.
        std::atomic<bool> done{ false }, waited{ false };
        std::thread title([&] {
            waited = away::WaitWhilePaused();
            done = true;
        });
        assert(Within([] { return away::detail::gate.Waiting() == 1; }));
        assert(!done);
        away::Enter(false, false, At(t0, 5));  // the screen came back
        assert(Within([&] { return done.load(); }));
        title.join();
        assert(waited);
        assert(away::Resolve(At(t0, 6)) == Action::Run);
        assert(away::Describe(At(t0, 6)).where == State::Playing);
    }

    void AHostWithAPlayerIsKeptDarkAndThenLeavesTheMatch()
    {
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);

        // Kept: the title is not held, the frames are let through.
        assert(!away::WaitWhilePaused());
        assert(away::detail::gate.Waiting() == 0);
        for (double s : { 1.0, 120.0, 599.0 })
        {
            Heard(At(t0, s));                  // the player keeps sending
            assert(away::Resolve(At(t0, s + 0.5)) == Action::Keep);
        }
        Heard(At(t0, 599.5));
        State state = away::Describe(At(t0, 599.5));
        assert(state.where == State::Kept && state.role == State::Hosts && state.secondsLeft == 1);
        Heard(At(t0, 100));
        state = away::Describe(At(t0, 100.25));
        assert(state.where == State::Kept && state.secondsLeft == 500);   // 499.75 s, rounded up

        // The bound: leave the match, once, however many frames take it up.
        Heard(At(t0, kKeep));
        assert(away::Resolve(At(t0, kKeep)) == Action::Leave);
        assert(away::Describe(At(t0, kKeep)).where == State::Ended);
        away::LeaveOnce();
        away::LeaveOnce();
        assert(g_left == 1);
        Heard(At(t0, kKeep + kLeave - 0.5));
        assert(away::Resolve(At(t0, kKeep + kLeave - 0.5)) == Action::Leave);

        // Then held for good, and the app is told the match is over.
        Heard(At(t0, kKeep + kLeave));
        assert(away::Resolve(At(t0, kKeep + kLeave)) == Action::Hold);
        state = away::Describe(At(t0, 3600));
        assert(state.where == State::Ended && state.role == State::Hosts);

        // Back, and away again: a new spell with its own time and its own leaving.
        away::Enter(false, false, At(t0, 7200));
        assert(away::Describe(At(t0, 7200)).where == State::Playing);
        Heard(At(t0, 7201));
        away::Enter(true, true, At(t0, 7201));
        assert(away::Resolve(At(t0, 7201.5)) == Action::Keep);
        assert(away::Describe(At(t0, 7201.5)).secondsLeft == 600);
        away::LeaveOnce();
        assert(g_left == 2);
    }

    void AMenuThatHearsStrangersIsHeldNotKept()
    {
        // The multiplayer menu, the campaign, the list of games before one is chosen: no session. A stranger's
        // search or reply, or the bytes of a lobby's stream, reach it, and with the screen off it was kept for
        // ten minutes under a wake lock and then sent `disconnect` into a menu: any datagram kept the game.
        Reset();
        const int64_t t0 = away::detail::SteadyNs();
        away::Enter(true, true, t0);
        for (double s : { 0.0, 1.0, 10.0, kKeep - 1, kKeep, kKeep + kLeave, 3600.0 })
        {
            Heard(At(t0, s));                  // heard this very moment, every time
            assert(away::Resolve(At(t0, s)) == Action::Hold);
            const State state = away::Describe(At(t0, s));
            assert(state.where == State::Held && state.role == State::None && state.secondsLeft == -1);
            assert(!away::OnlineWithOthers());
        }
        assert(g_left == 0);                   // nothing to leave
        // The same traffic once the title has a session (it made one, or joined one) is a match: kept.
        Heard(At(t0, 20));
        away::NoteSessions(true);
        assert(away::Resolve(At(t0, 20)) == Action::Keep);
        assert(away::Describe(At(t0, 20)).role == State::Joined);
        assert(away::OnlineWithOthers());
        // The session ends (XSessionDelete): held again.
        away::NoteSessions(false);
        assert(away::Resolve(At(t0, 21)) == Action::Hold);
        away::Enter(false, false, At(t0, 30));
    }

    void AReturnTakesBackALeaveTheTitleHasNotRun()
    {
        // The bound falls while the title swaps frames but polls no input (a level load, a movie): the leave
        // waits in the console's queue. The player comes back first; the command must go with the spell.
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);
        Heard(At(t0, kKeep));
        assert(away::Resolve(At(t0, kKeep)) == Action::Leave);
        away::LeaveOnce();
        assert(g_left == 1 && g_cancelled == 0);
        away::Enter(false, false, At(t0, kKeep + 2));            // back, inside the leave band
        assert(g_cancelled == 1);
        away::Enter(false, false, At(t0, kKeep + 3));            // nothing more is pending
        assert(g_cancelled == 1);
        // A spell that issued no leave has nothing to take back.
        Heard(At(t0, 700));
        away::Enter(true, true, At(t0, 700));
        away::Enter(false, false, At(t0, 710));
        assert(g_cancelled == 1 && g_left == 1);
        // The controls' editor opening after a leave is the player back at the screen too.
        Heard(At(t0, 800));
        away::Enter(true, true, At(t0, 800));
        away::Resolve(At(t0, 800 + kKeep));
        away::LeaveOnce();
        assert(g_left == 2);
        away::Enter(true, false, At(t0, 800 + kKeep + 1));
        assert(g_cancelled == 2);
        // The next spell leaves again, once, as ever.
        away::Enter(true, true, At(t0, 2000));
        away::LeaveOnce();
        away::LeaveOnce();
        assert(g_left == 3);
        away::Enter(false, false, At(t0, 2001));
        assert(g_cancelled == 3);
    }

    void AClientIsKeptLikeAHostAndSaidToBeOne()
    {
        Reset();
        away::NoteSessions(true);               // it joined somebody's session (xam.cpp)
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);
        Heard(At(t0, 10));                     // and it keeps hearing them
        State state = away::Describe(At(t0, 10));
        assert(state.where == State::Kept && state.role == State::Joined && state.secondsLeft == 590);
        assert(!away::WaitWhilePaused());
        Heard(At(t0, kKeep));
        assert(away::Resolve(At(t0, kKeep)) == Action::Leave);
        // The others stop being heard: the match is over, held.
        assert(away::Resolve(At(t0, kKeep + 5.1)) == Action::Hold);
        away::Enter(false, false, At(t0, 1000));
    }

    void ThePlayersGoQuietAndTheGameIsHeld()
    {
        // A host whose player has left: ten seconds on, nobody is heard, held.
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);
        assert(away::Resolve(At(t0, 4.9)) == Action::Keep);    // the last datagram was 4.9 s ago
        assert(away::Resolve(At(t0, 5.0)) == Action::Hold);    // exactly five: not "in the last five"
        assert(away::Describe(At(t0, 30)).where == State::Held);
        assert(away::Resolve(At(t0, 30)) == Action::Hold);
        away::Enter(false, false, At(t0, 60));
    }

    void TheEditorIsKeptWithNoEndAndLeftAloneByTheEndMatchButton()
    {
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, false, t0);          // the controls' editor
        for (double s : { 1.0, kKeep, 3600.0 })
        {
            Heard(At(t0, s));
            assert(away::Resolve(At(t0, s)) == Action::Keep);
            const State state = away::Describe(At(t0, s));
            assert(state.where == State::Kept && state.secondsLeft == -1);
        }
        away::LeaveNow();                      // not hidden: nothing to end
        assert(away::Resolve(away::detail::SteadyNs()) != Action::Leave);
        away::Enter(false, false, At(t0, 4000));
    }

    void EndMatchBringsTheBoundNearerAndNeverFurther()
    {
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs() - int64_t(100 * kSecond);   // lost 100 s ago
        away::Enter(true, true, t0);
        const int64_t now = away::detail::SteadyNs();
        Heard(now);
        assert(away::Resolve(now) == Action::Keep);
        away::LeaveNow();
        const int64_t later = away::detail::SteadyNs();
        Heard(later);
        assert(away::Resolve(later) == Action::Leave);
        assert(away::Describe(later).where == State::Ended);

        // Pressed again after the bound had passed: it is not put back.
        const int64_t since = away::detail::hiddenSinceNs.load();
        away::LeaveNow();
        assert(away::detail::hiddenSinceNs.load() == since);
        Reset();
        // With the gate open, or nothing hidden, it ends nothing.
        away::LeaveNow();
        assert(away::Resolve(away::detail::SteadyNs()) == Action::Run);
    }

    void ALeaveAtTheFirstFrameOfTheLeaveBand()
    {
        // The title's frame is where the leave is taken up (PaceWhileAway).
        Reset();
        away::NoteHosting(true);
        away::detail::keepSeconds.store(0.0);  // MW2_AWAY_KEEP=0
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);
        Heard(away::detail::SteadyNs());
        away::PaceWhileAway();
        assert(g_left == 1);
        Heard(away::detail::SteadyNs());
        away::PaceWhileAway();
        assert(g_left == 1);                   // once for the spell
        away::Enter(false, false, t0 + kSecond);
        away::PaceWhileAway();                 // in front: nothing
        assert(g_left == 1);
    }

    void TheMixerGoesOnWhilePlayersAreKept()
    {
        // The mixer is the title's own clock for its sounds: Black Ops' mixing
        // thread waits for each frame to be taken and gives a sound's voice
        // state back only by mixing on, so a mixer held while the title went
        // on for the others ran the pool of 222 dry in 13 s (Com_Error "ran out
        // of voice states"). It waits for what the title waits for
        // (away::MixerWaitWhilePaused); nobody hears it either way
        // (audio.cpp's SubmitFrame drops its frames).
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);
        Heard(away::detail::SteadyNs());
        assert(away::Current() == away::Action::Keep);
        assert(!away::WaitWhilePaused());      // the frame loop goes on, and the mixer with it
        assert(!away::MixerWaitWhilePaused());
        assert(away::detail::gate.Waiting() == 0);
        // Held (the others gone): the mixer stops with the title and goes on from where it stood.
        Reset();
        away::Enter(true, true, away::detail::SteadyNs());
        assert(away::Current() == away::Action::Hold);
        std::atomic<bool> done{ false };
        std::thread mixer([&] {
            away::MixerWaitWhilePaused();
            done = true;
        });
        assert(Within([] { return away::detail::gate.Waiting() == 1; }));
        assert(!done);
        away::Enter(false, false, away::detail::SteadyNs());
        assert(Within([&] { return done.load(); }));
        mixer.join();
    }

    void TheVoiceCaptureIsHeldEvenWithPlayersInTheGame()
    {
        // Nothing is captured or sent while the game is away, kept or not
        // (kernel/voice.cpp PumpMain asks for evenOnline).
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);
        Heard(away::detail::SteadyNs());
        assert(!away::WaitWhilePaused());      // the frame loop goes on
        std::atomic<bool> done{ false };
        std::thread capture([&] {
            away::WaitWhilePaused(true);
            done = true;
        });
        assert(Within([] { return away::detail::gate.Waiting() == 1; }));
        assert(!done);
        away::Enter(false, false, t0 + kSecond);
        assert(Within([&] { return done.load(); }));
        capture.join();
    }

    // ---- the leave of a System Link host is the title's End Game ----------------------------
    // Modern Warfare 2's joiner saw "Playlist has no entries" when its host left by a raw
    // `disconnect` (the others' title migrates the host and a System Link game has no playlist);
    // End Game ends the match for everybody and the joiner reads the match summary. Which leave a
    // copy sends is this table; away.cpp makes the text.
    void OnlyASystemLinkHostOfARunningMatchSendsEndGame()
    {
        using away::Leaving;
        // a title with an End Game, a System Link match that is on, a server joined
        assert(away::LeavingAs(true, true, true) == Leaving::EndMatch);
        // a lobby (no match on), a Live party's or private match's host, a player: `disconnect`
        assert(away::LeavingAs(true, false, true) == Leaving::Disconnect);
        assert(away::LeavingAs(true, true, false) == Leaving::Disconnect);
        assert(away::LeavingAs(true, false, false) == Leaving::Disconnect);
        // a title that has no End Game to send leaves as it always did, whatever it hosts
        for (bool link : { false, true })
            for (bool runs : { false, true })
                assert(away::LeavingAs(false, link, runs) == Leaving::Disconnect);
        static_assert(away::kEndMatchSeconds > 10.0 && away::kEndMatchSeconds >= 3 * away::kLeaveSeconds,
                      "the End Game's winners' screen and map rotation took 10 s on the PC");
    }

    void ASystemLinkMatchIsToldByTheKernel()
    {
        Reset();
        assert(!away::SystemLinkMatch());
        away::NoteSystemLinkMatch(true);
        assert(away::SystemLinkMatch());
        away::NoteSystemLinkMatch(false);
        assert(!away::SystemLinkMatch());
    }

    void AnEndGameHasLongerToLeaveAndASpellOverPutsItBack()
    {
        Reset();
        away::NoteHosting(true);
        away::NoteSystemLinkMatch(true);
        const int64_t t0 = away::detail::SteadyNs();
        Heard(t0);
        away::Enter(true, true, t0);
        // 5 s after the bound a plain leave is over (the table above) ...
        Heard(At(t0, kKeep + kLeave));
        assert(away::Resolve(At(t0, kKeep + kLeave)) == Action::Hold);
        // ... the leave that is End Game is told how long it takes, and the title keeps going for that long
        away::LeaveTakes(away::kEndMatchSeconds);
        for (double s : { kKeep, kKeep + kLeave, kKeep + 10.0, kKeep + away::kEndMatchSeconds - 0.001 })
        {
            Heard(At(t0, s));
            assert(away::Resolve(At(t0, s)) == Action::Leave);
            assert(!away::WaitWhilePaused());                 // not held: the title goes on and does it
        }
        Heard(At(t0, kKeep + away::kEndMatchSeconds));
        assert(away::Resolve(At(t0, kKeep + away::kEndMatchSeconds)) == Action::Hold);
        // The others went quiet once the match was over (the title disconnected): held at once, not at the end of the time
        Heard(At(t0, kKeep + 12.0));
        assert(away::Resolve(At(t0, kKeep + 20.0)) == Action::Hold);   // the last datagram is 8 s old
        // The player is back: the next spell has the ordinary time again.
        away::Enter(false, false, At(t0, 7200));
        assert(away::detail::leaveSeconds.load() == away::kLeaveSeconds);
        Heard(At(t0, 7201));
        away::Enter(true, true, At(t0, 7201));
        Heard(At(t0, 7201 + kKeep + kLeave));
        assert(away::Resolve(At(t0, 7201 + kKeep + kLeave)) == Action::Hold);
    }

    void EachWayOfLeavingTheFrontStartsTheTimeOnce()
    {
        Reset();
        away::NoteHosting(true);
        const int64_t t0 = away::detail::SteadyNs();
        away::Enter(true, true, t0);
        away::Enter(true, true, At(t0, 60));   // the screen was told off a second time: the clock is not restarted
        assert(away::detail::hiddenSinceNs.load() == t0);
        // The editor was open when the screen went off: lost, and from then.
        away::Enter(false, false, At(t0, 100));
        away::Enter(true, false, At(t0, 100));
        assert(!away::detail::hidden.load());
        away::Enter(true, true, At(t0, 120));
        assert(away::detail::hidden.load() && away::detail::hiddenSinceNs.load() == At(t0, 120));
        away::Enter(false, false, At(t0, 130));
        assert(!away::detail::hidden.load() && away::detail::hiddenSinceNs.load() == 0);
    }
}

int main()
{
    InFrontNothingApplies();
    NobodyElseIsHeldWhateverTheMode();
    OthersAreKeptForTheBoundAndThenLeft();
    UnderTheEditorTheOthersAreKeptWithNoEnd();
    TheLimitsAreTheCallers();
    TheModeFollowsWhatTheKernelAndTheNetworkSay();

    TheFlipsHostedMatchWithBots();
    AHostWithAPlayerIsKeptDarkAndThenLeavesTheMatch();
    AClientIsKeptLikeAHostAndSaidToBeOne();
    ThePlayersGoQuietAndTheGameIsHeld();
    TheEditorIsKeptWithNoEndAndLeftAloneByTheEndMatchButton();
    EndMatchBringsTheBoundNearerAndNeverFurther();
    ALeaveAtTheFirstFrameOfTheLeaveBand();
    TheMixerGoesOnWhilePlayersAreKept();
    TheVoiceCaptureIsHeldEvenWithPlayersInTheGame();
    EachWayOfLeavingTheFrontStartsTheTimeOnce();
    AMenuThatHearsStrangersIsHeldNotKept();
    AReturnTakesBackALeaveTheTitleHasNotRun();
    OnlyASystemLinkHostOfARunningMatchSendsEndGame();
    ASystemLinkMatchIsToldByTheKernel();
    AnEndGameHasLongerToLeaveAndASpellOverPutsItBack();
    std::puts("away-policy-test ok");
    std::fflush(stdout);
    return 0;
}
