// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Rect
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.ViewGroup
import kotlin.math.min

enum class Fit(val label: String) {
    SHARP("Largest, sharp pixels"),
    SMOOTH("Largest, smooth"),
    WHOLE("Exact multiple (2x, 3x...)"),
}

/** Holds the picture in its own shape within whatever space it is given. */
@SuppressLint("ViewConstructor")
class GameScreen(context: Context, private val placed: (Rect) -> Unit) : ViewGroup(context), SurfaceHolder.Callback {
    private val surface = SurfaceView(context)
    val picture = Rect()
    private var dotsW = 320
    private var dotsH = 240
    /** How many dots the console's screen has. */
    fun dots(w: Int, h: Int) { if (w != dotsW || h != dotsH) { dotsW = w; dotsH = h; requestLayout() } }
    var safe = Rect() // insets to keep clear of
        set(v) { if (field != v) { field = Rect(v); requestLayout() } }
    /** Touch controls are over it: upright, a tall picture leaves them room. */
    var room = false
        set(v) { if (field != v) { field = v; requestLayout() } }
    var fit = Fit.SHARP
        set(v) { field = v; requestLayout() }

    /** Touches, when nothing is over it to take them. */
    var onTouch: ((Float, Float, Boolean) -> Unit)? = null

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val tell = onTouch ?: return super.onTouchEvent(e)
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_MOVE -> if (e.actionMasked == MotionEvent.ACTION_MOVE || picture.contains(e.x.toInt(), e.y.toInt())) tell(e.x, e.y, true)
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> tell(0f, 0f, false)
        }
        return true
    }

    init {
        surface.holder.addCallback(this)
        surface.isFocusable = false
        addView(surface)
    }

    override fun onMeasure(widthMeasureSpec: Int, heightMeasureSpec: Int) {
        setMeasuredDimension(MeasureSpec.getSize(widthMeasureSpec), MeasureSpec.getSize(heightMeasureSpec))
    }

    override fun onLayout(changed: Boolean, l: Int, t: Int, r: Int, b: Int) {
        val w = r - l
        val h = b - t
        if (w <= 0 || h <= 0) return
        val portrait = h > w
        // Portrait: at the top, below any camera hole. Landscape: the middle, at full height.
        val availableH = if (portrait) h - safe.top - (if (room) safe.bottom + TouchControls.room(w, resources.displayMetrics.density) else 0) else h
        var scale = min(w / dotsW.toFloat(), availableH / dotsH.toFloat())
        if (fit == Fit.WHOLE && scale >= 1) scale = scale.toInt().toFloat()
        val pw = (dotsW * scale).toInt()
        val ph = (dotsH * scale).toInt()
        val x = (w - pw) / 2
        val y = if (portrait) safe.top else (h - ph) / 2
        picture.set(x, y, x + pw, y + ph)
        surface.measure(MeasureSpec.makeMeasureSpec(pw, MeasureSpec.EXACTLY), MeasureSpec.makeMeasureSpec(ph, MeasureSpec.EXACTLY))
        surface.layout(x, y, x + pw, y + ph)
        // Sharp: draw at a whole multiple first, so that the final stretch barely softens the edges.
        Native.setScale(if (fit == Fit.SMOOTH) 1 else min(1600 / dotsW, kotlin.math.ceil(scale).toInt()).coerceIn(1, 10))
        placed(picture)
    }

    override fun surfaceCreated(holder: SurfaceHolder) = Native.setSurface(holder.surface)
    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {}
    override fun surfaceDestroyed(holder: SurfaceHolder) = Native.setSurface(null)
}
