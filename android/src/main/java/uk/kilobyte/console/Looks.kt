// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.graphics.Canvas
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.drawable.Drawable
import kotlin.math.min

/**
 * How each console looks in the app: a colour, and an icon drawn on a square of 48 by 48. And what other apps
 * call its folders: of games, as ES-DE and others do, and of pictures, as RetroArch does.
 *
 * An icon's parts: b a body (x y w h, how round), i the same in ink, s a screen, c one in colour, p a D-pad (x y size),
 * d a dot (x y r), t a stick's top, o a ring, l a line (from, to, width).
 */
class Look(val colour: Int, private val icon: String, val folders: List<String>, val pictures: String) {
    private val parts by lazy { icon.split(';').map { p -> p.trim().split(' ').let { it[0] to it.drop(1).map(String::toFloat) } } }

    fun draw(canvas: Canvas, box: RectF, paint: Paint) {
        val k = min(box.width(), box.height()) / 48
        val x0 = box.centerX() - 24 * k
        val y0 = box.centerY() - 24 * k
        fun rect(a: List<Float>, colour: Int) { paint.color = colour; canvas.drawRoundRect(x0 + a[0] * k, y0 + a[1] * k, x0 + (a[0] + a[2]) * k, y0 + (a[1] + a[3]) * k, a[4] * k, a[4] * k, paint) }
        fun dot(a: List<Float>, colour: Int) { paint.color = colour; canvas.drawCircle(x0 + a[0] * k, y0 + a[1] * k, a[2] * k, paint) }
        for ((what, a) in parts) when (what) {
            "b" -> rect(a, colour)
            "i" -> rect(a, INK)
            "s" -> rect(a + 1f, GLASS)
            "c" -> {
                rect(a + 1f, INK)
                for ((i, c) in STRIPES.withIndex()) rect(listOf(a[0] + 1.5f + i * (a[2] - 3) / 4, a[1] + 1.5f, (a[2] - 3) / 4, a[3] - 3, 0f), c)
            }
            "p" -> { rect(listOf(a[0] - a[2], a[1] - a[2] / 3, a[2] * 2, a[2] * 2 / 3, .5f), INK); rect(listOf(a[0] - a[2] / 3, a[1] - a[2], a[2] * 2 / 3, a[2] * 2, .5f), INK) }
            "d" -> dot(a, INK)
            "t" -> dot(a, GLASS)
            "o" -> { paint.style = Paint.Style.STROKE; paint.strokeWidth = a[3] * k; dot(a, colour); paint.style = Paint.Style.FILL }
            "l" -> { paint.color = colour; paint.strokeWidth = a[4] * k; paint.strokeCap = Paint.Cap.ROUND; canvas.drawLine(x0 + a[0] * k, y0 + a[1] * k, x0 + a[2] * k, y0 + a[3] * k, paint) }
        }
    }

    /** As a picture for a view. */
    inner class Icon : Drawable() {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        override fun draw(canvas: Canvas) = this@Look.draw(canvas, RectF(bounds), paint)
        override fun setAlpha(alpha: Int) {}
        override fun setColorFilter(filter: ColorFilter?) {}
        @Deprecated("Deprecated in Java") override fun getOpacity() = PixelFormat.TRANSLUCENT
    }

    companion object {
        private const val INK = 0xFF131B2E.toInt()
        private const val GLASS = 0xFFDCE6F5.toInt()
        private val STRIPES = listOf(0xFFF2685C.toInt(), 0xFFF7C948.toInt(), 0xFF57C785.toInt(), 0xFF5AA2F5.toInt())

        val RECENT = Look(0xFFFFB43A.toInt(), "o 24 24 17 4;l 24 24 24 14 4;l 24 24 31 28 4", emptyList(), "")
        private val PLAIN = Look(0xFF8FA3C8.toInt(), "b 4 14 40 20 6;p 13 24 5;d 32 27 3;d 38 22 3", emptyList(), "")
        // LOOKS
        private val all = mapOf(
            "SG-1000" to Look(0xFF6FB7E9.toInt(), "b 8 29 32 12 3;b 22 12 4 19 2;b 18 5 12 12 6;d 15 35 2.5;d 33 35 2.5", listOf("sg-1000", "sg1000"), "Sega - SG-1000"),
            "NES" to Look(0xFFD9756B.toInt(), "b 3 15 42 19 2;p 12 24.5 5;d 31 27 3;d 38.5 27 3;i 20 26 6 2.5 1", listOf("nes", "famicom", "fc"), "Nintendo - Nintendo Entertainment System"),
            "Master System" to Look(0xFFE0564F.toInt(), "b 5 14 38 21 4;i 9 18.5 12 12 3;t 15 24.5 2;d 29.5 27 3.2;d 37 27 3.2", listOf("mastersystem", "master system", "sms"), "Sega - Master System - Mark III"),
            "PC Engine" to Look(0xFFF08A4B.toInt(), "b 3 15 42 18 9;p 12.5 24 5;d 30.5 27 3.2;d 38 22 3.2;i 20 27 5.5 2.5 1", listOf("pcengine", "pc engine", "pce", "tg16", "turbografx16"), "NEC - PC Engine - TurboGrafx 16"),
            "Mega Drive" to Look(0xFF7D8CF0.toInt(), "b 3 13 42 18 9;b 3 20 14 17 7;b 31 20 14 17 7;p 12.5 23 5;d 27.500 26 2.6;d 33.500 23.500 2.6;d 39.500 21 2.6", listOf("megadrive", "mega drive", "genesis", "md"), "Sega - Mega Drive - Genesis"),
            "Atari Lynx" to Look(0xFFE8A33D.toInt(), "b 1 14 46 20 7;c 15 17 18 14;p 8.5 24 4.500;d 39 20.500 2.6;d 39 27.500 2.6", listOf("atarilynx", "lynx"), "Atari - Lynx"),
            "Game Boy" to Look(0xFFB5BD68.toInt(), "b 12 2 24 44 3;s 16 7 16 14;p 18.500 31 4;d 27.500 33 2.4;d 32 30 2.4", listOf("gb", "game boy", "gameboy"), "Nintendo - Game Boy"),
            "Gamate" to Look(0xFF9AA7B8.toInt(), "b 11 3 26 42 7;s 15 9 18 13;p 18 31 4;d 27 31 2.6;d 32.500 31 2.6;i 18 39 5 2 1;i 25 39 5 2 1", listOf("gamate"), "Bit Corporation - Gamate"),
            "Game Gear" to Look(0xFF4FB3A5.toInt(), "b 2 11 44 26 11;c 14 15 20 15;p 8.500 22 4;d 39.500 25 2.6;d 40 18.500 2.6", listOf("gamegear", "game gear", "gg"), "Sega - Game Gear"),
            "Watara Supervision" to Look(0xFFC2A878.toInt(), "b 12 22 24 23 4;b 10 3 28 21 4;s 14 7 20 12;p 18 33 4;d 27 34 2.6;d 32 31 2.6", listOf("supervision", "watara supervision"), "Watara - Supervision"),
            "Mega Duck" to Look(0xFFF2CF4A.toInt(), "b 10 4 28 40 13;s 16 9 16 13;p 18 31 4;d 27.500 32 2.6;d 32.500 28.500 2.6", listOf("megaduck", "mega duck"), "Creatronic - Mega Duck"),
            "Game.com" to Look(0xFFA7B0BF.toInt(), "b 2 11 44 26 5;s 13 15 22 18;p 7.500 24 4;d 38 19.500 2;d 42 19.500 2;d 38 25 2;d 42 25 2", listOf("gamecom", "game.com"), "Tiger - Game.com"),
            "Neo Geo Pocket" to Look(0xFF8FB4D9.toInt(), "b 2 13 44 22 10;s 15 17 18 14;d 8.500 24 4.6;t 8.500 24 2;d 37.500 27 2.4;d 41.500 22.500 2.4", listOf("ngp", "neo geo pocket"), "SNK - Neo Geo Pocket"),
            "Game Boy Color" to Look(0xFFB56FD6.toInt(), "b 12 2 24 44 8;c 16 7 16 14;p 18.500 31 4;d 27.500 33 2.4;d 32 30 2.4", listOf("gbc", "game boy color", "gameboy color"), "Nintendo - Game Boy Color"),
            "WonderSwan" to Look(0xFF7FC7D9.toInt(), "b 3 13 42 22 4;s 16 17 18 14;d 9.500 17.500 1.8;d 9.500 22 1.8;d 9.500 27 1.8;d 9.500 31 1.8;d 38 27 2.4;d 42 23 2.4", listOf("wonderswan", "ws"), "Bandai - WonderSwan"),
            "Neo Geo Pocket Color" to Look(0xFF5C7FE0.toInt(), "b 2 13 44 22 10;c 15 17 18 14;d 8.500 24 4.6;t 8.500 24 2;d 37.500 27 2.4;d 41.500 22.500 2.4", listOf("ngpc", "neo geo pocket color"), "SNK - Neo Geo Pocket Color"),
            "WonderSwan Color" to Look(0xFF4CC2B0.toInt(), "b 3 13 42 22 4;c 16 17 18 14;d 9.500 17.500 1.8;d 9.500 22 1.8;d 9.500 27 1.8;d 9.500 31 1.8;d 38 27 2.4;d 42 23 2.4", listOf("wonderswancolor", "wonderswan color", "wsc"), "Bandai - WonderSwan Color"),
            "Pokemon Mini" to Look(0xFF6CCF8E.toInt(), "b 12 6 24 36 10;s 17 11 14 11;p 19 31 4;d 30 31 3", listOf("pokemini", "pokemonmini", "pokemon mini"), "Nintendo - Pokemon Mini"),
            "GP32" to Look(0xFFC9D2E0.toInt(), "b 2 13 44 22 7;c 13 16 22 16;p 7.500 24 4;d 39 27 2.4;d 42 22 2.4", listOf("gp32"), "GamePark - GP32"),
            "GP2X" to Look(0xFFE3E7EE.toInt(), "b 2 11 44 26 4;c 13 14 22 18;d 7.500 22 4.2;t 7.500 22 1.8;d 40.500 17.500 1.9;d 40.500 25.500 1.9;d 37.200 21.500 1.9;d 43.500 21.500 1.9", listOf("gp2x"), "GamePark - GP2X"),
        )
        // END
        fun of(m: Machine) = all[m.name] ?: PLAIN
    }
}
