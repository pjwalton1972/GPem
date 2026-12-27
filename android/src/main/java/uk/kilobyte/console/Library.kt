// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.content.SharedPreferences
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Handler
import android.util.LruCache
import java.io.File
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors

/** A game on the shelf. Its name's what's before any brackets, and what was in them is told apart. */
class Game(val machine: Machine, val item: Item, val at: Long = 0) {
    val base = item.name.substringBeforeLast('.')
    val title: String
    val tags: String
    init {
        val cut = Regex("""\s*[(\[]""").find(base)?.range?.first?.takeIf { it > 0 } ?: base.length
        title = base.substring(0, cut).replace('_', ' ').trim().ifEmpty { base }
        tags = Regex("""[(\[]([^)\]]*)[)\]]""").findAll(base.substring(cut)).joinToString(", ") { it.groupValues[1] }
    }
    val key get() = machine.name + "\n" + item.file.path + "\n" + (item.entry ?: "")
}

/** Each console's games, and those played lately. */
class Library(private val prefs: SharedPreferences, private val folders: Folders, private val handler: Handler) {
    private val found = ConcurrentHashMap<String, List<Game>>()
    private val places = ConcurrentHashMap<String, String>() // where they were found, in words
    private val worker = Executors.newSingleThreadExecutor()
    private var looked = 0L
    private val lately = HashMap<String, Long>()
    /** Told on the main thread that a console's games are known, or have changed. */
    var onFound: (Machine) -> Unit = {}

    fun games(m: Machine): List<Game>? = found[m.name]
    fun place(m: Machine) = places[m.name] ?: ""

    /** Looks for this console's, each time it's turned to; and then every one's, though not again for a minute. */
    fun look(first: Machine?, now: Boolean = false) {
        val time = System.currentTimeMillis()
        val all = now || time - looked > 60_000
        val soon = !now && first != null && time - (lately[first.name] ?: 0) < 3_000
        if (first != null) lately[first.name] = time
        if (!all && (first == null || soon)) return
        if (all) looked = time
        worker.execute {
            val tops = tops()
            for (m in listOfNotNull(first) + if (all) Machine.all.filter { it !== first } else emptyList()) {
                val games = runCatching { find(m, tops) }.getOrDefault(emptyList())
                val had = found.put(m.name, games)
                if (had == null || had.map { it.key } != games.map { it.key }) handler.post { onFound(m) }
            }
        }
    }

    /** Folders that could hold one for each console, by their names in small letters. */
    private fun tops(): Map<String, File> {
        val all = HashMap<String, File>()
        fun add(dir: File) = dir.listFiles()?.forEach { if (it.isDirectory && !it.name.startsWith(".")) all.putIfAbsent(it.name.lowercase(), it) }
        for (v in listOf(folders.root) + folders.volumes()) {
            for (d in v.listFiles().orEmpty()) if (d.isDirectory && d.name.lowercase() in listOf("roms", "games", "emulation")) { add(d); add(File(d, "roms")) }
        }
        return all
    }

    /** The folder chosen for it; or one that's named as other apps name them; or else the last that was looked in. */
    private fun folder(m: Machine, tops: Map<String, File>): Pair<File, Int>? {
        fun kept(key: String) = prefs.getString("$key ${m.name}", null)?.let { File(it) }?.takeIf { it.isDirectory }
        kept("games")?.let { return it to 5 }
        for (n in Look.of(m).folders + m.name.lowercase()) tops[n]?.let { return it to 5 }
        return kept("folder")?.let { it to 1 }
    }

    private fun find(m: Machine, tops: Map<String, File>): List<Game> {
        places.remove(m.name)
        val games = mutableListOf<Game>()
        folder(m, tops)?.let { (top, depth) ->
            places[m.name] = folders.short(top.path)
            val until = System.currentTimeMillis() + 8000
            fun look(dir: File, left: Int) {
                for (f in dir.listFiles().orEmpty()) {
                    if (games.size >= 5000 || System.currentTimeMillis() > until) return
                    if (f.name.startsWith(".")) continue
                    if (f.isDirectory) { if (left > 1 && !(dir == folders.root && f.name in OURS)) look(f, left - 1); continue }
                    val kind = if (f.name.endsWith(".zip", true)) Kind.ZIP else Folders.kind(f.name, f.length()) ?: continue
                    if (kind != Kind.FIRMWARE && m.takes(kind, f.name)) games += Game(m, Item(f.name, kind, f))
                }
            }
            look(top, depth)
        }
        if (m === Machine.GP2X) folders.knownGp2x()?.forEach { games += Game(m, it) }
        return games.distinctBy { it.key }.sortedWith(compareBy({ it.title.lowercase() }, { it.base }))
    }

    // Played lately, on any console: the last first

    fun recent(): List<Game> = prefs.getString("recent", "")!!.lines().mapNotNull { l ->
        val p = l.split('\t')
        val m = Machine.named(p[0])
        if (p.size != 6 || m == null) null
        else Game(m, Item(p[2], runCatching { Kind.valueOf(p[1]) }.getOrDefault(Kind.CART), File(p[3]), p[4].ifEmpty { null }), p[5].toLongOrNull() ?: 0)
    }.filter { it.item.file.exists() }

    fun played(m: Machine, i: Item) {
        val g = Game(m, i, System.currentTimeMillis())
        val all = (listOf(g) + recent().filter { it.key != g.key }).take(24)
        prefs.edit().putString("recent", all.joinToString("\n") { x -> listOf(x.machine.name, x.item.kind.name, x.item.name, x.item.file.path, x.item.entry ?: "", x.at.toString()).joinToString("\t") }).apply()
    }

    private companion object { val OURS = setOf("saves", "states", "bios", "art") }
}

/**
 * Pictures of games, from this device: our own art folder, those beside the games, and those that ES-DE and RetroArch
 * have fetched; then those we've fetched ourselves. Failing those, how the game looked when it was last left; or a plain
 * cover, with its name on.
 */
class Art(private val folders: Folders, private val handler: Handler) {
    private val worker = Executors.newSingleThreadExecutor()
    private val kept = object : LruCache<String, Bitmap>(24 * 1024) { override fun sizeOf(key: String, value: Bitmap) = value.byteCount / 1024 }
    private val none = ConcurrentHashMap.newKeySet<String>()
    private val lists = HashMap<String, Map<String, File>>()

    /** Forgets what wasn't there, as it may be now. */
    fun fresh() { none.clear(); kept.evictAll(); worker.execute { lists.clear() } }

    fun now(g: Game, size: Int): Bitmap? = kept[g.key + size]
    fun get(g: Game, size: Int, then: (Bitmap?) -> Unit) {
        val key = g.key + size
        kept[key]?.let { then(it); return }
        if (key in none) { then(null); return }
        worker.execute {
            val b = runCatching { (find(g) ?: folders.lastLook(g).takeIf { it.exists() })?.let { load(it, size) } }.getOrNull() ?: runCatching { cover(g, size) }.getOrNull()
            handler.post { if (b != null) kept.put(key, b) else none.add(key); then(b) }
        }
    }

    /** Which of these there's no picture of yet, but for how they last looked. */
    fun lacking(all: List<Game>, then: (List<Game>) -> Unit) = worker.execute { lists.clear(); val l = all.filter { runCatching { find(it) }.getOrNull() == null }; handler.post { then(l) } }

    /** Where a picture that's been chosen for a game goes: a zip with just the one game in it has its picture by the zip's name, as it's that on the shelf. */
    fun chosen(g: Game) = File(File(folders.root, "art/chosen/${g.machine.name}"), (if (g.item.entry != null && Folders.inside(g.item.file).size == 1) g.item.file.nameWithoutExtension else g.base) + ".png")
    fun fetched(m: Machine) = File(folders.root, "art/fetched/${m.name}")

    private fun list(dir: File): Map<String, File> = lists.getOrPut(dir.path) {
        dir.listFiles().orEmpty().filter { it.isFile && it.extension.lowercase() in listOf("png", "jpg", "jpeg", "webp") && !it.name.startsWith(".") }.associateBy { it.nameWithoutExtension.lowercase() }
    }

    private fun find(g: Game): File? = find(g, g.base.lowercase()) ?: if (g.item.entry != null) find(g, g.item.file.nameWithoutExtension.lowercase()) else null
    private fun find(g: Game, name: String): File? {
        val look = Look.of(g.machine)
        list(File(folders.root, "art/chosen/${g.machine.name}"))[name]?.let { return it }
        // RetroArch can't have these in a name
        val theirs = name.replace(Regex("[&*/:`<>?\\\\|\"]"), "_")
        list(File(File(folders.root, "art"), g.machine.name))[name]?.let { return it }
        val beside = g.item.file.parentFile
        if (beside != null) for (d in listOf(beside, File(beside, "images"), File(beside, "media/images"), File(beside, "media/covers"))) {
            val l = list(d)
            (l[name] ?: l["$name-image"] ?: l["$name-boxart"])?.let { return it }
        }
        for (v in folders.volumes()) {
            for (n in look.folders) for (k in listOf("covers", "miximages", "screenshots", "titlescreens"))
                list(File(v, "ES-DE/downloaded_media/$n/$k"))[name]?.let { return it }
            for (k in listOf("Named_Boxarts", "Named_Snaps", "Named_Titles"))
                list(File(v, "RetroArch/thumbnails/${look.pictures}/$k"))[theirs]?.let { return it }
        }
        return list(fetched(g.machine))[name]
    }

    private fun load(f: File, size: Int): Bitmap? {
        val o = BitmapFactory.Options().apply { inJustDecodeBounds = true }
        BitmapFactory.decodeFile(f.path, o)
        if (o.outWidth <= 0) return null
        o.inSampleSize = 1
        while (maxOf(o.outWidth, o.outHeight) / (o.inSampleSize * 2) >= size) o.inSampleSize *= 2
        o.inJustDecodeBounds = false
        return BitmapFactory.decodeFile(f.path, o)
    }
}
