// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.os.Handler

/**
 * The same shortcuts for every console, all with Select held. No other button is ever one by
 * itself. Select goes to the game as soon as it's clear that it's meant for the game: when it's let go,
 * when it's been held a while, or when it's with a button that isn't a shortcut.
 */
class Shortcuts(private val handler: Handler, private val select: (Boolean) -> Unit, private val act: (Act, Boolean) -> Unit) {
    enum class Act { MENU, SAVE, LOAD, SLOT_DOWN, SLOT_UP, FAST, REWIND, SHELF, SWAP }
    enum class With(val act: Act) { START(Act.MENU), R1(Act.SAVE), L1(Act.LOAD), LEFT(Act.SLOT_DOWN), RIGHT(Act.SLOT_UP), R2(Act.FAST), L2(Act.REWIND), UP(Act.SHELF), DOWN(Act.SWAP) }

    private var held = false // Select
    private var sent = false // to the game
    private var used = false // for a shortcut
    private val on = mutableSetOf<With>()
    private val late = Runnable { if (held && !used) send(true) }
    private val lift = Runnable { if (!held) send(false) }

    private fun send(down: Boolean) { if (sent != down) { sent = down; select(down) } }

    fun select(down: Boolean) {
        if (down == held) return
        held = down
        handler.removeCallbacks(late)
        handler.removeCallbacks(lift)
        if (down) {
            send(false)
            used = false
            handler.postDelayed(late, 300)
        } else {
            for (w in on.toList()) if (w == With.R2 || w == With.L2) act(w.act, false)
            if (!sent && !used) { send(true); handler.postDelayed(lift, 80) } else send(false)
        }
    }

    /** A button that's a shortcut with Select. Returns whether it was one now, so not for the game. */
    fun press(w: With, down: Boolean): Boolean {
        if (!down) {
            if (!on.remove(w)) return false
            if (held && (w == With.R2 || w == With.L2)) act(w.act, false)
            return true
        }
        if (w in on) return true
        if (!held) return false
        on += w
        used = true
        send(false)
        act(w.act, true)
        return true
    }

    /** Some other button, for the game: then so is Select. */
    fun other() { if (held && !used) send(true) }

    fun clear() {
        handler.removeCallbacks(late)
        handler.removeCallbacks(lift)
        held = false
        used = false
        on.clear()
        send(false)
    }
}
