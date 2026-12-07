package com.mw2.recomp

import java.io.File
import kotlin.math.roundToInt

/**
 * The frame-rate caps a screen is offered and the rates a run that follows
 * the device may be held to (Prefs.fpsLimits, Prefs.fpsSteps), without the
 * Android objects they are read from, so that they can be checked
 * (FrameRatesTest).
 *
 * A small graphics chip (MW2_SMALL_GPU: a Mali of one or two shader cores)
 * is offered 20 and 25 as well, as a choice and not a default. On a K56
 * (Mali-G57, one core, 60 Hz) The Bog under 30 ran at 28 frames a second
 * with 165 late in 95 s, under 20 (D3D's interval of three, each frame on
 * screen for three blanks) at 20.2 with 19 late, under 25 (the title's
 * limiter) at 25.6 with 34; Modern Warfare 3 and 2 ran at 25.1 and 22.1
 * under 25 against 23.6 and 20.3 under 30, but under 20 at 15.9 and 14.1,
 * a frame missing its third blank for a fourth. So Auto does not go under
 * 30 on such a chip: held to 20 by it, all three titles ran at 14 to 20.
 */
object FrameRates {

    /** The caps offered on every screen that has a mode that fast. */
    val LIMITS = listOf(30, 60, 90, 120)

    /** The caps a small chip is offered as well. */
    val SMALL_LIMITS = listOf(20, 25)

    /** The slowest cap there is: what a saved one is held to. */
    val LEAST = SMALL_LIMITS.first()

    /**
     * The fastest cap the screen can show: the highest of [LIMITS] at or
     * under its fastest mode, 3% under counted as the runtime's pacing
     * matches a mode (118.4 Hz is 120).
     */
    fun fastest(modes: List<Float>): Int {
        val top = modes.maxOrNull() ?: 60f
        return LIMITS.filter { it <= top * 1.03f }.maxOrNull() ?: 60
    }

    /**
     * The caps offered, slowest first: [LIMITS] up to the screen's
     * [fastest], on a small chip [SMALL_LIMITS], and the one saved (`saved`,
     * 0 for none) whatever it is.
     */
    fun limits(modes: List<Float>, small: Boolean, saved: Int): List<Int> {
        val top = fastest(modes)
        val slow = if (small) SMALL_LIMITS else emptyList()
        return (slow + LIMITS.filter { it <= top } + listOf(saved).filter { it > 0 }).distinct().sorted()
    }

    /**
     * The rates a run that follows the device may be held to, fastest first
     * (MW2_FPS_STEPS): the cap it starts at, and under it every rate the
     * screen has a mode for and the half of each, down to 30. Each is one
     * the screen shows evenly.
     *
     * [adreno6xxGen1]: an Adreno 6xx of the 615-619 class -- the Snapdragon
     * 670/710/712/720G/730/732G chips of 2018-21, whose graphics chip has about
     * a quarter of a Snapdragon 865's. Their run starts at 60 and may go to 30
     * (`MW2_FPS_STEPS=60,30`), not at the screen's fastest: the ~10 seconds
     * before the governor gives a rate up would be spent at one the chip cannot
     * keep (docs/drafts/older-hardware.md, "What frame rate to promise": 60 to
     * 80 ms a frame in the heaviest views at 120, scaled from the 865's, "rough
     * figures, not measurements"). Light levels and menus still reach 60.
     */
    fun steps(modes: List<Float>, adreno6xxGen1: Boolean = false): List<Int> {
        val top = if (adreno6xxGen1) minOf(fastest(modes), 60) else fastest(modes)
        val rates = modes.map { it.roundToInt() }
        return (rates + rates.map { it / 2 } + top).filter { it in LIMITS.first()..top }.distinct().sortedDescending()
    }

    /**
     * The rate a run that follows the device starts at: the first of [steps],
     * which is also what MW2_FPS_LIMIT must say (runtime/adaptive.cpp starts
     * the governor at the first of MW2_FPS_STEPS but leaves the limiter at
     * MW2_FPS_LIMIT until the governor changes it). The screen's [fastest]
     * on every chip but an Adreno 6xx gen1, whose is 60.
     */
    fun start(modes: List<Float>, adreno6xxGen1: Boolean = false): Int = steps(modes, adreno6xxGen1).first()

    /**
     * The rate of the mode the display is asked for to show `target` frames a
     * second (DisplayRate.request, and the native surface's vote, which names
     * the same rate: runtime/frame_rate.h ModeRate): the slowest mode that
     * shows them evenly (a 120 Hz mode shows 60 as well as a 60 Hz one),
     * else the slowest that is fast enough; null where none is.
     */
    fun modeRate(modes: List<Float>, target: Float): Float? {
        val fast = modes.filter { it >= target * 0.97f }
        return fast.filter { kotlin.math.abs(it / target - Math.round(it / target)) < 0.03f }.minOrNull() ?: fast.minOrNull()
    }

    /**
     * The shader cores of the Mali a kernel driver's gpuinfo names ("Mali-G57
     * 1 cores r0p1 0x9091"), or 0 where it names no Mali or no count: the
     * rule of runtime/android/perf.cpp's MaliCores.
     */
    fun maliCores(gpuinfo: String?): Int {
        val line = gpuinfo?.lineSequence()?.firstOrNull() ?: return 0
        if (!line.startsWith("Mali")) return 0
        return Regex("""(\d+) cores""").find(line)?.groupValues?.get(1)?.toIntOrNull() ?: 0
    }

    /** A Mali of one or two shader cores by the kernel's count: what MW2_SMALL_GPU is unset (runtime/render_size.cpp). */
    val smallChip: Boolean by lazy {
        val text = runCatching { File("/sys/class/misc/mali0/device/gpuinfo").readText() }.getOrNull()
        maliCores(text) in 1..2
    }

    /**
     * The chip number the kernel's kgsl driver names in
     * `/sys/class/kgsl/kgsl-3d0/gpu_model` ("Adreno650v3", "Adreno 618",
     * "Adreno619L"), 0 where it names none: the word, then the first run of
     * digits, whichever way the device spaces the two; the rule of
     * runtime/adreno_class.h (adreno::Number), which tests/adreno_class_test.cpp
     * and FrameRatesTest check over the same names.
     */
    fun adreno6xxNumber(gpuModel: String?): Int {
        val line = gpuModel?.lineSequence()?.firstOrNull() ?: return 0
        if (!line.startsWith("Adreno", ignoreCase = true)) return 0
        return line.substring("Adreno".length).trimStart(' ').takeWhile { it in '0'..'9' }.toIntOrNull() ?: 0
    }

    /**
     * An Adreno 6xx of the 615-619 class, by the model the kernel's kgsl
     * names: Mesa's "a6xx gen1" (Adreno 615/616/618/619). The 610 and 612 of
     * the "gen1 low" group below it, and the 620, 630, 640, 642L, 643, 644 and
     * 650 above it, are not in it. A phone in this class keeps only about a
     * quarter of a Snapdragon 865's graphics chip, and its adaptive run starts
     * at 60 rather than the screen's fastest ([steps]).
     */
    fun adreno6xxGen1(gpuModel: String?): Boolean = adreno6xxNumber(gpuModel) in 615..619

    /**
     * Whether a run asks the runtime for the scheduler's utilization clamp
     * (MW2_UCLAMP): the player's switch, and only on an Adreno 6xx gen1. The
     * switch is shown on that class alone, so a setting that outlived the
     * phone it was made on (a restored backup) is on where nothing shows it
     * and nothing can turn it off: it is not given to the run there.
     */
    fun uclampWanted(switchOn: Boolean, adreno6xxGen1: Boolean): Boolean = switchOn && adreno6xxGen1

    /** [adreno6xxGen1] asked of the kernel's own node, as the run reads it. */
    val adreno6xxGen1Chip: Boolean by lazy {
        val text = runCatching { File("/sys/class/kgsl/kgsl-3d0/gpu_model").readText() }.getOrNull()
        adreno6xxGen1(text)
    }
}
