package com.mw2.recomp

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.os.SystemClock
import android.util.AttributeSet
import android.util.Log
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * The on-screen pad: what it looks like, what a finger on it means, and the
 * editor that lets the player move it about.
 *
 * Two jobs in one view because they are the same geometry seen twice. In
 * play it reads fingers and pushes a controller state at the runtime; in
 * edit it reads fingers and moves the controls themselves. Nothing here
 * talks to the guest directly -- it all goes through NativeBridge, which is
 * the only thing the runtime sees.
 */
class TouchOverlayView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null,
) : View(context, attrs) {

    private val prefs by lazy { Prefs(context) }

    var layout: ControlLayout = ControlLayout.defaults()
        set(value) {
            field = value
            releaseEverything()
            invalidate()
        }

    /** Told when the selection changes so the editor's panel can follow. */
    var onSelectionChanged: ((ControlElement?) -> Unit)? = null

    /** Told when a control was moved or resized, so the layout can be saved. */
    var onLayoutEdited: (() -> Unit)? = null

    /** Which axes of a finger's look are turned round (Settings and the game's menu); read for each movement. */
    @Volatile
    var lookInvert: LookInvert = LookInvert.NONE

    /**
     * The game's Menu button is hidden (MenuButtonSetting), so ◀◀ and ▶ together open the menu
     * ([MenuChord]): each is held back for the chord's window before the game sees it.
     */
    var menuChordEnabled: Boolean = false
        set(value) {
            if (field == value) return
            field = value
            releaseEverything()
        }

    /** Told when ◀◀ and ▶ came down together; the game opens its menu. */
    var onMenuChord: (() -> Unit)? = null
    private val menuChord = MenuChord()

    var editing: Boolean = false
        set(value) {
            if (field == value) return
            field = value
            releaseEverything()
            selected = if (value) selected else null
            invalidate()
        }

    var selected: ControlElement? = null
        private set

    /** Snapping makes a tidy row possible with a thumb; the editor offers it. */
    var snapToGrid: Boolean = false

    private val density = resources.displayMetrics.density

    // ---- what is being touched right now ----------------------------------
    // A pointer is claimed by one control for as long as it is down, so a
    // thumb that slides off the fire button keeps firing -- which is what
    // every phone shooter does, and what a player expects.
    private val claims = HashMap<Int, ControlElement>()
    private val stickPositions = HashMap<String, FloatArray>()   // id -> normalised x, y
    private val dpadBits = HashMap<String, Int>()
    private val held = HashSet<String>()
    private val toggled = HashSet<String>()

    // The movement stick of Prefs.floatingStick sits where its finger first came down: id -> x, y in pixels.
    private val floatOrigins = HashMap<String, FloatArray>()
    private val pushScratch = FloatArray(2)

    /**
     * A finger that turns the view as it moves: one on the look area, or
     * one that went down on a button beside it and has been dragged off its
     * resting place -- the thumb on Fire goes on aiming without being
     * lifted. [turning] is false for that one until it has moved further
     * than a pressed thumb wobbles, so pressing a button does not jog the
     * aim.
     */
    private class Look(var lastX: Float, var lastY: Float, val downMillis: Long, var turning: Boolean) {
        val downX = lastX
        val downY = lastY
        var travelled = 0f
    }
    private val looks = HashMap<Int, Look>()

    // A tap on the look area holds the trigger for a moment (Prefs.tapToFire).
    private var tapFiring = false
    private val endTapFire = Runnable {
        tapFiring = false
        pushState()
    }

    // Fire also aims (Prefs.aimWhenFiring): while a press of Fire is being
    // managed (AimWhenFiring) the pad state has both triggers from it. And a
    // movement stick held at its edge presses sprint when the time is up
    // (Prefs.autoSprint, AutoSprint). Both are waited for: [recheckLater]
    // sends the state again when the next of them is due.
    private val aimFire = AimWhenFiring()
    private val autoSprint = AutoSprint()
    private val recheckLater = Runnable {
        pushState()
        invalidate()
    }

    private fun isFire(element: ControlElement) = element.kind == ControlKind.TRIGGER && element.value == 1

    /**
     * A debug build says when a trigger's or a button's finger came down and up, on the clock of the game's `trigger:` and
     * `buttons:` lines (tools/aim_fire.py): what the touch sent, to set beside what the title's poll saw.
     */
    private fun traceTrigger(element: ControlElement, what: String, millis: Long) {
        if (BuildConfig.DEBUG && (element.kind == ControlKind.TRIGGER || element.kind == ControlKind.BUTTON))
            Log.i("TouchTrigger", "${element.id} $what at $millis ms")
    }

    /** The stick that walks: the first left one. */
    private fun isMovementStick(element: ControlElement) = element.kind == ControlKind.STICK && element.value == 0

    /** Aim is held or toggled on: the sights are up or coming up on the player's say. */
    private fun playerAiming(): Boolean = layout.elements.any {
        it.visible && it.kind == ControlKind.TRIGGER && it.value == 0 &&
            (held.contains(it.id) || toggled.contains(it.id))
    }

    // ---- editing -----------------------------------------------------------
    private var dragPointer = -1
    private var dragElement: ControlElement? = null
    private var dragOffsetX = 0f
    private var dragOffsetY = 0f
    private var dragMoved = false
    private var pinchStartDistance = 0f
    private var pinchStartSize = 0f
    private var pinching = false

    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 2f * density
    }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }
    private val subText = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }
    private val highlightPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
    }
    private val notchPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
    }
    private val dimplePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
    }
    private val dashed = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeWidth = 2f * density
        pathEffect = DashPathEffect(floatArrayOf(10f * density, 8f * density), 0f)
    }
    private val path = Path()
    private val box = RectF()
    private val tempRect = RectF()

    init {
        isFocusable = false
        isClickable = false
        setWillNotDraw(false)
    }

    // ---- geometry ----------------------------------------------------------

    private fun centreX(element: ControlElement) = element.xFrac * width
    private fun centreY(element: ControlElement) = element.yFrac * height
    private fun radius(element: ControlElement) = element.sizeDp * density * 0.5f

    /**
     * The look area is the half of the screen its centre is in, all of it:
     * wherever a thumb lands beside the buttons, it turns the view.
     * Everything else is a circle.
     */
    private fun rectOf(element: ControlElement, into: RectF) {
        val left = if (element.xFrac >= 0.5f) width * 0.5f else 0f
        into.set(left, 0f, left + width * 0.5f, height.toFloat())
    }

    /** Whether a control is on the look area's side of the screen. */
    private fun besideLook(element: ControlElement): Boolean {
        val look = layout.elements.firstOrNull { it.kind == ControlKind.LOOK && it.visible } ?: return false
        return (element.xFrac >= 0.5f) == (look.xFrac >= 0.5f)
    }

    private fun hit(element: ControlElement, x: Float, y: Float): Boolean {
        if (element.kind == ControlKind.LOOK) {
            rectOf(element, box)
            return box.contains(x, y)
        }
        // A touch a little outside still counts: glass has no edges to feel,
        // and a button that needs to be hit exactly is a button that gets
        // missed in a firefight.
        val slack = 6f * density
        return hypot(x - centreX(element), y - centreY(element)) <= radius(element) + slack
    }

    /**
     * Buttons first, the look area last: it sits under everything. Where two
     * buttons' circles overlap, the touch is the one's whose centre it is
     * nearer to, in that button's own radii. The first in the layout used to
     * win, and the D-pad is before the triggers there: on a 5.5 inch screen
     * its circle reaches over the middle of LT beside it, so a tap on LT's
     * centre pressed the D-pad's corner and only LT's outer edge was LT.
     */
    private fun elementAt(x: Float, y: Float, includeHidden: Boolean = false): ControlElement? {
        var nearest: ControlElement? = null
        var nearestReach = Float.MAX_VALUE
        for (element in layout.elements) {
            if (element.kind == ControlKind.LOOK) continue
            if (!element.visible && !includeHidden) continue
            // A floating stick is not a place on the screen: the touch it takes is any that no button took.
            if (!editing && prefs.floatingStick && isMovementStick(element)) continue
            if (!hit(element, x, y)) continue
            val reach = hypot(x - centreX(element), y - centreY(element)) / radius(element)
            if (reach < nearestReach) {
                nearest = element
                nearestReach = reach
            }
        }
        if (nearest != null) return nearest
        for (element in layout.elements) {
            if (element.kind != ControlKind.LOOK) continue
            if (!element.visible && !includeHidden) continue
            if (hit(element, x, y)) return element
        }
        return null
    }

    // ---- the state the guest sees -------------------------------------------

    private fun pushState() {
        val now = SystemClock.uptimeMillis()
        val aimFiring = aimFire.managing(now)
        var buttons = 0
        var leftTrigger = 0
        var rightTrigger = 0
        var leftX = 0f
        var leftY = 0f
        var rightX = 0f
        var rightY = 0f

        for (element in layout.elements) {
            if (!element.visible) continue
            val on = held.contains(element.id) || toggled.contains(element.id)
            when (element.kind) {
                ControlKind.BUTTON -> {
                    // ◀◀ and ▶ are held back while they may turn out to be the menu chord.
                    val chordKey = if (menuChordEnabled && !element.toggle) MenuChord.buttonOf(element.id) else -1
                    if (if (chordKey >= 0) menuChord.holds(chordKey, now) else on) buttons = buttons or element.value
                }
                ControlKind.TRIGGER -> if (on && !(aimFiring && isFire(element))) {
                    if (element.value == 0) leftTrigger = 255 else rightTrigger = 255
                }
                ControlKind.DPAD -> buttons = buttons or (dpadBits[element.id] ?: 0)
                ControlKind.STICK -> {
                    val position = stickPositions[element.id]
                    if (position != null) {
                        if (element.value == 0) {
                            leftX += position[0]
                            leftY += position[1]
                        } else {
                            rightX += position[0]
                            rightY += position[1]
                        }
                    }
                }
                ControlKind.LOOK -> Unit   // sent as movement, not as a state
            }
        }
        if (tapFiring) rightTrigger = 255
        if (aimFiring) {
            leftTrigger = 255
            if (aimFire.rightTrigger(now)) rightTrigger = 255
        }
        // Sprint is the left stick's click: pressed for the player while the stick is held at its edge.
        if (prefs.autoSprint) {
            if (autoSprint.update(MoveStick.magnitude(leftX, leftY), now)) buttons = buttons or NativeBridge.L3
        } else {
            autoSprint.cancel()
        }
        NativeBridge.nativeTouchState(
            buttons, leftTrigger, rightTrigger,
            leftX.coerceIn(-1f, 1f), leftY.coerceIn(-1f, 1f),
            rightX.coerceIn(-1f, 1f), rightY.coerceIn(-1f, 1f),
        )
        removeCallbacks(recheckLater)
        val next = minOf(aimFire.nextChangeAt(now), autoSprint.nextChangeAt(now), menuChord.nextChangeAt(now))
        if (next != AimWhenFiring.NOT_YET) postDelayed(recheckLater, max(0L, next - now))
    }

    /** Everything up: called when the pad is hidden, edited, or paused. */
    fun releaseEverything() {
        claims.clear()
        stickPositions.clear()
        floatOrigins.clear()
        dpadBits.clear()
        held.clear()
        // Toggles survive a pause -- a player who was aiming down sights
        // before the phone rang is still aiming when they come back -- but
        // not the editor, which would otherwise leave a bit stuck down.
        if (editing) toggled.clear()
        looks.clear()
        removeCallbacks(endTapFire)
        removeCallbacks(recheckLater)
        aimFire.cancel()
        menuChord.cancel()
        autoSprint.cancel()
        tapFiring = false
        if (NativeBridge.isLoaded()) {
            NativeBridge.nativeLookEnd()
            pushState()
        }
        invalidate()
    }

    // ---- touches --------------------------------------------------------------

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(event: MotionEvent): Boolean {
        if (editing) return editTouch(event)
        return playTouch(event)
    }

    private fun playTouch(event: MotionEvent): Boolean {
        var changed = false
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val index = event.actionIndex
                changed = press(event.getPointerId(index), event.getX(index), event.getY(index), event.eventTime)
            }

            MotionEvent.ACTION_MOVE -> {
                for (index in 0 until event.pointerCount) {
                    val id = event.getPointerId(index)
                    val x = event.getX(index)
                    val y = event.getY(index)
                    looks[id]?.let { look ->
                        // Every sample between frames is sent, with its own
                        // time: the view then turns by the whole of the
                        // finger's path, not by its chord.
                        for (h in 0 until event.historySize) {
                            sendLook(
                                look, event.getHistoricalX(index, h), event.getHistoricalY(index, h),
                                event.getHistoricalEventTime(h),
                            )
                        }
                        sendLook(look, x, y, event.eventTime)
                    }
                    val element = claims[id] ?: continue
                    when (element.kind) {
                        ControlKind.STICK -> { moveStick(element, x, y); changed = true }
                        ControlKind.DPAD -> { moveDpad(element, x, y); changed = true }
                        else -> Unit
                    }
                }
            }

            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> {
                val index = event.actionIndex
                changed = release(event.getPointerId(index), event.getX(index), event.getY(index), event.eventTime)
            }

            MotionEvent.ACTION_CANCEL -> {
                releaseEverything()
                return true
            }
        }
        if (changed) {
            pushState()
            invalidate()
        }
        return true
    }

    private fun triggerHaptic() {
        if (!prefs.vibration) return
        try {
            performHapticFeedback(
                HapticFeedbackConstants.VIRTUAL_KEY,
                HapticFeedbackConstants.FLAG_IGNORE_GLOBAL_SETTING,
            )
        } catch (_: Throwable) {}
    }

    private fun press(pointerId: Int, x: Float, y: Float, millis: Long): Boolean {
        val element = elementAt(x, y) ?: return pressFloatingStick(pointerId, x, y, millis)
        if (element.kind == ControlKind.LOOK) {
            looks[pointerId] = Look(x, y, millis, turning = true)
            return false
        }
        triggerHaptic()
        claims[pointerId] = element
        traceTrigger(element, "down", millis)
        when (element.kind) {
            ControlKind.STICK -> moveStick(element, x, y)
            ControlKind.DPAD -> moveDpad(element, x, y)
            ControlKind.BUTTON, ControlKind.TRIGGER -> {
                if (element.toggle) {
                    val on = !toggled.remove(element.id)
                    if (on) toggled.add(element.id)
                    if (isFire(element) && prefs.aimWhenFiring) {
                        aimFire.delayMillis = prefs.aimWhenFiringDelay.toLong()
                        if (on) aimFire.press(millis, playerAiming()) else aimFire.release(millis)
                    }
                } else {
                    held.add(element.id)
                    if (menuChordEnabled) {
                        val chordKey = MenuChord.buttonOf(element.id)
                        if (chordKey >= 0 && menuChord.press(chordKey, millis)) {
                            // Not from inside the touch: the menu opens over a finger still down.
                            post { onMenuChord?.invoke() }
                        }
                    }
                    if (isFire(element) && prefs.aimWhenFiring) {
                        aimFire.delayMillis = prefs.aimWhenFiringDelay.toLong()
                        aimFire.press(millis, playerAiming())
                    }
                }
                if (besideLook(element)) looks[pointerId] = Look(x, y, millis, turning = false)
            }
            ControlKind.LOOK -> Unit
        }
        return true
    }

    private fun release(pointerId: Int, x: Float, y: Float, millis: Long): Boolean {
        var changed = false
        val look = looks.remove(pointerId)
        if (look != null) {
            // Where the finger really came up. Measured with scripted
            // swipes, a flick of 2 cm turned the view as if it had been
            // 1.7 to 2.2 and ten swipes there and back left it up to four
            // degrees aside, though the view turned by exactly the
            // movements reported: the last of them need not be where the
            // finger stopped (the system resamples a touch between
            // frames). With this the turn is from where the finger went
            // down to where it came up.
            sendLook(look, x, y, millis)
            if (looks.isEmpty()) NativeBridge.nativeLookEnd()
        }
        val element = claims.remove(pointerId)
        if (element != null) {
            traceTrigger(element, "up", millis)
            when (element.kind) {
                ControlKind.STICK -> {
                    stickPositions.remove(element.id)
                    floatOrigins.remove(element.id)
                }
                ControlKind.DPAD -> dpadBits.remove(element.id)
                else -> {
                    held.remove(element.id)
                    if (menuChordEnabled) {
                        val chordKey = MenuChord.buttonOf(element.id)
                        if (chordKey >= 0) menuChord.release(chordKey, millis)
                    }
                    if (isFire(element) && !element.toggle) aimFire.release(millis)
                }
            }
            changed = true
        } else if (look != null && prefs.tapToFire &&
            TouchLook.isTap(look.downMillis, millis, look.travelled, TAP_SLOP_DP * density)
        ) {
            tapFiring = true
            removeCallbacks(endTapFire)
            postDelayed(endTapFire, TouchLook.TAP_FIRE_MILLIS)
            changed = true
        }
        return changed
    }

    private fun sendLook(look: Look, x: Float, y: Float, millis: Long) {
        look.travelled = max(look.travelled, hypot(x - look.downX, y - look.downY))
        if (!look.turning) {
            if (look.travelled <= TAP_SLOP_DP * density) return
            // From here on, not from where it went down: the wobble that
            // was let pass is not made up in one jump.
            look.turning = true
            look.lastX = x
            look.lastY = y
            return
        }
        val dx = x - look.lastX
        val dy = y - look.lastY
        look.lastX = x
        look.lastY = y
        if (dx != 0f || dy != 0f) {
            val invert = lookInvert
            NativeBridge.nativeLookDelta(invert.right(dx), invert.down(dy), millis * NANOS_PER_MILLI)
        }
    }

    /**
     * The movement stick of Prefs.floatingStick: a finger that came down on
     * the stick's side of the screen where no button is takes the stick, and
     * the stick is centred where it came down. Its radius is the stick's
     * own, and it goes where the finger goes within it.
     */
    private fun pressFloatingStick(pointerId: Int, x: Float, y: Float, millis: Long): Boolean {
        if (!prefs.floatingStick) return false
        val stick = layout.elements.firstOrNull { isMovementStick(it) && it.visible } ?: return false
        if (!MoveStick.onMovementSide(x, width.toFloat(), stick.xFrac)) return false
        if (claims.containsValue(stick)) return false
        triggerHaptic()
        claims[pointerId] = stick
        floatOrigins[stick.id] = floatArrayOf(x, y)
        if (BuildConfig.DEBUG) Log.i("TouchStick", "origin ${x.roundToInt()} ${y.roundToInt()} at $millis ms")
        moveStick(stick, x, y)
        return true
    }

    private fun moveStick(element: ControlElement, x: Float, y: Float) {
        val origin = floatOrigins[element.id]
        MoveStick.deflection(
            x, y, origin?.get(0) ?: centreX(element), origin?.get(1) ?: centreY(element), radius(element), pushScratch,
        )
        stickPositions[element.id] = floatArrayOf(pushScratch[0], pushScratch[1])
    }

    private fun moveDpad(element: ControlElement, x: Float, y: Float) {
        val r = radius(element)
        val dx = (x - centreX(element)) / r
        val dy = (y - centreY(element)) / r
        // A dead centre press means nothing; past a third of the way out it
        // is a direction, and both axes can be on at once for the diagonals.
        val threshold = 0.32f
        val oldBits = dpadBits[element.id] ?: 0
        var bits = 0
        if (dy < -threshold) bits = bits or NativeBridge.UP
        if (dy > threshold) bits = bits or NativeBridge.DOWN
        if (dx < -threshold) bits = bits or NativeBridge.LEFT
        if (dx > threshold) bits = bits or NativeBridge.RIGHT
        dpadBits[element.id] = bits
        if (bits != 0 && bits != oldBits) {
            triggerHaptic()
        }
    }

    // ---- editing ----------------------------------------------------------------

    fun select(element: ControlElement?) {
        selected = element
        onSelectionChanged?.invoke(element)
        invalidate()
    }

    private fun editTouch(event: MotionEvent): Boolean {
        when (event.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val x = event.x
                val y = event.y
                // Hidden controls are still reachable in the editor: turning
                // one back on is impossible otherwise.
                val element = elementAt(x, y, includeHidden = true)
                if (element != null) {
                    select(element)
                    dragPointer = event.getPointerId(0)
                    dragElement = element
                    dragOffsetX = centreX(element) - x
                    dragOffsetY = centreY(element) - y
                    dragMoved = false
                } else {
                    select(null)
                    dragElement = null
                    dragPointer = -1
                }
            }

            MotionEvent.ACTION_POINTER_DOWN -> {
                // Two fingers on the selected control resize it. The look
                // area has no size of its own: it is half the screen.
                val element = dragElement ?: selected
                if (element != null && element.adjustable && event.pointerCount == 2) {
                    pinching = true
                    pinchStartDistance = max(1f, spread(event))
                    pinchStartSize = element.sizeDp
                }
            }

            MotionEvent.ACTION_MOVE -> {
                val element = dragElement ?: selected ?: return true
                if (pinching && event.pointerCount >= 2) {
                    val scale = spread(event) / pinchStartDistance
                    element.sizeDp = (pinchStartSize * scale)
                        .coerceIn(ControlLayout.MIN_SIZE_DP, ControlLayout.MAX_SIZE_DP)
                    dragMoved = true
                    onSelectionChanged?.invoke(element)
                    invalidate()
                    return true
                }
                val index = event.findPointerIndex(dragPointer)
                if (index < 0) return true
                var x = event.getX(index) + dragOffsetX
                var y = event.getY(index) + dragOffsetY
                if (snapToGrid) {
                    val step = 24f * density
                    x = (x / step).roundToInt() * step
                    y = (y / step).roundToInt() * step
                }
                // Kept on screen, with a margin so nothing hides under the
                // gesture bar or a punch-hole camera.
                val margin = 8f * density
                element.xFrac = (x.coerceIn(margin, width - margin)) / max(1, width)
                element.yFrac = (y.coerceIn(margin, height - margin)) / max(1, height)
                dragMoved = true
                invalidate()
            }

            MotionEvent.ACTION_POINTER_UP -> {
                if (event.pointerCount <= 2) pinching = false
            }

            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                if (dragMoved) onLayoutEdited?.invoke()
                dragPointer = -1
                dragElement = null
                pinching = false
                dragMoved = false
            }
        }
        return true
    }

    private fun spread(event: MotionEvent): Float {
        if (event.pointerCount < 2) return 1f
        return hypot(event.getX(0) - event.getX(1), event.getY(0) - event.getY(1))
    }

    // ---- drawing ------------------------------------------------------------------

    override fun onDraw(canvas: Canvas) {
        for (element in layout.elements) {
            if (!element.visible && !editing) continue
            val faded = editing && !element.visible
            val alpha = if (editing) max(0.28f, element.alpha) else element.alpha
            when (element.kind) {
                ControlKind.LOOK -> drawLook(canvas, element, faded)
                // A floating stick is drawn where the finger is, and not at all while none is down.
                ControlKind.STICK -> if (editing || !prefs.floatingStick || !isMovementStick(element) ||
                    floatOrigins.containsKey(element.id)
                ) drawStick(canvas, element, alpha, faded)
                ControlKind.DPAD -> drawDpad(canvas, element, alpha, faded)
                ControlKind.BUTTON, ControlKind.TRIGGER -> drawButton(canvas, element, alpha, faded)
            }
            if (editing && element === selected) drawSelection(canvas, element)
        }
    }

    private fun shade(alpha: Float, pressed: Boolean, faded: Boolean): Int {
        val a = (alpha * (if (faded) 0.45f else 1f) * 255).toInt().coerceIn(0, 255)
        return if (pressed) Color.argb(min(255, a + 70), 255, 255, 255)
        else Color.argb(a, 235, 238, 242)
    }

    private fun isOn(element: ControlElement): Boolean =
        held.contains(element.id) || toggled.contains(element.id) || when {
            // Aim lights up while Fire is holding it for the player, Run while the stick has pressed it.
            element.kind == ControlKind.TRIGGER && element.value == 0 -> aimFire.leftTrigger(SystemClock.uptimeMillis())
            element.kind == ControlKind.BUTTON && element.value == NativeBridge.L3 -> autoSprint.sprinting
            else -> false
        }

    companion object {
        /** How far a pressed thumb wobbles without meaning to move. */
        private const val TAP_SLOP_DP = 8f
        private const val NANOS_PER_MILLI = 1_000_000L

        // Authentic Xbox 360 Color Palette
        private const val COLOR_A = 0xFF107C10.toInt()      // Emerald Green
        private const val COLOR_A_GLOW = 0xFF22C55E.toInt()
        private const val COLOR_B = 0xFFB91C1C.toInt()      // Ruby Red
        private const val COLOR_B_GLOW = 0xFFEF4444.toInt()
        private const val COLOR_X = 0xFF1D4ED8.toInt()      // Royal Blue
        private const val COLOR_X_GLOW = 0xFF3B82F6.toInt()
        private const val COLOR_Y = 0xFFD97706.toInt()      // Amber Yellow
        private const val COLOR_Y_GLOW = 0xFFF59E0B.toInt()
        private const val COLOR_RT = 0xFFE11D48.toInt()     // Trigger Fire
        private const val COLOR_RT_GLOW = 0xFFFB7185.toInt()
        private const val COLOR_LT = 0xFF0EA5E9.toInt()     // Trigger Aim
        private const val COLOR_LT_GLOW = 0xFF38BDF8.toInt()
        private const val COLOR_BUMPER_GLOW = 0xFF94A3B8.toInt()

        /** The strength of a legend ([legendColor]) out of [base], 0..255: the same at every opacity, 45% in the editor for a hidden control. */
        internal fun legendAlpha(base: Int, faded: Boolean): Int =
            (base * (if (faded) 0.45f else 1f)).toInt().coerceIn(0, 255)
    }

    /**
     * A legend is a letter, an arrow or a caption (A, ▲, RT, FIRE, RUN, ▶): the marking that says
     * what a control is. It does not follow the control's opacity, which is for the control's own
     * body (fill, rim, glow); a body turned right down to see the game through still has its
     * legend. Only a hidden control shown in the editor ([faded]) dims it.
     */
    private fun legendColor(base: Int, faded: Boolean, r: Int = 255, g: Int = 255, b: Int = 255): Int =
        Color.argb(legendAlpha(base, faded), r, g, b)

    private fun drawButton(canvas: Canvas, element: ControlElement, alpha: Float, faded: Boolean) {
        val r = radius(element)
        val cx = centreX(element)
        val cy = centreY(element)
        val pressed = isOn(element)
        val fadeFactor = if (faded) 0.45f else 1f

        val id = element.id.lowercase()
        val isA = id == "a"
        val isB = id == "b"
        val isX = id == "x"
        val isY = id == "y"
        val isFaceButton = isA || isB || isX || isY
        val isRT = id == "rt"
        val isLT = id == "lt"
        val isBumper = id == "lb" || id == "rb"
        val isThumbClick = id == "l3" || id == "r3"
        val isMenu = id == "start" || id == "back"

        val coreColor = when {
            isA -> COLOR_A
            isB -> COLOR_B
            isX -> COLOR_X
            isY -> COLOR_Y
            isRT -> COLOR_RT
            isLT -> COLOR_LT
            isBumper -> 0xFF334155.toInt()
            else -> 0xFF1E242C.toInt()
        }

        val glowColor = when {
            isA -> COLOR_A_GLOW
            isB -> COLOR_B_GLOW
            isX -> COLOR_X_GLOW
            isY -> COLOR_Y_GLOW
            isRT -> COLOR_RT_GLOW
            isLT -> COLOR_LT_GLOW
            isBumper -> COLOR_BUMPER_GLOW
            else -> 0xFF94A3B8.toInt()
        }

        // Pressed radiant aura glow
        if (pressed) {
            fill.color = Color.argb(
                (alpha * fadeFactor * 130).toInt().coerceIn(0, 255),
                Color.red(glowColor), Color.green(glowColor), Color.blue(glowColor),
            )
            canvas.drawCircle(cx, cy, r * 1.15f, fill)
        }

        if (isFaceButton) {
            // Xbox 360 Jewel Face Button
            // 1. Dark bezel collar
            fill.color = Color.argb(
                (alpha * fadeFactor * 140).toInt().coerceIn(0, 255),
                18, 22, 28,
            )
            canvas.drawCircle(cx, cy, r, fill)

            // Bezel rim stroke
            stroke.color = Color.argb(
                (alpha * fadeFactor * 180).toInt().coerceIn(0, 255),
                48, 56, 70,
            )
            stroke.strokeWidth = max(1.5f, r * 0.05f)
            canvas.drawCircle(cx, cy, r - stroke.strokeWidth * 0.5f, stroke)

            // 2. Translucent jewel dome
            val jewelR = r * 0.84f
            val domeAlpha = if (pressed) 230 else 125
            fill.color = Color.argb(
                (alpha * fadeFactor * domeAlpha).toInt().coerceIn(0, 255),
                Color.red(coreColor), Color.green(coreColor), Color.blue(coreColor),
            )
            canvas.drawCircle(cx, cy, jewelR, fill)

            // Jewel perimeter rim
            stroke.color = Color.argb(
                (alpha * fadeFactor * (if (pressed) 255 else 180)).toInt().coerceIn(0, 255),
                Color.red(glowColor), Color.green(glowColor), Color.blue(glowColor),
            )
            stroke.strokeWidth = max(1.5f, jewelR * 0.08f)
            canvas.drawCircle(cx, cy, jewelR - stroke.strokeWidth * 0.5f, stroke)

            // 3. Specular gloss arc highlight (top curve of the acrylic dome)
            highlightPaint.color = Color.argb(
                (alpha * fadeFactor * 150).toInt().coerceIn(0, 255),
                255, 255, 255,
            )
            highlightPaint.strokeWidth = max(1.5f, jewelR * 0.07f)
            val arcInset = jewelR * 0.22f
            tempRect.set(cx - jewelR + arcInset, cy - jewelR + arcInset * 0.6f, cx + jewelR - arcInset, cy + jewelR - arcInset * 1.4f)
            canvas.drawArc(tempRect, -145f, 110f, false, highlightPaint)

            // 4. White bold embossed letter
            val label = element.label
            text.textSize = jewelR * 0.88f
            val textY = cy - (text.descent() + text.ascent()) * 0.5f

            // Shadow
            text.color = legendColor(160, faded, 0, 0, 0)
            canvas.drawText(label, cx, textY + 1.5f * density, text)

            // Main letter
            text.color = legendColor(255, faded)
            canvas.drawText(label, cx, textY, text)
        } else if (isRT || isLT) {
            // Xbox Ergonomic Trigger (RT / LT)
            val fillA = (alpha * fadeFactor * (if (pressed) 190 else 95)).toInt().coerceIn(0, 255)
            fill.color = Color.argb(fillA, Color.red(coreColor), Color.green(coreColor), Color.blue(coreColor))
            canvas.drawCircle(cx, cy, r, fill)

            stroke.color = Color.argb(
                (alpha * fadeFactor * (if (pressed) 255 else 170)).toInt().coerceIn(0, 255),
                Color.red(glowColor), Color.green(glowColor), Color.blue(glowColor),
            )
            stroke.strokeWidth = max(2f, r * 0.065f)
            canvas.drawCircle(cx, cy, r - stroke.strokeWidth * 0.5f, stroke)

            val triggerLabel = if (isRT) "RT" else "LT"
            val subLabel = if (isRT) "FIRE" else "AIM"

            text.textSize = r * 0.58f
            text.color = legendColor(255, faded)
            canvas.drawText(triggerLabel, cx, cy - r * 0.05f, text)

            subText.textSize = r * 0.26f
            subText.color = legendColor(220, faded, 226, 232, 240)
            canvas.drawText(subLabel, cx, cy + r * 0.42f, subText)

            if (element.toggle && toggled.contains(element.id)) {
                fill.color = Color.argb(255, 56, 189, 248)
                canvas.drawCircle(cx, cy - r * 0.55f, 3.5f * density, fill)
            }
        } else if (isBumper) {
            // Xbox Bumper (LB / RB)
            val fillA = (alpha * fadeFactor * (if (pressed) 180 else 85)).toInt().coerceIn(0, 255)
            fill.color = Color.argb(fillA, 30, 38, 48)
            canvas.drawCircle(cx, cy, r, fill)

            stroke.color = Color.argb(
                (alpha * fadeFactor * (if (pressed) 240 else 140)).toInt().coerceIn(0, 255),
                Color.red(glowColor), Color.green(glowColor), Color.blue(glowColor),
            )
            stroke.strokeWidth = max(1.5f, r * 0.055f)
            canvas.drawCircle(cx, cy, r - stroke.strokeWidth * 0.5f, stroke)

            text.textSize = r * 0.52f
            text.color = legendColor(255, faded)
            canvas.drawText(element.label, cx, cy - (text.descent() + text.ascent()) * 0.5f, text)
        } else if (isThumbClick) {
            // Thumbstick Click (L3 / R3)
            val fillA = (alpha * fadeFactor * (if (pressed) 180 else 80)).toInt().coerceIn(0, 255)
            fill.color = Color.argb(fillA, 24, 30, 38)
            canvas.drawCircle(cx, cy, r, fill)

            stroke.color = Color.argb(
                (alpha * fadeFactor * (if (pressed) 230 else 130)).toInt().coerceIn(0, 255),
                100, 116, 139,
            )
            stroke.strokeWidth = max(1.5f, r * 0.05f)
            canvas.drawCircle(cx, cy, r - stroke.strokeWidth * 0.5f, stroke)

            val tag = if (id == "l3") "LS" else "RS"
            val sub = if (id == "l3") "RUN" else "MELEE"

            text.textSize = r * 0.50f
            text.color = legendColor(255, faded)
            canvas.drawText(tag, cx, cy - r * 0.06f, text)

            subText.textSize = r * 0.25f
            subText.color = legendColor(210, faded, 148, 163, 184)
            canvas.drawText(sub, cx, cy + r * 0.40f, subText)
        } else if (isMenu) {
            // Start (▶) / Back (◀◀)
            val fillA = (alpha * fadeFactor * (if (pressed) 180 else 75)).toInt().coerceIn(0, 255)
            fill.color = Color.argb(fillA, 22, 27, 34)
            canvas.drawCircle(cx, cy, r, fill)

            stroke.color = Color.argb(
                (alpha * fadeFactor * (if (pressed) 230 else 120)).toInt().coerceIn(0, 255),
                100, 116, 139,
            )
            stroke.strokeWidth = max(1.5f, r * 0.045f)
            canvas.drawCircle(cx, cy, r - stroke.strokeWidth * 0.5f, stroke)

            val icon = if (id == "start") "▶" else "◀◀"
            text.textSize = r * (if (id == "start") 0.65f else 0.48f)
            text.color = legendColor(255, faded)
            canvas.drawText(icon, cx, cy - (text.descent() + text.ascent()) * 0.5f, text)
        } else {
            // Fallback general button
            fill.color = Color.argb((alpha * fadeFactor * (if (pressed) 160 else 75)).toInt().coerceIn(0, 255), 18, 22, 28)
            canvas.drawCircle(cx, cy, r, fill)
            stroke.color = shade(alpha, pressed, faded)
            stroke.strokeWidth = max(1.5f, r * 0.055f)
            canvas.drawCircle(cx, cy, r - stroke.strokeWidth * 0.5f, stroke)
            text.color = if (pressed) legendColor(255, faded) else legendColor(255, faded, 235, 238, 242)
            text.textSize = r * (if (element.label.length > 2) 0.52f else 0.8f)
            canvas.drawText(element.label, cx, cy - (text.descent() + text.ascent()) * 0.5f, text)
        }
    }

    private fun drawStick(canvas: Canvas, element: ControlElement, alpha: Float, faded: Boolean) {
        val r = radius(element)
        val origin = floatOrigins[element.id]
        val cx = origin?.get(0) ?: centreX(element)
        val cy = origin?.get(1) ?: centreY(element)
        val fadeFactor = if (faded) 0.45f else 1f
        val position = stickPositions[element.id]
        val isDeflected = position != null

        // 1. Outer socket base (metallic dish)
        fill.color = Color.argb((alpha * fadeFactor * 75).toInt().coerceIn(0, 255), 16, 20, 26)
        canvas.drawCircle(cx, cy, r, fill)

        // Outer socket rim stroke
        stroke.color = Color.argb((alpha * fadeFactor * 130).toInt().coerceIn(0, 255), 45, 55, 70)
        stroke.strokeWidth = max(1.5f, r * 0.035f)
        canvas.drawCircle(cx, cy, r - stroke.strokeWidth * 0.5f, stroke)

        // 4 Cardinal Guide Notches on the outer socket perimeter (Xbox stick housing style)
        val notchLen = r * 0.10f
        notchPaint.color = Color.argb((alpha * fadeFactor * 160).toInt().coerceIn(0, 255), 70, 85, 105)
        notchPaint.strokeWidth = max(1.5f, 2f * density)
        // Top
        canvas.drawLine(cx, cy - r, cx, cy - r + notchLen, notchPaint)
        // Bottom
        canvas.drawLine(cx, cy + r - notchLen, cx, cy + r, notchPaint)
        // Left
        canvas.drawLine(cx - r, cy, cx - r + notchLen, cy, notchPaint)
        // Right
        canvas.drawLine(cx + r - notchLen, cy, cx + r, cy, notchPaint)

        // 2. Knob position
        val knobX = cx + (position?.get(0) ?: 0f) * r * 0.62f
        val knobY = cy - (position?.get(1) ?: 0f) * r * 0.62f

        // Directional deflection vector glow
        if (isDeflected) {
            val stickDx = knobX - cx
            val stickDy = knobY - cy
            val dist = hypot(stickDx, stickDy)
            if (dist > 4f * density) {
                notchPaint.color = Color.argb((alpha * fadeFactor * 100).toInt().coerceIn(0, 255), 16, 124, 16)
                notchPaint.strokeWidth = max(2f, 3f * density)
                canvas.drawLine(cx, cy, knobX, knobY, notchPaint)
            }
        }

        // 3. Xbox 360 Thumbstick Cap / Knob
        val knobR = r * 0.38f

        // Outer rubber traction ring
        fill.color = Color.argb((alpha * fadeFactor * (if (isDeflected) 240 else 210)).toInt().coerceIn(0, 255), 36, 42, 52)
        canvas.drawCircle(knobX, knobY, knobR, fill)

        // Raised outer rim stroke
        stroke.color = Color.argb((alpha * fadeFactor * (if (isDeflected) 220 else 160)).toInt().coerceIn(0, 255), 68, 78, 94)
        stroke.strokeWidth = max(1.5f, knobR * 0.08f)
        canvas.drawCircle(knobX, knobY, knobR - stroke.strokeWidth * 0.5f, stroke)

        // Inner concave depression bowl
        val dishR = knobR * 0.72f
        fill.color = Color.argb((alpha * fadeFactor * 240).toInt().coerceIn(0, 255), 20, 24, 30)
        canvas.drawCircle(knobX, knobY, dishR, fill)

        // Inner dish bevel
        stroke.color = Color.argb((alpha * fadeFactor * 100).toInt().coerceIn(0, 255), 12, 14, 18)
        stroke.strokeWidth = max(1f, 1.5f * density)
        canvas.drawCircle(knobX, knobY, dishR, stroke)

        // 4. Center label when idle ("LS" or "RS")
        if (!isDeflected) {
            subText.textSize = dishR * 0.45f
            subText.color = Color.argb((alpha * fadeFactor * 130).toInt().coerceIn(0, 255), 148, 163, 184)
            val stickLabel = if (element.value == 1 || element.id.contains("right")) "RS" else "LS"
            canvas.drawText(stickLabel, knobX, knobY - (subText.descent() + subText.ascent()) * 0.5f, subText)
        }

        // 5. The 4 Signature Xbox Rubber Grip Dimples/Dots (Top, Bottom, Left, Right)
        val dotOffset = knobR * 0.44f
        val dotRadius = max(2f, 2.8f * density)

        dimplePaint.style = Paint.Style.FILL
        dimplePaint.color = Color.argb((alpha * fadeFactor * (if (isDeflected) 230 else 170)).toInt().coerceIn(0, 255), 88, 100, 118)

        // Top dot
        canvas.drawCircle(knobX, knobY - dotOffset, dotRadius, dimplePaint)
        // Bottom dot
        canvas.drawCircle(knobX, knobY + dotOffset, dotRadius, dimplePaint)
        // Left dot
        canvas.drawCircle(knobX - dotOffset, knobY, dotRadius, dimplePaint)
        // Right dot
        canvas.drawCircle(knobX + dotOffset, knobY, dotRadius, dimplePaint)
    }

    private fun drawDpad(canvas: Canvas, element: ControlElement, alpha: Float, faded: Boolean) {
        val r = radius(element)
        val arm = r * 0.40f
        val cx = centreX(element)
        val cy = centreY(element)
        val bits = dpadBits[element.id] ?: 0
        val fadeFactor = if (faded) 0.45f else 1f

        // 1. Metallic circular disc base behind the cross
        fill.color = Color.argb((alpha * fadeFactor * 85).toInt().coerceIn(0, 255), 16, 20, 26)
        canvas.drawCircle(cx, cy, r * 0.95f, fill)
        stroke.color = Color.argb((alpha * fadeFactor * 110).toInt().coerceIn(0, 255), 45, 55, 68)
        stroke.strokeWidth = max(1.5f, 1.8f * density)
        canvas.drawCircle(cx, cy, r * 0.95f, stroke)

        // 2. Xbox 360 Cross Path
        path.reset()
        path.moveTo(cx - arm, cy - r)
        path.lineTo(cx + arm, cy - r)
        path.lineTo(cx + arm, cy - arm)
        path.lineTo(cx + r, cy - arm)
        path.lineTo(cx + r, cy + arm)
        path.lineTo(cx + arm, cy + arm)
        path.lineTo(cx + arm, cy + r)
        path.lineTo(cx - arm, cy + r)
        path.lineTo(cx - arm, cy + arm)
        path.lineTo(cx - r, cy + arm)
        path.lineTo(cx - r, cy - arm)
        path.lineTo(cx - arm, cy - arm)
        path.close()

        // Metallic charcoal fill
        fill.color = Color.argb((alpha * fadeFactor * 160).toInt().coerceIn(0, 255), 26, 32, 42)
        canvas.drawPath(path, fill)

        // Outer beveled stroke
        stroke.color = Color.argb((alpha * fadeFactor * 190).toInt().coerceIn(0, 255), 65, 78, 96)
        stroke.strokeWidth = max(1.5f, r * 0.045f)
        canvas.drawPath(path, stroke)

        // 3. Active Quadrants (illuminated with Xbox Emerald Green)
        val upOn = bits and NativeBridge.UP != 0
        val downOn = bits and NativeBridge.DOWN != 0
        val leftOn = bits and NativeBridge.LEFT != 0
        val rightOn = bits and NativeBridge.RIGHT != 0

        fill.color = Color.argb((alpha * fadeFactor * 220).toInt().coerceIn(0, 255), 16, 124, 16)
        if (upOn) canvas.drawRect(cx - arm, cy - r, cx + arm, cy - arm, fill)
        if (downOn) canvas.drawRect(cx - arm, cy + arm, cx + arm, cy + r, fill)
        if (leftOn) canvas.drawRect(cx - r, cy - arm, cx - arm, cy + arm, fill)
        if (rightOn) canvas.drawRect(cx + arm, cy - arm, cx + r, cy + arm, fill)

        // 4. Directional Chevrons / Arrows
        text.textSize = r * 0.28f
        val arrowYOffset = (text.descent() + text.ascent()) * 0.5f

        // Up arrow
        text.color = if (upOn) Color.WHITE else legendColor(180, faded, 148, 163, 184)
        canvas.drawText("▲", cx, cy - r * 0.65f - arrowYOffset, text)

        // Down arrow
        text.color = if (downOn) Color.WHITE else legendColor(180, faded, 148, 163, 184)
        canvas.drawText("▼", cx, cy + r * 0.65f - arrowYOffset, text)

        // Left arrow
        text.color = if (leftOn) Color.WHITE else legendColor(180, faded, 148, 163, 184)
        canvas.drawText("◀", cx - r * 0.65f, cy - arrowYOffset, text)

        // Right arrow
        text.color = if (rightOn) Color.WHITE else legendColor(180, faded, 148, 163, 184)
        canvas.drawText("▶", cx + r * 0.65f, cy - arrowYOffset, text)

        // 5. Center pivot dish
        fill.color = Color.argb((alpha * fadeFactor * 230).toInt().coerceIn(0, 255), 18, 22, 28)
        canvas.drawCircle(cx, cy, arm * 0.55f, fill)
        stroke.color = Color.argb((alpha * fadeFactor * 140).toInt().coerceIn(0, 255), 50, 60, 75)
        stroke.strokeWidth = max(1f, 1.5f * density)
        canvas.drawCircle(cx, cy, arm * 0.55f, stroke)
    }

    private fun drawLook(canvas: Canvas, element: ControlElement, faded: Boolean) {
        // Invisible while playing: it is a region, not a control.
        if (!editing) return
        rectOf(element, box)
        dashed.color = if (faded) Color.argb(90, 120, 170, 255) else Color.argb(170, 120, 170, 255)
        canvas.drawRoundRect(box, 14f * density, 14f * density, dashed)
        text.color = dashed.color
        text.textSize = 15f * density
        canvas.drawText(element.label, box.centerX(), box.centerY(), text)
    }

    private fun drawSelection(canvas: Canvas, element: ControlElement) {
        stroke.color = Color.argb(230, 120, 200, 120)
        stroke.strokeWidth = 2.5f * density
        if (element.kind == ControlKind.LOOK) {
            rectOf(element, box)
            box.inset(-6f * density, -6f * density)
            canvas.drawRoundRect(box, 16f * density, 16f * density, stroke)
        } else {
            canvas.drawCircle(centreX(element), centreY(element), radius(element) + 7f * density, stroke)
        }
    }

    /** Used by the editor's panel to keep the drawing in step with a slider. */
    fun refresh() = invalidate()
}
