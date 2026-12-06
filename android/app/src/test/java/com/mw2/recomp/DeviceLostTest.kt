package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import javax.xml.parsers.DocumentBuilderFactory

/**
 * A run that ended because the graphics driver lost the Vulkan device (DeviceLost):
 * the marker the run leaves and the message the launcher chooses from it, what the
 * driver's record says afterwards while the gate still lets it start, and the
 * message's strings in every language the app has.
 */
class DeviceLostTest {

    private val marker = "pid=22041\ntime=1796464000\ndevice=Mali-G52 MC2\ndriver=PanVK Mesa 25.1.0\nopened=libvulkan_panfrost.so from /data/user/0/x/files/drivers/panvk\nfellback=0\n"

    // ---- the marker ------------------------------------------------------------------------------

    @Test
    fun theMarkerTheRunLeavesIsRead() {
        val read = DeviceLost.parse(marker)!!
        assertEquals(22041, read.pid)
        assertEquals(1796464000L, read.time)
        assertEquals("22041@1796464000", read.key)
        assertEquals("Mali-G52 MC2", read.device)
        assertEquals("PanVK Mesa 25.1.0", read.driver)
        assertTrue(read.opened.startsWith("libvulkan_panfrost.so"))
        assertFalse(read.ownInstead)
        assertTrue(DeviceLost.parse(marker.replace("fellback=0", "fellback=1"))!!.ownInstead)
    }

    @Test
    fun aFileThatIsNotAMarkerIsNotOne() {
        assertNull(DeviceLost.parse(""))
        assertNull(DeviceLost.parse("device=Mali-G52 MC2\n"))
        assertNull(DeviceLost.parse("pid=none\n"))
        assertNull(DeviceLost.parse("pid=0\n"))
        assertNull(DeviceLost.parse("pid=-5\n"))
        // A value with an '=' inside keeps it.
        assertEquals("a=b", DeviceLost.parse("pid=7\nopened=a=b\n")!!.opened)
    }

    @Test
    fun aProcessNumberThatCameRoundAgainIsAnotherLoss() {
        val first = DeviceLost.parse("pid=7\ntime=100\n")!!
        val later = DeviceLost.parse("pid=7\ntime=900\n")!!
        assertNotEquals(first.key, later.key)
        // A marker without a time still has a key.
        assertEquals("7@0", DeviceLost.parse("pid=7\n")!!.key)
    }

    // ---- which driver, which message --------------------------------------------------------------

    private val runs = listOf(Prefs.DriverRun(100, "system", true), Prefs.DriverRun(22041, "dir:panvk-soulexit", true))

    @Test
    fun theDriverIsTheOneTheRunStartedOn() {
        val who = DeviceLost.who(DeviceLost.parse(marker)!!, runs, "system")
        assertEquals("dir:panvk-soulexit", who.id)
        assertFalse(who.own)
    }

    @Test
    fun aRunTheLauncherDoesNotKnowIsOnTheDriverNowSelected() {
        val who = DeviceLost.who(DeviceLost.parse("pid=999\n")!!, runs, "dir:panvk-soulexit")
        assertEquals("dir:panvk-soulexit", who.id)
        assertFalse(who.own)
        assertTrue(DeviceLost.who(DeviceLost.parse("pid=999\n")!!, runs, DriverCatalog.SYSTEM).own)
    }

    @Test
    fun theSystemsDriverIsTheOwnOne() {
        val who = DeviceLost.who(DeviceLost.parse(marker.replace("22041", "100"))!!, runs, "dir:panvk-soulexit")
        assertEquals("system", who.id)
        assertTrue(who.own)
    }

    @Test
    fun aSelectedDriverThatDidNotLoadIsTheOwnOneThatLostTheDevice() {
        val who = DeviceLost.who(DeviceLost.parse(marker.replace("fellback=0", "fellback=1"))!!, runs, "system")
        assertEquals(DriverCatalog.SYSTEM, who.id)
        assertTrue(who.own)
    }

    @Test
    fun aCustomDriverGetsTheMessageThatNamesAnotherDriverAndTheOwnOneDoesNot() {
        assertEquals(R.string.device_lost_message, DeviceLost.messageRes(own = false))
        assertEquals(R.string.device_lost_message_own, DeviceLost.messageRes(own = true))
        assertNotEquals(DeviceLost.messageRes(true), DeviceLost.messageRes(false))
    }

    // ---- the record ------------------------------------------------------------------------------

    @Test
    fun aGoodDriverThatLostTheChipNoLongerReadsPlainGood() {
        assertEquals("good", DeviceLost.record("good", 0))
        val once = DeviceLost.record("good", 1)
        assertNotEquals("good", once)
        assertEquals("good; lost the graphics chip in a game on this phone once", once)
        assertEquals("good; lost the graphics chip in a game on this phone 3 times", DeviceLost.record("good", 3))
        // A driver nothing else is known of, and one that failed its test, say it as well.
        assertEquals("untested", DeviceLost.record(null, 0))
        assertEquals("untested; lost the graphics chip in a game on this phone once", DeviceLost.record(null, 1))
        assertTrue(DeviceLost.record("fail: the test frame is wrong", 2).startsWith("fail: the test frame is wrong; lost"))
    }

    @Test
    fun theGateStillLetsAGoodDriverThatLostTheChipStart() {
        // The verdict is not changed by a lost device (a separate count in Prefs.driverLostDevices): the gate reads it alone.
        assertEquals(DriverGate.Decision.Start, DriverGate.decide("good", ""))
        assertNull(DriverGate.failure("good"))
        assertEquals("good", DriverGate.afterFirstFrames("good"))
        // The record is not a failure, whatever it says: it is never given to the gate.
        assertNull(DriverGate.failure(DeviceLost.record("good", 2)))
        assertEquals(DriverGate.Decision.Start, DriverGate.decide(DeviceLost.record("good", 2), ""))
    }

    // ---- the strings -----------------------------------------------------------------------------

    @Test
    fun theMessagesAreInEveryLanguage() {
        val names = listOf("device_lost_message", "device_lost_message_own", "driver_status_lost", "driver_status_lost_times")
        val folders = File("src/main/res").listFiles { file -> file.name == "values" || file.name.startsWith("values-") }.orEmpty()
            .filter { File(it, "strings.xml").isFile }
        assertEquals("English and the thirteen translations", 14, folders.size)
        for (folder in folders) {
            val present = resStrings(folder)
            val missing = names - present.keys
            assertTrue("${folder.name} lacks $missing", missing.isEmpty())
            // The custom driver's message takes the driver's name and says so twice nowhere else.
            assertTrue("${folder.name}: device_lost_message names the driver", present.getValue("device_lost_message").contains("%1\$s"))
            assertFalse("${folder.name}: device_lost_message_own takes no name", present.getValue("device_lost_message_own").contains("%"))
            assertTrue("${folder.name}: the count", present.getValue("driver_status_lost_times").contains("%1\$d"))
        }
    }

    /**
     * The message tells the player where the driver list is, by the words the launcher shows for it: the
     * "Help and settings" heading (group_help) over the "Graphics driver" entry (graphics_driver, which
     * is also the dialog's title), in this language's own strings. Not "Settings", which is another
     * entry of that list and has no such screen.
     */
    @Test
    fun theMessageNamesTheLaunchersOwnPathToTheDriverList() {
        val layout = File("src/main/res/layout/activity_main.xml").readText()
        val heading = layout.indexOf("@string/group_help")
        val entry = layout.indexOf("@string/graphics_driver")
        assertTrue("the launcher's menu has the Graphics driver entry under the Help and settings heading", heading in 0 until entry)
        assertTrue("and no other heading between them", !layout.substring(heading + 1, entry).contains("MenuHeading"))
        for (folder in languageFolders()) {
            val present = resStrings(folder)
            val group = unescaped(present.getValue("group_help"))
            val driver = unescaped(present.getValue("graphics_driver"))
            assertNotEquals("${folder.name}: the heading and the entry are two labels", group, driver)
            val message = unescaped(present.getValue("device_lost_message"))
            val path = "$group › $driver"
            assertTrue("${folder.name}: device_lost_message names the path \"$path\" (group_help › graphics_driver of this language)", message.contains(path))
            assertEquals("${folder.name}: one path in the message, no other \u203A", 1, message.count { it == '\u203A' })
            // Not the neighbours: the "Settings" entry's label in front of the arrow would be the old, wrong path.
            val before = message.substringBefore('\u203A').trimEnd()
            assertTrue("${folder.name}: the path begins with Help and settings, not ${present.getValue("settings")}", before.endsWith(group))
            assertTrue("${folder.name}: the path ends with Graphics driver", message.substringAfter('\u203A').trimStart().startsWith(driver))
        }
    }

    /**
     * The dialog shows about seven lines of a landscape phone before it scrolls: the first paragraph of the
     * custom driver's message has to carry the driver (%1$s) and the advice (the path), and stay short
     * enough, with a long driver name put in, to be seen without a scroll. The reason and details follow.
     */
    @Test
    fun theFirstParagraphOfTheCustomDriversMessageNamesTheDriverAndTheAdvice() {
        val longName = "PanVK Mali Bifrost and Valhall (kbase) (Mesa 27.0.0-devel-58f2c55)"
        for (folder in languageFolders()) {
            val present = resStrings(folder)
            val message = unescaped(present.getValue("device_lost_message"))
            val first = message.substringBefore("\n\n")
            assertTrue("${folder.name}: the details come in a second paragraph", message.contains("\n\n"))
            assertTrue("${folder.name}: the first paragraph names the driver", first.contains("%1\$s"))
            assertTrue("${folder.name}: the first paragraph has the advice, the path", first.contains(unescaped(present.getValue("graphics_driver"))))
            val shown = first.replace("%1\$s", longName)
            assertTrue("${folder.name}: the first paragraph is ${shown.length} characters with a long name; at most 230 fit without a scroll", shown.length <= 230)
        }
    }

    private fun languageFolders(): List<File> =
        File("src/main/res").listFiles { file -> file.name == "values" || file.name.startsWith("values-") }.orEmpty()
            .filter { File(it, "strings.xml").isFile }

    private fun resStrings(folder: File): Map<String, String> {
        val strings = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(File(folder, "strings.xml")).getElementsByTagName("string")
        return (0 until strings.length).associate { strings.item(it).attributes.getNamedItem("name").nodeValue to strings.item(it).textContent }
    }

    /** What Android makes of a string resource's escapes. */
    private fun unescaped(text: String) = text.replace("\\'", "'").replace("\\n", "\n")
}
