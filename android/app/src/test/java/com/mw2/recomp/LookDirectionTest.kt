package com.mw2.recomp

import kotlin.math.cos
import kotlin.math.sin
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * The gyroscope and a finger turn the view the same way, in every way the
 * phone is held and with each setting of Invert looking up and down and left
 * and right (aw-recomp#11: the gyroscope looked down where a swipe up looked
 * up, with the switch on or off, which a switch that turns both together
 * cannot put right).
 *
 * The phones are built from what the system says of them, not from what
 * GyroLook does: the game rotation vector takes the phone's axes (X to the
 * right of its natural screen, Y to its natural top, Z out of the screen) to
 * the world's (X east, Y north, Z up), and the display is at ROTATION_90 when
 * the phone has been turned a quarter anticlockwise from its natural
 * position (Display.getRotation), at ROTATION_270 when clockwise.
 *
 * Sideways is the turn about the world's vertical, so a turn of the hand to
 * the right must look right wherever the phone's own axes lie: any of the
 * three standing vertical, either way up, the screen leaned back by 30 to 60
 * degrees, a sensor mounted upside down or turned in the case, a clamshell's
 * base (aw-recomp#27, a Retroid Pocket Flip 2 on which it looked left; none
 * of these does, which is why that one has a switch of its own).
 */
class LookDirectionTest {

    private class Attitude(val x: Float, val y: Float, val z: Float, val w: Float) {
        operator fun times(o: Attitude) = Attitude(
            w * o.x + x * o.w + y * o.z - z * o.y,
            w * o.y - x * o.z + y * o.w + z * o.x,
            w * o.z + x * o.y - y * o.x + z * o.w,
            w * o.w - x * o.x - y * o.y - z * o.z,
        )
    }

    private fun about(x: Float, y: Float, z: Float, degrees: Float): Attitude {
        val half = Math.toRadians(degrees.toDouble()).toFloat() / 2f
        return Attitude(x * sin(half), y * sin(half), z * sin(half), cos(half))
    }

    /**
     * A phone held up in front of a player who faces north, its screen
     * towards them, with the display at [rotation] (Surface.ROTATION_*),
     * then leaned back by [leanedBack] degrees. At rotation 0 the phone's Y
     * is up; at 1 its natural top edge points west (the screen's right is
     * the phone's -Y); at 3 east; at 2 down.
     */
    private fun held(rotation: Int, leanedBack: Float = 0f): Attitude {
        val quarterTurnsAnticlockwise = when (rotation) {
            1 -> 90f
            2 -> 180f
            3 -> -90f
            else -> 0f
        }
        return about(1f, 0f, 0f, leanedBack) * about(1f, 0f, 0f, 90f) * about(0f, 0f, 1f, quarterTurnsAnticlockwise)
    }

    /** What the view does for the phone going from [before] to [after]: right, then down, in degrees. */
    private fun turnBetween(before: Attitude, after: Attitude, rotation: Int): FloatArray {
        val gyro = GyroLook()
        val out = FloatArray(2)
        gyro.turn(before.x, before.y, before.z, before.w, 1_000_000_000L, rotation, out)
        assertTrue(gyro.turn(after.x, after.y, after.z, after.w, 1_005_000_000L, rotation, out))
        return out
    }

    // The player tips the top edge of the screen towards themselves (the
    // phone turns about the east-west axis, the top coming south): looking up.
    private fun tiltUp(rotation: Int, leanedBack: Float = 0f): FloatArray {
        val before = held(rotation, leanedBack)
        return turnBetween(before, about(1f, 0f, 0f, 0.5f) * before, rotation)
    }

    private fun tiltDown(rotation: Int, leanedBack: Float = 0f): FloatArray {
        val before = held(rotation, leanedBack)
        return turnBetween(before, about(1f, 0f, 0f, -0.5f) * before, rotation)
    }

    // The player turns the phone clockwise seen from above: looking right.
    private fun turnRight(rotation: Int, leanedBack: Float = 0f): FloatArray {
        val before = held(rotation, leanedBack)
        return turnBetween(before, about(0f, 0f, 1f, -0.5f) * before, rotation)
    }

    private fun turnLeft(rotation: Int): FloatArray {
        val before = held(rotation)
        return turnBetween(before, about(0f, 0f, 1f, 0.5f) * before, rotation)
    }

    private val rotations = intArrayOf(0, 1, 2, 3)
    private val combinations = listOf(
        LookInvert(horizontal = false, vertical = false),
        LookInvert(horizontal = false, vertical = true),
        LookInvert(horizontal = true, vertical = false),
        LookInvert(horizontal = true, vertical = true),
    )

    // A finger moving up the glass 8 pixels, and right across it: what the
    // overlay hands the runtime is the movement through the same switches.
    private fun swipeUp(invert: LookInvert) = invert.down(-8f)
    private fun swipeDown(invert: LookInvert) = invert.down(8f)
    private fun swipeRight(invert: LookInvert) = invert.right(8f)
    private fun swipeLeft(invert: LookInvert) = invert.right(-8f)

    private fun sign(value: Float) = if (value < 0f) -1 else if (value > 0f) 1 else 0

    @Test
    fun aSwipeUpAndATiltUpLookTheSameWayWhateverTheSwitches() {
        for (rotation in rotations) for (lean in floatArrayOf(0f, 35f, -20f)) {
            val up = tiltUp(rotation, lean)
            val down = tiltDown(rotation, lean)
            assertEquals("rotation $rotation, leaned back $lean", 0.5f, -up[1], 1e-3f)
            assertEquals("rotation $rotation, leaned back $lean", 0.5f, down[1], 1e-3f)
            for (invert in combinations) {
                val label = "rotation $rotation, leaned back $lean, invert vertical ${invert.vertical}"
                // Positive is downwards: up is negative and Invert turns it round.
                assertEquals(label, if (invert.vertical) 1 else -1, sign(swipeUp(invert)))
                assertEquals(label, sign(swipeUp(invert)), sign(invert.down(up[1])))
                assertEquals(label, sign(swipeDown(invert)), sign(invert.down(down[1])))
            }
        }
    }

    @Test
    fun aSwipeRightAndATurnRightLookTheSameWayWhateverTheSwitches() {
        // Sideways was never at fault: the turn about the vertical does not
        // depend on how the screen is turned, and this keeps it so.
        for (rotation in rotations) {
            val right = turnRight(rotation)
            val left = turnLeft(rotation)
            assertEquals(0.5f, right[0], 1e-3f)
            assertEquals(-0.5f, left[0], 1e-3f)
            assertEquals(0f, right[1], 1e-3f)
            for (invert in combinations) {
                val label = "rotation $rotation, invert horizontal ${invert.horizontal}"
                assertEquals(label, if (invert.horizontal) -1 else 1, sign(swipeRight(invert)))
                assertEquals(label, sign(swipeRight(invert)), sign(invert.right(right[0])))
                assertEquals(label, sign(swipeLeft(invert)), sign(invert.right(left[0])))
            }
        }
    }

    @Test
    fun theSameMovementOfThePhoneIsTheSameTurnInEveryLandscape() {
        // Tipping the top edge towards the player and turning clockwise is
        // the same hand movement whichever landscape the screen is in.
        val reference = tiltUp(0)
        val sideways = turnRight(0)
        for (rotation in rotations) {
            assertEquals(reference[1], tiltUp(rotation)[1], 1e-3f)
            assertEquals(sideways[0], turnRight(rotation)[0], 1e-3f)
        }
    }

    @Test
    fun aNodDoesNotTurnTheViewSideways() {
        for (rotation in rotations) {
            assertEquals(0f, tiltUp(rotation)[0], 1e-3f)
            assertEquals(0f, turnRight(rotation)[1], 1e-3f)
        }
    }

    // ---- sideways, wherever the phone's own axes lie ----

    private val noMount = Attitude(0f, 0f, 0f, 1f)

    /** The attitude a sensor reports when the screen's is [pose] and its own frame is turned from the screen's by [mount]. */
    private fun reported(pose: Attitude, mount: Attitude) = pose * mount

    /** What the view does for a turn of the hand of [degrees] anticlockwise seen from above (negative: to the right). */
    private fun handTurn(pose: Attitude, mount: Attitude, degrees: Float, rotation: Int): FloatArray {
        val before = reported(pose, mount)
        return turnBetween(before, about(0f, 0f, 1f, degrees) * before, rotation)
    }

    // Which of the phone's axes is the vertical: its Z lying flat, either side up; its Y standing on an edge; its X
    // on the other. Every one is facing a way of its own (35 degrees from the world's Y).
    private val facing = about(0f, 0f, 1f, 35f)
    private val poses = linkedMapOf(
        "flat, screen up (Z up)" to facing,
        "flat, screen down (Z down)" to facing * about(1f, 0f, 0f, 180f),
        "upright, natural top edge up (Y up)" to facing * about(1f, 0f, 0f, 90f),
        "upright, natural top edge down (Y down)" to facing * about(1f, 0f, 0f, -90f),
        "on its side, natural right edge up (X up)" to facing * about(0f, 1f, 0f, -90f),
        "on its side, natural left edge up (X down)" to facing * about(0f, 1f, 0f, 90f),
    )

    // How the sensor's frame may sit in the case, from the screen's: as it is; upside down about each axis, so that
    // its Z points down (a sensor in a clamshell's base, or a board fitted the wrong way up); turned a quarter in the
    // plane; and turned about the phone's Y by the angle a lid leaned back makes with its base.
    private val mounts = linkedMapOf(
        "as the screen's" to noMount,
        "upside down about X (Z down, Y reversed)" to about(1f, 0f, 0f, 180f),
        "upside down about Y (Z down, X reversed)" to about(0f, 1f, 0f, 180f),
        "turned half a turn about Z (X and Y reversed)" to about(0f, 0f, 1f, 180f),
        "turned a quarter about Z" to about(0f, 0f, 1f, 90f),
        "turned a quarter the other way about Z" to about(0f, 0f, 1f, -90f),
        "in a clamshell's base, lid 30 degrees" to about(0f, 1f, 0f, 30f),
        "in a clamshell's base, lid 45 degrees" to about(0f, 1f, 0f, 45f),
        "in a clamshell's base, lid 60 degrees" to about(0f, 1f, 0f, 60f),
        "in a clamshell's base, lid -30 degrees" to about(0f, 1f, 0f, -30f),
        "in a clamshell's base, lid -60 degrees" to about(0f, 1f, 0f, -60f),
    )

    @Test
    fun aTurnToTheRightLooksRightWhicheverAxisOfThePhoneIsVertical() {
        for ((name, pose) in poses) for (rotation in rotations) {
            val label = "$name, rotation $rotation"
            assertEquals("$label, a turn to the right", 0.5f, handTurn(pose, noMount, -0.5f, rotation)[0], 1e-3f)
            assertEquals("$label, a turn to the left", -0.5f, handTurn(pose, noMount, 0.5f, rotation)[0], 1e-3f)
        }
    }

    @Test
    fun aTurnToTheRightLooksRightHoweverTheSensorSitsInTheCase() {
        for ((name, mount) in mounts) for (rotation in rotations) for (lean in floatArrayOf(0f, 30f, 45f, 60f)) {
            val label = "$name, rotation $rotation, leaned back $lean"
            val pose = held(rotation, lean)
            assertEquals("$label, to the right", 0.5f, handTurn(pose, mount, -0.5f, rotation)[0], 1e-3f)
            assertEquals("$label, to the left", -0.5f, handTurn(pose, mount, 0.5f, rotation)[0], 1e-3f)
        }
        // Every pose too, with every mounting: the world's frame does not know where the sensor's axes are.
        for ((poseName, pose) in poses) for ((name, mount) in mounts) {
            assertEquals("$poseName, $name", 0.5f, handTurn(pose, mount, -0.5f, 1)[0], 1e-3f)
        }
    }

    @Test
    fun leaningTheScreenBackThirtyToSixtyDegreesChangesNeitherHalf() {
        for (rotation in rotations) for (lean in floatArrayOf(30f, 45f, 60f)) {
            val label = "rotation $rotation, leaned back $lean"
            assertEquals(label, 0.5f, turnRight(rotation, lean)[0], 1e-3f)
            assertEquals(label, 0f, turnRight(rotation, lean)[1], 1e-3f)
            assertEquals(label, -0.5f, tiltUp(rotation, lean)[1], 1e-3f)
            assertEquals(label, 0f, tiltUp(rotation, lean)[0], 1e-3f)
        }
    }

    @Test
    fun aLandscapeNaturalDeviceAtRotationZeroTurnsAsAPortraitOneDoes() {
        // A tablet's natural position is landscape: its X runs along the long edge and its display is at ROTATION_0
        // when it is held so. The sensor's axes are the screen's whatever the shape, so it is the phone's ROTATION_0.
        val tablet = held(0, 20f)
        assertEquals(0.5f, handTurn(tablet, noMount, -0.5f, 0)[0], 1e-3f)
        assertEquals(-0.5f, tiltUp(0, 20f)[1], 1e-3f)
        assertEquals(0f, tiltUp(0, 20f)[0], 1e-3f)
        // Lying on a table, it is a turn about its Z.
        assertEquals(0.5f, handTurn(facing, noMount, -0.5f, 0)[0], 1e-3f)
    }

    @Test
    fun aSensorInAClamshellsBaseTurnsUpAndDownAsTheScreenDoes() {
        // Played in landscape the lid's hinge runs along the screen's left-to-right axis, the phone's Y: the base's
        // frame is the screen's turned about that axis, which the up and down of ROTATION_90 and 270 does not see.
        for (rotation in intArrayOf(1, 3)) for (lid in floatArrayOf(-60f, -45f, -30f, 30f, 45f, 60f)) {
            for (lean in floatArrayOf(0f, 30f, 60f)) {
                val before = reported(held(rotation, lean), about(0f, 1f, 0f, lid))
                val up = turnBetween(before, about(1f, 0f, 0f, 0.5f) * before, rotation)
                val label = "rotation $rotation, lid $lid, leaned back $lean"
                assertEquals(label, -0.5f, up[1], 1e-3f)
                assertEquals(label, 0f, up[0], 1e-3f)
            }
        }
    }

    /** As [turnBetween], with nothing to turn (GyroLook says so by returning false) as no turn at all. */
    private fun turnOrNothing(before: Attitude, after: Attitude, rotation: Int): FloatArray {
        val gyro = GyroLook()
        val out = FloatArray(2)
        gyro.turn(before.x, before.y, before.z, before.w, 1_000_000_000L, rotation, out)
        return if (gyro.turn(after.x, after.y, after.z, after.w, 1_005_000_000L, rotation, out)) out else floatArrayOf(0f, 0f)
    }

    @Test
    fun aRollOfTheScreenIsNotAYawUnlessTheScreenIsFlat() {
        // Turning the phone about its own Z, the screen's normal: upright it is the world's horizontal and looks
        // nowhere; lying flat it is the vertical and is a turn. No axis of the phone is the answer by itself.
        val upright = held(0)
        val rolled = turnOrNothing(upright, upright * about(0f, 0f, 1f, 0.5f), 0)
        assertEquals(0f, rolled[0], 1e-3f)
        assertEquals(0f, rolled[1], 1e-3f)
        val flat = facing
        val spun = turnBetween(flat, flat * about(0f, 0f, 1f, -0.5f), 0)
        assertEquals(0.5f, spun[0], 1e-3f)
    }

    // ---- the gyroscope's own left and right ----

    @Test
    fun theGyroscopesOwnSwitchPutsASidewaysTurnRightWithoutTouchingUpAndDown() {
        // A console whose gyroscope gives a turn of the hand the wrong way sideways and the right way up and down (a
        // Retroid Pocket Flip 2, in its owner's hands): the turn about the vertical arrives mirrored.
        for (rotation in rotations) {
            val before = held(rotation)
            val mirroredRight = turnBetween(before, about(0f, 0f, 1f, 0.5f) * before, rotation)
            val mirroredLeft = turnBetween(before, about(0f, 0f, 1f, -0.5f) * before, rotation)
            val nodUp = turnBetween(before, about(1f, 0f, 0f, 0.5f) * before, rotation)
            val nodDown = turnBetween(before, about(1f, 0f, 0f, -0.5f) * before, rotation)
            // As GyroLook makes it, the view goes the wrong way for the hand and up and down is right.
            assertEquals(-0.5f, mirroredRight[0], 1e-3f)
            assertEquals(0.5f, mirroredLeft[0], 1e-3f)
            assertEquals(-0.5f, nodUp[1], 1e-3f)
            for (invert in combinations) {
                val label = "rotation $rotation, invert ${invert.horizontal}/${invert.vertical}"
                val gyro = invert.forGyroscope(reversedSideways = true)
                // With the gyroscope's switch on, a turn of the hand to the right goes where a swipe to the right
                // goes, and to the left where a swipe to the left goes, whatever Invert says of both.
                assertEquals(label, sign(swipeRight(invert)), sign(gyro.right(mirroredRight[0])))
                assertEquals(label, sign(swipeLeft(invert)), sign(gyro.right(mirroredLeft[0])))
                // Up and down is as it was: a tip up goes where a swipe up goes, a tip down where a swipe down goes.
                assertEquals(label, sign(swipeUp(invert)), sign(gyro.down(nodUp[1])))
                assertEquals(label, sign(swipeDown(invert)), sign(gyro.down(nodDown[1])))
                assertEquals(label, invert.vertical, gyro.vertical)
                // Off, it is Invert and nothing else.
                assertEquals(label, invert.horizontal, invert.forGyroscope(reversedSideways = false).horizontal)
                assertEquals(label, invert.vertical, invert.forGyroscope(reversedSideways = false).vertical)
            }
        }
    }
}
