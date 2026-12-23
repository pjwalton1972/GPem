// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.gpem

import android.content.Context
import android.os.Environment
import java.io.File
import java.io.IOException
import java.util.zip.ZipEntry
import java.util.zip.ZipFile

const val FIRMWARE_SIZE = 512L * 1024

/** Where GPem keeps things: a GPem folder on shared storage, easy to reach from a PC. */
class Folders(private val context: Context) {
    val root = File(Environment.getExternalStorageDirectory(), "GPem")
    val firmware get() = File(root, "firmware.bin")
    val eeprom get() = File(root, "eeprom.bin")
    /** Cards with the games' own saves on them; the originals are left alone. */
    val saves get() = File(root, "saves")

    fun make() { saves.mkdirs() }

    /** Internal storage, then any SD cards. */
    fun volumes(): List<File> {
        val found = context.getExternalFilesDirs(null).filterNotNull().mapNotNull { f ->
            f.path.indexOf("/Android/").takeIf { it > 0 }?.let { File(f.path.substring(0, it)) }
        }
        return (listOf(Environment.getExternalStorageDirectory()) + found).distinct()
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

    companion object {
        /** Just the file's name, so that a zip can't write outside our folder. */
        fun safeName(path: String): String {
            val n = path.substringAfterLast('/').substringAfterLast('\\')
            return if (n.isEmpty() || n == "." || n == "..") "card.smc" else n
        }

        fun kind(name: String, size: Long): Kind? = when {
            name.endsWith(".smc", true) -> Kind.CARD
            name.endsWith(".bin", true) && size == FIRMWARE_SIZE -> Kind.FIRMWARE
            else -> null
        }

        /** Why a zip has nothing for us, in words that help. */
        fun whyEmpty(zip: File): String = try {
            ZipFile(zip).use { z ->
                val names = z.entries().asSequence().filter { !it.isDirectory }.map { it.name.lowercase() }.toList()
                when {
                    names.any { it.endsWith(".fxe") || it.endsWith(".gxb") } ->
                        "That zip holds a GP32 program (.fxe), not a ROM. GPem needs a firmware dump, a 512 KB .bin file, or a game card, an .smc file"
                    names.any { it.endsWith(".bin") } -> "The .bin in that zip isn't 512 KB, so it isn't a whole GP32 firmware"
                    names.any { it.endsWith(".zip") } -> "There's another zip inside that one: unpack it first"
                    else -> "No GP32 card (.smc) or firmware (.bin) in that zip"
                }
            }
        } catch (e: Exception) { "Couldn't read that zip: it may be damaged or only partly copied" }

        /** The cards and firmware inside a zip. */
        fun inside(zip: File): List<Item> = try {
            ZipFile(zip).use { z ->
                z.entries().asSequence().filter { e: ZipEntry -> !e.isDirectory && !e.name.contains("__MACOSX") }
                    .mapNotNull { e -> kind(e.name, e.size)?.let { Item(safeName(e.name), it, zip, e.name) } }
                    .sortedBy { it.name.lowercase() }.toList()
            }
        } catch (e: Exception) { emptyList() }
    }
}

enum class Kind { UP, FOLDER, ZIP, CARD, FIRMWARE }

class Item(val name: String, val kind: Kind, val file: File, val entry: String? = null)
