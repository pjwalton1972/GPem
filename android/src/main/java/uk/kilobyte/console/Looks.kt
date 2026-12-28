// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.content.res.Resources
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.drawable.Drawable
import java.io.File
import kotlin.math.min

/**
 * How each console looks in the app: a colour, and a picture of it. And what other apps call its folders: of games,
 * as ES-DE and others do, and of pictures, as RetroArch does.
 *
 * Most of the pictures are KyleBing's (see notices/licences/console_icons.txt). There can be others, of the user's own.
 */
class Look(val colour: Int, private val id: Int, val folders: List<String>, val pictures: String) {
    @Volatile private var own: Bitmap? = null
    private var ownAt = 0L
    private val picture by lazy { if (id == 0) null else BitmapFactory.decodeResource(res, id)?.apply { setHasMipMap(true) } }

    fun draw(canvas: Canvas, box: RectF, paint: Paint) {
        val b = own ?: picture
        if (b == null) { clock(canvas, box, paint); return }
        val k = min(box.width() / b.width, box.height() / b.height)
        val w = b.width * k / 2
        val h = b.height * k / 2
        paint.isFilterBitmap = true
        canvas.drawBitmap(b, null, RectF(box.centerX() - w, box.centerY() - h, box.centerX() + w, box.centerY() + h), paint)
    }

    /** What's been played lately. */
    private fun clock(canvas: Canvas, box: RectF, paint: Paint) {
        val r = min(box.width(), box.height()) * 0.4f
        val x = box.centerX()
        val y = box.centerY()
        paint.color = colour
        paint.style = Paint.Style.STROKE
        paint.strokeWidth = r * 0.24f
        paint.strokeCap = Paint.Cap.ROUND
        canvas.drawCircle(x, y, r, paint)
        canvas.drawLine(x, y, x, y - r * 0.56f, paint)
        canvas.drawLine(x, y, x + r * 0.4f, y + r * 0.24f, paint)
        paint.style = Paint.Style.FILL
    }

    /** As a picture for a view. */
    inner class Icon : Drawable() {
        private val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
        override fun draw(canvas: Canvas) = this@Look.draw(canvas, RectF(bounds), paint)
        override fun setAlpha(alpha: Int) {}
        override fun setColorFilter(filter: ColorFilter?) {}
        @Deprecated("Deprecated in Java") override fun getOpacity() = PixelFormat.TRANSLUCENT
    }

    companion object {
        private lateinit var res: Resources
        fun start(r: Resources) { res = r }
        /** Uses any of the user's own, which are named for the console: "Game Boy.png". Returns whether there are any that it hadn't seen. */
        @Synchronized
        fun own(dir: File): Boolean {
            var any = false
            for (f in dir.listFiles().orEmpty()) if (f.extension.lowercase() in listOf("png", "webp", "jpg", "jpeg")) {
                val look = all.entries.firstOrNull { it.key.equals(f.nameWithoutExtension, true) }?.value ?: continue
                if (look.ownAt == f.lastModified()) continue
                look.ownAt = f.lastModified()
                val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                BitmapFactory.decodeFile(f.path, o)
                o.inSampleSize = 1
                while (maxOf(o.outWidth, o.outHeight) / o.inSampleSize > 1024) o.inSampleSize *= 2
                o.inJustDecodeBounds = false
                look.own = BitmapFactory.decodeFile(f.path, o)?.apply { setHasMipMap(true) } ?: continue
                any = true
            }
            return any
        }

        val RECENT = Look(0xFFFFB43A.toInt(), 0, emptyList(), "")
        private val PLAIN = Look(0xFF8FA3C8.toInt(), R.drawable.icon_gp32, emptyList(), "")
        private val all = mapOf(
            "Atari 2600" to Look(0xFFC98A4B.toInt(), R.drawable.icon_atari2600, listOf("atari2600", "a2600", "atari 2600"), "Atari - 2600"),
            "ColecoVision" to Look(0xFFD9695F.toInt(), R.drawable.icon_coleco, listOf("colecovision", "coleco"), "Coleco - ColecoVision"),
            "SG-1000" to Look(0xFF6FB7E9.toInt(), R.drawable.icon_sg1000, listOf("sg-1000", "sg1000"), "Sega - SG-1000"),
            "NES" to Look(0xFFD9756B.toInt(), R.drawable.icon_nes, listOf("nes", "famicom", "fc"), "Nintendo - Nintendo Entertainment System"),
            "Master System" to Look(0xFFE0564F.toInt(), R.drawable.icon_mastersystem, listOf("mastersystem", "master system", "sms"), "Sega - Master System - Mark III"),
            "PC Engine" to Look(0xFFF08A4B.toInt(), R.drawable.icon_pcengine, listOf("pcengine", "pc engine", "pce", "tg16", "turbografx16"), "NEC - PC Engine - TurboGrafx 16"),
            "Mega Drive" to Look(0xFF7D8CF0.toInt(), R.drawable.icon_megadrive, listOf("megadrive", "mega drive", "genesis", "md"), "Sega - Mega Drive - Genesis"),
            "Atari Lynx" to Look(0xFFE8A33D.toInt(), R.drawable.icon_lynx, listOf("atarilynx", "lynx"), "Atari - Lynx"),
            "Game Boy" to Look(0xFFB5BD68.toInt(), R.drawable.icon_gb, listOf("gb", "game boy", "gameboy"), "Nintendo - Game Boy"),
            "Super Nintendo" to Look(0xFF9B86DD.toInt(), R.drawable.icon_snes, listOf("snes", "sfc", "super nintendo", "superfamicom", "super famicom"), "Nintendo - Super Nintendo Entertainment System"),
            "Gamate" to Look(0xFF9AA7B8.toInt(), R.drawable.icon_gamate, listOf("gamate"), "Bit Corporation - Gamate"),
            "Game Gear" to Look(0xFF4FB3A5.toInt(), R.drawable.icon_gamegear, listOf("gamegear", "game gear", "gg"), "Sega - Game Gear"),
            "Watara Supervision" to Look(0xFFC2A878.toInt(), R.drawable.icon_supervision, listOf("supervision", "watara supervision"), "Watara - Supervision"),
            "Mega Duck" to Look(0xFFF2CF4A.toInt(), R.drawable.icon_megaduck, listOf("megaduck", "mega duck"), "Creatronic - Mega Duck"),
            "Game.com" to Look(0xFFA7B0BF.toInt(), R.drawable.icon_gamecom, listOf("gamecom", "game.com"), "Tiger - Game.com"),
            "Neo Geo Pocket" to Look(0xFF8FB4D9.toInt(), R.drawable.icon_ngp, listOf("ngp", "neo geo pocket"), "SNK - Neo Geo Pocket"),
            "Game Boy Color" to Look(0xFFB56FD6.toInt(), R.drawable.icon_gbc, listOf("gbc", "game boy color", "gameboy color"), "Nintendo - Game Boy Color"),
            "WonderSwan" to Look(0xFF7FC7D9.toInt(), R.drawable.icon_ws, listOf("wonderswan", "ws"), "Bandai - WonderSwan"),
            "Neo Geo Pocket Color" to Look(0xFF5C7FE0.toInt(), R.drawable.icon_ngpc, listOf("ngpc", "neo geo pocket color"), "SNK - Neo Geo Pocket Color"),
            "WonderSwan Color" to Look(0xFF4CC2B0.toInt(), R.drawable.icon_wsc, listOf("wonderswancolor", "wonderswan color", "wsc"), "Bandai - WonderSwan Color"),
            "Game Boy Advance" to Look(0xFF6A78E0.toInt(), R.drawable.icon_gba, listOf("gba", "game boy advance", "gameboy advance"), "Nintendo - Game Boy Advance"),
            "Pokemon Mini" to Look(0xFF6CCF8E.toInt(), R.drawable.icon_pokemini, listOf("pokemini", "pokemonmini", "pokemon mini"), "Nintendo - Pokemon Mini"),
            "GP32" to Look(0xFFC9D2E0.toInt(), R.drawable.icon_gp32, listOf("gp32"), "GamePark - GP32"),
            "GP2X" to Look(0xFFE3E7EE.toInt(), R.drawable.icon_gp2x, listOf("gp2x"), "GamePark - GP2X"),
        )
        fun of(m: Machine) = all[m.name] ?: PLAIN
    }
}
