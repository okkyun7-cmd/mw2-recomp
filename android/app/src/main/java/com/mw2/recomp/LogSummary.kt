package com.mw2.recomp

import android.content.Context
import java.io.File

/**
 * The log screen's text: what is running, what went wrong, and where the run got
 * to -- not the log.
 *
 * The log is a few hundred lines that record every decision the runtime took,
 * which is the right thing to attach to a bug report and the wrong thing to put
 * in front of somebody on a phone: the four lines that matter are somewhere in
 * the middle of it. So this reads the end of the log, keeps the run that is
 * being asked about, counts what warned and what failed, and prints each kind of
 * warning once with a count rather than printing four hundred of them. The whole
 * log is still one button away, because sometimes the whole log is what is
 * wanted.
 */
object LogSummary {

    /** A run is appended after a line of its own, so the tail holds several. */
    private const val kRunMarker = "===== new run"

    /** The end of the log is the part that describes the run being looked at. */
    private const val kScanBytes = 1 shl 20

    /** Kinds of warning and error printed; the rest are counted, not shown. */
    private const val kNotableLines = 20

    /** How far the run got: a line or two, twelve to be sure. */
    private const val kTailLines = 12

    /** A crash is the most precise evidence there is, and its top says it. */
    private const val kCrashLines = 14

    /** One line, so a dumped buffer cannot fill the screen it is shown on. */
    private const val kLineLength = 200

    /** The first line of a fault's report in the run's log (runtime/crash.cpp). */
    private val kFaultMarkers = listOf("---- guest fault", "---- the process is ending", "---- indirect call")

    /**
     * An address, which is the part a line repeats with and the part nobody
     * reads. Two lines that differ only here are one line that happened twice:
     * the runtime naming four hundred different blocks in four hundred warnings
     * is four hundred warnings about one thing.
     */
    private val ADDRESS = Regex("0x[0-9a-fA-F]+")

    /** The seconds MW2_LOG_TIME puts in front of a line (runtime/log.h, Stamp), on Android by default: "   12.345 ". */
    private val STAMP = Regex("""^\s*\d+\.\d{3} (?=\[)""")

    /** A line of the kinds that come a hundred at a time in a run that did not play smoothly. */
    private val NOISE = Regex("""^\s*(?:\d+\.\d{3} )?\[[a-zA-Z]\] (STUTTER(?! MARK)|DISPLAY)\b""")

    /** The time a STUTTER or DISPLAY line names for itself. */
    private val AT_SECONDS = Regex("""\bat (\d+\.\d+) s""")

    /** How much of a log's start the shared report keeps: its start-up lines, up to the first of the run's own. */
    private const val kGameHead = 15_000
    private const val kLauncherHead = 10_000

    /** What is read of a log that is longer than its share: its last 16 MB, which holds the newest run unless one ran past that. */
    private const val kReadMost = 16 shl 20

    /** The cut marker's room: "... 1234567 lines cut ...\n". */
    private const val kCutMarkerRoom = 40

    /**
     * The header's line of the renderer ("device · backend · texture path"), or
     * nothing when the process asked has none: the launcher has no Vulkan
     * device, and a line made of the pipeline's defaults would say "none" and a
     * CPU decoder on every phone. The game's own log has the right one.
     */
    internal fun rendererLine(renderer: String): String =
        if (renderer.isBlank()) "" else renderer.split('|').joinToString(" · ")

    fun build(context: Context, renderer: String, sessionTail: String): String
    {
        val log = File(context.filesDir, "game.log").readTextTail(kScanBytes)
            .ifBlank { File(context.filesDir, "launcher.log").readTextTail(kScanBytes) }
        val crash = crashOf(context)
        // Nothing has run yet: the screen says so rather than counting the
        // errors of a log that does not exist.
        if (log.isBlank() && crash.isBlank() && sessionTail.isBlank())
            return context.getString(R.string.log_empty)

        val run = log.substringAfterLast(kRunMarker).lines().filter { it.isNotBlank() }
        // A fault's report (runtime/crash.cpp) ends the log with a hundred
        // error lines of registers and stack, each unlike the last: counted
        // as kinds of error they were all the summary showed. Its top is
        // what says what happened, so it is shown as the crash and the
        // counts are of the run before it.
        val faultAt = run.indexOfLast { line -> kFaultMarkers.any { it in line } }
        val fault = if (faultAt >= 0) run.subList(faultAt, run.size) else emptyList()
        val lines = if (faultAt >= 0) run.subList(0, faultAt) else run

        val errors = lines.count { levelOf(it) == 'E' }
        val warnings = lines.count { levelOf(it) == 'w' }

        // In the order each kind first appears, with how often it happened.
        val counts = LinkedHashMap<String, Int>()
        val examples = LinkedHashMap<String, String>()
        for (line in lines)
        {
            val level = levelOf(line) ?: continue
            if (level != 'w' && level != 'E') continue
            val shape = shapeOf(line)
            if (!counts.containsKey(shape)) examples[shape] = trimmed(line)
            counts[shape] = (counts[shape] ?: 0) + 1
        }
        val recent = counts.keys.toList().takeLast(kNotableLines)
        val hidden = counts.size - recent.size

        val where = collapse(lines.takeLast(kTailLines * 4).ifEmpty {
            sessionTail.lines().filter { it.isNotBlank() }.takeLast(kTailLines * 4)
        })

        return buildString {
            append(context.getString(R.string.game_title))
                .append(" · build ").append(BuildConfig.BUILD_SHA).append('\n')
            val rendererLine = rendererLine(renderer)
            if (rendererLine.isNotEmpty()) append(rendererLine).append('\n')
            // Android's own word on the run's process: the only account of a
            // run that was killed, which wrote nothing itself.
            val exit = DeviceInfo.lastRunExit(context)
            if (exit.isNotBlank()) append(trimmed(exit)).append('\n')

            val stopped = crash.lines().filter { it.isNotBlank() }.ifEmpty { fault }
            if (stopped.isNotEmpty())
            {
                append('\n').append(context.getString(R.string.log_stopped)).append('\n')
                stopped.take(kCrashLines).forEach { append(trimmed(it)).append('\n') }
            }

            append('\n')
            if (errors == 0 && warnings == 0)
                append(context.getString(R.string.log_none)).append('\n')
            else
                append(context.getString(R.string.log_counts, errors, warnings)).append('\n')
            for (shape in recent)
            {
                append(examples[shape])
                val count = counts[shape] ?: 1
                if (count > 1) append("  ×").append(count)
                append('\n')
            }
            if (hidden > 0) append(context.getString(R.string.log_more, hidden)).append('\n')

            val tail = where.takeLast(kTailLines)
            if (tail.isNotEmpty())
            {
                append('\n').append(context.getString(R.string.log_where)).append('\n')
                for ((line, count) in tail)
                {
                    append(line)
                    if (count > 1) append("  ×").append(count)
                    append('\n')
                }
            }

            append('\n').append(context.getString(R.string.log_share_note))
        }
    }

    /**
     * What Share sends, and enough on its own for a bug report: the app and
     * the device, how the system says the last runs ended (with a native
     * crash's backtrace), each process's log, the crash files, what the app
     * was in the middle of, and this session's lines.
     *
     * It is shared as a file (LogShare.kt). Each part has a share of at
     * most 220,000 characters together, so no part can push another out and
     * the file stays one any app takes: the ends of the logs are the parts
     * anyone reads. A custom driver's own error file takes the last of it
     * where there is one ([driverErrors]).
     */
    fun whole(context: Context, sessionTail: String): String = buildString {
        append("===== report =====\n")
        DeviceInfo.lines(context).forEach { append(it).append('\n') }
        val exits = DeviceInfo.exits(context)
        if (exits.isNotBlank())
            append("\n===== how the last runs ended, newest first (Android's record) =====\n")
                .append(exits.take(16_000))
        append('\n')
        for ((name, most, head) in listOf(
            Triple("game.log", 70_000, kGameHead), Triple("launcher.log", 40_000, kLauncherHead),
            Triple("last-crash-game.txt", 8_000, 0), Triple("last-crash-launcher.txt", 8_000, 0),
            Triple("boot-trail-game.txt", 3_000, 0), Triple("boot-trail-launcher.txt", 3_000, 0),
        ))
        {
            val file = File(context.filesDir, name)
            if (!file.exists()) continue
            append("===== ").append(name).append(" =====\n")
            append(readShared(file, most, head)).append("\n\n")
        }
        append(driverErrors(context.getExternalFilesDir(null)?.let { File(it, kDriverErrorsName) }))
        if (sessionTail.isNotBlank())
            append("===== this session =====\n").append(sessionTail.takeLast(40_000))
    }

    /**
     * The file a community PanVK driver (soulexit's) writes its failed GPU jobs to
     * when it cannot write to /sdcard/Download: in the app's external files
     * folder. Where a game lost the graphics chip it holds the driver's own
     * account of why.
     */
    internal const val kDriverErrorsName = "panvk_errors.txt"

    /** How much of that file the report carries: its last 32 KB. */
    internal const val kDriverErrorsMost = 32 * 1024

    /**
     * [file]'s section of the report: a heading and the last [kDriverErrorsMost]
     * bytes of it, from the start of a line, or "" where there is no such file
     * or nothing in it -- the report is then what it was without this.
     */
    internal fun driverErrors(file: File?): String {
        if (file == null || !file.isFile) return ""
        val size = file.length()
        var text = file.readTextTail(kDriverErrorsMost)
        if (size > kDriverErrorsMost) text = text.substringAfter('\n', "")
        if (text.isBlank()) return ""
        val heading = if (size > kDriverErrorsMost) "$kDriverErrorsName, the driver's own error file: the last ${kDriverErrorsMost / 1024} KB of ${size / 1024} KB"
        else "$kDriverErrorsName, the driver's own error file"
        return "===== $heading =====\n" + text.trimEnd('\n') + "\n\n"
    }

    /**
     * A file's share of the report: all of it when it fits in [most] characters,
     * else its head and its end ([fit]). Only the last [kReadMost] bytes of a
     * file past that are read, so a log that grew without bound is not read
     * whole into memory.
     */
    private fun readShared(file: File, most: Int, head: Int): String =
        if (file.length() <= most) file.readTextTail(most)
        else fit(file.readTextTail(kReadMost), most, head)

    /**
     * [text] in at most [most] characters. A text that fits is returned as it
     * is. One that does not keeps what a long run would otherwise lose and what
     * a report needs to be read from the start: the first [head] characters of
     * its newest run (the swapchain, the device, the driver, the verdict on the
     * disc), a line saying how many lines were cut, and the end of it, which
     * says where the run got to. The newest run is the one a report is about:
     * the log holds the runs before it too, and they only fill what the newest
     * leaves.
     *
     * Before anything is cut the runs of STUTTER and DISPLAY lines are folded
     * to one line each with a count ([squeeze]), so the end holds more of what
     * differs. Cuts are made between lines.
     */
    internal fun fit(text: String, most: Int, head: Int): String
    {
        if (text.length <= most) return text
        val runAt = text.lastIndexOf(kRunMarker).coerceAtLeast(0)
        val earlier = text.substring(0, runAt)
        val entries = squeeze(text.substring(runAt).lines().dropLastWhile { it.isEmpty() })
        val size = entries.sumOf { it.text.length + 1 }

        // The newest run fits once it is folded: the runs before it take what is left.
        if (size <= most)
        {
            val room = most - size
            val before = when
            {
                earlier.length <= room -> earlier
                room <= 0 -> ""
                else -> earlier.takeLast(room).substringAfter('\n', "")
            }
            return buildString {
                append(before)
                entries.forEach { append(it.text).append('\n') }
            }
        }

        var headCount = 0
        var headSize = 0
        while (headCount < entries.size && headSize + entries[headCount].text.length + 1 <= head)
            headSize += entries[headCount++].text.length + 1

        // Room for the cut marker is kept: it names a number of up to six digits.
        val room = most - headSize - kCutMarkerRoom
        var tailFrom = entries.size
        var tailSize = 0
        while (tailFrom > headCount && tailSize + entries[tailFrom - 1].text.length + 1 <= room)
            tailSize += entries[--tailFrom].text.length + 1

        val cut = (headCount until tailFrom).sumOf { entries[it].lines }
        return buildString {
            for (i in 0 until headCount) append(entries[i].text).append('\n')
            if (cut > 0) append("... ").append(cut).append(if (cut == 1) " line" else " lines").append(" cut ...\n")
            for (i in tailFrom until entries.size) append(entries[i].text).append('\n')
        }
    }

    /** A line of the report: its text, and how many lines of the log it stands for. */
    internal class Entry(val text: String, val lines: Int)

    /**
     * [lines] with each run of STUTTER and DISPLAY lines (runtime/stutters.cpp)
     * made one line per kind: the first of its kind in the run, and how many
     * there were, with when the last was. A run of them is a stretch of play
     * that was not smooth, one fact told a hundred times over; the lines around
     * it say what the run was doing. "STUTTER MARK" lines, which a player
     * wrote down on purpose, are never folded.
     */
    internal fun squeeze(lines: List<String>): List<Entry>
    {
        val out = ArrayList<Entry>()
        var i = 0
        while (i < lines.size)
        {
            if (noiseOf(lines[i]) == null)
            {
                out.add(Entry(lines[i], 1))
                i++
                continue
            }
            // The run: every line from here that is one of the two kinds, in the order each kind first came.
            val firsts = LinkedHashMap<String, String>()
            val lasts = HashMap<String, String>()
            val counts = HashMap<String, Int>()
            while (i < lines.size)
            {
                val kind = noiseOf(lines[i]) ?: break
                if (!firsts.containsKey(kind)) firsts[kind] = lines[i]
                lasts[kind] = lines[i]
                counts[kind] = (counts[kind] ?: 0) + 1
                i++
            }
            for ((kind, first) in firsts)
            {
                val count = counts.getValue(kind)
                if (count == 1)
                {
                    out.add(Entry(first, 1))
                    continue
                }
                val last = AT_SECONDS.find(lasts.getValue(kind))?.groupValues?.get(1)
                out.add(Entry(trimmed(first) + "  (×" + count + (if (last != null) ", the last at $last s" else "") + ")", count))
            }
        }
        return out
    }

    /** "STUTTER" or "DISPLAY" for a line of one of those kinds, else null. */
    private fun noiseOf(line: String): String? = NOISE.find(line)?.groupValues?.get(1)

    /** The other process's crash, which is the one that matters, or this one's. */
    private fun crashOf(context: Context): String
    {
        for (name in listOf("last-crash-game.txt", "last-crash-launcher.txt"))
        {
            val file = File(context.filesDir, name)
            if (file.exists() && file.length() > 0) return file.readTextTail(8_000)
        }
        return Trail.lastCrash(context)
    }

    /**
     * Runs of one line, as (the last of them, how many). The end of a log is
     * often the same line sixty times -- sixty objects waited on, sixty textures
     * restaged -- and the line that says where the run got to is the one after
     * them, which this is what leaves room for.
     */
    private fun collapse(lines: List<String>): List<Pair<String, Int>>
    {
        val out = ArrayList<Pair<String, Int>>()
        for (line in lines)
        {
            val last = out.lastOrNull()
            if (last != null && shapeOf(last.first) == shapeOf(line))
                out[out.size - 1] = last.first to last.second + 1
            else
                out.add(trimmed(line) to 1)
        }
        return out
    }

    /**
     * The level a line carries, or null for anything that is not one of the
     * runtime's lines: a stack trace, a blank line, the separator between runs.
     *
     * The marker is "[x] " at the front, except that the log's seconds
     * (MW2_LOG_TIME, on by default on Android) put nine columns of them in
     * front of it -- so the search is bounded rather than a prefix test, and
     * the bracket is closed at once, which is what keeps a genuine line apart
     * from a bracketed address inside a trace.
     */
    internal fun levelOf(line: String): Char?
    {
        val at = line.indexOf('[')
        if (at < 0 || at > 16) return null
        if (at + 2 >= line.length || line[at + 2] != ']') return null
        val level = line[at + 1]
        return if (level == 'i' || level == 'w' || level == 'E' || level == 'k') level else null
    }

    /** The line without its address numbers and without the seconds MW2_LOG_TIME put in front: what two lines of one kind share. */
    internal fun shapeOf(line: String): String = ADDRESS.replace(STAMP.replaceFirst(line, ""), "0x…")

    private fun trimmed(line: String): String =
        if (line.length <= kLineLength) line else line.take(kLineLength - 3) + "..."
}
