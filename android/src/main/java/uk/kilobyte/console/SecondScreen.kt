// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.app.Presentation
import android.content.Context
import android.os.Bundle
import android.view.Display
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View

/** Shows the game on a dual-screen handheld's other display; button presses there go back to the activity. */
class SecondScreen(
    outer: Context,
    display: Display,
    private val content: View,
    private val keys: (KeyEvent) -> Boolean,
    private val motion: (MotionEvent) -> Boolean,
) : Presentation(outer, display, android.R.style.Theme_Material_NoActionBar_Fullscreen) {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(content)
        window?.let { hideSystemUi(it) }
    }
    override fun dispatchKeyEvent(event: KeyEvent) = keys(event) || super.dispatchKeyEvent(event)
    override fun dispatchGenericMotionEvent(ev: MotionEvent) = motion(ev) || super.dispatchGenericMotionEvent(ev)
}
