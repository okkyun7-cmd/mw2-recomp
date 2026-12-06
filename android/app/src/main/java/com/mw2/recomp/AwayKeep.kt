package com.mw2.recomp

import android.content.Context
import android.os.PowerManager

/**
 * The Android side of [AwayNotice], in the run's process: the processor's
 * wake lock and the line in the game's notification ([GameService]).
 *
 * The lock is held only while the game is kept going for other players with
 * the screen away, for the time they are kept and a margin: it is taken with
 * its own time out, so a run that is forgotten, or a bug here, cannot hold the
 * phone awake for hours. A game that is not kept lets the phone sleep.
 */
object AwayKeep {
    private const val TAG = "mw2:match-kept"

    private var lock: PowerManager.WakeLock? = null

    /** What was last asked for, which the service says again when it starts. */
    @Volatile
    var current: AwayNotice.Plan = AwayNotice.plan(true, AwayNotice.PLAYING, AwayNotice.NOBODY, -1)
        private set

    fun apply(context: Context, plan: AwayNotice.Plan) {
        when (plan.lock) {
            AwayNotice.Lock.HOLD -> hold(context, plan.lockMs)
            AwayNotice.Lock.RELEASE -> release()
            AwayNotice.Lock.SHORTEN -> shorten(plan.lockMs)
        }
        // The lock's time out moves with every look; the words do not.
        val words = plan.line != current.line || plan.minutes != current.minutes || plan.endMatch != current.endMatch
        current = plan
        if (words) GameService.say(context, plan)
    }

    /** The End match button was pressed: the runtime has been told, and says where the game stands now. */
    fun afterEnd(context: Context) {
        if (!NativeBridge.isLoaded()) return
        val state = IntArray(3)
        NativeBridge.nativeAway(state)
        // The button is on the notification only while nobody sees the game.
        apply(context, AwayNotice.plan(false, state[0], state[1], state[2]))
    }

    private fun hold(context: Context, milliseconds: Long) {
        val held = lock ?: (context.getSystemService(Context.POWER_SERVICE) as PowerManager)
            .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, TAG)
            .apply { setReferenceCounted(false) }
            .also { lock = it }
        // Not counted: asking again moves the time out, which is what a look
        // at the runtime a few seconds later wants.
        held.acquire(milliseconds)
    }

    /** The game was told to leave the match: a lock that is held is cut down to what the leave needs; none is taken. */
    private fun shorten(milliseconds: Long) {
        lock?.let { if (it.isHeld) it.acquire(milliseconds) }
    }

    /** The lock let go, whatever time it had left; the run is over or the game is seen. */
    fun release() {
        lock?.let { if (it.isHeld) it.release() }
    }
}
