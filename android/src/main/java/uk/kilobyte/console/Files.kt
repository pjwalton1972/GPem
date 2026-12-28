// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.os.Environment
import java.io.File
import java.io.IOException
import java.util.zip.ZipEntry
import java.util.zip.ZipFile

const val FIRMWARE_SIZE = 512L * 1024

/** Where things are kept: a KilobyteConsole folder on shared storage, easy to reach from a PC. */
class Folders(private val context: Context) {
    val root = File(Environment.getExternalStorageDirectory(), "KilobyteConsole")
    val firmware get() = File(root, "firmware.bin")
    /** The makers' own BIOSes, for those consoles that can use them. */
    val bioses get() = File(root, "bios")
    val eeprom get() = File(root, "eeprom.bin")
    /** Cards with the games' own saves on them; the originals are left alone. */
    val saves get() = File(root, "saves")

    private val states get() = File(root, "states")
    fun state(card: String, slot: Int) = File(states, "$card.$slot.state")
    /** Where a game was left, to carry on from. */
    fun left(card: String) = File(states, "$card.left.state")

    /** How a game looked when it was last left, which stays when it's been carried on with. */
    fun lastLook(name: String) = File(states, "$name.last.png")
    fun lastLook(g: Game) = lastLook(nameOf(g.machine, g.base))
    /** What a game's states are called. */
    fun nameOf(m: Machine, base: String) = if (m.cartridges) "$base.${m.name}" else if (m === Machine.GP2X) "$base.gp2x" else base
    fun keepLook(name: String) { keepScreen(lastLook(name)) }
    /** Keeps what's on the screen as a picture. Returns whether it could. */
    fun keepScreen(to: File) = runCatching {
        val p = Native.picture()
        val b = Bitmap.createBitmap(p, 2, p[0], p[0], p[1], Bitmap.Config.ARGB_8888)
        to.outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) }
    }.getOrDefault(false)

    /** The picture that goes with a state. */
    fun pictureOf(state: File) = File(state.path.removeSuffix(".state") + ".png")
    private val pictures = HashMap<String, Picture>()
    fun picture(state: File): Picture? {
        val f = pictureOf(state)
        val at = f.lastModified()
        if (at == 0L || !state.exists()) return null
        pictures[f.path]?.let { if (it.at == at) return it }
        val b = BitmapFactory.decodeFile(f.path) ?: return null
        if (pictures.size > 30) pictures.clear()
        return Picture(b, at).also { pictures[f.path] = it }
    }
    /** Saves what's on the screen with a state. It isn't a failure if it can't. */
    fun savePicture(state: File) {
        keepScreen(pictureOf(state))
    }

    fun make() {
        // This was GPem at first, with a folder of that name: carry on with it.
        val old = File(Environment.getExternalStorageDirectory(), "GPem")
        if (!root.exists() && old.isDirectory && old.renameTo(root)) list.delete() // where the programs were
        saves.mkdirs()
        states.mkdirs()
    }

    /** Internal storage, then any SD cards. */
    fun volumes(): List<File> {
        val found = context.getExternalFilesDirs(null).filterNotNull().mapNotNull { f ->
            f.path.indexOf("/Android/").takeIf { it > 0 }?.let { File(f.path.substring(0, it)) }
        }
        return (listOf(Environment.getExternalStorageDirectory()) + found).distinct()
    }

    /** All the GP2X programs in storage, zipped or not. Leaves other apps' folders alone. */
    fun findGp2x(stop: () -> Boolean): List<Item> {
        val found = mutableListOf<Item>()
        val until = System.currentTimeMillis() + 20000
        val ours = gp2xSaves("").path.trimEnd('/')
        fun look(dir: File, depth: Int) {
            for (f in dir.listFiles().orEmpty().sortedBy { it.name.lowercase() }) {
                if (stop() || found.size >= 500 || System.currentTimeMillis() > until) return
                if (f.name.startsWith(".")) continue
                if (f.isDirectory) { if (depth < 8 && f.path != ours && !(depth == 0 && f.name == "Android")) look(f, depth + 1) }
                else if (kind(f.path, 0) == Kind.GP2X) found += Item(f.name, Kind.GP2X, f)
                else if (f.name.endsWith(".zip", true)) found += inside(f).filter { it.kind == Kind.GP2X }
            }
        }
        look(root, 1) // ours first
        for (v in volumes()) look(v, 0)
        return found.distinctBy { it.file.path + "\n" + it.entry }.sortedBy { it.name.lowercase() }
    }

    /** Where a file is, short enough to read. */
    fun where(i: Item): String {
        val v = volumes().firstOrNull { i.file.path.startsWith(it.path + "/") }
        val path = if (v == null) i.file.path else i.file.path.removePrefix(v.path + "/")
        return if (i.entry != null) path else path.substringBeforeLast('/', "")
    }

    /** Copies a zip's file out, so that the core can read it. */
    fun extract(zip: File, entry: String): File {
        val name = safeName(entry)
        val out = File(File(context.cacheDir, "card").apply { deleteRecursively(); mkdirs() }, name)
        ZipFile(zip).use { z ->
            val e = z.getEntry(entry) ?: throw IOException("missing from the zip")
            z.getInputStream(e).use { i -> out.outputStream().use { o -> i.copyTo(o, 1 shl 16) } }
        }
        return out
    }

    /** What a GP2X program changes is kept here, apart from its own files. */
    fun gp2xSaves(name: String) = File(File(root, "gp2x"), name)

    /** The GP2X programs found last time, to start the menu with while looking again. */
    private val list get() = File(File(root, "gp2x"), ".programs")
    fun knownGp2x(): List<Item>? = runCatching {
        list.readLines().filter { it.isNotEmpty() }.map { l -> val p = l.split('\t'); val f = File(p[0]); Item((p.getOrNull(1) ?: f.name).substringAfterLast('/'), Kind.GP2X, f, p.getOrNull(1)) }.filter { it.file.exists() }
    }.getOrNull()
    fun rememberGp2x(items: List<Item>) {
        runCatching { list.parentFile?.mkdirs(); list.writeText(items.joinToString("\n") { i -> i.file.path + (i.entry?.let { "\t" + it } ?: "") }) }
    }

    /** GPem's GP2X libraries, menu and instruments, copied out of the app the first time and after each update. */
    fun libraries(): File {
        val dir = File(context.filesDir, "gp2xlib")
        val info = context.packageManager.getPackageInfo(context.packageName, 0)
        val done = File(context.filesDir, "gp2x.done")
        val stamp = info.lastUpdateTime.toString()
        if (runCatching { done.readText() }.getOrNull() == stamp) return dir
        done.delete()
        dir.deleteRecursively()
        menu().deleteRecursively()
        File(context.externalCacheDir ?: context.cacheDir, "gp2x").deleteRecursively() // zips were unpacked there once
        fun copy(from: String, to: File) {
            val inside = context.assets.list(from).orEmpty()
            if (inside.isEmpty()) context.assets.open(from).use { i -> to.outputStream().use { o -> i.copyTo(o, 1 shl 16) } }
            else { to.mkdirs(); for (n in inside) copy("$from/$n", File(to, n)) }
        }
        copy("soft", File(dir, "soft"))
        copy("hard", File(dir, "hard"))
        copy("menu", menu())
        copy("timidity", File(context.filesDir, "gp2xtimidity"))
        done.writeText(stamp)
        return dir
    }
    fun menu() = File(context.filesDir, "gp2xmenu")

    /** A path in words: from the top of the storage it's on. */
    fun short(path: String) = volumes().firstOrNull { path.startsWith(it.path + "/") }?.let { path.removePrefix(it.path + "/") } ?: path

    companion object {
        /** Just the file's name, so that a zip can't write outside our folder. */
        fun safeName(path: String): String {
            val n = path.substringAfterLast('/').substringAfterLast('\\')
            return if (n.isEmpty() || n == "." || n == "..") "card.smc" else n
        }

        fun kind(name: String, size: Long): Kind? = when {
            // A GP32's card, or a Super Nintendo's game, which is always smaller
            name.endsWith(".smc", true) -> if (size < 8L * 1024 * 1024) Kind.MAYBE else Kind.CARD
            name.endsWith(".fxe", true) || name.endsWith(".gxb", true) -> Kind.PROGRAM
            // .gpu is for tools. The autorun ones only start another, at a place on a card.
            // Those in other menus' scripts folders do things to the console, not for us.
            "/$name".contains("/scripts/", true) -> null
            name.endsWith(".gpe", true) || (name.endsWith(".gpu", true) && !name.substringAfterLast('/').equals("autorun.gpu", true)) -> Kind.GP2X
            name.endsWith(".bin", true) && size == FIRMWARE_SIZE -> Kind.FIRMWARE
            name.contains('.') && "." + name.substringAfterLast('.').lowercase() in cartridges -> Kind.CART
            (name.endsWith(".bin", true) || name.endsWith(".rom", true)) && size in 2048..4L * 1024 * 1024 -> Kind.MAYBE
            else -> null
        }

        /** What the consoles that take cartridges call their files. */
        private val cartridges by lazy { Machine.all.filter { it.cartridges }.flatMap { it.extensions }.toSet() }

        /** The cards, programs, cartridges and firmware inside a zip. Anything that only might be one counts if nothing else does. */
        fun inside(zip: File): List<Item> = try {
            ZipFile(zip).use { z ->
                usable(z).mapNotNull { e -> kind(e.name, e.size)?.let { Item(safeName(e.name), it, zip, e.name) } }
                    .sortedBy { it.name.lowercase() }.let { all -> all.filter { it.kind != Kind.MAYBE }.ifEmpty { all } }
            }
        } catch (e: Exception) { emptyList() }

        private fun usable(z: ZipFile): List<ZipEntry> = z.entries().asSequence().filter { e: ZipEntry ->
            !e.isDirectory && !e.name.contains("__MACOSX") && !e.name.substringAfterLast('/').startsWith(".") && !e.name.split('/', '\\').contains("..")
        }.toList()

        /** Why a zip has nothing for us, in words that help. */
        fun whyEmpty(zip: File): String = try {
            ZipFile(zip).use { z ->
                val names = usable(z).map { it.name.lowercase() }
                when {
                    names.any { it.endsWith(".bin") } -> "The .bin in that zip isn't the right size for a cartridge or a GP32 firmware"
                    names.any { it.endsWith(".zip") } -> "There's another zip inside that one: unpack it first"
                    else -> "Nothing in that zip is for any of the consoles here"
                }
            }
        } catch (e: Exception) { "Couldn't read that zip: it may be damaged or only partly copied" }
    }

    /**
     * Makes a card from a program, or from a whole zip of one: programs often need the files
     * that came with them. A zip laid out like a card keeps its folders; anything else goes in GAME.
     */
    fun cardFrom(item: Item): File? {
        val dir = File(context.cacheDir, "card").apply { deleteRecursively(); mkdirs() }
        val names = mutableListOf("AUTORUN.GPM")
        val files = mutableListOf("")
        if (item.kind == Kind.PROGRAM && item.entry == null) {
            names += "GAME/" + item.name
            files += item.file.path
        } else ZipFile(item.file).use { z ->
            val entries = usable(z)
            // One folder around everything is just how it was zipped.
            val tops = entries.map { it.name.substringBefore('/', "") }.distinct()
            val wrap = tops.singleOrNull()?.takeIf { it.isNotEmpty() && it.uppercase() !in CARD_FOLDERS }?.let { "$it/" } ?: ""
            val asCard = entries.any { it.name.removePrefix(wrap).substringBefore('/', "").uppercase() in CARD_FOLDERS }
            for ((i, e) in entries.withIndex()) {
                val f = File(dir, "$i")
                z.getInputStream(e).use { s -> f.outputStream().use { o -> s.copyTo(o, 1 shl 16) } }
                names += (if (asCard) "" else "GAME/") + e.name.removePrefix(wrap)
                files += f.path
            }
        }
        val card = File(dir, "card.smc")
        return if (Native.makeCard(names.toTypedArray(), files.toTypedArray(), card.path)) card else null
    }
}

private val CARD_FOLDERS = setOf("GAME", "GPMM", "GPETC", "GPSYS", "MP3")

class Picture(val bitmap: Bitmap, val at: Long)

/** A console. */
class Machine(val name: String, val extensions: List<String>, val about: String, val bios: String, val cartridges: Boolean, buttons: String = "",
              /** About its maker's own BIOS, if it can use that. */ val more: String = "", /** It has a menu of its own, with nothing in it. */ val alone: Boolean = false) {
    /** Whether a file is for it, or could be. */
    fun takes(kind: Kind, file: String) = when (kind) {
        Kind.ZIP -> true
        Kind.CARD, Kind.PROGRAM, Kind.FIRMWARE -> this === GP32
        Kind.GP2X -> this === GP2X
        Kind.CART -> cartridges && "." + file.substringAfterLast('.').lowercase() in extensions
        Kind.MAYBE -> cartridges
        else -> false
    }

    /** What it calls its buttons, where that isn't what we do. */
    val names = Gp.named(buttons)

    companion object {
        val GP32 = Machine("GP32", listOf(".smc", ".fxe", ".gxb"), "GamePark, 2001", "", false)
        val GP2X = Machine("GP2X", listOf(".gpe"), "GamePark Holdings, 2005", "None needed: Kilobyte Console stands in for its Linux", false)
        /** Oldest first. */
        val all by lazy {
            (Native.consoles().map { it.split('\t') }.map { Machine(it[0], it[1].trim().split(' '), it[2], it[3], true, it[4], it[5], it[6] == "1") } + GP32 + GP2X).sortedBy { it.about.takeLast(4) }
        }
        fun named(name: String?) = all.firstOrNull { it.name == name }
    }
}

enum class Kind { UP, FOLDER, ZIP, CARD, PROGRAM, FIRMWARE, GP2X, MENU, CART, MAYBE }

class Item(val name: String, val kind: Kind, val file: File, val entry: String? = null)
