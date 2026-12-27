// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.drawable.GradientDrawable
import android.text.TextUtils
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.FrameLayout
import android.widget.GridView
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView
import kotlin.math.abs
import kotlin.math.min

/** Something on the shelf to choose: a game, or something else the console can do. */
class Entry(val title: String, val detail: String, val game: Game? = null, val look: Look? = null, val action: () -> Unit)

private const val AMBER = 0xFFFFB43A.toInt()
private const val SOFT = 0xFFAEB9D0.toInt()
private const val DARK = 0xFF101828.toInt()
private const val PLAIN = 0xFF1E2A44.toInt()
private const val BRIGHT = 0xFF2F4A86.toInt()

/** A colour, some of the way to another. */
private fun mix(a: Int, b: Int, t: Float) = Color.rgb(
    (Color.red(a) + (Color.red(b) - Color.red(a)) * t).toInt(), (Color.green(a) + (Color.green(b) - Color.green(a)) * t).toInt(), (Color.blue(a) + (Color.blue(b) - Color.blue(a)) * t).toInt())

/**
 * The consoles along the top, as tabs, and the games of the one that's chosen beneath. It's all worked by touch, and by a
 * gamepad: L1 and R1 for the consoles, and up and down for the games.
 */
@SuppressLint("ViewConstructor", "ClickableViewAccessibility")
class Shelf(context: Context, private val art: Art, private val does: Does) : LinearLayout(context) {
    interface Does {
        fun turned(m: Machine?)     // to a console, or to what's been played lately if it's null
        fun looking(e: Entry?)      // what's under the gamepad's bar, for the other screen
        fun settings(m: Machine)
        fun find(m: Machine)
        fun menu()
        fun count(m: Machine): Int? // of its games, if it's known
        fun touched()
    }

    private val dp = resources.displayMetrics.density
    private fun px(v: Int) = (v * dp).toInt()
    private fun label(size: Float, colour: Int) = TextView(context).apply { textSize = size; setTextColor(colour); maxLines = 1; ellipsize = TextUtils.TruncateAt.END }
    private fun box(colour: Int, r: Int = 10) = GradientDrawable().apply { cornerRadius = r * dp; setColor(colour) }
    private fun button(text: String, act: () -> Unit) = label(15f, Color.WHITE).apply {
        this.text = text
        gravity = Gravity.CENTER
        minHeight = px(44)
        setPadding(px(14), 0, px(14), 0)
        background = box(PLAIN)
        isFocusable = false
        setOnClickListener { act() }
    }

    private val tabs = listOf<Machine?>(null) + Machine.all
    private var at = 1
    val machine get() = tabs[at]
    private fun look(m: Machine?) = if (m == null) Look.RECENT else Look.of(m)

    private val cells = tabs.mapIndexed { i, m ->
        LinearLayout(context).apply {
            orientation = VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
            minimumWidth = px(76)
            setPadding(px(9), px(5), px(9), px(6))
            isFocusable = false
            contentDescription = m?.name ?: "Recent"
            addView(ImageView(context).apply { setImageDrawable(look(m).Icon()) }, LayoutParams(px(58), px(42)))
            addView(label(12f, SOFT).apply { text = m?.name ?: "Recent" }, LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT))
            setOnClickListener { does.touched(); turn(i) }
        }
    }
    private val strip = HorizontalScrollView(context).apply {
        isHorizontalScrollBarEnabled = false
        isFocusable = false
        addView(LinearLayout(context).apply { for (c in cells) addView(c, LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT).apply { setMargins(px(2), 0, px(2), 0) }) })
    }
    private val every = object : View(context) { // the button for all of them at once
        val p = Paint(Paint.ANTI_ALIAS_FLAG)
        override fun onDraw(canvas: Canvas) {
            p.color = if (showAll) AMBER else SOFT
            val s = 6 * dp
            for (i in 0..2) for (j in 0..2) { val x = width / 2 + (i - 1) * 9 * dp; val y = height / 2 + (j - 1) * 9 * dp; canvas.drawRoundRect(x - s / 2, y - s / 2, x + s / 2, y + s / 2, dp, dp, p) }
        }
    }.apply { setOnClickListener { does.touched(); all(!showAll) }; contentDescription = "All consoles" }

    private val name = label(23f, Color.WHITE).apply { setTypeface(typeface, android.graphics.Typeface.BOLD) }
    private val about = label(13f, SOFT).apply { maxLines = 2 }
    private val find = button("Find games") { does.touched(); machine?.let { does.find(it) } }
    private val settings = button("Settings") { does.touched(); machine?.let { does.settings(it) } }
    private val head = LinearLayout(context)
    private val words = LinearLayout(context).apply { orientation = VERTICAL }
    private val above = FrameLayout(context) // where the name goes when there's no room for it beside the buttons
    private val hint = label(12f, SOFT).apply { gravity = Gravity.CENTER; setPadding(px(8), px(5), px(8), px(6)) }
    private val said = label(15f, SOFT).apply { maxLines = 8; gravity = Gravity.CENTER; setPadding(px(28), px(20), px(28), px(20)) }

    private var entries = listOf<Entry>()
    private var selected = 0
    private var showAll = false
    private var small = false // there's not much height
    /** Whether a gamepad is working it, rather than the game: then there's a bar on one of them, and what its buttons do. */
    var active = false
        set(v) { field = v; hint.visibility = if (v && pads) VISIBLE else GONE; refresh() }
    var pads = false
        set(v) { if (field != v) { field = v; active = active } }
    private fun refresh() { games.notifyDataSetChanged(); consoles.notifyDataSetChanged() }

    private val games = object : BaseAdapter() {
        override fun getCount() = entries.size
        override fun getItem(position: Int) = entries[position]
        override fun getItemId(position: Int) = position.toLong()
        override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
            val v = convertView as? LinearLayout ?: LinearLayout(context).apply {
                gravity = Gravity.CENTER_VERTICAL
                setPadding(px(8), px(5), px(12), px(5))
                addView(ImageView(context).apply { background = box(0xFF0A0F1C.toInt(), 6); clipToOutline = true }, LayoutParams(px(72), px(54)).apply { rightMargin = px(14) })
                val words = LinearLayout(context).apply { orientation = VERTICAL }
                addView(words, LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f))
                words.addView(label(17f, Color.WHITE))
                words.addView(label(13f, SOFT))
            }
            val e = entries[position]
            val pic = v.getChildAt(0) as ImageView
            val wide = px(if (small) 54 else 72)
            if (pic.layoutParams.width != wide) { pic.layoutParams.width = wide; pic.layoutParams.height = wide * 3 / 4; v.setPadding(px(8), px(if (small) 2 else 5), px(12), px(if (small) 2 else 5)); pic.requestLayout() }
            val words = v.getChildAt(1) as LinearLayout
            (words.getChildAt(0) as TextView).text = e.title
            (words.getChildAt(1) as TextView).apply { text = e.detail; visibility = if (e.detail.isEmpty()) GONE else VISIBLE }
            v.background = box(if (active && position == selected) mix(DARK, look(machine).colour, 0.38f) else Color.TRANSPARENT)
            pic.tag = e
            fun put(b: Bitmap?) {
                if (b != null) { pic.scaleType = ImageView.ScaleType.FIT_CENTER; pic.setPadding(0, 0, 0, 0); pic.setImageBitmap(b) }
                else { pic.scaleType = ImageView.ScaleType.FIT_CENTER; pic.setPadding(px(8), px(5), px(8), px(5)); pic.setImageDrawable((e.game?.let { Look.of(it.machine) } ?: e.look ?: look(machine)).Icon()) }
            }
            put(e.game?.let { art.now(it, SMALL) })
            e.game?.let { g -> if (art.now(g, SMALL) == null) art.get(g, SMALL) { if (it != null && pic.tag === e) put(it) } }
            return v
        }
    }
    private val list = ListView(context).apply {
        divider = null
        isFocusable = false
        setSelector(android.R.color.transparent)
        setPadding(px(6), 0, px(6), px(10))
        clipToPadding = false
        isFastScrollEnabled = true
        adapter = games
        setOnItemClickListener { _, _, i, _ -> does.touched(); selected = i; refresh(); entries.getOrNull(i)?.action?.invoke() }
    }

    private val consoles = object : BaseAdapter() {
        override fun getCount() = tabs.size
        override fun getItem(position: Int) = position
        override fun getItemId(position: Int) = position.toLong()
        override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
            val v = convertView as? LinearLayout ?: LinearLayout(context).apply {
                orientation = VERTICAL
                gravity = Gravity.CENTER_HORIZONTAL
                setPadding(px(4), px(8), px(4), px(8))
                addView(ImageView(context), LayoutParams(px(78), px(58)))
                addView(label(13f, Color.WHITE).apply { gravity = Gravity.CENTER })
                addView(label(11f, SOFT).apply { gravity = Gravity.CENTER })
            }
            val m = tabs[position]
            (v.getChildAt(0) as ImageView).setImageDrawable(look(m).Icon())
            (v.getChildAt(1) as TextView).text = m?.name ?: "Recent"
            (v.getChildAt(2) as TextView).text = if (m == null) "Played lately" else m.about.takeLast(4) + (does.count(m)?.takeIf { it > 0 }?.let { "  \u00B7  $it" } ?: "")
            v.background = box(if (position == at) mix(DARK, look(m).colour, 0.38f) else PLAIN, 12)
            return v
        }
    }
    private val grid = GridView(context).apply {
        isFocusable = false
        setSelector(android.R.color.transparent)
        columnWidth = px(104)
        numColumns = GridView.AUTO_FIT
        stretchMode = GridView.STRETCH_COLUMN_WIDTH
        horizontalSpacing = px(8)
        verticalSpacing = px(8)
        setPadding(px(12), px(4), px(12), px(12))
        clipToPadding = false
        adapter = consoles
        visibility = GONE
        setOnItemClickListener { _, _, i, _ -> does.touched(); all(false); turn(i) }
    }
    private val beside = Hero(context, art) // what's chosen, when there's room to show it here
    private val body = LinearLayout(context)

    init {
        orientation = VERTICAL
        isClickable = true // touches mustn't reach the game's controls underneath
        setPadding(0, 0, 0, 0)
        val top = LinearLayout(context).apply { gravity = Gravity.CENTER_VERTICAL }
        top.addView(strip, LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f))
        top.addView(every, LayoutParams(px(52), px(54)))
        addView(top, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply { setMargins(px(6), px(6), 0, 0) })
        words.addView(name)
        words.addView(about)
        above.setPadding(px(16), px(8), px(12), 0)
        above.visibility = GONE
        addView(above)
        head.apply {
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(16), px(8), px(12), px(8))
            addView(words, LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f))
            for (b in listOf(find, settings)) addView(b, LayoutParams(LayoutParams.WRAP_CONTENT, px(44)).apply { leftMargin = px(8) })
        }
        addView(head)
        val left = FrameLayout(context)
        val whole = FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        left.addView(list, whole)
        left.addView(said, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM))
        left.addView(grid, whole)
        body.addView(left, LayoutParams(0, LayoutParams.MATCH_PARENT, 3f))
        body.addView(beside, LayoutParams(0, LayoutParams.MATCH_PARENT, 2f))
        addView(body, LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f))
        addView(hint, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT))
        hint.text = "L1 R1 console    A play    X find games    Y settings    Select all    Start menu"
    }

    /** Room for what's chosen beside the list: a wide screen, if the other one isn't showing it. */
    var alone = true
        set(v) { field = v; fit(width, height) }
    private fun fit(w: Int, h: Int) {
        val want = if (alone && w > h && w > 640 * dp) VISIBLE else GONE
        if (beside.visibility != want) post { beside.visibility = want }
        val low = h in 1 until (460 * dp).toInt()
        if (low != small) post {
            small = low
            name.textSize = if (low) 19f else 23f
            about.maxLines = if (low) 1 else 2
            head.setPadding(px(16), px(if (low) 2 else 8), px(12), px(if (low) 3 else 8))
            for (b in listOf(find, settings)) { b.minHeight = px(if (low) 38 else 44); b.layoutParams.height = b.minHeight }
            for (c in cells) { c.setPadding(px(9), px(if (low) 2 else 5), px(9), px(if (low) 3 else 6)); c.getChildAt(0).layoutParams.apply { width = px(if (low) 50 else 58); height = px(if (low) 36 else 42) } }
            hint.setPadding(px(8), px(if (low) 2 else 5), px(8), px(if (low) 3 else 6))
            requestLayout()
            refresh()
        }
        val narrow = w < 540 * dp && !low
        if (narrow != (name.parent === above)) post {
            (name.parent as? ViewGroup)?.removeView(name)
            if (narrow) above.addView(name) else words.addView(name, 0)
            above.visibility = if (narrow && !showAll) VISIBLE else GONE
        }
    }
    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) { super.onSizeChanged(w, h, oldw, oldh); fit(w, h); post { centre(false) } }

    private fun centre(smooth: Boolean) {
        val c = cells[at]
        val x = c.left + c.width / 2 - strip.width / 2
        if (smooth) strip.smoothScrollTo(x, 0) else strip.scrollTo(x, 0)
    }

    private fun turn(i: Int, smooth: Boolean = true) {
        at = (i + tabs.size) % tabs.size
        selected = 0
        paint()
        centre(smooth)
        does.turned(machine)
        list.setSelection(0)
    }
    private fun paint() {
        val colour = look(machine).colour
        for ((i, c) in cells.withIndex()) {
            c.background = if (i == at) box(mix(DARK, colour, 0.38f), 12) else null
            (c.getChildAt(1) as TextView).setTextColor(if (i == at) Color.WHITE else SOFT)
        }
        background = GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, intArrayOf(mix(DARK, colour, 0.16f), DARK, DARK))
        val m = machine
        find.visibility = if (m == null) GONE else VISIBLE
        settings.visibility = if (m == null) GONE else VISIBLE
    }

    /** How many games there are has changed. */
    fun recount() { if (showAll) consoles.notifyDataSetChanged() }
    /** So have the consoles' pictures. */
    fun repaint() { for (c in cells) c.getChildAt(0).invalidate(); refresh(); beside.invalidate() }

    /** Goes to a console's games, without a word to anyone. */
    fun go(m: Machine?) { at = tabs.indexOf(m).coerceAtLeast(0); paint(); post { centre(false) } }

    /** What there is on it now; and if there's nothing, or little, what to do about that. */
    fun put(title: String, text: String, items: List<Entry>, words: String, keep: Boolean) {
        name.text = title
        about.text = text
        val was = entries.getOrNull(selected)?.let { it.game?.key ?: it.title }
        entries = items
        selected = if (keep && was != null) items.indexOfFirst { (it.game?.key ?: it.title) == was }.coerceAtLeast(0) else 0
        said.text = words
        said.visibility = if (words.isEmpty() || showAll) GONE else VISIBLE
        (said.layoutParams as FrameLayout.LayoutParams).gravity = if (items.isEmpty()) Gravity.CENTER else Gravity.BOTTOM
        said.requestLayout()
        refresh()
        tell()
    }
    private fun tell() { val e = entries.getOrNull(selected); beside.show(e?.game?.machine ?: machine, e?.game); does.looking(e) }

    private fun all(on: Boolean) {
        showAll = on
        every.invalidate()
        head.visibility = if (on) GONE else VISIBLE
        above.visibility = if (on || name.parent !== above) GONE else VISIBLE
        list.visibility = if (on) GONE else VISIBLE
        grid.visibility = if (on) VISIBLE else GONE
        said.visibility = if (on || said.text.isEmpty()) GONE else VISIBLE
        if (on) grid.setSelection(at)
        refresh()
    }

    // The gamepad's

    fun move(dx: Int, dy: Int) {
        if (showAll) {
            val to = at + dx + dy * grid.numColumns.coerceAtLeast(1)
            if (to in tabs.indices) { at = to; paint(); centre(false); refresh(); grid.smoothScrollToPosition(at) }
            return
        }
        if (dx != 0) { turn(at + dx); return }
        if (entries.isEmpty()) return
        val to = selected + dy
        selected = if (dy == 1 && to >= entries.size) 0 else if (dy == -1 && to < 0) entries.size - 1 else to.coerceIn(0, entries.size - 1)
        refresh()
        val first = list.firstVisiblePosition
        val last = list.lastVisiblePosition
        if (selected <= first || selected >= last) list.setSelection(maxOf(0, selected - maxOf(1, (last - first) / 2)))
        tell()
    }
    fun side(by: Int) { if (showAll) all(false); turn(at + by) }
    fun page(by: Int) { if (!showAll) move(0, by * maxOf(2, list.lastVisiblePosition - list.firstVisiblePosition - 1)) }
    fun choose() { if (showAll) { all(false); turn(at) } else entries.getOrNull(selected)?.action?.invoke() }
    fun all() = all(!showAll)
    /** Whether B had something to close here. */
    fun back(): Boolean { if (!showAll) return false; all(false); turn(at); return true }
    fun find() { machine?.let { does.find(it) } }
    fun settings() { machine?.let { does.settings(it) } }

    // A swipe across the games turns to the next console

    private var downX = 0f
    private var downY = 0f
    override fun onInterceptTouchEvent(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> { downX = e.x; downY = e.y }
            MotionEvent.ACTION_MOVE -> { val dx = abs(e.x - downX); return !showAll && downY > strip.bottom + px(6) && dx > 28 * dp && dx > abs(e.y - downY) * 2 }
        }
        return false
    }
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (e.actionMasked == MotionEvent.ACTION_UP && abs(e.x - downX) > 60 * dp && abs(e.x - downX) > abs(e.y - downY) * 1.5f) { does.touched(); turn(at + if (e.x < downX) 1 else -1) }
        return true
    }

    private companion object { const val SMALL = 220 }
}

/** The console or the game that's chosen, large: beside the shelf, or on the other screen. */
@SuppressLint("ViewConstructor")
class Hero(context: Context, private val art: Art) : View(context) {
    private val dp = resources.displayMetrics.density
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val words = android.text.TextPaint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER }
    private var machine: Machine? = null
    private var game: Game? = null
    private var picture: Bitmap? = null
    /** Something to say under it. */
    var note = ""
        set(v) { if (field != v) { field = v; invalidate() } }

    fun show(m: Machine?, g: Game?) {
        if (m === machine && g?.key == game?.key) return
        machine = m
        game = g
        picture = null
        if (g != null) art.get(g, 900) { if (game === g) { picture = it; invalidate() } }
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val w = width.toFloat()
        val h = height.toFloat()
        val look = machine?.let { Look.of(it) } ?: Look.RECENT
        fill.shader = LinearGradient(0f, 0f, 0f, h, mix(DARK, look.colour, 0.30f), DARK, Shader.TileMode.CLAMP)
        canvas.drawRect(0f, 0f, w, h, fill)
        fill.shader = null
        val big = min(30 * dp, h * 0.075f)
        val m = 24 * dp
        val textTop = h - m - big * 2.9f
        val area = RectF(m, m, w - m, textTop - 12 * dp)
        val b = picture
        if (b != null) {
            val k = min(area.width() / b.width, area.height() / b.height)
            val bw = b.width * k
            val bh = b.height * k
            canvas.drawBitmap(b, null, RectF(area.centerX() - bw / 2, area.centerY() - bh / 2, area.centerX() + bw / 2, area.centerY() + bh / 2), fill)
        } else {
            val s = min(area.width(), area.height()) * 0.8f
            look.draw(canvas, RectF(area.centerX() - s / 2, area.centerY() - s / 2, area.centerX() + s / 2, area.centerY() + s / 2), fill)
        }
        fun line(s: String, y: Float, size: Float, colour: Int, bold: Boolean) {
            words.textSize = size
            words.color = colour
            words.isFakeBoldText = bold
            canvas.drawText(TextUtils.ellipsize(s, words, w - m * 2, TextUtils.TruncateAt.END).toString(), w / 2, y, words)
        }
        val g = game
        line(g?.title ?: machine?.name ?: "Recent", textTop + big * 0.9f, big, Color.WHITE, true)
        line(if (g != null) listOf(g.machine.name, g.tags).filter { it.isNotEmpty() }.joinToString("  \u00B7  ") else machine?.about ?: "Played lately", textTop + big * 1.65f, big * 0.52f, SOFT, false)
        if (note.isNotEmpty()) line(note, textTop + big * 2.45f, big * 0.52f, AMBER, false)
    }
}
