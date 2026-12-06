package com.mw2.recomp

import android.view.Display

/**
 * Whether anybody can see the game: the one rule for when it is paused.
 *
 * An activity is told it is not in front when another app comes up or the
 * screen goes off, and that is where the pause began. It is not the whole
 * answer on every phone: one that dozes, or whose display is turned off
 * without the phone sleeping (a handheld's own screen-off, `cmd display
 * power-off`, an always-on display), may leave an activity resumed, and a
 * game that goes on behind a screen that is off, a hosted match with it,
 * costs the battery hours (a Retroid Pocket Flip 2 was found with one that
 * had run for 15). So the pause follows what is seen: the activity in front
 * *and* the display on *and* the device interactive (GameActivity.syncAway).
 *
 * Pure, so a test holds it ([VisibilityTest]); the activity reads the system.
 */
object Visibility {

    /**
     * Whether a display in [state] (Display.STATE_*) shows what a window
     * draws. Off, dozing and the two suspended states do not (the suspended
     * "on" is the always-on display, which a coprocessor draws); one whose
     * state is not known is taken to, as one that cannot be read must not
     * stop a game that is being played.
     */
    fun displayShows(state: Int?): Boolean = when (state) {
        null, Display.STATE_UNKNOWN, Display.STATE_ON, Display.STATE_VR -> true
        else -> false
    }

    /**
     * Whether the game is seen: [resumed] (between onResume and onPause), the
     * display on, and the device [interactive] -- null when it cannot be asked,
     * which counts as yes for the same reason.
     */
    fun shown(resumed: Boolean, displayState: Int?, interactive: Boolean?): Boolean =
        resumed && displayShows(displayState) && interactive != false
}

/**
 * What one [GameActivity] instance has told the runtime of the pause
 * (`nativeSetPaused`), so that it tells it only what changed -- and tells it
 * everything on its first sync.
 *
 * The runtime outlives the activity: a run that is going on is found again by
 * the next instance (`nativeStart` answers true for it). An activity the system
 * recreates over a spell away (the language, the font size or bold text changed,
 * or on Android 12 and later a wallpaper change) is a new instance that finds a
 * run its predecessor's `onPause` closed the gate of. Its first sync works out
 * paused=false, and an instance that began by believing it had told the runtime
 * `false` would take that for nothing to say: the gate would stay closed for
 * good, the picture frozen or black, the sound paused, and a hosted match still
 * counting its bound. So a new instance has told nothing: null, never `false`.
 *
 * Pure, so a test holds it ([AwayToldTest]).
 */
class AwayTold {
    private var paused: Boolean? = null
    private var hidden: Boolean? = null

    /**
     * Whether the runtime is to be told [paused] and [hidden] now: on the
     * first call of an instance whatever they are, after that when either
     * changed. What is told is remembered.
     */
    fun needsTelling(paused: Boolean, hidden: Boolean): Boolean {
        if (paused == this.paused && hidden == this.hidden) return false
        this.paused = paused
        this.hidden = hidden
        return true
    }
}
