package com.mw2.recomp

/**
 * What the app shows and holds while the game is away, from what the runtime
 * says of it (`nativeAway`, runtime/away_policy.h): the line in the game's
 * notification, whether it offers to end the match, and whether the phone's
 * processor is kept awake.
 *
 * The runtime decides what the game does (held, kept for the other players,
 * left their match); this decides what the player is told and what the phone
 * is asked for, and is pure so that a test holds it ([AwayNoticeTest]).
 *
 * The processor is kept awake only while the game is kept for others, for the
 * time they are kept and a margin and no longer, by the lock's own time out:
 * a game that is not seen and not kept lets the phone sleep, and one that is
 * kept does not stop going on behind a screen that is off.
 */
object AwayNotice {
    // Where the game stands (runtime/away.h, State::Where).
    const val PLAYING = 0
    const val HELD = 1
    const val KEPT = 2
    const val ENDED = 3

    // In what role (State::Role).
    const val NOBODY = 0
    const val HOSTS = 1
    const val JOINED = 2

    /** What the processor is held for, past the time the others are kept: the game leaves their match in it. */
    const val MARGIN_MS = 30_000L

    /** How often a game that is kept is looked at again: it may be held or have left by then. */
    const val RECHECK_MS = 10_000L

    /**
     * What is left of the lock once the game has been told to leave the match: the leave is a few seconds of its
     * frames, or about ten for a System Link host's End Game, which the runtime gives 30 s at most
     * (runtime/away_policy.h, kEndMatchSeconds).
     */
    const val LEAVE_MS = 30_000L

    /** Which line the notification says. */
    enum class Line { RUNNING, HELD, KEPT_HOST, KEPT_GUEST, ENDED }

    /** What is done with the wake lock: held for [Plan.lockMs] at most, cut down to [Plan.lockMs] where it is held, or let go. */
    enum class Lock { HOLD, SHORTEN, RELEASE }

    data class Plan(
        val line: Line,
        /** The minutes left of the time the others are kept, for the lines that say them. */
        val minutes: Int,
        /** An End match button on the notification. */
        val endMatch: Boolean,
        val lock: Lock,
        /** The wake lock's own time out, for [Lock.HOLD] and [Lock.SHORTEN]. */
        val lockMs: Long,
        /** When to ask the runtime again; 0 when nothing is to change before the game is back. */
        val recheckMs: Long,
    )

    /**
     * [shown]: somebody sees the game (Visibility), so it is not away at all,
     * whatever the runtime says of a pause the app made under the player's
     * eyes. [where], [role] and [secondsLeft] are the runtime's.
     */
    fun plan(shown: Boolean, where: Int, role: Int, secondsLeft: Int): Plan {
        if (shown || where == PLAYING) return Plan(Line.RUNNING, 0, false, Lock.RELEASE, 0, 0)
        return when (where) {
            HELD -> Plan(Line.HELD, 0, false, Lock.RELEASE, 0, 0)
            KEPT -> {
                val left = secondsLeft.coerceAtLeast(0)
                Plan(
                    line = if (role == HOSTS) Line.KEPT_HOST else Line.KEPT_GUEST,
                    minutes = ((left + 59) / 60).coerceAtLeast(1),
                    endMatch = true,
                    lock = Lock.HOLD,
                    lockMs = left * 1000L + MARGIN_MS,
                    recheckMs = RECHECK_MS,
                )
            }
            // The game was told to leave the match (the bound, or End match), which it does in its
            // own frames, a few seconds: the lock that has been held until now is cut down to what
            // they need, and not left to run out the time the others were to be kept.
            ENDED -> Plan(Line.ENDED, 0, false, Lock.SHORTEN, LEAVE_MS, 0)
            else -> Plan(Line.RUNNING, 0, false, Lock.RELEASE, 0, 0)
        }
    }
}
