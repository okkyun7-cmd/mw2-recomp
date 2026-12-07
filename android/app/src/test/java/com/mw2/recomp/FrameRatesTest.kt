package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * FrameRates with the screens the project has: the K56 (one 60 Hz mode,
 * Mali-G57 with one core) and the AYN Thor (60 and 120).
 */
class FrameRatesTest {

    private val k56 = listOf(60f)
    private val thor = listOf(60f, 120f)

    @Test
    fun aSmallChipIsOfferedTwentyAndTwentyFive() {
        assertEquals(listOf(20, 25, 30, 60), FrameRates.limits(k56, small = true, saved = 0))
        assertEquals(listOf(20, 25, 30, 60, 90, 120), FrameRates.limits(thor, small = true, saved = 0))
    }

    @Test
    fun anyOtherChipIsOfferedWhatItWasBefore() {
        assertEquals(listOf(30, 60), FrameRates.limits(k56, small = false, saved = 0))
        assertEquals(listOf(30, 60, 90, 120), FrameRates.limits(listOf(60f, 90f, 120f), small = false, saved = 0))
        assertEquals(listOf(30, 60, 90, 120), FrameRates.limits(listOf(60f, 118.4f), small = false, saved = 0))
    }

    @Test
    fun theSavedLimitIsShownWhateverItIs() {
        assertEquals(listOf(30, 45, 60), FrameRates.limits(k56, small = false, saved = 45))
        // Chosen on a small chip, kept once the chip is no longer taken for one.
        assertEquals(listOf(20, 30, 60), FrameRates.limits(k56, small = false, saved = 20))
    }

    @Test
    fun autoStopsAtThirtyOnEveryChip() {
        // Held to 20 by Auto, the K56 ran its three titles at 14 to 20 frames a second.
        assertEquals(listOf(60, 30), FrameRates.steps(k56))
        assertEquals(listOf(120, 60, 30), FrameRates.steps(thor))
        // No mode read: the 60 the screen is taken for.
        assertEquals(listOf(60), FrameRates.steps(emptyList()))
    }

    @Test
    fun anAdreno6xxGen1ChipStartsAtSixtyNotTheScreensRate() {
        // A 120 Hz screen on an Adreno 618 (the Poco X3 NFC's chip): the run
        // starts at 60 and may go to 30, never at 120 (docs/drafts/older-hardware.md).
        assertEquals(listOf(60, 30), FrameRates.steps(thor, adreno6xxGen1 = true))
        // A screen with a 90 Hz mode: its half (45) is still a rate the
        // display shows evenly, but nothing above 60 is.
        assertEquals(listOf(60, 45, 30), FrameRates.steps(listOf(60f, 90f, 120f), adreno6xxGen1 = true))
        // A 60 Hz screen on such a chip is the same as any other.
        assertEquals(listOf(60, 30), FrameRates.steps(k56, adreno6xxGen1 = true))
        assertEquals(listOf(60), FrameRates.steps(emptyList(), adreno6xxGen1 = true))
    }

    /** The chips the project and its players have, by the text their kernel gives, on the screens they have. */
    @Test
    fun theStepsAndTheStartOfAnAdreno618AgainstA650A740AndAMali() {
        val screens = listOf(thor, k56, listOf(60f, 90f, 120f), listOf(60f, 118.4f))
        for (modes in screens) {
            // The class: the run starts at 60, which is also the limit Auto says (MW2_FPS_LIMIT).
            for (model in listOf("Adreno618v2", "Adreno 618", "Adreno616", "Adreno619L")) {
                val gen1 = FrameRates.adreno6xxGen1(model)
                assertTrue(model, gen1)
                assertEquals("$model on $modes", 60, FrameRates.start(modes, gen1))
                assertTrue("$model on $modes", FrameRates.steps(modes, gen1).all { it <= 60 })
            }
            // The chips that are left as they were: the screen's fastest, the steps unchanged.
            for (model in listOf("Adreno650v3", "Adreno740v1", "Adreno730", "Adreno610", "Adreno620", "Mali-G57 1 cores r0p1 0x9091", "", null)) {
                val gen1 = FrameRates.adreno6xxGen1(model)
                assertFalse(model ?: "null", gen1)
                assertEquals("$model on $modes", FrameRates.steps(modes), FrameRates.steps(modes, gen1))
                assertEquals("$model on $modes", FrameRates.fastest(modes), FrameRates.start(modes, gen1))
            }
        }
        // The steps themselves, against the unchanged ones.
        assertEquals(listOf(120, 60, 30), FrameRates.steps(thor, FrameRates.adreno6xxGen1("Adreno740v1")))
        assertEquals(listOf(120, 60, 30), FrameRates.steps(thor, FrameRates.adreno6xxGen1("Adreno650v3")))
        assertEquals(listOf(60, 30), FrameRates.steps(thor, FrameRates.adreno6xxGen1("Adreno618v2")))
        assertEquals(listOf(60, 30), FrameRates.steps(k56, FrameRates.adreno6xxGen1("Mali-G57 1 cores")))
    }

    /** What an Adreno 6xx's kernel text names, as the native side (tests/adreno_class_test.cpp) is checked over the same names. */
    private val chips = listOf(
        // The class: Mesa's "a6xx gen1".
        Triple("Adreno615", 615, true), Triple("Adreno616", 616, true), Triple("Adreno618", 618, true),
        Triple("Adreno619", 619, true), Triple("Adreno619L", 619, true),
        // As the kernel writes a revision after the number, and as some builds space the word.
        Triple("Adreno618v2", 618, true), Triple("Adreno616v1", 616, true), Triple("Adreno 618", 618, true),
        Triple("Adreno 619L", 619, true), Triple("adreno618", 618, true), Triple("Adreno  616", 616, true),
        Triple("Adreno 619\n", 619, true),
        // Gen1 low, below the class.
        Triple("Adreno605", 605, false), Triple("Adreno608", 608, false), Triple("Adreno610", 610, false),
        Triple("Adreno 610", 610, false), Triple("Adreno612", 612, false), Triple("Adreno613", 613, false),
        // Just outside it on both sides.
        Triple("Adreno614", 614, false), Triple("Adreno620", 620, false), Triple("Adreno 620", 620, false),
        // Above it: the Flip 2's 650 among them.
        Triple("Adreno630", 630, false), Triple("Adreno635", 635, false), Triple("Adreno640", 640, false),
        Triple("Adreno642L", 642, false), Triple("Adreno643", 643, false), Triple("Adreno644", 644, false),
        Triple("Adreno650", 650, false), Triple("Adreno650v3", 650, false), Triple("Adreno660", 660, false),
        Triple("Adreno680", 680, false), Triple("Adreno690", 690, false),
        // The 7xx and 8xx: the Thor's 740 among them.
        Triple("Adreno702", 702, false), Triple("Adreno730", 730, false), Triple("Adreno735", 735, false),
        Triple("Adreno740", 740, false), Triple("Adreno 740v1", 740, false), Triple("Adreno750", 750, false),
        Triple("Adreno830", 830, false),
        // Older than the 6xx.
        Triple("Adreno512", 512, false), Triple("Adreno540", 540, false),
        // Names that are no chip number of the class however the digits fall.
        Triple("Adreno6180", 6180, false), Triple("Adreno61", 61, false), Triple("Adreno", 0, false),
        Triple("Adreno ", 0, false), Triple("Adreno (TM) 618", 0, false), Triple("Adreno6", 6, false),
        // Not an Adreno.
        Triple("Mali-G57 1 cores r0p1 0x9091", 0, false), Triple("Mali-G615 10 cores", 0, false),
        Triple("Mali-G610", 0, false), Triple("618", 0, false), Triple("Turnip Adreno (TM) 618", 0, false),
        Triple("", 0, false),
    )

    @Test
    fun theAdreno6xxGen1ClassIsThe615To619() {
        for ((model, number, gen1) in chips) {
            assertEquals("\"$model\" names", number, FrameRates.adreno6xxNumber(model))
            assertEquals("\"$model\" is ${if (gen1) "" else "not "}of the class", gen1, FrameRates.adreno6xxGen1(model))
        }
        assertFalse(FrameRates.adreno6xxGen1(null))
        assertEquals(0, FrameRates.adreno6xxNumber(null))
    }

    @Test
    fun theClampIsAskedOfTheRunOnTheClassThatShowsTheSwitchOnly() {
        // On: the player's switch on the class.
        assertTrue(FrameRates.uclampWanted(switchOn = true, adreno6xxGen1 = true))
        // Off by default, whatever the chip.
        assertFalse(FrameRates.uclampWanted(switchOn = false, adreno6xxGen1 = true))
        // A setting that outlived its phone (a restored backup) is not given to the run on another chip,
        // where the switch is hidden and nothing can turn it off.
        assertFalse(FrameRates.uclampWanted(switchOn = true, adreno6xxGen1 = false))
        assertFalse(FrameRates.uclampWanted(switchOn = false, adreno6xxGen1 = false))
        assertFalse(FrameRates.uclampWanted(true, FrameRates.adreno6xxGen1("Adreno650v3")))
        assertFalse(FrameRates.uclampWanted(true, FrameRates.adreno6xxGen1("Mali-G57 1 cores")))
    }

    @Test
    fun theModeALimitIsShownAtIsTheSlowestOneThatShowsItEvenlyElseTheSlowestFastEnough() {
        assertEquals(120f, FrameRates.modeRate(thor, 90f))
        assertEquals(120f, FrameRates.modeRate(thor, 120f))
        assertEquals(60f, FrameRates.modeRate(thor, 60f))
        assertEquals(60f, FrameRates.modeRate(thor, 45f))
        assertEquals(60f, FrameRates.modeRate(thor, 30f))
        assertEquals(60f, FrameRates.modeRate(k56, 45f))
        assertEquals(90f, FrameRates.modeRate(listOf(60f, 90f, 120f), 90f))
        // The panel's 118.4 is a 120, and the limit of 120 is shown at it.
        assertEquals(118.4f, FrameRates.modeRate(listOf(60f, 118.4f), 120f))
        assertEquals(59.94f, FrameRates.modeRate(listOf(59.94f, 119.88f), 60f))
        assertEquals(119.88f, FrameRates.modeRate(listOf(59.94f, 119.88f), 90f))
        // Faster than any mode: none.
        assertEquals(null, FrameRates.modeRate(k56, 90f))
    }

    @Test
    fun theKernelsCountOfAMalisCores() {
        assertEquals(1, FrameRates.maliCores("Mali-G57 1 cores r0p1 0x9091\nmali0                  22950\n"))
        assertEquals(2, FrameRates.maliCores("Mali-G52 2 cores r1p0 0x7402"))
        assertEquals(10, FrameRates.maliCores("Mali-G710 10 cores r0p0 0xA862"))
        assertEquals(0, FrameRates.maliCores("Adreno 650"))
        assertEquals(0, FrameRates.maliCores("Mali-G57 r0p1"))
        assertEquals(0, FrameRates.maliCores(""))
        assertEquals(0, FrameRates.maliCores(null))
    }
}
