package com.mw2.recomp

import android.view.Display
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * Whether anybody can see the game (Visibility): the activity in front, the
 * display on and the device interactive, all three. A Retroid Pocket Flip 2
 * was found with a game that had gone on for 15 hours behind a screen that was
 * off, and the pause that followed the lifecycle alone is not the whole answer
 * on a phone that dozes or turns its display off without sleeping.
 */
class VisibilityTest {

    @Test
    fun onlyAnOnDisplayShowsAWindow() {
        assertTrue(Visibility.displayShows(Display.STATE_ON))
        assertTrue(Visibility.displayShows(Display.STATE_VR))
        for (state in listOf(Display.STATE_OFF, Display.STATE_DOZE, Display.STATE_DOZE_SUSPEND, Display.STATE_ON_SUSPEND))
            assertFalse("state $state", Visibility.displayShows(state))
    }

    @Test
    fun aDisplayThatCannotBeReadIsTakenToShow() {
        // A game that is being played must not be stopped on a guess.
        assertTrue(Visibility.displayShows(null))
        assertTrue(Visibility.displayShows(Display.STATE_UNKNOWN))
    }

    @Test
    fun theWholeTableOfFrontDisplayAndDevice() {
        val states = listOf(Display.STATE_ON, Display.STATE_OFF, Display.STATE_DOZE)
        for (resumed in listOf(true, false))
            for (state in states)
                for (interactive in listOf(true, false)) {
                    val expected = resumed && state == Display.STATE_ON && interactive
                    assertEquals(
                        "resumed=$resumed display=$state interactive=$interactive",
                        expected,
                        Visibility.shown(resumed, state, interactive),
                    )
                }
    }

    @Test
    fun aScreenOffBehindAResumedActivityIsNotShown() {
        // The case the lifecycle alone misses: the activity was never told.
        assertFalse(Visibility.shown(true, Display.STATE_OFF, true))
        assertFalse(Visibility.shown(true, Display.STATE_DOZE, false))
        assertFalse(Visibility.shown(true, Display.STATE_ON, false))
    }

    @Test
    fun anotherAppInFrontWithTheScreenOnIsNotShown() {
        assertFalse(Visibility.shown(false, Display.STATE_ON, true))
    }

    @Test
    fun whatCannotBeAskedCountsAsYes() {
        assertTrue(Visibility.shown(true, null, null))
        assertTrue(Visibility.shown(true, Display.STATE_ON, null))
        assertFalse(Visibility.shown(false, null, null))
    }
}
