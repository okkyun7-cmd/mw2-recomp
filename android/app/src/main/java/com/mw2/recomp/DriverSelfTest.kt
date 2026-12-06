package com.mw2.recomp

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.app.Service
import android.content.Context
import android.content.Intent
import android.graphics.PixelFormat
import android.media.ImageReader
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Process
import android.os.SystemClock
import java.io.File
import kotlin.concurrent.thread

/**
 * Whether a driver can run the renderer, found out before the game is
 * started on it (runtime/gpu/vulkan/selftest.cpp): the device made as a run
 * makes it, one frame drawn off screen with shaders built as the renderer's
 * are, and its pixels compared with what they must be.
 *
 * In a process of its own (":drivertest", [DriverTestService]): a driver is
 * opened once in a process's life, and one that crashes or hangs takes that
 * process and not the launcher. The process writes each step to a file as
 * it starts it, so one that died has said how far it got.
 */
object DriverSelfTest {

    /** What a test said. [device] and the rest are the Vulkan driver's own account of itself, "" where it never got that far. */
    data class Result(
        val passed: Boolean,
        /** In English, as the log is: why it failed, or "". */
        val reason: String,
        val device: String = "",
        val vendorId: String = "",
        val deviceId: String = "",
        val driverName: String = "",
        val driverInfo: String = "",
        val api: String = "",
        val opened: String = "",
        /** The same frame drawn other ways after a textured draw failed (selftest.cpp, Variant), each "name ok" or "name FAILED (what)". */
        val variants: String = "",
        /**
         * The way the renderer draws on this driver instead of its usual one (selftest.cpp, Form), or "": the
         * frame drawn as the renderer usually draws failed ([usual] says how) and drawn this way it passed, so
         * the test passed. The game is told it (GameActivity.applyDriver, MW2_DRIVER_FORM).
         */
        val form: String = "",
        /** Why the frame drawn the usual way failed, where [form] saved the test; else "". */
        val usual: String = "",
        /**
         * On Arm's own driver, what a cutout drawn after a pipeline bind left of its depth, with the depth
         * tests left as they were and set again, and what a second draw of that pipeline left of it with
         * nothing sent since the first, the sets bound again, the culling set again or the tests set again
         * (selftest.cpp, the report's `bind=`): each "kept" or "lost" with the two pixels read. "" where
         * the test did not ask. The renderer sends the tests again on every Mali, after a bind and before
         * every hardware draw (bind_state.h); "lost" on the first is Arm's erratum 3809538.
         */
        val bind: String = "",
        /**
         * Why the swapchain stage failed (selftest.cpp, MakeSwapchain) after the frame was drawn right, or "": the
         * driver would not make a swapchain on the window the test made, or died or hung in doing it. A driver
         * the player chose or the catalog offers fails on it ([passed] false); the phone's own does not ([settle]).
         */
        val swapchainFailure: String = "",
        /**
         * False where the test says nothing of the driver ([reason] says what happened instead): it could not
         * be started, its process was gone or silent before the driver was opened, or the system ended the
         * process from outside -- for memory, with the app, by the player ([parse], [End.KILLED]). Never
         * written down against the driver: asked again, now and at the next start (DriverAuto.test, DriverAuto.run).
         */
        val verdict: Boolean = true,
        /**
         * The step at which the test's process ended with nothing to say how (before Android 11, or no record
         * of the end): the driver's when it happens at the same step twice in a row ([confirm]), else "".
         */
        val diedAt: String = "",
    ) {
        /** One line for the log and a shared report. */
        fun line(): String = buildString {
            append(
                when {
                    !verdict -> "NO VERDICT: $reason"
                    !passed -> "FAILED: $reason"
                    form.isNotEmpty() -> "passed drawn the $form way (the usual way it failed: $usual)"
                    else -> "passed"
                },
            )
            if (passed && swapchainFailure.isNotEmpty()) {
                append("; the swapchain stage failed ($swapchainFailure), not held against the phone's own driver: the game starts")
            }
            // Which of the other ways came out right names what the driver gets wrong.
            if (variants.isNotEmpty()) append("; the frame drawn other ways: $variants")
            if (bind.isNotEmpty()) append("; the depth tests after a pipeline bind (a cutout's discard): $bind")
            if (device.isNotEmpty()) append("; $device (vendor $vendorId device $deviceId), $driverName $driverInfo, Vulkan $api")
        }
    }

    /**
     * What a driver's result comes to for the game. The test's window is an ImageReader's, not the game's
     * SurfaceView, so a phone's own driver that drew the frame right and would not make a swapchain on it
     * is not stopped from starting the game, which has the real surface: the failure stays in the log and the
     * report. A driver the player chose or the catalog offers has no such standing: the same failure fails it.
     */
    fun settle(result: Result, phonesOwnDriver: Boolean): Result =
        if (phonesOwnDriver && !result.passed && result.swapchainFailure.isNotEmpty()) {
            result.copy(passed = true, reason = "", verdict = true, diedAt = "")
        } else result

    /**
     * How the test's process ended, as far as the system says (ApplicationExitInfo, Android 11 on).
     * [CRASHED]: by what happened inside it (a signal the kernel raised, an exception, an exit of its own).
     * [KILLED]: from outside. [UNKNOWN]: the system keeps no such record, or had none of this process.
     */
    enum class End { CRASHED, KILLED, UNKNOWN }

    /**
     * What an exit record ([reason] and [status] as ApplicationExitInfo has them) says of the end of the
     * test's process. A fault inside a driver is a native crash (SIGSEGV, SIGABRT, SIGBUS and their like: the
     * system keeps a tombstone); a driver that gives up calls exit. The rest is somebody else's doing: the
     * low-memory killer (on the AYN Thor, 3 December 2026, it ended six tests in a row at adj 500 while it
     * was ending every process from adj 50 up, "critical pressure and device is low on memory", with 13 GB
     * available: a first start straight after 7.7 GB of game files were copied), SIGKILL, which nothing
     * raises against itself by accident, the app force-stopped or swiped away, a permission changed, the
     * package updated, a main thread the system called not responding.
     */
    fun endOf(reason: Int, status: Int): End = when (reason) {
        ApplicationExitInfo.REASON_CRASH_NATIVE, ApplicationExitInfo.REASON_CRASH, ApplicationExitInfo.REASON_EXIT_SELF -> End.CRASHED
        ApplicationExitInfo.REASON_SIGNALED -> if (status == SIGKILL) End.KILLED else End.CRASHED
        ApplicationExitInfo.REASON_UNKNOWN -> End.UNKNOWN
        else -> End.KILLED
    }

    private const val SIGKILL = 9

    /**
     * The verdict in a report file. A file without a result line is a
     * process that died or hung ([ended]: it is known to be gone): the last
     * step it began is where, and [end] whose doing it was ([how]: the
     * system's word for it, for the log).
     *
     * Not a verdict: a process gone or silent before it wrote its first step
     * (the driver was never opened), and one ended from outside at any step
     * ([End.KILLED]). A crash the system vouches for ([End.CRASHED]) fails
     * the driver at that step. Where the system says nothing ([End.UNKNOWN])
     * the failure stands as it always did, marked ([Result.diedAt]) so that
     * it is asked again and held against the driver only when it happens at
     * the same step twice ([confirm]). A frame that came out wrong before
     * the process ended is a verdict however it ended.
     */
    fun parse(report: String, ended: Boolean, end: End = End.UNKNOWN, how: String = ""): Result {
        val values = HashMap<String, String>()
        val variants = ArrayList<String>()
        var stage = ""
        for (line in report.lineSequence()) {
            val at = line.indexOf('=')
            if (at <= 0) continue
            val key = line.substring(0, at)
            val value = line.substring(at + 1)
            if (key == "stage") stage = value else if (key == "variant") variants.add(value) else values[key] = value
        }
        val result = values["result"]
        val died = result == null && values["base"] == null && ended
        val killed = died && stage.isNotEmpty() && end == End.KILLED
        val said = if (how.isEmpty()) "" else " ($how)"
        val reason = when {
            result == "pass" -> ""
            result != null -> result.removePrefix("fail:").ifEmpty { "unknown" }
            // The frame itself failed and one of its variants died or hung: the frame's reason stays the reason.
            values["base"] != null -> "${values["base"]!!.removePrefix("fail:")}; then the driver ${if (ended) "crashed" else "hung"} at ${stageName(stage)}"
            stage.isEmpty() -> if (ended) "$ENDED_EARLY$said" else "the test did not start"
            killed -> "the test's process was ended from outside at ${stageName(stage)}$said"
            else -> "the driver ${if (ended) "crashed" else "hung"} at ${stageName(stage)}"
        }
        val verdict = result != null || values["base"] != null || (stage.isNotEmpty() && !killed)
        // The frame was drawn right ("drawing=pass") and the swapchain stage after it failed, or died or hung.
        val swapchainFailure = when {
            values["drawing"] != "pass" -> ""
            values["swapchain"]?.startsWith("fail:") == true -> values["swapchain"]!!.removePrefix("fail:").ifEmpty { "unknown" }
            result == null && stage == "swapchain" && !killed -> "the driver ${if (ended) "crashed" else "hung"} at ${stageName(stage)}"
            else -> ""
        }
        val passed = result == "pass"
        // A form is only ever the reason a test passed: written before a result line, it is nothing without one.
        val form = if (passed) values["form"].orEmpty() else ""
        return Result(
            passed = passed,
            reason = reason,
            device = values["device"].orEmpty(),
            vendorId = values["vendor"].orEmpty(),
            deviceId = values["deviceId"].orEmpty(),
            driverName = values["driverName"].orEmpty(),
            driverInfo = values["driverInfo"].orEmpty(),
            api = values["api"].orEmpty(),
            opened = values["driver"].orEmpty(),
            variants = variants.joinToString(", "),
            form = form,
            usual = if (form.isEmpty()) "" else values["base"].orEmpty().removePrefix("fail:"),
            bind = values["bind"].orEmpty(),
            swapchainFailure = swapchainFailure,
            verdict = verdict,
            diedAt = if (died && verdict && end == End.UNKNOWN) stage else "",
        )
    }

    /**
     * Whether [first] is asked again at once: it says nothing of the driver, or the test's process died with
     * nothing to say whose doing it was. Not a test that could not be started at all (the app is out of
     * sight): that waits for the next start.
     */
    fun again(first: Result): Boolean =
        !first.passed && (!first.verdict || first.diedAt.isNotEmpty()) && !first.reason.startsWith(NOT_STARTED)

    /**
     * What a test and the one made straight after it ([again]) come to. An answer the second time is the
     * answer: a pass, a frame drawn wrong, a crash the system vouches for. A process that died twice at the
     * same step, with nothing to say it was ended from outside, died of the driver: a crash comes back, a
     * kill for memory does not land on the same step twice. Anything else says nothing of the driver.
     */
    fun confirm(first: Result, second: Result): Result = when {
        !second.verdict || second.diedAt.isEmpty() -> second
        first.verdict && first.diedAt == second.diedAt -> second.copy(diedAt = "")
        else -> second.copy(
            verdict = false,
            diedAt = "",
            reason = "the test's process ended twice and not at the same step (${first.reason}; then ${second.reason})",
        )
    }

    /**
     * How many starts of the app in a row a driver's test may end without a verdict before the app stops
     * asking and the driver stays in use untested: the run's own watch (FrameWatch, DriverAuto.afterRun)
     * is then what judges it. Asked again when the app, the catalog or the system changes.
     */
    const val UNSETTLED_STARTS = 3

    /** Whether a driver whose test gave no verdict at [starts] starts in a row is tested again at the next. */
    fun testedAgainAfter(starts: Int): Boolean = starts < UNSETTLED_STARTS

    private fun stageName(stage: String): String = when (stage) {
        "open" -> "loading"
        "instance" -> "vkCreateInstance"
        "device" -> "making the device"
        "shaders" -> "the shaders"
        "pipelines" -> "compiling the pipelines"
        "draw" -> "drawing the test frame"
        "variants" -> "the frame drawn other ways"
        "compare" -> "reading the frame back"
        "swapchain" -> "making a swapchain for the screen"
        else -> stage
    }

    private const val TIMEOUT_MS = 25_000L

    /** How long the system's record of the test's process is waited for after it was seen gone: it is written a moment later. */
    private const val EXIT_RECORD_MS = 1_500L
    private val lock = Any()

    /** How the reason of a test that never ran begins: it says nothing of the driver. */
    const val NOT_STARTED = "the test could not be started"

    /** How the reason of a test whose process was gone before it wrote a step, so before the driver was opened, begins ([parse]). */
    private const val ENDED_EARLY = "the test's process ended before it began"

    private fun reportFile(context: Context) = File(context.filesDir, "driver-selftest.txt")

    /**
     * Tests [driver], or the phone's own driver for null. Blocks for as long
     * as the test takes, a few seconds, and [TIMEOUT_MS] at the most: not
     * for the main thread. One test at a time.
     */
    fun run(context: Context, driver: DriverStore.Driver?): Result = synchronized(lock) {
        val app = context.applicationContext
        val report = reportFile(app)
        // The last test's process, if it is still there: it is on its way out, and its end is not this test's.
        val last = endProcess(app)
        report.delete()
        val intent = Intent(app, DriverTestService::class.java)
            .putExtra(DriverTestService.DIRECTORY, driver?.directory?.absolutePath.orEmpty())
            .putExtra(DriverTestService.LIBRARY, driver?.library.orEmpty())
            .putExtra(DriverTestService.REPORT, report.absolutePath)
        try {
            app.startService(intent)
        } catch (error: Exception) {
            // The app is not in front (Android 8 on): asked again when it is.
            return Result(false, "$NOT_STARTED (${error.message})", verdict = false)
        }
        val began = SystemClock.elapsedRealtime()
        val beganAt = System.currentTimeMillis()
        var pid: Int? = null
        var ended = false
        while (SystemClock.elapsedRealtime() - began < TIMEOUT_MS) {
            Thread.sleep(100)
            val text = read(report)
            if (text.contains("\nresult=") || text.startsWith("result=")) break
            // The last test's process, still listed while it dies, is not this test's.
            val now = processId(app)?.takeIf { it != last }
            if (now != null) pid = now
            // Gone without a verdict, after it was seen or should long have been.
            if (now == null && (pid != null || SystemClock.elapsedRealtime() - began > 5_000)) {
                ended = true
                break
            }
        }
        // What the process wrote in its last moment.
        if (ended) Thread.sleep(150)
        val text = read(report)
        // Whose doing the end was: only asked where the report has no answer of its own.
        val exit = if (ended && !text.contains("\nresult=") && !text.startsWith("result=")) exitOf(app, pid, beganAt, last) else null
        val result = settle(parse(text, ended, exit?.first ?: End.UNKNOWN, exit?.second.orEmpty()), phonesOwnDriver = driver == null)
        endProcess(app)
        result
    }

    /**
     * The system's record of the end of the test's process [pid] (null: never seen; the newest end of a
     * test's process since [since] that is not [last], the test before's), as [endOf] reads it and in the
     * system's words; null where there is none: before Android 11, or not within [EXIT_RECORD_MS].
     */
    private fun exitOf(context: Context, pid: Int?, since: Long, last: Int?): Pair<End, String>? {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return null
        val name = context.packageName + DriverTestService.PROCESS
        val manager = context.getSystemService(ActivityManager::class.java)
        val until = SystemClock.elapsedRealtime() + EXIT_RECORD_MS
        while (true) {
            val record = try {
                manager.getHistoricalProcessExitReasons(context.packageName, pid ?: 0, 8)
                    .firstOrNull { it.processName == name && it.pid != last && it.timestamp >= since }
            } catch (_: Throwable) {
                null
            }
            val timeUp = SystemClock.elapsedRealtime() >= until
            // A record the system has not yet put a reason to is waited for like one that is not there.
            if (record != null && (timeUp || record.reason != ApplicationExitInfo.REASON_UNKNOWN)) {
                val end = endOf(record.reason, record.status)
                // A record written before the low-memory killer's word of it reads "killed by a signal, signal 9".
                val status = if (record.reason == ApplicationExitInfo.REASON_SIGNALED) ", signal ${record.status}" else ""
                return end to "the system's record: ${DeviceInfo.reason(record.reason)}$status" +
                    (record.description?.let { ", \"$it\"" } ?: "")
            }
            if (timeUp) return null
            Thread.sleep(100)
        }
    }

    private fun read(file: File): String = try {
        file.readText()
    } catch (_: Exception) {
        ""
    }

    private fun processId(context: Context): Int? {
        val name = context.packageName + DriverTestService.PROCESS
        return context.getSystemService(ActivityManager::class.java).runningAppProcesses
            ?.firstOrNull { it.processName == name }?.pid
    }

    /** The test's process, ended: the next test opens its driver in a new one. Returns the process it ended, or null. */
    private fun endProcess(context: Context): Int? {
        try {
            context.stopService(Intent(context, DriverTestService::class.java))
        } catch (_: Exception) {
        }
        return processId(context)?.also { SelfEnds.note(context, it, "the app ended its driver test"); Process.killProcess(it) }
    }
}

/**
 * The self-test's process: loads the runtime, selects the driver it was
 * handed, runs the test, and ends itself. It shows nothing and keeps
 * nothing; what it found is in the report file.
 */
class DriverTestService : Service() {

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val directory = intent?.getStringExtra(DIRECTORY).orEmpty()
        val library = intent?.getStringExtra(LIBRARY).orEmpty()
        val report = intent?.getStringExtra(REPORT).orEmpty()
        // One test in a process's life.
        if (report.isEmpty() || started) return START_NOT_STICKY
        started = true
        thread(name = "driver-selftest") {
            // A window the compositor takes frames from, as the game's surface is: the driver must make a swapchain
            // on it (selftest.cpp), or it draws and shows nothing. Frames presented to it are taken and dropped.
            var reader: ImageReader? = null
            var drain: HandlerThread? = null
            try {
                try {
                    reader = ImageReader.newInstance(256, 256, PixelFormat.RGBA_8888, 3)
                    drain = HandlerThread("driver-selftest-window").also { it.start() }
                    reader.setOnImageAvailableListener({ source ->
                        try {
                            source.acquireLatestImage()?.close()
                        } catch (_: Exception) {
                        }
                    }, Handler(drain.looper))
                } catch (_: Throwable) {
                    // No window: the swapchain is not tried, as before.
                    reader?.close()
                    reader = null
                }
                if (!NativeBridge.launcher(this)) {
                    File(report).writeText("result=fail:the runtime would not load (${NativeBridge.loadError()})\n")
                } else {
                    // A debug build's options.txt (MW2_TEST_REFUSE_DEVICE=1: a phone without descriptor indexing).
                    DebugOptions.apply(this)
                    NativeBridge.nativeSelectDriver(directory, library)
                    NativeBridge.nativeDriverSelfTest(report, reader?.surface)
                }
            } catch (error: Throwable) {
                try {
                    File(report).appendText("result=fail:${error.message ?: error.toString()}\n")
                } catch (_: Throwable) {
                }
            }
            SelfEnds.end(this, "the driver test was over")
        }
        return START_NOT_STICKY
    }

    companion object {
        const val PROCESS = ":drivertest"
        const val DIRECTORY = "directory"
        const val LIBRARY = "library"
        const val REPORT = "report"

        @Volatile
        private var started = false
    }
}
