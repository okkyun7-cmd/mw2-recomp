package com.mw2.recomp

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

/**
 * What the Resolution scale does on a Mali and what it says there
 * (ResolutionScale.kt): its value sizes the 3D scene through the runtime's
 * own switches; everywhere else, and at 100% on a Mali, the scene setting is
 * what it was.
 */
class ResolutionScaleTest {
    private val scenes = listOf(
        GraphicsPresets.SCENE_FOLLOWS, GraphicsPresets.SCENE_WHOLE, GraphicsPresets.SCENE_SMALLER,
    )

    /** What the app gave the runtime for the scene before the Mali's rule. */
    private fun before(scene: Int): List<Pair<String, String>> = when (scene) {
        GraphicsPresets.SCENE_WHOLE -> listOf("MW2_SCENE_DYNAMIC" to "0", "MW2_SCENE" to "console")
        GraphicsPresets.SCENE_SMALLER -> listOf("MW2_SCENE_SHARE" to "70")
        else -> emptyList()
    }

    @Test
    fun aMaliIsRecognisedByTheNameTheGlDriverGives() {
        // Mali (the K56's), a Mali with a G6xx number, and Arm's Immortalis: all vendor 0x13B5 to the runtime.
        assertTrue(ResolutionScale.isMali("Mali-G57 (ARM), OpenGL ES 3.2 v1.r41p0-01eac0; Vulkan 1.1.0 declared"))
        assertTrue(ResolutionScale.isMali("Mali-G610 (ARM), OpenGL ES 3.2 v1.r32p1"))
        assertTrue(ResolutionScale.isMali("Immortalis-G715 (ARM), OpenGL ES 3.2"))
        assertFalse(ResolutionScale.isMali("Adreno (TM) 650 (Qualcomm), OpenGL ES 3.2 V@0676.42"))
        assertFalse(ResolutionScale.isMali("Xclipse 940 (Samsung Electronics), OpenGL ES 3.2"))
        assertFalse(ResolutionScale.isMali("PowerVR Rogue GE8320"))
        assertFalse("a phone that would not say", ResolutionScale.isMali("OpenGL ES would not say; no Vulkan declared"))
        assertFalse(ResolutionScale.isMali(""))
    }

    @Test
    fun offAMaliTheSliderNeverTouchesTheScene() {
        for (scene in scenes) for (percent in ResolutionScale.LOWEST..ResolutionScale.WHOLE) {
            assertEquals("scene $scene at $percent%", before(scene), ResolutionScale.sceneOptions(scene, percent, mali = false))
        }
    }

    @Test
    fun aMaliAt100PercentIsWhatItRanBefore() {
        for (scene in scenes) {
            assertEquals(before(scene), ResolutionScale.sceneOptions(scene, 100, mali = true))
        }
        // Dynamic from the whole scene down to the runtime's floor: no switch at all.
        assertTrue(ResolutionScale.sceneOptions(GraphicsPresets.SCENE_FOLLOWS, 100, mali = true).isEmpty())
    }

    @Test
    fun aMaliBelow100StartsTheFollowingSceneAtTheValue() {
        for (percent in ResolutionScale.LOWEST until ResolutionScale.WHOLE) {
            assertEquals(
                "at $percent%", listOf("MW2_SCENE_CEILING" to percent.toString()),
                ResolutionScale.sceneOptions(GraphicsPresets.SCENE_FOLLOWS, percent, mali = true),
            )
        }
    }

    @Test
    fun theBoundsAre35AndWhole() {
        assertEquals(35, ResolutionScale.LOWEST)
        assertEquals(100, ResolutionScale.WHOLE)
        assertEquals(
            "below the slider's end is its end",
            listOf("MW2_SCENE_CEILING" to "35"), ResolutionScale.sceneOptions(GraphicsPresets.SCENE_FOLLOWS, 10, true),
        )
        assertEquals(
            listOf("MW2_SCENE_CEILING" to "35"), ResolutionScale.sceneOptions(GraphicsPresets.SCENE_FOLLOWS, 35, true),
        )
        assertEquals(
            "above 100 is the whole scene as before",
            emptyList<Pair<String, String>>(), ResolutionScale.sceneOptions(GraphicsPresets.SCENE_FOLLOWS, 130, true),
        )
        assertEquals(
            listOf("MW2_SCENE_CEILING" to "99"), ResolutionScale.sceneOptions(GraphicsPresets.SCENE_FOLLOWS, 99, true),
        )
    }

    @Test
    fun aWholeSceneIsHeldAtTheValueAndNeverFollowsTheLoad() {
        val options = ResolutionScale.sceneOptions(GraphicsPresets.SCENE_WHOLE, 58, mali = true)
        assertEquals(listOf("MW2_SCENE" to "console", "MW2_SCENE_SHARE" to "58"), options)
        assertFalse("nothing to step it", options.any { it.first == "MW2_SCENE_CEILING" })
    }

    @Test
    fun alwaysSmallerIsThe70PercentOrTheValueIfThatIsSmaller() {
        fun share(percent: Int) = ResolutionScale.sceneOptions(GraphicsPresets.SCENE_SMALLER, percent, mali = true)
        assertEquals(listOf("MW2_SCENE_SHARE" to "70"), share(99))
        assertEquals(listOf("MW2_SCENE_SHARE" to "70"), share(70))
        assertEquals(listOf("MW2_SCENE_SHARE" to "58"), share(58))
        assertEquals(listOf("MW2_SCENE_SHARE" to "35"), share(35))
    }

    @Test
    fun aFreshInstallOnAMaliRunsAsAMaliDidBefore() {
        // Nothing stored, no mark: the 70% the screen shows is the app's, not the player's.
        assertFalse(ResolutionScale.setByPlayer(null, null))
        assertEquals(100, ResolutionScale.effective(null, null))
        for (preset in listOf(GraphicsPresets.AUTOMATIC, GraphicsPresets.BALANCED)) {
            val values = GraphicsPresets.values(preset)!!
            assertEquals(
                "preset $preset untouched: no switch, the scene whole down to its floor",
                emptyList<Pair<String, String>>(),
                ResolutionScale.sceneOptions(values.scene, ResolutionScale.effective(null, null), mali = true),
            )
        }
    }

    @Test
    fun anUpdateWithNoStoredValueRunsAsBefore() {
        // An older app that never wrote the resolution (the getter's 0.7 default) and never wrote a mark.
        assertEquals(100, ResolutionScale.effective(null, null))
        assertEquals(
            listOf("MW2_SCENE_SHARE" to "70"),
            ResolutionScale.sceneOptions(GraphicsPresets.SCENE_SMALLER, ResolutionScale.effective(null, null), true),
        )
    }

    @Test
    fun anUpdateWithTheOldDefaultStoredRunsAsBefore() {
        // A preset (or a player who chose 70%) wrote 0.70 under an older app: the two cannot be told apart, and count
        // as the app's, so a Mali does as it did before.
        assertFalse(ResolutionScale.setByPlayer(ResolutionScale.DEFAULT, null))
        assertEquals(100, ResolutionScale.effective(ResolutionScale.DEFAULT, null))
        // A stored value that is not the default can only have come from the slider (or Best looking's 100): the
        // player's, and it caps the scene.
        assertTrue(ResolutionScale.setByPlayer(35, null))
        assertEquals(35, ResolutionScale.effective(35, null))
        assertEquals(58, ResolutionScale.effective(58, null))
        assertEquals(100, ResolutionScale.effective(100, null))
    }

    @Test
    fun aValueThePlayerSetCapsTheScene() {
        // From now on the slider writes a mark: 70% chosen on purpose is 70%.
        assertTrue(ResolutionScale.setByPlayer(70, true))
        assertEquals(70, ResolutionScale.effective(70, true))
        assertEquals(
            listOf("MW2_SCENE_CEILING" to "70"),
            ResolutionScale.sceneOptions(GraphicsPresets.SCENE_FOLLOWS, ResolutionScale.effective(70, true), mali = true),
        )
        assertEquals(42, ResolutionScale.effective(42, true))
        assertEquals("below the slider's end", 35, ResolutionScale.effective(10, true))
        assertEquals(100, ResolutionScale.effective(100, true))
    }

    @Test
    fun aPresetAndResetAreNotThePlayersValue() {
        // A preset or Reset to automatic writes its own resolution with the mark false.
        for (preset in listOf(
            GraphicsPresets.AUTOMATIC, GraphicsPresets.BATTERY, GraphicsPresets.BALANCED, GraphicsPresets.BEST,
            GraphicsPresets.LOWEST,
        )) {
            val values = GraphicsPresets.values(preset)!!
            assertEquals(
                "preset $preset as before",
                ResolutionScale.sceneOptions(values.scene, 100, mali = true),
                ResolutionScale.sceneOptions(values.scene, ResolutionScale.effective(values.resolution, false), true),
            )
            assertEquals(100, ResolutionScale.effective(values.resolution, false))
        }
        // Best looking and Battery saver's options are what they were before this change, whole and 70%.
        val best = GraphicsPresets.values(GraphicsPresets.BEST)!!
        assertEquals(before(best.scene), ResolutionScale.sceneOptions(best.scene, ResolutionScale.effective(100, false), true))
        val battery = GraphicsPresets.values(GraphicsPresets.BATTERY)!!
        assertEquals(
            before(battery.scene), ResolutionScale.sceneOptions(battery.scene, ResolutionScale.effective(70, false), true),
        )
        assertEquals("the default is the constant the presets use", GraphicsPresets.values(GraphicsPresets.AUTOMATIC)!!.resolution, ResolutionScale.DEFAULT)
    }

    @Test
    fun aMaliSaysThatTheRowSizesTheScene() {
        assertNotEquals(ResolutionScale.label(false), ResolutionScale.label(true))
        assertNotEquals(ResolutionScale.hint(false), ResolutionScale.hint(true))
        assertNotEquals(ResolutionScale.advancedIntro(false), ResolutionScale.advancedIntro(true))
        assertNotEquals(ResolutionScale.menuLabel(false), ResolutionScale.menuLabel(true))
        assertEquals(R.string.resolution, ResolutionScale.label(false))
        assertEquals(R.string.resolution_hint, ResolutionScale.hint(false))
        assertEquals(R.string.advanced_intro, ResolutionScale.advancedIntro(false))
        assertEquals(R.string.menu_resolution, ResolutionScale.menuLabel(false))
        assertEquals(R.string.resolution_mali, ResolutionScale.label(true))
        assertEquals(R.string.resolution_hint_mali, ResolutionScale.hint(true))
        assertEquals(R.string.advanced_intro_mali, ResolutionScale.advancedIntro(true))
        assertEquals(R.string.menu_resolution_mali, ResolutionScale.menuLabel(true))
        assertTrue("the scene is sized where the game starts", ResolutionScale.afterRestart(true))
        assertFalse("the surface is resized at once elsewhere", ResolutionScale.afterRestart(false))
    }

    @Test
    fun theLogLineIsForAMaliAndNamesTheSwitch() {
        assertNull(ResolutionScale.logLine(GraphicsPresets.SCENE_FOLLOWS, 50, 50, mali = false))
        assertEquals(
            "resolution 50% sizes the 3D scene on this chip (a Mali): MW2_SCENE_CEILING=50",
            ResolutionScale.logLine(GraphicsPresets.SCENE_FOLLOWS, 50, 50, mali = true),
        )
        assertEquals(
            "resolution 100% sizes the 3D scene on this chip (a Mali): whole, as before",
            ResolutionScale.logLine(GraphicsPresets.SCENE_FOLLOWS, 100, 100, mali = true),
        )
        assertEquals(
            "the untouched default says it is not the player's",
            "resolution 70% (not set by the player: counts as 100%) sizes the 3D scene on this chip (a Mali): whole, as before",
            ResolutionScale.logLine(GraphicsPresets.SCENE_FOLLOWS, 70, 100, mali = true),
        )
    }

    @Test
    fun everyLanguageHasTheFourMaliTexts() {
        val names = listOf("resolution_mali", "resolution_hint_mali", "advanced_intro_mali", "menu_resolution_mali")
        val folders = File("src/main/res").listFiles { file -> file.isDirectory && file.name.startsWith("values") }.orEmpty()
        assertTrue("the languages were found", folders.size >= 14)
        for (folder in folders) {
            val text = File(folder, "strings.xml").readText()
            for (name in names) assertTrue("${folder.name} has $name", text.contains("<string name=\"$name\">"))
        }
    }
}
