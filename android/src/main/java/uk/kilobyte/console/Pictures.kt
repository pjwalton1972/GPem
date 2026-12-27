// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import android.text.TextUtils
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileNotFoundException
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

/** A plain cover for a game that has no picture: its name, in its console's colour. */
fun cover(g: Game, size: Int): Bitmap {
    val h = size.toFloat()
    val w = h * 0.75f
    val look = Look.of(g.machine)
    val b = Bitmap.createBitmap(w.toInt(), h.toInt(), Bitmap.Config.ARGB_8888)
    val c = Canvas(b)
    val p = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    p.shader = LinearGradient(0f, 0f, 0f, h, mix(DARK, look.colour, 0.62f), mix(DARK, look.colour, 0.22f), Shader.TileMode.CLAMP)
    c.drawRect(0f, 0f, w, h, p)
    p.shader = null
    p.color = look.colour
    c.drawRect(0f, 0f, w, h * 0.025f, p)
    c.drawRect(0f, h * 0.975f, w, h, p)
    look.draw(c, RectF(w * 0.2f, h * 0.60f, w * 0.8f, h * 0.90f), p)
    // As large as it goes in, without breaking a word
    val t = TextPaint(Paint.ANTI_ALIAS_FLAG).apply { color = Color.WHITE; typeface = Typeface.DEFAULT_BOLD }
    val across = w * 0.84f
    val down = h * 0.46f
    t.textSize = h * 0.115f
    fun laid() = StaticLayout.Builder.obtain(g.title, 0, g.title.length, t, across.toInt()).setAlignment(Layout.Alignment.ALIGN_CENTER)
        .setIncludePad(false).setMaxLines(6).setEllipsize(TextUtils.TruncateAt.END).build()
    while (t.textSize > h * 0.05f && (laid().height > down || g.title.split(' ').any { t.measureText(it) > across })) t.textSize *= 0.92f
    val l = laid()
    c.save()
    c.translate((w - across) / 2, h * 0.08f + (down - l.height) / 2)
    l.draw(c)
    c.restore()
    return b
}

/**
 * Fetches pictures of games from our web site, where tools/console_art.py puts them. For each console there's a list
 * of the games it has them for, which is matched up here: all the site's asked for is the list, and those pictures.
 */
class Pictures(private val from: String, private val m: Machine, private val into: File) {
    class Got(val games: Int, val without: Int, val failed: Int)
    class None : IOException()
    val site get() = runCatching { URL(from).host.removePrefix("www.") }.getOrDefault(from)
    private val there = from.trimEnd('/') + "/" + folder(m.name) + "/"

    /** Fetches those there are for these. Runs until it's done, or it's told to stop. */
    fun get(games: List<Game>, stop: () -> Boolean, said: (Int, Int) -> Unit): Got {
        val list = Titles(String(read("list.txt", 8 shl 20)).lineSequence())
        val jobs = games.distinctBy { it.base }.mapNotNull { g -> list.find(g.base)?.let { g to it } }
        into.mkdirs()
        val done = AtomicInteger()
        val failed = AtomicInteger()
        val pool = Executors.newFixedThreadPool(4)
        for ((g, id) in jobs) pool.execute {
            if (stop()) return@execute
            try {
                val b = read("$id.webp", 4 shl 20)
                val part = File(into, "." + g.base + ".part")
                part.writeBytes(b)
                if (!part.renameTo(File(into, g.base + ".webp"))) throw IOException("couldn't keep it")
            } catch (e: IOException) { failed.incrementAndGet() }
            said(done.incrementAndGet(), jobs.size)
        }
        pool.shutdown()
        while (!pool.awaitTermination(200, TimeUnit.MILLISECONDS)) if (stop()) pool.shutdownNow()
        return Got(done.get() - failed.get(), games.distinctBy { it.base }.size - jobs.size, failed.get())
    }

    private fun read(name: String, most: Int): ByteArray {
        val c = URL(there + name).openConnection() as HttpURLConnection
        c.connectTimeout = 15_000
        c.readTimeout = 20_000
        c.setRequestProperty("User-Agent", "KilobyteConsole")
        try {
            if (c.responseCode == 404) throw if (name == "list.txt") None() else FileNotFoundException(name)
            if (c.responseCode != 200) throw IOException("it answered ${c.responseCode}")
            val out = ByteArrayOutputStream()
            c.inputStream.use { i ->
                val b = ByteArray(16384)
                while (true) { val n = i.read(b); if (n < 0) break; out.write(b, 0, n); if (out.size() > most) throw IOException("it's too big") }
            }
            return out.toByteArray()
        } catch (e: IOException) { c.disconnect(); throw e }
    }

    companion object {
        const val FROM = "https://www.kilobyte-emu.com/console_art/"
        /** What a console's folder is called there. */
        fun folder(name: String) = name.lowercase().replace(Regex("[^a-z0-9]+"), "-").trim('-')
    }
}

/** The names of the games there are pictures for, and finding a game's among them. */
class Titles(lines: Sequence<String>) {
    private val exact = HashMap<String, String>()
    private val loose = HashMap<String, MutableList<Pair<String, String>>>()
    init {
        for (l in lines) {
            val p = l.split('\t')
            if (p.size != 2 || !ID.matches(p[0])) continue
            exact[plain(p[1])] = p[0]
            loose.getOrPut(title(p[1])) { mutableListOf() } += p[1].lowercase() to p[0]
        }
    }

    /** By its whole name; or else by its title, and of those the one that's most like it. */
    fun find(name: String): String? {
        exact[plain(name)]?.let { return it }
        val t = title(name)
        if (t.isEmpty()) return null
        val mine = tags(name)
        return loose[t]?.maxByOrNull { (n, _) ->
            val its = tags(n)
            its.count { it in mine } * 10 + (if (its.any { it in EARLY && it !in mine }) -100 else 0) +
                (if ("world" in its) 4 else if ("usa" in its) 3 else if ("europe" in its) 2 else if ("japan" in its) 1 else 0)
        }?.second
    }

    private companion object {
        val ID = Regex("[0-9a-f]{16}")
        val EARLY = setOf("proto", "beta", "demo", "sample", "pirate", "unl", "aftermarket")
        val SHORT = mapOf("u" to "usa", "e" to "europe", "j" to "japan", "w" to "world", "ue" to "usa", "ju" to "japan")
        fun plain(n: String) = n.lowercase().replace(Regex("[&*/:`<>?\\\\|\"]"), "_")
        fun title(n: String): String {
            val s = n.lowercase().replace('_', ' ').split(Regex("""\s*[(\[]"""), 2)[0].replace(Regex("^(the|a|an) |, (the|a|an)\\b"), "")
            return s.filter { it.isLetterOrDigit() }
        }
        fun tags(n: String) = Regex("""[(\[]([^)\]]*)[)\]]""").findAll(n.lowercase()).flatMap { it.groupValues[1].split(',', ' ') }.map { it.trim() }.map { SHORT[it] ?: it }.filter { it.isNotEmpty() }.toSet()
    }
}
