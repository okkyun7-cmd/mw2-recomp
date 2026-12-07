package com.mw2.recomp

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.view.View
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/**
 * The on-screen pad's opacity setting (case C0363: at a low opacity the letters of A, B, X, Y and
 * the D-pad's arrows were gone while LB, RB, the triggers, the stick clicks and Start and Back kept
 * theirs). Opacity is for a control's body; its legend (letter, arrow, caption) keeps its strength.
 */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [34])
class TouchLegendTest {
    /** Every string the overlay draws, with the alpha of the paint it was drawn with. */
    private class Legends(bitmap: Bitmap) : Canvas(bitmap) {
        val drawn = ArrayList<Pair<String, Int>>()

        override fun drawText(text: String, x: Float, y: Float, paint: Paint) {
            drawn.add(text to Color.alpha(paint.color))
            super.drawText(text, x, y, paint)
        }
    }

    /** What the default layout's legends are drawn at when every control is set to [opacity], in drawing order. */
    private fun legendsAt(opacity: Float, configure: (TouchOverlayView) -> Unit = {}): List<Pair<String, Int>> {
        val context = RuntimeEnvironment.getApplication()
        val view = TouchOverlayView(context)
        val layout = ControlLayout.defaults()
        for (element in layout.elements) {
            element.alpha = opacity
            // The right stick and Talk are off to begin with; the legends are all there is to compare.
            element.visible = true
        }
        view.layout = layout
        configure(view)
        view.measure(
            View.MeasureSpec.makeMeasureSpec(1920, View.MeasureSpec.EXACTLY),
            View.MeasureSpec.makeMeasureSpec(1080, View.MeasureSpec.EXACTLY),
        )
        view.layout(0, 0, 1920, 1080)
        val canvas = Legends(Bitmap.createBitmap(1920, 1080, Bitmap.Config.ARGB_8888))
        view.draw(canvas)
        return canvas.drawn
    }

    @Test
    fun theFaceButtonsAndTheArrowsAreDrawn() {
        val strings = legendsAt(1f).map { it.first }
        for (legend in listOf("A", "B", "X", "Y", "▲", "▼", "◀", "▶", "RB", "LB", "RT", "LT")) {
            assertTrue("$legend is drawn", legend in strings)
        }
    }

    @Test
    fun noLegendFollowsTheOpacity() {
        val full = legendsAt(1f)
        // The stick's own LS and RS sit on its knob and go with it; they are not a button's legend.
        fun legends(list: List<Pair<String, Int>>) = list.filter { it.first != "LS" && it.first != "RS" }
        for (opacity in listOf(0.45f, 0.5f, 0.05f)) {
            assertEquals("legends at $opacity", legends(full), legends(legendsAt(opacity)))
        }
    }

    @Test
    fun theFaceLettersAndArrowsAreReadableAtTheLowestOpacity() {
        val lowest = legendsAt(0.05f)
        for (legend in listOf("A", "B", "X", "Y")) {
            // The letter is drawn twice, its shadow (black) first, and the letter itself.
            val alphas = lowest.filter { it.first == legend }.map { it.second }
            assertTrue("$legend at 5%: $alphas", alphas.max() >= 200)
        }
        for (legend in listOf("▲", "▼", "◀", "▶")) {
            val alphas = lowest.filter { it.first == legend }.map { it.second }
            assertTrue("$legend at 5%: $alphas", alphas.max() >= 150)
        }
    }

    @Test
    fun aHiddenControlShownInTheEditorIsDimmedAndNothingElse() {
        assertEquals(255, TouchOverlayView.legendAlpha(255, false))
        assertEquals(180, TouchOverlayView.legendAlpha(180, false))
        assertEquals(114, TouchOverlayView.legendAlpha(255, true))
        assertEquals(0, TouchOverlayView.legendAlpha(0, true))
    }
}
