// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView

/** What a save slot shows: its picture, and when it was saved, or that it's empty. */
class Slot(val picture: Picture?, val text: String)

/**
 * The screen that the game isn't on, where there are two: the consoles and their games; about the game that's on, its
 * save slots, and the things there are to do; or the touch controls. Nothing here is only here: it's all in the menu too.
 */
@SuppressLint("ViewConstructor", "ClickableViewAccessibility")
class SidePanel(context: Context, private val does: Does, controls: View) : LinearLayout(context) {
    interface Does {
        fun slot(n: Int)
        fun save()
        fun load()
        fun rewind(on: Boolean)
        fun fast()
        fun menu()
        fun open()
        fun swap()
        fun tab(n: Int)
    }

    private val dp = resources.displayMetrics.density
    private fun px(v: Int) = (v * dp).toInt()
    private fun label(size: Float, colour: Long) = TextView(context).apply { textSize = size; setTextColor(colour.toInt()) }
    private fun box(colour: Long, line: Boolean = false) = GradientDrawable().apply { cornerRadius = 10 * dp; setColor(colour.toInt()); if (line) setStroke(px(3), AMBER.toInt()) }
    // Nothing takes the focus: the gamepad stays with the game.
    private fun button(text: String, act: () -> Unit) = label(16f, 0xFFFFFFFF).apply {
        this.text = text
        gravity = Gravity.CENTER
        minimumHeight = px(52)
        background = box(PLAIN)
        isFocusable = false
        setOnClickListener { act() }
    }
    private fun row(vararg views: View) = LinearLayout(context).apply {
        isBaselineAligned = false
        for (v in views) addView(v, LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f).apply { setMargins(px(4), px(4), px(4), px(4)) })
    }

    private val tabs = listOf(button("Consoles") { does.tab(CONSOLES) }, button("Game") { does.tab(GAME) }, button("Touch controls") { does.tab(TOUCH) }).onEach { it.minimumHeight = px(42) }
    private val title = label(22f, AMBER)
    private val about = label(14f, SOFT)
    private val speed = label(12f, SOFT)
    private val pictures = List(SLOTS) { ImageView(context).apply { scaleType = ImageView.ScaleType.FIT_CENTER; setBackgroundColor(Color.BLACK) } }
    private val times = List(SLOTS) { label(12f, SOFT).apply { gravity = Gravity.CENTER; maxLines = 2; minLines = 2 } }
    private val cells = List(SLOTS) { i ->
        LinearLayout(context).apply {
            orientation = VERTICAL
            setPadding(px(6), px(6), px(6), px(4))
            isFocusable = false
            addView(pictures[i], LayoutParams(LayoutParams.MATCH_PARENT, px(76)))
            addView(times[i], LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT))
            setOnClickListener { does.slot(i + 1) }
        }
    }
    private val save = button("Save") { does.save() }
    private val load = button("Load") { does.load() }
    private val rewind = button("Rewind") {}.apply {
        setOnTouchListener { v, e ->
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN -> { v.background = box(BRIGHT); does.rewind(true) }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> { v.background = box(PLAIN); does.rewind(false) }
            }
            true
        }
    }
    private val fast = button("Fast forward") { does.fast() }
    private val game = ScrollView(context)
    private val touch = FrameLayout(context)
    private val shelf = FrameLayout(context)

    init {
        orientation = VERTICAL
        setBackgroundColor(0xFF101828.toInt())
        addView(row(*tabs.toTypedArray()).apply { setPadding(px(6), 0, px(6), 0) })
        val all = LinearLayout(context).apply { orientation = VERTICAL; setPadding(px(10), 0, px(10), px(8)) }
        fun put(v: View, side: Int = 6, top: Int = 0) = all.addView(v, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply { setMargins(px(side), px(top), px(side), 0) })
        put(title, 8, 8)
        put(about, 8)
        put(speed, 8, 2)
        put(row(*cells.toTypedArray()), 0, 8)
        put(row(save, load, rewind, fast), 0)
        put(row(button("Menu") { does.menu() }, button("Open game") { does.open() }, button("Swap") { does.swap() }), 0)
        put(label(13f, SOFT).apply { text = "Hold Select and press:  R1 save   L1 load   \u25C0 \u25B6 slot   R2 fast   L2 rewind   Start menu   \u25B2 consoles   \u25BC swap screens" }, 8, 10)
        game.addView(all)
        game.isFocusable = false
        val content = FrameLayout(context)
        content.addView(game, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
        content.addView(touch, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
        content.addView(shelf, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
        addView(content, LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f))
        hold(controls)
        show(GAME)
    }

    /** Takes the shelf, which is over the game when there's one screen. */
    fun holdShelf(v: View) {
        (v.parent as? android.view.ViewGroup)?.removeView(v)
        shelf.addView(v, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
    }

    /** Takes the touch controls, which are over the game when there's one screen. */
    fun hold(controls: View) {
        (controls.parent as? android.view.ViewGroup)?.removeView(controls)
        touch.addView(controls, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))
    }

    fun show(tab: Int) {
        for ((i, v) in listOf(shelf, game, touch).withIndex()) v.visibility = if (i == tab) VISIBLE else GONE
        tabs.forEachIndexed { i, t -> t.background = box(if (i == tab) BRIGHT else PLAIN) }
    }

    /** Slots: none if there's nothing to save. */
    fun tell(name: String, what: String, howFast: String, slots: List<Slot>, chosen: Int, canRewind: Boolean, isFast: Boolean) {
        title.text = name
        about.text = what
        speed.text = howFast
        val any = slots.isNotEmpty()
        for (i in 0 until SLOTS) {
            val s = slots.getOrNull(i)
            pictures[i].setImageBitmap(s?.picture?.bitmap)
            times[i].text = "${i + 1}\n" + (s?.text ?: "")
            cells[i].background = box(PLAIN, i + 1 == chosen)
            cells[i].alpha = if (any) 1f else 0.4f
        }
        for (b in listOf(save, load)) b.alpha = if (any) 1f else 0.4f
        rewind.alpha = if (canRewind) 1f else 0.4f
        fast.background = box(if (isFast) BRIGHT else PLAIN)
    }

    companion object {
        const val CONSOLES = 0
        const val GAME = 1
        const val TOUCH = 2
        private const val AMBER = 0xFFFFB43AL
        private const val SOFT = 0xFFAEB9D0L
        private const val PLAIN = 0xFF1E2A44L
        private const val BRIGHT = 0xFF2F4A86L
    }
}
