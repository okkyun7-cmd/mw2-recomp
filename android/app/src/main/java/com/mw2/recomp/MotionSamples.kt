package com.mw2.recomp

import android.view.MotionEvent
import kotlin.math.abs

/**
 * The reports a motion event stands for.
 *
 * Android does not deliver a pad's axis reports one by one: those that come
 * in between two frames of the app arrive as a single event, whose own
 * values are the newest report and whose history ([MotionEvent.getHistorySize])
 * is the older ones. A trigger pulled and let go inside one frame -- a tap,
 * 33 ms at 30 frames a second -- is in the history and nowhere else: the
 * event ends with the trigger at rest. Reading only the event's own values,
 * as GamepadInput did, never saw it, however the runtime held on to what it
 * was told (tap_latch.h). The same goes for the left trigger and for a D-pad
 * that is a hat (AXIS_HAT_X, AXIS_HAT_Y), the other axes that stand for a button.
 *
 * The samples are numbered from the oldest, 0, to the newest, `size - 1`.
 */
internal class MotionSamples(private val event: MotionEvent) {
    private val history = event.historySize

    /** The history and the event's own values. */
    val size: Int get() = history + 1

    /** [axis] at [sample]; the first pointer's, which is the only one a pad has. */
    fun value(axis: Int, sample: Int): Float =
        if (sample < history) event.getHistoricalAxisValue(axis, sample) else event.getAxisValue(axis)
}

/** What a pad reported at one sample of a motion event: sticks (the dead zone taken out), triggers (0 to 1) and hat. */
internal class PadReading(
    val lx: Float, val ly: Float, val rx: Float, val ry: Float,
    val lt: Float, val rt: Float, val hatX: Float, val hatY: Float,
) {
    /** Sticks centred, triggers let go, hat in the middle: a pad's first report on connecting. */
    val atRest: Boolean
        get() = lx == 0f && ly == 0f && rx == 0f && ry == 0f && lt <= 0.1f && rt <= 0.1f &&
            abs(hatX) <= 0.5f && abs(hatY) <= 0.5f
}

/** The readings of a motion event, oldest first. */
internal object PadReadings {
    fun of(event: MotionEvent): List<PadReading> {
        val samples = MotionSamples(event)
        return List(samples.size) { reading(event, samples, it) }
    }

    private fun reading(event: MotionEvent, samples: MotionSamples, at: Int): PadReading {
        fun value(which: Int) = samples.value(which, at)
        val lx = stick(event, MotionEvent.AXIS_X, value(MotionEvent.AXIS_X))
        val ly = stick(event, MotionEvent.AXIS_Y, value(MotionEvent.AXIS_Y))
        val rx = if (has(event, MotionEvent.AXIS_Z)) stick(event, MotionEvent.AXIS_Z, value(MotionEvent.AXIS_Z))
        else stick(event, MotionEvent.AXIS_RX, value(MotionEvent.AXIS_RX))
        val ry = if (has(event, MotionEvent.AXIS_RZ)) stick(event, MotionEvent.AXIS_RZ, value(MotionEvent.AXIS_RZ))
        else stick(event, MotionEvent.AXIS_RY, value(MotionEvent.AXIS_RY))
        val lt = value(MotionEvent.AXIS_LTRIGGER).takeIf { it > 0f } ?: value(MotionEvent.AXIS_BRAKE)
        val rt = value(MotionEvent.AXIS_RTRIGGER).takeIf { it > 0f } ?: value(MotionEvent.AXIS_GAS)
        // Some pads report the d-pad as a hat rather than as keys.
        return PadReading(lx, ly, rx, ry, lt, rt, value(MotionEvent.AXIS_HAT_X), value(MotionEvent.AXIS_HAT_Y))
    }

    private fun has(event: MotionEvent, axis: Int): Boolean =
        event.device?.getMotionRange(axis, event.source) != null

    /**
     * One axis, with the device's own flat zone taken out. A worn stick that
     * rests at 0.12 would otherwise walk the player into a wall; the device
     * knows how far it drifts and says so.
     */
    private fun stick(event: MotionEvent, which: Int, raw: Float): Float {
        val range = event.device?.getMotionRange(which, event.source)
        val flat = range?.flat ?: 0.05f
        val dead = maxOf(flat, 0.08f)
        if (abs(raw) <= dead) return 0f
        val sign = if (raw < 0) -1f else 1f
        return sign * ((abs(raw) - dead) / (1f - dead)).coerceIn(0f, 1f)
    }
}

/** What one call of `NativeBridge.nativePadState` carries besides the sticks: the buttons, and the triggers from 0 to 255. */
internal data class PadPush(val buttons: Int, val leftTrigger: Int, val rightTrigger: Int)

/**
 * What the runtime is told of the readings of one motion event.
 *
 * The runtime keeps a press that came and went between two of the title's
 * reads (tap_latch.h), but only one it was told of, so the buttons that are
 * axes -- the triggers and the hat -- are handed on reading by reading, oldest
 * first. A reading that says what the one before it did is not told again: a
 * held trigger, a stick on the move, a slow analogue pull that stays on one
 * side of the title's dead zone is told once, as before the history was read;
 * a tap is told as it was, pressed and then let go. The newest reading is
 * always told, and it is the one the sticks are taken from: their history is
 * not replayed, the newest report wins.
 *
 * No Android here, so the rule is tested on its own (PadReplayTest).
 */
internal object PadReplay {
    private const val DPAD = NativeBridge.UP or NativeBridge.DOWN or NativeBridge.LEFT or NativeBridge.RIGHT

    /**
     * The calls to make for [readings] (oldest first), given the pad's [buttons]
     * as they were and its [triggers], which end as the newest reading has them:
     * one for each reading that changes a button or a trigger, and one for the
     * newest whatever it changes. So one call when only a stick moved, and
     * never more than there are readings.
     */
    fun pushes(readings: List<PadReading>, triggers: PadTriggers, buttons: Int): List<PadPush> {
        val calls = ArrayList<PadPush>(2)
        var told = PadPush(buttons, triggers.value(PadTriggers.LEFT), triggers.value(PadTriggers.RIGHT))
        for ((at, read) in readings.withIndex()) {
            triggers.axis(PadTriggers.LEFT, read.lt)
            triggers.axis(PadTriggers.RIGHT, read.rt)
            var bits = told.buttons and DPAD.inv()
            if (read.hatX < -0.5f) bits = bits or NativeBridge.LEFT
            if (read.hatX > 0.5f) bits = bits or NativeBridge.RIGHT
            if (read.hatY < -0.5f) bits = bits or NativeBridge.UP
            if (read.hatY > 0.5f) bits = bits or NativeBridge.DOWN
            val now = PadPush(bits, triggers.value(PadTriggers.LEFT), triggers.value(PadTriggers.RIGHT))
            if (now != told || at == readings.lastIndex) calls.add(now)
            told = now
        }
        return calls
    }
}
