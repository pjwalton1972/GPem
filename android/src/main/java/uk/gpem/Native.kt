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
    external fun reset(firmware: Int, year: Int, month: Int, day: Int, hour: Int, minute: Int, second: Int, holdB: Int): Boolean
    external fun saveState(path: String): Boolean
    /** 0 or 1: loaded, on GPem's firmware or the original; -1 needs another firmware; -2 no good. */
    external fun loadState(path: String): Int
    external fun setRunning(on: Boolean)
    external fun setSurface(surface: Surface?)
    external fun setScale(k: Int)
    external fun setButtons(buttons: Int)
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
}
