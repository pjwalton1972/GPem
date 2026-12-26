// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.gpem

import android.view.Surface

/** The emulator core (native.cpp). */
object Native {
    init { System.loadLibrary("gpem") }

    external fun loadFirmware(path: String): Boolean
    external fun makeCard(names: Array<String>, files: Array<String>, out: String): Boolean
    external fun loadEeprom(path: String)
    external fun insertCard(path: String, savePath: String): Boolean
    external fun removeCard()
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
    external fun saveState(path: String): Boolean
    /** 0 or 1: loaded, on GPem's firmware or the original; -1 needs another firmware; -2 no good. */
    external fun loadState(path: String): Int
    external fun setRunning(on: Boolean)
    external fun setSurface(surface: Surface?)
    external fun setScale(k: Int)
    external fun setButtons(buttons: Int)
    /** The GP2X's touchscreen, in its pixels; x is -1 when nothing's touching it. */
    external fun setTouch(x: Int, y: Int)
    /** Whether the program running reads the touchscreen. */
    external fun usesTouch(): Boolean
    external fun setFast(on: Boolean)
    external fun save(): Boolean
    external fun fps(): Float
    external fun frameMs(): Float
}

/** The GP32's buttons, as the core numbers them. */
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
}
