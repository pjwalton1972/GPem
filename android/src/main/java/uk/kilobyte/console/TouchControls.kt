// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.min

/** On-screen buttons. Sits over the whole window; the game's picture shows through. */
@SuppressLint("ViewConstructor")
class TouchControls(
    context: Context,
    private val onButtons: (Int) -> Unit,
    private val onMenu: () -> Unit,
    /** The consoles: from their icon beside the menu's, or a swipe across the picture. */
    private val onShelf: () -> Unit,
    private val onTouch: () -> Unit,
    /** The game's own touchscreen: where in this view, and whether it's held. Returns whether the game has one. */
    private val onGame: (Float, Float, Boolean) -> Boolean,
) : View(context) {
    companion object {
        /** The least height they're comfortable in, with the screen upright. */
        fun room(width: Int, dp: Float) = (min(width / 6.4f, 74 * dp) * 0.75f * 4.45f + 42 * dp).toInt()
    }
    private class Key(val label: String, val bit: Int, val box: RectF, val round: Boolean)

    private val dp = resources.displayMetrics.density
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeWidth = 1.5f * dp; color = 0x90FFFFFF.toInt() }
    private val letters = Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER; color = 0xD0FFFFFF.toInt(); isFakeBoldText = true }
    private var keys = listOf<Key>()
    private val menuBox = RectF()
    private val shelfBox = RectF()
    private var swipeX = Float.NaN // where a touch on the picture began
    private var swipeY = 0f
    private var padX = 0f
    private var padY = 0f
    private var padR = 0f
    private var held = 0
    private var menuTouch = -1
    private var gameTouch = -1
    private val cross = Path()

    /** Whether the buttons are drawn and work (hidden while a gamepad is in use). */
    var shown = true
        set(v) { if (field != v) { field = v; press(0); invalidate() } }

    /** What the console calls its buttons, where it isn't what's here. */
    var names = mapOf<Int, String>()
        set(v) { if (field != v) { field = v; arrange(lastArea, lastPicture) } }
    /** Which buttons the console has. */
    var has = 0x3FF
        set(v) { if (field != v) { field = v; press(0); arrange(lastArea, lastPicture) } }
    /** The GP2X has X and Y buttons too. */
    private val four get() = has and Gp.X != 0 && has and Gp.Y != 0
    /** And the ColecoVision has a keypad. */
    private val pad get() = has and Gp.KEYS != 0
    private var lastArea = Rect()
    private var lastPicture = Rect()

    /** Free area for the controls: the window less any cut-outs; and the picture's place. */
    fun arrange(area: Rect, picture: Rect) {
        lastArea = area
        lastPicture = picture
        if (area.isEmpty) return
        val portrait = area.height() > area.width()
        val m = 14 * dp
        // Upright, everything goes below the picture, smaller if need be, though not too small to press.
        // It takes 4.45 u and a margin from top to bottom.
        val room = area.bottom - maxOf(area.top, picture.bottom) - 3 * m
        val u = if (portrait) min(area.width() / 6.4f, 74 * dp).let { min(it, maxOf(room / 4.45f, it * 0.6f)) } else min(area.height() / 5.2f, 74 * dp)
        val l = area.left + m
        val r = area.right - m
        val bottom = area.bottom - m
        padR = u * 1.25f
        val top: Float
        if (portrait) {
            val needs = u * 4.45f + m
            top = min(maxOf(area.top, picture.bottom) + m, bottom - needs)
            val spare = maxOf(0f, bottom - top - needs)
            padY = if (pad) top + u * 0.75f + padR + m else top + u * 1.0f + padR + m + spare * 0.45f
        } else {
            top = area.top + m
            padY = area.top + area.height() * 0.56f
        }
        padX = l + padR
        val d = u * 0.56f
        val shoulderH = u * 0.72f
        val bx = r - u * 1.25f
        fun circle(x: Float, y: Float, d: Float) = RectF(x - d, y - d, x + d, y + d)
        val o = u * 0.8f
        val e = u * 0.45f
        // As on the consoles: the GP2X has Y at the top, A left, B right and X at the bottom. The WonderSwan's second
        // four are there too, or A and B are, as gamepads that are marked as the consoles were have them.
        fun name(bit: Int, s: String) = names[bit]?.uppercase() ?: s
        // The Mega Drive's three are in a row, going up to the right, and a second row's above them if there are six
        val rows = names[Gp.Y] == "A" && names[Gp.A] == "C"
        val six = rows && four
        fun row(vararg bits: Int, up: Float, d: Float) = bits.mapIndexed { i, b -> Key(name(b, ""), b, circle(r - u * (0.5f + 1.06f * (2 - i)), padY + u * (up - 0.3f * i), u * d), true) }
        val face = if (rows) row(Gp.Y, Gp.B, Gp.A, up = if (six) 0.8f else 0.4f, d = if (six) 0.46f else 0.5f) + (if (six) row(Gp.L, Gp.X, Gp.R, up = -0.25f, d = 0.38f) else emptyList())
        else if (four && names[Gp.X] != null) listOf(
            Key(name(Gp.X, "X"), Gp.X, circle(bx, padY - o, e), true), Key(name(Gp.B, "B"), Gp.B, circle(bx, padY + o, e), true),
            Key(name(Gp.Y, "Y"), Gp.Y, circle(bx - o, padY, e), true), Key(name(Gp.A, "A"), Gp.A, circle(bx + o, padY, e), true),
        ) else if (four) listOf(
            Key("Y", Gp.Y, circle(bx, padY - o, e), true), Key("X", Gp.X, circle(bx, padY + o, e), true),
            Key("A", Gp.A, circle(bx - o, padY, e), true), Key("B", Gp.B, circle(bx + o, padY, e), true),
        ) else listOf(
            Key(name(Gp.B, "B"), Gp.B, circle(bx - u * 0.62f, padY + u * 0.5f, d), true),
            Key(name(Gp.A, "A"), Gp.A, circle(bx + u * 0.62f, padY - u * 0.5f, d), true),
        )
        val pillW = u * 1.15f
        val pillH = u * 0.5f
        val py = if (portrait) padY + padR + u * 0.45f else bottom - pillH
        val mid = area.exactCenterX()
        val selectX = if (portrait) mid - pillW - m / 2 else l + padR - pillW / 2
        val startX = if (portrait) mid + m / 2 else bx - pillW / 2
        keys = listOf(
            Key(names[Gp.L]?.uppercase() ?: "L", Gp.L, RectF(l, top, l + u * 1.7f, top + shoulderH), false),
            Key(names[Gp.R]?.uppercase() ?: "R", Gp.R, RectF(r - u * 1.7f, top, r, top + shoulderH), false),
            Key(names[Gp.SELECT]?.uppercase() ?: "SELECT", Gp.SELECT, RectF(selectX, py, selectX + pillW, py + pillH), false),
            Key(names[Gp.START]?.uppercase() ?: "START", Gp.START, RectF(startX, py, startX + pillW, py + pillH), false),
        ).filter { has and it.bit != 0 && !(six && (it.bit == Gp.L || it.bit == Gp.R)) } + face + (if (!four && has and Gp.X != 0) listOf(Key(name(Gp.X, "X"), Gp.X, (if (portrait) padY else bottom - pillH / 2).let { RectF(mid - pillW / 2, it - pillH / 2, mid + pillW / 2, it + pillH / 2) }, false)) else emptyList()) + if (pad) keypad(area, l, r, top, u, bottom, portrait) else emptyList()
        val s = 40 * dp
        if (portrait) menuBox.set(mid - s, top, mid, top + s)
        else menuBox.set(l + u * 1.7f + m, top, l + u * 1.7f + m + s, top + s)
        shelfBox.set(menuBox)
        shelfBox.offset(s + if (portrait) 0f else m / 2, 0f)
        val a = padR
        val w = padR * 0.36f
        cross.reset()
        cross.addRoundRect(padX - a, padY - w, padX + a, padY + w, w * 0.4f, w * 0.4f, Path.Direction.CW)
        val upright = Path()
        upright.addRoundRect(padX - w, padY - a, padX + w, padY + a, w * 0.4f, w * 0.4f, Path.Direction.CW)
        cross.op(upright, Path.Op.UNION)
        invalidate()
    }

    /** As it is on the console, three across, under the rest or over the fire buttons; or in two long rows, if there's no room for that. */
    private fun keypad(area: Rect, l: Float, r: Float, top: Float, u: Float, bottom: Float, portrait: Boolean): List<Key> {
        val g = u * 0.1f
        val from = if (portrait) padY + padR + u * 0.2f else top
        val to = if (portrait) bottom else padY - u * 1.2f
        val across = if (portrait && to - from < u * 2.3f) 6 else 3
        val down = 12 / across
        val h = min((to - from - g * (down - 1)) / down, u * 0.8f)
        val w = if (across == 6) (r - l - g * 5) / 6 else if (portrait) u * 1.5f else (u * 2.5f - g * 2) / 3
        val left = if (portrait) area.exactCenterX() - (w * across + g * (across - 1)) / 2 else r - w * 3 - g * 2
        return Gp.keypad.mapIndexed { i, (s, bit) ->
            val x = left + i % across * (w + g)
            val y = from + i / across * (h + g)
            Key(s, bit, RectF(x, y, x + w, y + h), false)
        }
    }

    override fun onDraw(canvas: Canvas) {
        if (!shown) return
        fill.color = 0x48A8B4CC
        canvas.drawPath(cross, fill)
        canvas.drawPath(cross, line)
        if (held and 15 != 0) {
            val x = padX + padR * 0.62f * ((if (held and Gp.RIGHT != 0) 1 else 0) - (if (held and Gp.LEFT != 0) 1 else 0))
            val y = padY + padR * 0.62f * ((if (held and Gp.DOWN != 0) 1 else 0) - (if (held and Gp.UP != 0) 1 else 0))
            fill.color = 0xA0FFB43A.toInt()
            canvas.drawCircle(x, y, padR * 0.28f, fill)
        }
        for (k in keys) {
            fill.color = if (held and k.bit != 0) 0xB0FFB43A.toInt() else 0x48A8B4CC
            val c = if (k.round) k.box.width() / 2 else k.box.height() * 0.4f
            canvas.drawRoundRect(k.box, c, c, fill)
            canvas.drawRoundRect(k.box, c, c, line)
            letters.textSize = if (k.label.length > 1) k.box.height() * 0.4f else k.box.height() * 0.46f
            letters.measureText(k.label).let { if (it > k.box.width() * 0.84f) letters.textSize *= k.box.width() * 0.84f / it }
            canvas.drawText(k.label, k.box.centerX(), k.box.centerY() - (letters.ascent() + letters.descent()) / 2, letters)
        }
        val w = menuBox.width() * 0.28f
        for (i in -1..1) canvas.drawLine(menuBox.centerX() - w, menuBox.centerY() + i * w * 0.62f, menuBox.centerX() + w, menuBox.centerY() + i * w * 0.62f, line)
        for (i in -1..1 step 2) for (j in -1..1 step 2) { val x = shelfBox.centerX() + i * w * 0.55f; val y = shelfBox.centerY() + j * w * 0.55f; val e = w * 0.34f; canvas.drawRoundRect(x - e, y - e, x + e, y + e, dp, dp, line) }
    }

    private fun press(b: Int) {
        if (b == held) return
        if (b and held.inv() != 0) performHapticFeedback(android.view.HapticFeedbackConstants.KEYBOARD_TAP)
        held = b
        onButtons(b)
        invalidate()
    }

    fun liftGame() {
        if (gameTouch < 0) return
        gameTouch = -1
        onGame(0f, 0f, false)
    }

    private fun onButton(x: Float, y: Float) = hypot(x - padX, y - padY) < padR * 1.1f || menuBox.contains(x, y) || shelfBox.contains(x, y) ||
        keys.any { x > it.box.left - 3 * dp && x < it.box.right + 3 * dp && y > it.box.top - 3 * dp && y < it.box.bottom + 3 * dp }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val action = e.actionMasked
        val index = e.actionIndex
        if (action == MotionEvent.ACTION_CANCEL) { menuTouch = -1; liftGame(); press(0); return true }
        // The picture is the console's touchscreen, wherever there isn't a button on it.
        if ((action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) && four && gameTouch < 0) {
            val x = e.getX(index)
            val y = e.getY(index)
            if (lastPicture.contains(x.toInt(), y.toInt()) && !(shown && onButton(x, y)) && onGame(x, y, true)) gameTouch = e.getPointerId(index)
        }
        if (gameTouch >= 0) {
            if ((action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) && e.getPointerId(index) == gameTouch) { liftGame(); if (action == MotionEvent.ACTION_UP) { press(0); return true } }
            else { val i = e.findPointerIndex(gameTouch); if (i < 0) liftGame() else if (action == MotionEvent.ACTION_MOVE) onGame(e.getX(i), e.getY(i), true) }
        }
        if (action == MotionEvent.ACTION_DOWN) {
            swipeX = if (gameTouch < 0 && lastPicture.contains(e.x.toInt(), e.y.toInt()) && !(shown && (onButton(e.x, e.y) || hypot(e.x - padX, e.y - padY) < padR * 1.45f))) e.x else Float.NaN
            swipeY = e.y
        } else if (action == MotionEvent.ACTION_POINTER_DOWN) swipeX = Float.NaN
        else if (action == MotionEvent.ACTION_UP && !swipeX.isNaN()) {
            val far = abs(e.x - swipeX)
            swipeX = Float.NaN
            if (far > 90 * dp && far > abs(e.y - swipeY) * 2) { press(0); onShelf(); return true }
        }
        if (!shown) {
            if (action == MotionEvent.ACTION_UP && gameTouch < 0) onTouch()
            return true
        }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            if (menuBox.contains(e.getX(index), e.getY(index)) || shelfBox.contains(e.getX(index), e.getY(index))) menuTouch = e.getPointerId(index)
        }
        val lifting = if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) index else -1
        if (lifting >= 0 && e.getPointerId(lifting) == menuTouch) {
            menuTouch = -1
            if (menuBox.contains(e.getX(lifting), e.getY(lifting))) { press(0); onMenu(); return true }
            if (shelfBox.contains(e.getX(lifting), e.getY(lifting))) { press(0); onShelf(); return true }
        }
        var b = 0
        for (i in 0 until e.pointerCount) {
            if (i == lifting || e.getPointerId(i) == menuTouch || e.getPointerId(i) == gameTouch) continue
            val x = e.getX(i)
            val y = e.getY(i)
            val dx = x - padX
            val dy = y - padY
            val dist = hypot(dx, dy)
            if (dist < padR * 1.45f) {
                if (dist > padR * 0.22f) {
                    // Eight directions: a diagonal wherever the two parts are within 67.5 degrees of each other.
                    if (abs(dx) > abs(dy) * 0.414f) b = b or (if (dx > 0) Gp.RIGHT else Gp.LEFT)
                    if (abs(dy) > abs(dx) * 0.414f) b = b or (if (dy > 0) Gp.DOWN else Gp.UP)
                }
                continue
            }
            val near = (if (four || pad) 3 else 8) * dp
            for (k in keys) if (x > k.box.left - near && x < k.box.right + near && y > k.box.top - near && y < k.box.bottom + near) b = b or k.bit
        }
        press(b)
        return true
    }
}
