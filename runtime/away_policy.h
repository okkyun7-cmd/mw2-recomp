#pragma once
// What a game does while it is not in front, as one table. The pure part of
// runtime/away.h, kept apart so that a test holds it (tests/away_policy_test.cpp)
// and the whole rule reads in one place. The app's own half, what is shown and
// when the phone's processor may sleep, is AwayNotice.kt, and what counts as
// "not in front" is Visibility.kt; docs/android.md says the rule in words.
//
// Not in front is the screen's say as well as the activity's: the app closes
// the pause gate when the activity leaves the front, when the screen goes off
// or into doze (whatever the activity was told), and while the controls'
// editor is open. `hidden` is the first two: nobody can see the screen.
//
//   Run    in front. Nothing here applies.
//   Hold   nobody is in the game with the player -- single player, a menu, a
//          match of bots, a host whose match has nobody in it: the title
//          stops, at its frame and at every wait of its that runs out.
//   Keep   other players are in the game, and it goes on for them: its frames
//          come ten a second, nothing is drawn (the renderer skips them, as
//          nobody sees them), nothing is heard, and the app holds the
//          processor awake for as long as this lasts, no longer than `keep`
//          seconds from when the screen was lost. Under the controls' editor,
//          which a player is looking at, it has no end.
//   Leave  `keep` is over: the game leaves the match once, as a player's Leave
//          game does, and goes on for `grace` seconds while the title does it.
//   Hold   again after that, until the player comes back.
//
// Other players are those whose datagram this copy took in the last five
// seconds (away.h), and only a copy that is in a session has any: the kernel
// says whether it made or joined one (kernel/xam.cpp). A copy with no session at
// all -- a menu, the campaign, the list of games before one is chosen -- is held
// whatever it hears: a stranger's search or reply, or the bytes of a lobby's
// stream, are the network's business and not a match to keep (a wake lock for
// ten minutes and then a `disconnect` in a menu). A hosting copy with nobody
// heard is a match of bots: held.

#include <cstdint>

namespace away
{
    // What this copy is doing with the others, as far as it can tell. The
    // kernel knows whether it hosts a session and whether it is in one at all
    // (kernel/xam.cpp); a copy in a session that hosts nothing is in somebody
    // else's match.
    enum class Mode : uint8_t
    {
        Alone,    // is in no session: single player, a menu, the list of games
        Host,     // hosts a session: a match of bots if nobody is heard
        Joined,   // is in a session it does not host: a match somebody else hosts
    };

    enum class Action : uint8_t
    {
        Run,      // in front
        Hold,     // the title stops
        Keep,     // the title goes on, undrawn, at ten frames a second
        Leave,    // leave the match now; keep going while the title does
    };

    // How long the others are kept, from when the screen was lost, and how
    // long the title has to leave the match after that.
    constexpr double kKeepSeconds = 600.0;
    constexpr double kLeaveSeconds = 5.0;
    // A System Link host that is made to leave sends the title's own End Game
    // (the entry of its pause menu), which ends the match for everybody and
    // takes the title about ten seconds on its own (the winners' screen, then
    // the map rotation that disconnects). Its Leave has this long, at most;
    // it is over sooner when nobody is heard any more.
    constexpr double kEndMatchSeconds = 30.0;

    // What the title is told to leave with. A title that has an End Game to
    // send (title.h gives it a way to) and hosts a System Link match that is
    // on sends it: a raw `disconnect` is a host that vanished, which the
    // others' title answers by migrating the host to one of them (a Live
    // matchmaking game's playlist chooses the next map), and a System Link
    // game has no playlist: Modern Warfare 2's players saw the error
    // "Playlist has no entries". Everybody else, a player or a Live party's
    // host, leaves with `disconnect` as a player's Leave game does.
    enum class Leaving : uint8_t { Disconnect, EndMatch };
    constexpr Leaving LeavingAs(bool titleHasEndMatch, bool hostsSystemLinkMatch, bool matchRuns)
    {
        return titleHasEndMatch && hostsSystemLinkMatch && matchRuns ? Leaving::EndMatch : Leaving::Disconnect;
    }

    // How recently another copy's datagram makes it "heard": many of a match's
    // or a lobby's packets come in this.
    constexpr double kHeardSeconds = 5.0;

    struct Inputs
    {
        bool paused = false;     // the app closed the pause gate
        bool hidden = false;     // ... because nobody can see the screen (not the editor)
        Mode mode = Mode::Alone;
        bool humans = false;     // another copy was heard in the last kHeardSeconds
        double hiddenFor = 0;    // seconds since the screen was lost; meaningful when hidden
    };

    struct Limits
    {
        double keep = kKeepSeconds;
        double leave = kLeaveSeconds;
    };

    constexpr Mode ModeOf(bool hosting, bool inSession)
    {
        return hosting ? Mode::Host : inSession ? Mode::Joined : Mode::Alone;
    }

    // The table. `humans` of an Alone copy counts for nothing: it is in no
    // session, so there is no match it could be keeping, and what it hears is
    // the network's other business.
    constexpr Action Decide(const Inputs& in, const Limits& limits = {})
    {
        if (!in.paused) return Action::Run;
        if (in.mode == Mode::Alone || !in.humans) return Action::Hold;
        // Paused by the app while the player looks at the screen: the others
        // are kept for as long as that lasts.
        if (!in.hidden) return Action::Keep;
        if (in.hiddenFor < limits.keep) return Action::Keep;
        if (in.hiddenFor < limits.keep + limits.leave) return Action::Leave;
        return Action::Hold;
    }
}
