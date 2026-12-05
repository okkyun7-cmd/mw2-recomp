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
            val document = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(File(folder, "strings.xml"))
            val strings = document.getElementsByTagName("string")
            val present = (0 until strings.length).associate {
                strings.item(it).attributes.getNamedItem("name").nodeValue to strings.item(it).textContent
            }
            val missing = names - present.keys
            assertTrue("${folder.name} lacks $missing", missing.isEmpty())
            // The custom driver's message takes the driver's name and says so twice nowhere else.
            assertTrue("${folder.name}: device_lost_message names the driver", present.getValue("device_lost_message").contains("%1\$s"))
            assertFalse("${folder.name}: device_lost_message_own takes no name", present.getValue("device_lost_message_own").contains("%"))
            assertTrue("${folder.name}: the count", present.getValue("driver_status_lost_times").contains("%1\$d"))
        }
    }
}
