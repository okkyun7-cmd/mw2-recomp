package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * What the app shows and holds while the game is away (AwayNotice), from what
 * the runtime says of it (runtime/away_policy.h): a game that is seen says
 * nothing new and holds nothing; one that is held lets the phone sleep; one
 * that is kept for other players holds the processor, for the time they are
 * kept and a margin and no longer, and offers to end the match.
 */
class AwayNoticeTest {
    private fun plan(shown: Boolean, where: Int, role: Int = AwayNotice.NOBODY, left: Int = -1) =
        AwayNotice.plan(shown, where, role, left)

    @Test
    fun aGameThatIsSeenSaysTheOldLineAndHoldsNothing() {
        // Whatever the runtime says of a pause the app made under the player's eyes (the controls' editor).
        for (where in listOf(AwayNotice.PLAYING, AwayNotice.HELD, AwayNotice.KEPT, AwayNotice.ENDED)) {
            val p = plan(true, where, AwayNotice.HOSTS, 300)
            assertEquals("where=$where", AwayNotice.Line.RUNNING, p.line)
            assertFalse(p.endMatch)
            assertEquals(AwayNotice.Lock.RELEASE, p.lock)
            assertEquals(0L, p.recheckMs)
        }
    }

    @Test
    fun aGameAtPlayIsNotAway() {
        val p = plan(false, AwayNotice.PLAYING)
        assertEquals(AwayNotice.Line.RUNNING, p.line)
        assertEquals(AwayNotice.Lock.RELEASE, p.lock)
    }

    @Test
    fun aHeldGameLetsThePhoneSleepAndHasNothingToAsk() {
        val p = plan(false, AwayNotice.HELD, AwayNotice.NOBODY)
        assertEquals(AwayNotice.Line.HELD, p.line)
        assertFalse(p.endMatch)
        assertEquals(AwayNotice.Lock.RELEASE, p.lock)
        // Nothing changes until the game is back: it is deaf as well as still.
        assertEquals(0L, p.recheckMs)
    }

    @Test
    fun aKeptHostSaysItsMinutesOffersTheEndAndHoldsTheProcessor() {
        val p = plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, 480)
        assertEquals(AwayNotice.Line.KEPT_HOST, p.line)
        assertEquals(8, p.minutes)
        assertTrue(p.endMatch)
        assertEquals(AwayNotice.Lock.HOLD, p.lock)
        // The time they are kept and a margin, not a second more: the lock's own time out is the bound.
        assertEquals(480_000L + AwayNotice.MARGIN_MS, p.lockMs)
        assertEquals(AwayNotice.RECHECK_MS, p.recheckMs)
    }

    @Test
    fun aKeptGuestHasItsOwnLineAndTheSameBound() {
        val p = plan(false, AwayNotice.KEPT, AwayNotice.JOINED, 125)
        assertEquals(AwayNotice.Line.KEPT_GUEST, p.line)
        assertEquals(3, p.minutes)
        assertTrue(p.endMatch)
        assertEquals(AwayNotice.Lock.HOLD, p.lock)
        assertEquals(125_000L + AwayNotice.MARGIN_MS, p.lockMs)
    }

    @Test
    fun minutesRoundUpAndNeverSayZero() {
        assertEquals(1, plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, 1).minutes)
        assertEquals(1, plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, 60).minutes)
        assertEquals(2, plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, 61).minutes)
        assertEquals(10, plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, 600).minutes)
        // The last seconds, and a runtime that says nothing yet.
        assertEquals(1, plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, 0).minutes)
        assertEquals(1, plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, -1).minutes)
    }

    @Test
    fun theLockIsNeverLongerThanTheTimeLeftAndAMargin() {
        // The bound of "never silently for hours": whatever the runtime says, the lock ends by itself soon after.
        for (left in listOf(-1, 0, 1, 59, 600, 3600)) {
            val p = plan(false, AwayNotice.KEPT, AwayNotice.HOSTS, left)
            assertTrue("left=$left", p.lockMs <= left.coerceAtLeast(0) * 1000L + AwayNotice.MARGIN_MS)
            assertTrue("left=$left", p.lockMs >= AwayNotice.MARGIN_MS)
        }
    }

    @Test
    fun aGameThatLeftTheMatchSaysSoAndCutsTheLockToWhatTheLeaveNeeds() {
        val p = plan(false, AwayNotice.ENDED, AwayNotice.HOSTS, 0)
        assertEquals(AwayNotice.Line.ENDED, p.line)
        assertFalse(p.endMatch)
        // Not let go at once: the title is leaving the match in its own frames. Not left to run out either: End match
        // pressed with minutes of the bound left held the processor awake for those minutes (AYN Thor, 20 min bound).
        assertEquals(AwayNotice.Lock.SHORTEN, p.lock)
        assertEquals(AwayNotice.LEAVE_MS, p.lockMs)
        assertTrue(p.lockMs <= AwayNotice.MARGIN_MS)
        // A System Link host of Modern Warfare 2's match leaves with End Game, which the runtime gives 30 s
        // (away_policy.h's kEndMatchSeconds): the processor stays awake that long, not 10 s.
        assertTrue(p.lockMs >= 30_000L)
        assertEquals(0L, p.recheckMs)
    }

    @Test
    fun onlyAKeptGameHoldsTheProcessor() {
        val holds = mutableListOf<Int>()
        for (where in listOf(AwayNotice.PLAYING, AwayNotice.HELD, AwayNotice.KEPT, AwayNotice.ENDED, 9))
            for (shown in listOf(true, false))
                if (plan(shown, where, AwayNotice.HOSTS, 100).lock == AwayNotice.Lock.HOLD) holds.add(where)
        assertEquals(listOf(AwayNotice.KEPT), holds)
    }

    @Test
    fun aStateThisAppDoesNotKnowIsTheOldLine() {
        val p = plan(false, 9)
        assertEquals(AwayNotice.Line.RUNNING, p.line)
        assertEquals(AwayNotice.Lock.RELEASE, p.lock)
    }
}
