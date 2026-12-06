package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

/**
 * The custom driver's own error file in the shared report (LogSummary.driverErrors):
 * no section where there is no file, all of a short one, and the last 32 KB of a long one.
 */
class DriverErrorsReportTest {
    @get:Rule
    val folder = TemporaryFolder()

    private fun errors(text: String): File = File(folder.root, LogSummary.kDriverErrorsName).apply { writeText(text) }

    @Test
    fun noFileNoSection() {
        assertEquals("", LogSummary.driverErrors(null))
        assertEquals("", LogSummary.driverErrors(File(folder.root, LogSummary.kDriverErrorsName)))
        // A folder of that name is not the file.
        assertEquals("", LogSummary.driverErrors(folder.newFolder("dir")))
    }

    @Test
    fun anEmptyFileSaysNothingEither() {
        assertEquals("", LogSummary.driverErrors(errors("")))
        assertEquals("", LogSummary.driverErrors(errors("\n \n")))
    }

    @Test
    fun aShortFileIsThereWhole() {
        val text = "job 3: GPU fault, exception 0x55 (page fault)\njob 4: not started\n"
        val section = LogSummary.driverErrors(errors(text))
        assertEquals("===== panvk_errors.txt, the driver's own error file =====\n" + text + "\n", section)
    }

    @Test
    fun aLongFileCarriesItsLast32KBFromTheStartOfALine() {
        val lines = (0 until 5_000).map { "job $it: GPU fault, exception 0x55 at 0x${(it * 4096L).toString(16)}" }
        val text = lines.joinToString("\n") + "\n"
        assertTrue(text.length > 100_000)
        val section = LogSummary.driverErrors(errors(text))
        val heading = section.lineSequence().first()
        assertTrue(heading, heading.startsWith("===== panvk_errors.txt, the driver's own error file: the last 32 KB of "))
        val body = section.substringAfter('\n').trimEnd('\n')
        // At most 32 KB, whole lines, and the file's end.
        assertTrue(body.length <= 32 * 1024)
        assertTrue(body.length > 30 * 1024)
        assertEquals(lines.last(), body.lines().last())
        assertTrue(body.lines().all { it.startsWith("job ") && it.contains("exception 0x55") })
        assertFalse(body.contains(lines.first()))
        assertTrue(text.endsWith(body + "\n"))
    }

    @Test
    fun aFileJustWithin32KBIsNotCut() {
        val text = "x".repeat(32 * 1024 - 1) + "\n"
        val section = LogSummary.driverErrors(errors(text))
        assertFalse(section.contains("the last 32 KB"))
        assertTrue(section.contains(text.trimEnd('\n')))
    }
}
