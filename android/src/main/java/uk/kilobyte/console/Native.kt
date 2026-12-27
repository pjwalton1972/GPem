// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.view.Surface

/** The emulator core (native.cpp). */
object Native {
    init { System.loadLibrary("gpem") }

    external fun loadFirmware(path: String): Boolean
    external fun makeCard(names: Array<String>, files: Array<String>, out: String): Boolean
    external fun loadEeprom(path: String)
    external fun insertCard(path: String, savePath: String): Boolean
    external fun removeCard()
    /** Whether the card has one of GamePark's own games on it, and there's no GamePark firmware to run it with. */
    external fun needsFirmware(): Boolean
    /** The consoles that take cartridges: each one's name, its files' extensions with a space after each, who made it, about its BIOS, what it calls its buttons, about its maker's own BIOS, and 1 if it's something with nothing in it, with tabs between. */
    external fun consoles(): Array<String>
    /** Puts in a cartridge and switches on. Likely is the console chosen, for files that nothing else tells of. Returns the console's name; or nothing, and changes nothing, if it's for none of them. With no path, it's the likely one by itself. */
    external fun startCart(path: String, name: String, likely: String, saves: String): String
    /** What it calls its buttons with this in it: as "L Option 1,START Pause". */
    external fun names(): String
    /** Whether the console's motor is on: 0 or 1, or -1 if it hasn't one. */
    external fun rumble(): Int
    /** Takes out whatever's in, and leaves the screen dark. */
    external fun blank()
    /** A maker's own BIOS, or a part of one, which games started from then on use. Returns the console it's for, or nothing. */
    external fun giveBios(path: String): String
    /** Whether all of it's there. */
    external fun hasBios(console: String): Boolean
    external fun preferBios(console: String, theirs: Boolean)
    external fun isCart(path: String, name: String): Boolean
    /** The screen's width and height, and the buttons there are (see Gp). */
    external fun shape(): IntArray
    external fun reset(firmware: Int, year: Int, month: Int, day: Int, hour: Int, minute: Int, second: Int, holdB: Int): Boolean
    /** Entry: of the program, if the file's a zip; or else nothing. */
    external fun startGp2x(file: String, entry: String, saves: String, libraries: String): Boolean
    external fun startMenu(files: Array<String>, entries: Array<String>, saves: String, libraries: String, menu: String): Boolean
    /** Why the last program the menu started didn't last, and a folder to put what it lacked in. Said once. */
    external fun takeNotice(): Array<String>
    /** What the GP32's wireless link has to say, once; or nothing. */
    external fun takeNews(): String
    external fun missingFolder(): String
    /** Whether to translate programs to the device's own code. Returns whether it is now. */
    external fun setRecompiler(on: Boolean): Boolean
    external fun gp2xRunning(): Boolean
    /** The last thing that went wrong in a GP2X program, or nothing. */
    external fun problem(): String
    /** The last few lines a GP2X program printed. */
    external fun lastWords(): String
    external fun missingFiles(): String
    /** What's on its screen: the width, the height, and then the dots. */
    external fun picture(): IntArray
    external fun saveState(path: String): Boolean
    /** 0 or 1: loaded, on GPem's firmware or the original; -1 needs another firmware; -2 no good; -3 for another game. */
    external fun loadState(path: String): Int
    external fun setRunning(on: Boolean)
    external fun setSurface(surface: Surface?)
    external fun setScale(k: Int)
    external fun setButtons(buttons: Int)
    /** How many can play on what's in it. */
    external fun players(): Int
    external fun setSecond(there: Boolean, buttons: Int)
    /** The console's touchscreen, in its pixels; x is -1 when nothing's touching it. */
    external fun setTouch(x: Int, y: Int)
    /** Whether there's one, or whether the GP2X program running reads it. */
    external fun usesTouch(): Boolean
    external fun setFast(on: Boolean)
    /** Runs back through the last while of play, for as long as it's on. */
    external fun setRewind(on: Boolean)
    external fun save(): Boolean
    external fun fps(): Float
    external fun frameMs(): Float
}

/** The buttons, as the core numbers them. */
object Gp {
    const val LEFT = 1
    const val DOWN = 2
    const val RIGHT = 4
    const val UP = 8
    const val L = 0x10
    const val B = 0x20
    const val A = 0x40
    const val R = 0x80
    const val START = 0x100
    const val SELECT = 0x200
    // The GP2X has these too
    const val X = 0x400
    const val Y = 0x800
    const val STICK = 0x1000
    const val VOLUP = 0x2000
    const val VOLDOWN = 0x4000
    // A keypad's, on each of the ColecoVision's controllers: 0 to 9, * and #
    const val KEY0 = 0x10000
    const val KEYS = 0xFFF0000
    const val STAR = KEY0 shl 10
    const val HASH = KEY0 shl 11
    /** As they're set out: each one's name, and its button. */
    val keypad = "123456789*0#".map { it.toString() to (when (it) { '*' -> STAR; '#' -> HASH; else -> KEY0 shl (it - '0') }) }

    private val words = mapOf("L" to L, "R" to R, "A" to A, "B" to B, "X" to X, "Y" to Y, "START" to START, "SELECT" to SELECT)
    /** From the core's list of what a console calls them. */
    fun named(s: String) = s.split(',').mapNotNull { n -> words[n.substringBefore(' ')]?.let { it to n.substringAfter(' ') } }.toMap()
}
