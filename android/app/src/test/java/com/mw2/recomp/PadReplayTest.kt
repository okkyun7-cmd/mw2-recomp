package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * What the runtime is told of the readings in one motion event (PadReplay):
 * a tap that is in the history reaches it, and what was told before the
 * history was read -- a held trigger, a slow pull, a stick on the move -- is
 * told the same, in no more calls.
 */
class PadReplayTest {
    private val up = NativeBridge.UP
    private val right = NativeBridge.RIGHT
    private val a = NativeBridge.A

    private fun reading(lt: Float = 0f, rt: Float = 0f, hatX: Float = 0f, hatY: Float = 0f, lx: Float = 0f) =
        PadReading(lx, 0f, 0f, 0f, lt, rt, hatX, hatY)

    private fun pushes(vararg readings: PadReading, triggers: PadTriggers = PadTriggers(), buttons: Int = 0) =
        PadReplay.pushes(readings.toList(), triggers, buttons)

    @Test
    fun aRightTriggerPulledAndLetGoInOneEventIsToldPulledAndThenLetGo() {
        assertEquals(listOf(PadPush(0, 0, 255), PadPush(0, 0, 0)), pushes(reading(rt = 1f), reading(rt = 0f)))
    }

    @Test
    fun aLeftTriggerPulledAndLetGoInOneEventIsToldPulledAndThenLetGo() {
        assertEquals(listOf(PadPush(0, 255, 0), PadPush(0, 0, 0)), pushes(reading(lt = 1f), reading(lt = 0f)))
    }

    @Test
    fun aHatPressedAndLetGoInOneEventIsToldPressedAndThenLetGo() {
        assertEquals(listOf(PadPush(right, 0, 0), PadPush(0, 0, 0)), pushes(reading(hatX = 1f), reading(hatX = 0f)))
        assertEquals(listOf(PadPush(up, 0, 0), PadPush(0, 0, 0)), pushes(reading(hatY = -1f), reading(hatY = 0f)))
    }

    @Test
    fun aHatTapKeepsTheButtonsThatAreHeld() {
        assertEquals(
            listOf(PadPush(a or right, 0, 0), PadPush(a, 0, 0)),
            pushes(reading(hatX = 1f), reading(hatX = 0f), buttons = a),
        )
    }

    @Test
    fun aTriggerAndAHatInTheSameFrameAreToldTogether() {
        assertEquals(
            listOf(PadPush(right, 0, 255), PadPush(0, 0, 0)),
            pushes(reading(rt = 1f, hatX = 1f), reading()),
        )
    }

    @Test
    fun aPullLetGoAndPulledAgainInOneEventEndsPulled() {
        val told = pushes(reading(rt = 1f), reading(rt = 0f), reading(rt = 1f))
        assertEquals(listOf(255, 0, 255), told.map { it.rightTrigger })
    }

    @Test
    fun aHeldTriggerIsToldOnceWhateverTheHistory() {
        val triggers = PadTriggers().apply { axis(PadTriggers.RIGHT, 1f) }
        val told = pushes(reading(rt = 1f), reading(rt = 1f), reading(rt = 1f), reading(rt = 1f), triggers = triggers)
        assertEquals(listOf(PadPush(0, 0, 255)), told)
    }

    @Test
    fun aHeldKeyIsNotLetGoByTheReportsOfAnAxisAtRest() {
        // A pad that sends both: every stick report carries the trigger axes at 0.
        val triggers = PadTriggers().apply { key(PadTriggers.RIGHT, true) }
        val told = pushes(reading(), reading(), reading(), triggers = triggers)
        assertEquals(listOf(PadPush(0, 0, 255)), told)
    }

    @Test
    fun aSlowAnalogPullReadsAsBefore() {
        // What onMotion told when it read only the newest report is the last call here, with the same value;
        // the calls before it only carry the steps the pull made on the way.
        val told = pushes(reading(rt = 0.1f), reading(rt = 0.2f), reading(rt = 0.3f))
        assertEquals(listOf(25, 51, 76), told.map { it.rightTrigger })
        assertEquals(PadPush(0, 0, PadTriggers().also { it.axis(PadTriggers.RIGHT, 0.3f) }.value(PadTriggers.RIGHT)), told.last())
    }

    @Test
    fun aStickOnTheMoveIsOneCallHoweverLongTheHistory() {
        val moving = Array(12) { reading(lx = it / 12f) }
        assertEquals(listOf(PadPush(0, 0, 0)), pushes(*moving))
    }

    @Test
    fun aSingleReportIsOneCallEvenWhenItChangesNothing() {
        assertEquals(listOf(PadPush(0, 0, 0)), pushes(reading()))
    }

    @Test
    fun noMoreCallsThanThereAreReadings() {
        val steps = Array(8) { reading(rt = (it + 1) / 8f, lt = 1f - it / 8f) }
        assertTrue(pushes(*steps).size <= steps.size)
    }

    @Test
    fun theTriggersEndAsTheNewestReadingHasThem() {
        val triggers = PadTriggers()
        pushes(reading(rt = 1f), reading(rt = 0f), triggers = triggers)
        assertEquals(0, triggers.value(PadTriggers.RIGHT))
        pushes(reading(rt = 0f), reading(rt = 0.5f), triggers = triggers)
        assertEquals(127, triggers.value(PadTriggers.RIGHT))
    }
}
