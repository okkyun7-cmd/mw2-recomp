package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * What the shared report keeps of a log (LogSummary.fit): all of one that fits,
 * the start and the end of one that does not with the number of lines between,
 * the runs of STUTTER and DISPLAY lines folded to a line each, and all of it
 * with the seconds that Android's log has in front of every line.
 */
class LogSummaryTest {
    private val marker = "===== new run, pid 4242 ====="

    /** A run of [count] lines: "[i] line 0 ...", after the marker the runtime writes first. */
    private fun run(count: Int, stamp: Boolean = false): String = buildString {
        append('\n').append(marker).append('\n')
        for (i in 0 until count) append(if (stamp) "%9.3f ".format(java.util.Locale.ROOT, i / 10.0) else "").append("[i] line $i of the start-up and the run that follows it\n")
    }

    @Test
    fun aLogThatFitsIsReturnedAsItIs() {
        val log = run(50)
        assertEquals(log, LogSummary.fit(log, log.length, 15_000))
        assertEquals(log, LogSummary.fit(log, 70_000, 15_000))
    }

    @Test
    fun aLogThatDoesNotFitKeepsItsHeadItsEndAndTheCountBetween() {
        val log = run(5_000)
        val out = LogSummary.fit(log, 70_000, 15_000)
        assertTrue(out.length <= 70_000)
        val lines = out.lines().filter { it.isNotBlank() }
        // The start of the run, with its marker: the lines that say what the device and driver were.
        assertEquals(marker, lines[0])
        assertEquals("[i] line 0 of the start-up and the run that follows it", lines[1])
        // The end, where the run got to.
        assertEquals("[i] line 4999 of the start-up and the run that follows it", lines.last())
        // What is between is said to be cut, and the number is the number of lines that are not in the output.
        val at = lines.indexOfFirst { it.startsWith("... ") }
        val cut = Regex("""\.\.\. (\d+) lines cut \.\.\.""").matchEntire(lines[at])!!.groupValues[1].toInt()
        val shown = lines.size - 1 /* the cut line */
        assertEquals(5_001 /* the marker is a line of the log too */, shown + cut)
        // The head is about as long as it was asked to be, and no line is cut in two.
        val head = lines.subList(0, at).joinToString("\n").length
        assertTrue(head in 14_000..15_000)
        assertTrue(lines.subList(at + 1, lines.size).all { it.startsWith("[i] line ") && it.endsWith("follows it") })
        assertEquals(cut + 1, lines[at + 1].substringAfter("line ").substringBefore(' ').toInt() - lines[at - 1].substringAfter("line ").substringBefore(' ').toInt())
    }

    @Test
    fun theNewestRunIsTheOneKeptFromItsStart() {
        val log = run(100) + run(4_000).replace("4242", "4343")
        val out = LogSummary.fit(log, 70_000, 15_000)
        // The old run is not in a report about the new one when the new one has to be cut.
        assertFalse("pid 4242" in out)
        assertTrue(out.trimStart().startsWith("===== new run, pid 4343"))
    }

    @Test
    fun anOldRunFillsWhatTheNewestLeaves() {
        val log = run(800) + run(40)
        val out = LogSummary.fit(log, log.length - 100, 15_000)
        assertTrue(out.length <= log.length - 100)
        assertTrue(out.endsWith(log.substring(log.lastIndexOf("\n===== new run") + 1)))
        assertFalse("... " in out)
    }

    @Test
    fun runsOfStutterAndDisplayLinesAreOneLineWithACount() {
        val lines = listOf(
            "[i] gpu: started",
            "[w] STUTTER 1: 2 blanks lost at 10.500 s -- 40.1 ms between world frames; a",
            "[w] DISPLAY at 10.600 s: the window let 1 frame go unshown (before frame 99)",
            "[w] STUTTER 2: 1 blank lost at 11.250 s -- 33.4 ms between world frames; b",
            "[w] STUTTER 3: 1 blank lost at 12.750 s -- 33.4 ms between world frames; b",
            "[i] loaded the map",
            "[w] STUTTER 4: 1 blank lost at 20.000 s -- 33.4 ms between world frames; b",
            "[w] STUTTER MARK 1 (key) at 21.000 s: the last stutter was 1000 ms before",
            "[w] STUTTER MARK 2 (key) at 22.000 s: no stutter logged yet",
        )
        val out = LogSummary.squeeze(lines)
        assertEquals(
            listOf(
                "[i] gpu: started",
                "[w] STUTTER 1: 2 blanks lost at 10.500 s -- 40.1 ms between world frames; a  (×3, the last at 12.750 s)",
                "[w] DISPLAY at 10.600 s: the window let 1 frame go unshown (before frame 99)",
                "[i] loaded the map",
                "[w] STUTTER 4: 1 blank lost at 20.000 s -- 33.4 ms between world frames; b",
                // A mark is written on purpose: never folded.
                "[w] STUTTER MARK 1 (key) at 21.000 s: the last stutter was 1000 ms before",
                "[w] STUTTER MARK 2 (key) at 22.000 s: no stutter logged yet",
            ),
            out.map { it.text },
        )
        // Each entry knows how many lines of the log it stands for, which is what the cut count adds up.
        assertEquals(lines.size, out.sumOf { it.lines })
    }

    @Test
    fun aBlankRendererLeavesNoLineInTheHeader() {
        // The launcher has no Vulkan device and nativeRendererInfo answers "" there: no "none" device, no texture path.
        assertEquals("", LogSummary.rendererLine(""))
        assertEquals("", LogSummary.rendererLine("  "))
        assertEquals(
            "Turnip Adreno (TM) 740 · Dynamic Rendering (VK 1.3) · Hardware BC",
            LogSummary.rendererLine("Turnip Adreno (TM) 740|Dynamic Rendering (VK 1.3)|Hardware BC"),
        )
    }

    @Test
    fun foldedLinesLeaveRoomForMoreOfTheEnd() {
        val noisy = buildString {
            append('\n').append(marker).append('\n')
            for (i in 0 until 300) append("[i] start-up line $i\n")
            for (i in 0 until 3_000) {
                append("[w] STUTTER $i: 1 blank lost at $i.000 s -- 33.4 ms between world frames; x\n")
                append("[w] DISPLAY at $i.500 s: the window let 1 frame go unshown (before frame $i)\n")
            }
            for (i in 0 until 400) append("[i] the end, line $i\n")
        }
        val out = LogSummary.fit(noisy, 20_000, 5_000)
        // Everything but the start-up and the end folded to two lines: it all fits.
        assertTrue(out.length <= 20_000)
        assertTrue("[i] start-up line 0\n" in out)
        assertTrue("[i] the end, line 399\n" in out)
        assertTrue("STUTTER 0: 1 blank lost at 0.000 s -- 33.4 ms between world frames; x  (×3000, the last at 2999.000 s)" in out)
        assertTrue("DISPLAY at 0.500 s: the window let 1 frame go unshown (before frame 0)  (×3000, the last at 2999.500 s)" in out)
        assertFalse("lines cut" in out)
    }

    @Test
    fun theSecondsInFrontOfALineAreKeptAndDoNotGetInTheWay() {
        val lines = listOf(
            "   10.500 [w] STUTTER 1: 2 blanks lost at 10.500 s -- 40.1 ms between world frames; a",
            "   10.600 [w] DISPLAY at 10.600 s: the window let 1 frame go unshown (before frame 99)",
            "   11.250 [w] STUTTER 2: 1 blank lost at 11.250 s -- 33.4 ms between world frames; b",
            "12345.678 [i] a line long after",
        )
        val out = LogSummary.squeeze(lines).map { it.text }
        assertEquals(
            listOf(
                "   10.500 [w] STUTTER 1: 2 blanks lost at 10.500 s -- 40.1 ms between world frames; a  (×2, the last at 11.250 s)",
                "   10.600 [w] DISPLAY at 10.600 s: the window let 1 frame go unshown (before frame 99)",
                "12345.678 [i] a line long after",
            ),
            out,
        )
        // The marker is found, as a level, with or without them.
        assertEquals('w', LogSummary.levelOf("   10.500 [w] STUTTER 1"))
        assertEquals('E', LogSummary.levelOf("12345.678 [E] the title reported a dirty disc"))
        assertEquals('i', LogSummary.levelOf("[i] gpu: started"))
        assertNull(LogSummary.levelOf("   10.500 #04 libllvm-qgl.so+0x2b9140"))
        assertNull(LogSummary.levelOf("   10.500 backtrace [0x1234] not a level"))
        // Two warnings of one kind are one kind whatever second each came at.
        assertEquals(
            LogSummary.shapeOf("   10.500 [w] texture 0x1000 will not restage"),
            LogSummary.shapeOf("   99.999 [w] texture 0x2000 will not restage"),
        )
        assertEquals(LogSummary.shapeOf("[w] texture 0x1000 will not restage"), LogSummary.shapeOf("   99.999 [w] texture 0x2000 will not restage"))
        // A stamped log is cut at lines as an unstamped one is.
        val log = run(5_000, stamp = true)
        val fitted = LogSummary.fit(log, 70_000, 15_000)
        assertTrue(fitted.length <= 70_000)
        assertTrue("    0.000 [i] line 0 of" in fitted)
        assertTrue("  499.900 [i] line 4999 of" in fitted)
        assertTrue(Regex("""\.\.\. \d+ lines cut \.\.\.""").containsMatchIn(fitted))
    }
}
