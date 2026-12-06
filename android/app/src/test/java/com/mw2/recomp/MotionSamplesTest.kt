package com.mw2.recomp

import android.view.InputDevice
import android.view.MotionEvent
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * What Android gives GamepadInput.onMotion when a pad's reports are batched:
 * a trigger pulled and let go inside one frame, or a D-pad that is a hat
 * pressed and let go, is in the event's history, and the event's own values
 * say the pad is at rest (the Retroid Pocket Flip 2's built-in pad: a short
 * pull of a trigger by its axis never reached the game).
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [34])
class MotionSamplesTest {
    private fun report(vararg axes: Pair<Int, Float>) = MotionEvent.PointerCoords().apply {
        for ((axis, value) in axes) setAxisValue(axis, value)
    }

    /** A pad's motion event of these reports, the oldest first: the last is the event's own values, the rest its history. */
    private fun batched(vararg reports: MotionEvent.PointerCoords): MotionEvent {
        val properties = MotionEvent.PointerProperties().apply {
            id = 0
            toolType = MotionEvent.TOOL_TYPE_UNKNOWN
        }
        val event = MotionEvent.obtain(
            0L, 0L, MotionEvent.ACTION_MOVE, 1, arrayOf(properties), arrayOf(reports[0]),
            0, 0, 1f, 1f, 9, 0, InputDevice.SOURCE_JOYSTICK, 0,
        )
        for (at in 1 until reports.size) event.addBatch(at.toLong(), arrayOf(reports[at]), 0)
        return event
    }

    private fun MotionSamples.of(axis: Int): List<Float> = List(size) { value(axis, it) }

    /** What the runtime is told of a pad whose triggers were let go and whose buttons were [held], for this event. */
    private fun told(event: MotionEvent, held: Int = 0): List<PadPush> =
        PadReplay.pushes(PadReadings.of(event), PadTriggers(), held)

    @Test
    fun aPullAndReleaseInsideOneFrameIsStillThere() {
        val event = batched(report(MotionEvent.AXIS_GAS to 1f), report(MotionEvent.AXIS_GAS to 0f))
        // What onMotion read until now: the pull is not in it.
        assertEquals(0f, event.getAxisValue(MotionEvent.AXIS_GAS), 0f)
        val samples = MotionSamples(event)
        assertEquals(2, samples.size)
        assertEquals(listOf(1f, 0f), samples.of(MotionEvent.AXIS_GAS))
    }

    @Test
    fun anEventWithNoHistoryIsOneSample() {
        val samples = MotionSamples(batched(report(MotionEvent.AXIS_GAS to 0.6f)))
        assertEquals(1, samples.size)
        assertEquals(listOf(0.6f), samples.of(MotionEvent.AXIS_GAS))
    }

    @Test
    fun theSamplesComeOldestFirstAndTheEventsOwnValuesLast() {
        val gas = floatArrayOf(0f, 0.4f, 1f, 0.2f, 0f)
        val samples = MotionSamples(batched(*Array(gas.size) { report(MotionEvent.AXIS_GAS to gas[it]) }))
        assertEquals(5, samples.size)
        assertEquals(gas.toList(), samples.of(MotionEvent.AXIS_GAS))
    }

    @Test
    fun everyAxisIsReadAtTheSameSample() {
        val samples = MotionSamples(
            batched(
                report(MotionEvent.AXIS_GAS to 1f, MotionEvent.AXIS_HAT_X to 0f),
                report(MotionEvent.AXIS_GAS to 0f, MotionEvent.AXIS_HAT_X to 1f),
            ),
        )
        assertEquals(listOf(1f, 0f), samples.of(MotionEvent.AXIS_GAS))
        assertEquals(listOf(0f, 1f), samples.of(MotionEvent.AXIS_HAT_X))
    }

    @Test
    fun aRightTriggerTapByItsAxisReachesTheRuntimeWhicheverNameTheAxisHas() {
        for (axis in listOf(MotionEvent.AXIS_GAS, MotionEvent.AXIS_RTRIGGER)) {
            val event = batched(report(axis to 1f), report(axis to 0f))
            assertEquals("axis $axis", listOf(PadPush(0, 0, 255), PadPush(0, 0, 0)), told(event))
        }
    }

    @Test
    fun aLeftTriggerTapByItsAxisReachesTheRuntimeWhicheverNameTheAxisHas() {
        for (axis in listOf(MotionEvent.AXIS_BRAKE, MotionEvent.AXIS_LTRIGGER)) {
            val event = batched(report(axis to 1f), report(axis to 0f))
            assertEquals("axis $axis", listOf(PadPush(0, 255, 0), PadPush(0, 0, 0)), told(event))
        }
    }

    @Test
    fun aDpadTapByTheHatReachesTheRuntimeInEveryDirection() {
        val directions = listOf(
            MotionEvent.AXIS_HAT_X to 1f to NativeBridge.RIGHT,
            MotionEvent.AXIS_HAT_X to -1f to NativeBridge.LEFT,
            MotionEvent.AXIS_HAT_Y to -1f to NativeBridge.UP,
            MotionEvent.AXIS_HAT_Y to 1f to NativeBridge.DOWN,
        )
        for ((axisAndValue, bit) in directions) {
            val (axis, value) = axisAndValue
            val event = batched(report(axis to value), report(axis to 0f))
            assertEquals("hat $axis $value", listOf(PadPush(bit, 0, 0), PadPush(0, 0, 0)), told(event))
        }
    }

    @Test
    fun aHatTapLeavesTheButtonsThatAreHeld() {
        val event = batched(report(MotionEvent.AXIS_HAT_X to 1f), report(MotionEvent.AXIS_HAT_X to 0f))
        assertEquals(
            listOf(PadPush(NativeBridge.A or NativeBridge.RIGHT, 0, 0), PadPush(NativeBridge.A, 0, 0)),
            told(event, held = NativeBridge.A),
        )
    }

    @Test
    fun aSlowPullThatNothingBatchedIsOneCallAsBefore() {
        val event = batched(report(MotionEvent.AXIS_GAS to 0.5f))
        assertEquals(listOf(PadPush(0, 0, 127)), told(event))
    }

    @Test
    fun aStickOnTheMoveInsideOneFrameIsOneCallWithTheNewestValue() {
        val event = batched(
            report(MotionEvent.AXIS_X to 0.2f), report(MotionEvent.AXIS_X to 0.5f), report(MotionEvent.AXIS_X to 0.9f),
        )
        assertEquals(1, told(event).size)
        val readings = PadReadings.of(event)
        assertEquals(3, readings.size)
        // The sticks are the newest report's: GamepadInput.onMotion takes them from the last reading.
        assertEquals(readings.last().lx, (0.9f - 0.08f) / (1f - 0.08f), 1e-6f)
    }
}
