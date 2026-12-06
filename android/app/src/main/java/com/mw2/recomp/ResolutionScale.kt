package com.mw2.recomp

import androidx.annotation.StringRes

/**
 * What the Resolution scale setting does, and says it does, on the phone's
 * chip. Everywhere but a Mali it is the share of the screen's pixels the
 * picture is made at (Prefs.surfaceScale, GameActivity.surfaceSize). A Mali
 * makes its swapchain the title's own frame whatever the window's size
 * (runtime/gpu/vulkan/presenter.cpp, MW2_WINDOW_FRAME), so there the setting
 * did nothing at all; it sizes the 3D scene instead, which the HUD and the
 * menus are no part of, through the scene's own switches
 * (runtime/gpu/vulkan/renderer_scene.cpp, docs/switches.md):
 *
 * - 100% is what a Mali ran before: the scene whole while the graphics chip
 *   has time, and drawn smaller while it is late, down to its floor (58% of
 *   its width, 42% on a Mali that is not under the small chip's frame).
 * - Under 100% it is the share of its width the scene starts at and is drawn
 *   at most at. Where the scene follows the load it steps down from there to
 *   the floor as before; set at or below the floor, it is held at what was
 *   asked, so 58% is the K56's old floor held, and 50, 42 and 35% (the
 *   slider's end) are the sizes below it. The runtime has ten steps (100, 92,
 *   84, 76, 70, 64, 58, 50, 42 and 35%) and takes the smallest at or above
 *   the value: 45% is the 50% step.
 * - "Always smaller" is its 70% or this value if that is smaller; "whole"
 *   (never drawn smaller by the load) is held at this value.
 * - A player who never moved the slider has no value on a Mali: a fresh
 *   install, and an update with nothing stored or with the old default
 *   stored, run as a Mali did before (100%); only a value the player set
 *   caps the scene ([effective], Prefs.sceneResolution).
 *
 * Nothing Android in the rules, so they are checked without a phone
 * (ResolutionScaleTest).
 */
object ResolutionScale {
    /** The slider's ends in percent. */
    const val LOWEST = 35
    const val WHOLE = 100

    /** What a fresh install and Automatic have (Prefs.resolutionScale): not a choice of the player's. */
    const val DEFAULT = 70

    /**
     * Whether the stored resolution is one the player set himself. [mark] is
     * what Prefs writes from its setter on (the slider, in Settings or in the
     * game's menu), true, and a preset or Reset writes false; null where an
     * older app stored the resolution and wrote no mark. Of those, nothing
     * stored and the old default ([DEFAULT]) cannot be told from a player who
     * chose 70%, and count as not set (the Mali ran as it did before); any
     * other stored value can only have come from the slider, and counts as set.
     */
    fun setByPlayer(stored: Int?, mark: Boolean?): Boolean = mark ?: (stored != null && stored != DEFAULT)

    /**
     * The resolution the scene is sized by on a Mali: what the player set,
     * and 100% for one who never moved the slider, so a fresh install and an
     * update get the scene as a Mali ran before (whole, down to its floor
     * under load) and only a value the player set caps it. [stored] is null
     * where nothing is stored.
     */
    fun effective(stored: Int?, mark: Boolean?): Int =
        if (setByPlayer(stored, mark)) (stored ?: DEFAULT).coerceIn(LOWEST, WHOLE) else WHOLE

    /** Whether [gpuText] (DeviceInfo.gpu) names an ARM chip, the runtime's vendor test for a Mali (0x13B5). */
    fun isMali(gpuText: String): Boolean = Gpu.parse(gpuText).vendor == Gpu.MALI

    /**
     * The runtime's switches for the 3D scene (GraphicsPresets.SCENE_*) at
     * [resolution] percent on a chip that [mali] is or is not, as name to
     * value pairs. Off a Mali, and at 100% on it, the scene setting alone.
     */
    fun sceneOptions(scene: Int, resolution: Int, mali: Boolean): List<Pair<String, String>> {
        val asked = resolution.coerceIn(LOWEST, WHOLE)
        if (!mali || asked >= WHOLE) {
            return when (scene) {
                GraphicsPresets.SCENE_WHOLE -> listOf("MW2_SCENE_DYNAMIC" to "0", "MW2_SCENE" to "console")
                GraphicsPresets.SCENE_SMALLER -> listOf("MW2_SCENE_SHARE" to GraphicsPresets.SMALLER_PERCENT.toString())
                else -> emptyList()
            }
        }
        return when (scene) {
            // Never drawn smaller by the load, the console's own scene, at the share asked.
            GraphicsPresets.SCENE_WHOLE -> listOf("MW2_SCENE" to "console", "MW2_SCENE_SHARE" to asked.toString())
            GraphicsPresets.SCENE_SMALLER ->
                listOf("MW2_SCENE_SHARE" to minOf(asked, GraphicsPresets.SMALLER_PERCENT).toString())
            // Follows the load: starts at the share and is drawn at most at it.
            else -> listOf("MW2_SCENE_CEILING" to asked.toString())
        }
    }

    /** Settings' slider label. */
    @StringRes
    fun label(mali: Boolean): Int = if (mali) R.string.resolution_mali else R.string.resolution

    /** The hint under Settings' slider. */
    @StringRes
    fun hint(mali: Boolean): Int = if (mali) R.string.resolution_hint_mali else R.string.resolution_hint

    /** The line over the Advanced page: which of its settings take effect at once. */
    @StringRes
    fun advancedIntro(mali: Boolean): Int = if (mali) R.string.advanced_intro_mali else R.string.advanced_intro

    /** The game menu's row. */
    @StringRes
    fun menuLabel(mali: Boolean): Int = if (mali) R.string.menu_resolution_mali else R.string.menu_resolution

    /**
     * Whether a change to the row waits for the next start: the scene is
     * sized where the game starts, not while it runs (the surface of
     * another chip's is resized at once).
     */
    fun afterRestart(mali: Boolean): Boolean = mali

    /** The line `graphics:` of the log, said where the scene is sized by it; null elsewhere. */
    fun logLine(scene: Int, shown: Int, effective: Int, mali: Boolean): String? {
        if (!mali) return null
        val options = sceneOptions(scene, effective, true)
        val said = if (shown == effective) "resolution $shown%"
        else "resolution $shown% (not set by the player: counts as $effective%)"
        return "$said sizes the 3D scene on this chip (a Mali): " +
            (options.joinToString(", ") { "${it.first}=${it.second}" }.ifEmpty { "whole, as before" })
    }
}
