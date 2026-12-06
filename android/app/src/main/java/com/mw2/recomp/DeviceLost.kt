package com.mw2.recomp

import android.content.Context
import java.io.File

/**
 * A run that ended because the graphics driver lost the Vulkan device, said
 * when the player is back on the launcher.
 *
 * Case: a Redmi 12 (Mali-G52 MC2) on a community PanVK driver passed the
 * driver self-test and drew the menu; at the first 3D frame the device was
 * lost, the runtime ended the run (runtime/gpu/vulkan/renderer.cpp,
 * EndRunOnLostDevice) with exit code 0 -- nothing for the system to record as
 * a crash -- and the launcher came back with no word, still calling the
 * driver good.
 *
 * The run's process writes [FILE] in the app's files folder just before it
 * ends (runtime/android/driver.cpp, NoteDeviceLost), with its pid. The
 * launcher reads it ([DriverAuto.afterLostDevice]), tells the player once,
 * and counts the loss against the driver the run was on
 * ([Prefs.driverLostDevices]). That count is a record, not a verdict: a lost
 * device can be a one-off or this app's renderer on a sound driver, so
 * [DriverGate] does not read it and nothing is refused or switched for it.
 */
object DeviceLost {

    /** The file the run leaves (runtime/android/driver.cpp). */
    const val FILE = "device-lost.txt"

    /**
     * What the run wrote down: its process and the time (seconds since 1970; a process
     * number comes round again), the Vulkan device and driver as they name themselves,
     * what the runtime opened, and whether the driver the player selected had not
     * loaded and the phone's own was in use instead.
     */
    class Marker(
        val pid: Int, val time: Long, val device: String, val driver: String, val opened: String, val ownInstead: Boolean,
    ) {
        /** What the launcher remembers this loss by (Prefs.deviceLostCounted, deviceLostTold). */
        val key: String get() = "$pid@$time"
    }

    /** [text] as the run wrote it ("name=value" lines), or null where it is not a marker: no process number. */
    fun parse(text: String): Marker? {
        val values = text.lineSequence().mapNotNull { line ->
            val at = line.indexOf('=')
            if (at <= 0) null else line.substring(0, at).trim() to line.substring(at + 1).trim()
        }.toMap()
        val pid = values["pid"]?.toIntOrNull() ?: return null
        if (pid <= 0) return null
        return Marker(
            pid, values["time"]?.toLongOrNull() ?: 0L, values["device"].orEmpty(), values["driver"].orEmpty(), values["opened"].orEmpty(),
            values["fellback"] == "1",
        )
    }

    /** The marker the last lost device left, or null where there is none. Reads a file: not for the main thread. */
    fun read(context: Context): Marker? = try {
        val file = File(context.filesDir, FILE)
        if (file.isFile) parse(file.readText()) else null
    } catch (_: Throwable) {
        null
    }

    /** Which driver the lost run was on, by the name Prefs.driverVerdicts keeps it under, and whether that is the phone's own. */
    class Who(val id: String, val own: Boolean)

    /**
     * The driver a lost run was on: the one [runs] (Prefs.driverRuns) says its
     * process started on, else [currentId]; and the phone's own when the
     * selected driver had not loaded and the system's was in use instead.
     */
    fun who(marker: Marker, runs: List<Prefs.DriverRun>, currentId: String): Who {
        if (marker.ownInstead) return Who(DriverCatalog.SYSTEM, true)
        val id = runs.firstOrNull { it.pid == marker.pid }?.id ?: currentId
        return Who(id, id == DriverCatalog.SYSTEM)
    }

    /** The text the launcher tells the player: for the phone's own driver, or for one that is not (it also says another may behave differently). */
    fun messageRes(own: Boolean): Int = if (own) R.string.device_lost_message_own else R.string.device_lost_message

    fun message(context: Context, own: Boolean, driverName: String): String =
        if (own) context.getString(messageRes(true)) else context.getString(messageRes(false), driverName)

    /**
     * What this phone has found out about a driver, in English as the log is:
     * its verdict ("good", "ok", "fail: <why>", or "untested") and, when a game
     * on it has lost the graphics chip, that. A driver that did draw the
     * game's first frames and then lost the device is not "good" and nothing
     * more, though its verdict stays what it was ([DriverGate] reads that).
     */
    fun record(verdict: String?, lost: Int): String {
        val base = verdict ?: "untested"
        if (lost <= 0) return base
        return "$base; lost the graphics chip in a game on this phone " + if (lost == 1) "once" else "$lost times"
    }

    /** The same for the driver screen, in the player's language; "" where nothing was lost. */
    fun statusLine(context: Context, lost: Int): String = when {
        lost <= 0 -> ""
        lost == 1 -> context.getString(R.string.driver_status_lost)
        else -> context.getString(R.string.driver_status_lost_times, lost)
    }
}
