// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.widget.BaseAdapter
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ListView
import android.widget.TextView

class Row(val title: String, val detail: String = "", val picture: Picture? = null, val action: () -> Unit)

/** The menu and the file browser: one list, worked by touch or by the handheld's buttons. */
@SuppressLint("ViewConstructor")
class ListPanel(context: Context, private val onBack: () -> Unit) : LinearLayout(context) {
    private val dp = resources.displayMetrics.density
    private val heading = TextView(context)
    private val note = TextView(context)
    private val list = ListView(context)
    private val button = TextView(context) // below the list, for the X button too
    private val hint = TextView(context)
    private var onExtra: (() -> Unit)? = null
    private var rows = listOf<Row>()
    private var selected = 0

    private val adapter = object : BaseAdapter() {
        override fun getCount() = rows.size
        override fun getItem(position: Int) = rows[position]
        override fun getItemId(position: Int) = position.toLong()
        override fun getView(position: Int, convertView: View?, parent: ViewGroup?): View {
            val v = convertView as? LinearLayout ?: LinearLayout(context).apply {
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = px(52)
                setPadding(px(16), px(8), px(16), px(8))
                addView(ImageView(context).apply { scaleType = ImageView.ScaleType.FIT_CENTER }, LayoutParams(px(96), px(72)).apply { rightMargin = px(14) })
                val words = LinearLayout(context).apply { orientation = VERTICAL }
                addView(words, LayoutParams(0, LayoutParams.WRAP_CONTENT, 1f))
                words.addView(TextView(context).apply { textSize = 17f; setTextColor(Color.WHITE) })
                words.addView(TextView(context).apply { textSize = 13f; setTextColor(0xFFAEB9D0.toInt()) })
            }
            val r = rows[position]
            (v.getChildAt(0) as ImageView).apply { setImageBitmap(r.picture?.bitmap); visibility = if (r.picture == null) GONE else VISIBLE }
            val words = v.getChildAt(1) as LinearLayout
            (words.getChildAt(0) as TextView).text = r.title
            (words.getChildAt(1) as TextView).apply { text = r.detail; visibility = if (r.detail.isEmpty()) GONE else VISIBLE }
            v.background = GradientDrawable().apply {
                cornerRadius = 10 * dp
                setColor(if (position == selected) 0xFF2F4A86.toInt() else Color.TRANSPARENT)
            }
            return v
        }
    }

    init {
        orientation = VERTICAL
        setBackgroundColor(0xF2101828.toInt())
        isClickable = true // touches mustn't reach the game's controls underneath
        heading.apply { textSize = 21f; setTextColor(0xFFFFB43A.toInt()); setPadding(px(16), px(14), px(16), px(2)) }
        note.apply { textSize = 14f; setTextColor(0xFFAEB9D0.toInt()); setPadding(px(16), 0, px(16), px(8)) }
        list.apply {
            divider = null
            isFocusable = false
            setSelector(android.R.color.transparent)
            setPadding(px(6), 0, px(6), px(10))
            clipToPadding = false
            adapter = this@ListPanel.adapter
            setOnItemClickListener { _, _, position, _ -> selected = position; this@ListPanel.adapter.notifyDataSetChanged(); choose() }
        }
        addView(heading)
        addView(note)
        addView(list, LayoutParams(LayoutParams.MATCH_PARENT, 0, 1f))
        button.apply {
            textSize = 16f
            setTextColor(Color.WHITE)
            gravity = Gravity.CENTER
            minimumHeight = px(48)
            background = GradientDrawable().apply { cornerRadius = 10 * dp; setColor(0xFF2F4A86.toInt()) }
            setOnClickListener { extra() }
        }
        addView(button, LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT).apply { setMargins(px(16), px(6), px(16), px(2)) })
        hint.apply { textSize = 12f; setTextColor(0xFFAEB9D0.toInt()); gravity = Gravity.CENTER; setPadding(px(16), px(4), px(16), px(8)) }
        addView(hint)
    }

    private fun px(v: Int) = (v * dp).toInt()

    fun show(title: String, text: String, items: List<Row>, select: Int = 0) {
        heading.text = title
        note.text = text
        note.visibility = if (text.isEmpty()) GONE else VISIBLE
        rows = items
        selected = select.coerceIn(0, maxOf(0, items.size - 1))
        button.visibility = GONE
        hint.visibility = GONE
        onExtra = null
        adapter.notifyDataSetChanged()
        list.setSelection(maxOf(0, selected - 2))
        visibility = VISIBLE
        bringToFront()
    }

    /** Something else to do here, until the next show: by its button, or X. */
    fun offer(label: String, hints: String, action: () -> Unit) {
        button.text = label
        button.visibility = VISIBLE
        hint.text = hints
        hint.visibility = VISIBLE
        onExtra = action
    }
    fun extra() { onExtra?.invoke() }

    fun setTitle(text: String) { heading.text = text }
    fun setNote(text: String) { note.text = text; note.visibility = if (text.isEmpty()) GONE else VISIBLE }

    val selection get() = selected

    fun move(by: Int) {
        if (rows.isEmpty()) return
        val to = selected + by
        selected = when {
            by == 1 && to >= rows.size -> 0
            by == -1 && to < 0 -> rows.size - 1
            else -> to.coerceIn(0, rows.size - 1)
        }
        adapter.notifyDataSetChanged()
        val first = list.firstVisiblePosition
        val last = list.lastVisiblePosition
        if (selected <= first || selected >= last) list.setSelection(maxOf(0, selected - maxOf(1, (last - first) / 2)))
    }

    fun choose() { rows.getOrNull(selected)?.action?.invoke() }
    fun back() = onBack()
}
