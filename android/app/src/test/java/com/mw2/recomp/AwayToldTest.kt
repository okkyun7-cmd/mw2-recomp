package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * What a GameActivity instance tells the runtime of the pause (AwayTold). The
 * runtime outlives the activity, so an instance the system recreates over a
 * spell away finds a run whose gate its predecessor's onPause closed: the
 * system's language, font size or bold text changed, or on Android 12 and later
 * a wallpaper change, none of them in the manifest's configChanges. Its first
 * sync works out paused=false; an instance that began by taking itself to have
 * told the runtime `false` never opens the gate, and the run stays frozen and
 * mute for good.
 */
class AwayToldTest {

    @Test
    fun aNewInstanceTellsTheRuntimeOnItsFirstSyncWhateverItWorksOut() {
        // The case of the recreated activity is (false, false): shown, no editor.
        for (paused in listOf(false, true))
            for (hidden in listOf(false, true))
                assertTrue("first sync paused=$paused hidden=$hidden", AwayTold().needsTelling(paused, hidden))
    }

    @Test
    fun anInstanceTellsOnlyWhatChanged() {
        val told = AwayTold()
        assertTrue(told.needsTelling(false, false))
        assertFalse(told.needsTelling(false, false))
        assertFalse(told.needsTelling(false, false))
        assertTrue(told.needsTelling(true, true))       // the screen went off
        assertFalse(told.needsTelling(true, true))
        assertTrue(told.needsTelling(true, false))      // the controls' editor, hidden no longer
        assertTrue(told.needsTelling(false, false))     // and back
        assertFalse(told.needsTelling(false, false))
    }

    @Test
    fun anActivityRecreatedOverASpellAwayOpensTheGateItsPredecessorClosed() {
        // The run, as the native side holds it: what the last nativeSetPaused said.
        var gatePaused = false
        fun sync(told: AwayTold, paused: Boolean, hidden: Boolean) {
            if (told.needsTelling(paused, hidden)) gatePaused = paused
        }

        val before = AwayTold()
        sync(before, false, false)      // in play
        sync(before, true, true)        // Home: onPause closes the gate
        assertTrue(gatePaused)

        // The font size changes while the game is away, and the system recreates the activity.
        val after = AwayTold()
        sync(after, false, false)       // the new instance is resumed and shown
        assertFalse("the gate stayed closed for good", gatePaused)
        assertEquals(false, gatePaused)
    }

    @Test
    fun anActivityRecreatedWhileTheGameIsPlayedTellsTheRunItsStateToo() {
        var told = 0
        val after = AwayTold()
        if (after.needsTelling(false, false)) told++
        assertEquals(1, told)           // harmless: audio::SetPaused and title_pulse::Away(false) return at once
    }
}
