// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.console

import android.Manifest
import android.app.Activity
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.Rect
import android.hardware.display.DisplayManager
import android.hardware.input.InputManager
import android.net.Uri
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Bundle
import android.os.Environment
import android.os.Handler
import android.os.Looper
import android.os.VibrationEffect
import android.os.Vibrator
import android.provider.OpenableColumns
import android.provider.Settings
import android.util.DisplayMetrics
import android.view.Display
import android.view.ViewGroup
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.Window
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.TextView
import android.widget.Toast
import java.io.File
import java.text.DateFormat
import java.util.Calendar
import java.util.Date
import java.util.Locale
import java.util.concurrent.Callable
import java.util.concurrent.Executors
import kotlin.concurrent.thread
import kotlin.math.hypot

@Suppress("DEPRECATION") // the flags work on every version we support
fun hideSystemUi(w: Window) {
    w.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_FULLSCREEN or
        View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
        View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
}

const val SLOTS = 5
/** The consoles' buttons, by name. */
private val BUTTONS = listOf("A" to Gp.A, "B" to Gp.B, "X" to Gp.X, "Y" to Gp.Y, "L" to Gp.L, "R" to Gp.R, "Start" to Gp.START, "Select" to Gp.SELECT,
    "Up" to Gp.UP, "Down" to Gp.DOWN, "Left" to Gp.LEFT, "Right" to Gp.RIGHT, "Stick, pressed" to Gp.STICK, "Volume up" to Gp.VOLUP, "Volume down" to Gp.VOLDOWN) + Gp.keypad.map { (s, bit) -> "Key $s" to bit }

class MainActivity : Activity() {
    private lateinit var prefs: SharedPreferences
    private lateinit var folders: Folders
    private lateinit var root: FrameLayout
    private lateinit var screen: GameScreen
    private lateinit var controls: TouchControls
    private lateinit var panel: ListPanel
    private var canRecompile = false
    private lateinit var speed: TextView
    private lateinit var empty: Hero          // in the game's place, when there isn't one
    private lateinit var shelf: Shelf         // the consoles and their games
    private lateinit var library: Library
    private lateinit var art: Art
    private lateinit var side: SidePanel      // for the other screen, when there are two
    private lateinit var gameBox: FrameLayout // the game's screen then
    private lateinit var sideBox: FrameLayout // and the other
    private val handler = Handler(Looper.getMainLooper())

    private var second: SecondScreen? = null
    private var resumed = false
    private var haveOriginal = false // a GamePark firmware is installed
    private var usingOriginal = false
    private var switchedOn = false
    private var started = false      // storage is open and the console set up
    private var busy = false         // copying a card in
    private var card = ""            // name of the card inserted
    private var gp2x: Item? = null   // the GP2X program running, if one is
    private var cart: Item? = null   // or the cartridge
    private var system: Machine? = null // the console chosen; none until the first time
    private var told = false         // that it has finished
    private var pendingOpen: Intent? = null
    private var panelBack: () -> Unit = {}

    private var touchButtons = 0
    private var keyButtons = 0
    private var stickButtons = 0
    private var heldFast = false
    private val shortcuts = Shortcuts(handler, { down -> keyButtons = if (down) keyButtons or Gp.SELECT else keyButtons and Gp.SELECT.inv(); sendButtons() }, ::shortcut)
    private var menuFast = false
    private var buttonsRow = 0       // where that is in the menu
    private var keyTap = 0           // a key of the console's own keypad, chosen from the menu
    private var menuStick = 0        // which way the stick is held, in the menu

    private var padSeen = false

    // ------------------------------------------------------------ life cycle

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        prefs = getSharedPreferences("settings", Context.MODE_PRIVATE)
        canRecompile = Native.setRecompiler(true)
        if (!prefs.getBoolean("recompiler", true)) Native.setRecompiler(false)
        folders = Folders(this)
        Look.start(resources)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        root = FrameLayout(this)
        root.setBackgroundColor(Color.BLACK)
        controls = TouchControls(this, { touchButtons = it; sendButtons() }, { openMenu() }, { openShelf() }, { padSeen = false; updateControls() }, ::touchGame)
        screen = GameScreen(this) { arrange() }
        screen.fit = runCatching { Fit.valueOf(prefs.getString("fit", "")!!) }.getOrDefault(Fit.SHARP)
        speed = TextView(this).apply {
            setTextColor(0xFFFFB43A.toInt())
            setShadowLayer(3f, 1f, 1f, Color.BLACK)
            textSize = 13f
            setPadding(12, 4, 12, 4)
        }
        art = Art(folders, handler)
        library = Library(prefs, folders, handler)
        library.onFound = { if (it === shelf.machine) fillShelf(true) else shelf.recount() }
        empty = Hero(this, art).apply { visibility = View.GONE }
        shelf = Shelf(this, art, shelved)
        panel = ListPanel(this) { panelBack() }
        panel.visibility = View.GONE
        side = SidePanel(this, does, controls)
        gameBox = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        sideBox = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        oneScreen()
        controls.addOnLayoutChangeListener { _, _, _, _, _, _, _, _, _ -> arrange() }
        root.setOnApplyWindowInsetsListener { _, insets ->
            val c = insets.displayCutout
            cutout = if (c == null) Rect() else Rect(c.safeInsetLeft, c.safeInsetTop, c.safeInsetRight, c.safeInsetBottom)
            keepClear()
            insets
        }
        // Something must hold the focus even in touch mode, or Android swallows the first
        // D-pad press after each touch while it looks for something to focus.
        root.isFocusable = true
        root.isFocusableInTouchMode = true
        root.defaultFocusHighlightEnabled = false
        setContentView(root)
        root.requestFocus()
        hideSystemUi(window)
        updateControls()
        if (intent?.action == Intent.ACTION_VIEW && savedInstanceState == null) pendingOpen = intent
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        if (intent.action == Intent.ACTION_VIEW) { pendingOpen = intent; if (started && resumed) openPending() }
    }

    override fun onStart() {
        super.onStart()
        displays().registerDisplayListener(displayListener, handler)
    }

    override fun onStop() {
        displays().unregisterDisplayListener(displayListener)
        handler.removeCallbacks(screenCheck)
        if (second != null) oneScreen() // the other screen is someone else's now
        super.onStop()
    }

    override fun onResume() {
        super.onResume()
        resumed = true
        hideSystemUi(window)
        placeScreen()
        if (!allowed()) askForStorage() else if (!started) start() else { forgetPlace(); openPending(); updateRunning() }
        handler.removeCallbacks(tick)
        handler.post(tick)
        handler.removeCallbacks(motor)
        handler.post(motor)
    }

    override fun onPause() {
        resumed = false
        handler.removeCallbacks(tick)
        handler.removeCallbacks(motor)
        motor.stop()
        listen(false)
        releaseAll()
        updateRunning()
        if (started) { save(); if (!busy) keepPlace() }
        super.onPause()
    }

    override fun onDestroy() {
        getSystemService(InputManager::class.java)?.unregisterInputDeviceListener(padWatch)
        second?.dismiss()
        second = null
        super.onDestroy()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) hideSystemUi(window)
    }

    private val tick = object : Runnable {
        var n = 0
        override fun run() {
            handler.postDelayed(this, 1000)
            speed.visibility = if (prefs.getBoolean("speed", false) && panel.visibility != View.VISIBLE) View.VISIBLE else View.GONE
            speed.text = speedText()
            tellSide()
            // Games write to the card as you play: keep up with them, off the main thread.
            if (started && ++n % 10 == 0) thread { Native.save() }
            Native.takeNews().let { if (it.isNotEmpty()) { toast(it); listen(true) } }
            if (gp2x?.kind == Kind.MENU && !busy && !shelfOn && panel.visibility != View.VISIBLE) notice()
            if (gp2x != null && !told && !busy && !shelfOn && panel.visibility != View.VISIBLE && !Native.gp2xRunning()) finished()
        }
    }

    /** Shakes the device when a console's motor is on. */
    private val motor = object : Runnable {
        private var on = false
        private val vibrator by lazy { getSystemService(Vibrator::class.java) }
        override fun run() {
            val now = if (started && !shelfOn && panel.visibility != View.VISIBLE) Native.rumble() else 0
            handler.postDelayed(this, if (now < 0) 500 else 16)
            if (now == 1 && !on && prefs.getBoolean("rumble", true)) {
                on = true
                vibrator?.vibrate(VibrationEffect.createOneShot(5000, VibrationEffect.DEFAULT_AMPLITUDE)) // until it's stopped
            } else if (now != 1) stop()
        }
        fun stop() {
            if (on) vibrator?.cancel()
            on = false
        }
    }

    private fun speedText(): String {
        val ms = Native.frameMs()
        return String.format(Locale.UK, "%.0f fps, %.1f ms a frame (%.0f%% of the time)", Native.fps(), ms, ms * 6)
    }

    private fun save() {
        if (!Native.save()) toast("Couldn't write the saves in ${folders.saves}")
    }

    private fun updateRunning() {
        Native.setRunning(resumed && !busy && panel.visibility != View.VISIBLE && !shelfOn && switchedOn)
        empty.visibility = if (started && !switchedOn) View.VISIBLE else View.GONE
    }

    /** Wi-Fi saves power by ignoring messages that are for everyone, which is how consoles find each other. */
    private var everyone: WifiManager.MulticastLock? = null
    private fun listen(on: Boolean) {
        if (on && everyone == null) everyone = runCatching { (applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager).createMulticastLock("KilobyteConsole").apply { setReferenceCounted(false); acquire() } }.getOrNull()
        else if (!on) { everyone?.release(); everyone = null }
    }

    private fun toast(s: String) = Toast.makeText(this, s, Toast.LENGTH_LONG).show()

    // ------------------------------------------------------------ storage

    private fun allowed() = if (Build.VERSION.SDK_INT >= 30) Environment.isExternalStorageManager()
        else checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    private fun askForStorage() {
        panelBack = { finish() }
        showPanel("Welcome to Kilobyte Console", "It opens your games from this device's storage, and keeps their saves in a KilobyteConsole folder there. It needs your permission to do that.", listOf(
            Row("Allow access to files") {
                if (Build.VERSION.SDK_INT >= 30) {
                    val ours = Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:$packageName"))
                    try { startActivity(ours) } catch (e: Exception) {
                        // Some handhelds only have the general list.
                        try { startActivity(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) }
                        catch (e: Exception) { toast("Allow All files access for Kilobyte Console in Android's settings") }
                    }
                } else {
                    requestPermissions(arrayOf(Manifest.permission.WRITE_EXTERNAL_STORAGE, Manifest.permission.READ_EXTERNAL_STORAGE), 1)
                }
            },
            Row("Close Kilobyte Console") { finish() },
        ))
    }

    private fun start() {
        started = true
        getSystemService(InputManager::class.java)?.registerInputDeviceListener(padWatch, handler)
        countPads()
        folders.make()
        Native.loadEeprom(folders.eeprom.path)
        haveOriginal = folders.firmware.exists() && Native.loadFirmware(folders.firmware.path)
        folders.bioses.listFiles()?.forEach { if (it.length() in 1..4L * 1024 * 1024) Native.giveBios(it.path) }
        for (m in Machine.all) if (m.more.isNotEmpty()) Native.preferBios(m.name, prefs.getBoolean("theirs ${m.name}", true))
        val was = Machine.named(prefs.getString("console", null))
        val old = prefs.getString("card", null)?.let { File(it) } // from before each console had its own
        when {
            pendingOpen != null -> { hidePanel(); system = was; openPending() }
            was != null -> { system = was; hidePanel(); openShelf() }
            old != null && old.exists() -> { hidePanel(); insert(Item(prefs.getString("cardName", old.name)!!, kindOf(prefs.getString("cardKind", "")), old, prefs.getString("cardEntry", null))) }
            else -> { hidePanel(); openShelf(Machine.all[0]) }
        }
        updateRunning()
    }

    private fun openPending() {
        val uri = pendingOpen?.data ?: return
        pendingOpen = null
        if (uri.scheme == "file") {
            val f = File(uri.path ?: return)
            choose(Item(f.name, if (f.name.endsWith(".zip", true)) Kind.ZIP else Folders.kind(f.name, f.length()) ?: Kind.CARD, f))
            return
        }
        // Another app's file: take a copy.
        busy = true
        updateRunning()
        thread {
            val got = runCatching {
                val name = contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null } ?: "card.smc"
                val f = File(File(cacheDir, "opened").apply { mkdirs() }, Folders.safeName(name))
                contentResolver.openInputStream(uri)!!.use { i -> f.outputStream().use { o -> i.copyTo(o, 1 shl 16) } }
                f
            }.getOrNull()
            runOnUiThread {
                busy = false
                if (got == null) toast("Couldn't open that file")
                else choose(Item(got.name, if (got.name.endsWith(".zip", true)) Kind.ZIP else Folders.kind(got.name, got.length()) ?: Kind.CARD, got))
                updateRunning()
            }
        }
    }

    // ------------------------------------------------------------ console

    private fun restart() {
        val c = Calendar.getInstance()
        usingOriginal = Native.reset(prefs.getInt("firmware", 0), c[Calendar.YEAR], c[Calendar.MONTH] + 1, c[Calendar.DAY_OF_MONTH], c[Calendar.HOUR_OF_DAY], c[Calendar.MINUTE], c[Calendar.SECOND],
            if (prefs.getBoolean("holdB", true)) 40 else 0)
        gp2x = null
        cart = null
        switchedOn = true
        now(Machine.GP32)
        reshape()
    }

    private fun now(s: Machine) {
        system = s
        prefs.edit().putString("console", s.name).apply()
    }

    private fun kindOf(s: String?) = runCatching { Kind.valueOf(s!!) }.getOrDefault(Kind.CARD)

    /** What was in each console last, to resume. */
    private fun remember(i: Item) { if (i.kind != Kind.MENU) library.played(system!!, i); if (i.kind != Kind.MENU) prefs.edit().putString("last ${system!!.name}", listOf(i.kind.name, i.name, i.file.path, i.entry ?: "").joinToString("\t")).apply() }
    private fun lastIn(s: Machine): Item? {
        val p = prefs.getString("last ${s.name}", null)?.split('\t')
        val i = if (p != null && p.size == 4) Item(p[1], kindOf(p[0]), File(p[2]), p[3].ifEmpty { null })
            else if (s === Machine.GP32) prefs.getString("gp32Card", null)?.let { Item(prefs.getString("gp32CardName", "")!!, kindOf(prefs.getString("gp32CardKind", "")), File(it), prefs.getString("gp32CardEntry", null)) } // as it was once
            else null
        return i?.takeIf { it.file.exists() }
    }

    /** A setting that each console has of its own. */
    private fun own(key: String, s: Machine? = system) = "$key ${s?.name}"

    // The shelf: every console, and its games. With one screen it's over the game; with two it's on the other one, and touching it there
    // leaves the game going. The gamepad has it if it was opened with that, or if there's nothing on to play; the game waits meanwhile.

    private var shelfOn = false // the gamepad has it
    private var aim: Machine? = null // the console being looked at, which needn't be the one that's on
    private var leaving = 0L    // when B was last pressed with nowhere to go back to

    private fun openShelf(on: Machine? = aim ?: system ?: Machine.all[0]) {
        if (!started) return
        if (!shelfOn) {
            releaseAll()
            menuStick = Gp.UP // which may be what opened it
            if (card.isNotEmpty() && switchedOn && gp2x?.kind != Kind.MENU) { // how it looks now
                val name = stateName()
                keeper.execute { folders.keepLook(name); runOnUiThread { if (shelf.visibility == View.VISIBLE) { art.fresh(); fillShelf(true) } } }
            }
        }
        shelfOn = true
        if (second != null) sideTab = SidePanel.CONSOLES
        shelf.visibility = View.VISIBLE
        shelf.pads = padSeen || hasButtons()
        shelf.active = true
        shelf.go(on)
        aim = on
        art.fresh()
        thread { if (runCatching { Look.own(File(folders.root, "art/icons")) }.getOrDefault(false)) runOnUiThread { shelf.repaint(); empty.invalidate() } }
        library.look(on)
        fillShelf(false)
        updateControls()
        updateRunning()
    }
    private fun closeShelf() {
        if (!switchedOn) { openShelf(); return }
        shelfOn = false
        shelf.active = false
        aim = null
        if (second == null) shelf.visibility = View.GONE else if (sideTab == SidePanel.CONSOLES) sideTab = SidePanel.GAME
        updateControls()
        updateRunning()
        tellSide()
    }
    private fun shelfBack() {
        if (shelf.back()) return
        if (switchedOn) { closeShelf(); return }
        val now = System.currentTimeMillis()
        if (now - leaving < 3000) finish() else { leaving = now; quickToast("Again to close Kilobyte Console") }
    }

    private val shelved = object : Shelf.Does {
        override fun turned(m: Machine?) { aim = m; library.look(m); fillShelf(false) }
        override fun looking(e: Entry?) { if (::empty.isInitialized) empty.show(e?.game?.machine ?: shelf.machine, e?.game) }
        override fun settings(m: Machine) { if (busy) return; if (m === system && switchedOn) openMenu(1) else withNothing(m) { openMenu(1) } }
        override fun find(m: Machine) { if (busy) return; aim = m; if (m === Machine.GP2X) findGp2x() else browse(gamesFolder(m), home = { hidePanel() }) }
        override fun menu() = openMenu()
        override fun count(m: Machine) = library.games(m)?.size
        override fun touched() { if (switchedOn && second != null && shelfOn) { shelfOn = false; shelf.active = false; updateRunning() } }
    }

    private fun ago(t: Long): String {
        val m = (System.currentTimeMillis() - t) / 60_000
        return if (m < 2) "Just now" else if (m < 60) "$m minutes ago" else if (m < 120) "An hour ago" else if (m < 1440) "${m / 60} hours ago" else if (m < 2880) "Yesterday" else DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(t))
    }
    private fun playing(g: Game) = switchedOn && g.machine === system && (cart ?: gp2x)?.let { it.file == g.item.file && it.entry == g.item.entry } == true
    private fun canCarryOn(g: Game) = folders.left(folders.nameOf(g.machine, g.base)).exists()
    private fun play(g: Game) {
        if (busy) return
        if (playing(g)) { closeShelf(); return }
        aim = g.machine
        // In a zip, it goes by the name of what's inside
        val i = if (g.item.kind != Kind.ZIP) g.item else Folders.inside(g.item.file).singleOrNull()?.takeIf { it.kind == Kind.CART || it.kind == Kind.MAYBE } ?: g.item
        if (i.kind != Kind.ZIP && canCarryOn(Game(g.machine, i))) insert(i, true) else choose(i)
    }

    private fun fillShelf(keep: Boolean) {
        val m = shelf.machine
        fun entry(g: Game, also: String) = Entry(g.title, listOf(also, if (playing(g)) "On now" else if (canCarryOn(g)) "Carries on from where you left it" else "", g.tags).filter { it.isNotEmpty() }.joinToString("  \u00B7  "), g) { play(g) }
        if (m == null) {
            val all = library.recent()
            shelf.put("Recent", "Played lately, on any console", all.map { entry(it, listOf(it.machine.name, if (it.at > 0) ago(it.at) else "").filter { s -> s.isNotEmpty() }.joinToString("  \u00B7  ")) },
                if (all.isEmpty()) "What you've played will be here.\n\nChoose a console above." else "", keep)
            return
        }
        val games = library.games(m)
        val first = mutableListOf<Entry>()
        // The last one played on it goes first, wherever its file is
        val last = library.recent().firstOrNull { it.machine === m } ?: lastIn(m)?.let { Game(m, it) }
        if (last != null) first += entry(last, "Last played")
        if (m === Machine.GP2X) first += Entry("GP2X menu", "All its programs on this device, sorted into sections", look = Look.of(m)) { if (!busy) withNothing(m) { closePanel() } }
        else if (m === Machine.GP32 || m.alone) first += Entry("Start with nothing in it", if (m.alone) "It has a menu of its own" else "", look = Look.of(m)) { if (!busy) withNothing(m) { closePanel() } }
        val rest = games.orEmpty().filter { it.key != last?.key }
        val bios = if (m.more.isEmpty()) "" else if (Native.hasBios(m.name)) "${m.about.substringBefore(',')}'s own BIOS is here" else "BIOS built in. ${m.about.substringBefore(',')}'s own can be used too: see Settings"
        val where = if (games == null) "Looking for games..." else if (rest.isEmpty() && last == null) "" else "${rest.size + if (last != null) 1 else 0} " + (if (rest.size + (if (last != null) 1 else 0) == 1) "game" else "games") + if (library.place(m).isNotEmpty()) " in ${library.place(m)}" else ""
        shelf.put(m.name, m.about + (if (where.isNotEmpty()) "  \u00B7  $where" else "") + if (bios.isNotEmpty()) "\n$bios" else "", first + rest.map { entry(it, "") },
            if (games != null && rest.isEmpty()) "Its games go in a folder of theirs, such as ROMs/${Look.of(m).folders.first()}. If yours are somewhere else, choose Find games, go to them, and press Use this folder." else "", keep)
    }

    /** Switches to a console with no game in it: some have a menu of their own, and the others are dark. */
    private fun withNothing(s: Machine, then: () -> Unit) {
        if (s === Machine.GP2X) { insertGp2x(gp2xMenu(), then = then); return }
        keepPlace()
        placeKept()
        card = ""
        if (s === Machine.GP32) { Native.removeCard(); restart() }
        else {
            if (!s.alone) Native.blank()
            gp2x = null
            cart = null
            switchedOn = s.alone && Native.startCart("", "", s.name, folders.saves.path).isNotEmpty()
            now(s)
            reshape()
        }
        then()
        updateRunning()
    }

    /** The last game, if it isn't what's in now. */
    private fun toResume() = system?.let { lastIn(it) }?.takeIf { card.isEmpty() || gp2x?.kind == Kind.MENU }

    private var dotsWide = 320
    private var dotsHigh = 240
    /** Fits the picture and the touch controls to the console that's on. */
    private fun reshape() {
        val (w, h, buttons) = Native.shape()
        dotsWide = w
        dotsHigh = h
        screen.dots(w, h)
        screen.fit = runCatching { Fit.valueOf(prefs.getString(own("fit"), prefs.getString("fit", ""))!!) }.getOrDefault(Fit.SHARP)
        controls.has = buttons
        controls.names = Gp.named(Native.names()).ifEmpty { system?.names ?: emptyMap() }
    }

    private fun machine() = system?.name ?: ""

    /** Any of the consoles that take cartridges. */
    private fun insertCart(item: Item, again: Boolean = false, resume: Boolean = false) {
        val likely = (aim ?: system)?.name ?: ""
        val before = if (again) "" else leaving()
        busy = true
        updateRunning()
        thread {
            placeKept()
            val file = runCatching { if (item.entry != null) folders.extract(item.file, item.entry) else item.file }.getOrNull()
            val bios = if (file != null && item.kind == Kind.MAYBE) Native.giveBios(file.path) else ""
            val got = if (file == null || bios.isNotEmpty()) "" else runCatching { Native.startCart(file.path, item.name, likely, folders.saves.path) }.getOrDefault("")
            if (bios.isNotEmpty()) runCatching { folders.bioses.mkdirs(); val to = File(folders.bioses, "$bios ${file!!.length() / 1024} KB.bin"); if (file.canonicalPath != to.canonicalPath) file.copyTo(to, overwrite = true) }
            runOnUiThread {
                busy = false
                if (bios.isNotEmpty()) { forgetPlace(); gotBios(Machine.named(bios)!!) }
                else if (got.isEmpty()) {
                    forgetPlace()
                    toast("${item.name} isn't for any of the consoles here")
                    if (!switchedOn) openShelf()
                } else {
                    cart = item
                    now(Machine.named(got)!!)
                    gp2x = null
                    told = false
                    switchedOn = true
                    card = item.name.substringBeforeLast('.')
                    remember(Item(item.name, Kind.CART, item.file, item.entry))
                    reshape()
                    closePanel()
                    left(before)
                    if (resume) carryOn() else forgetPlace()
                }
                updateRunning()
            }
        }
    }

    /** Says what's been done with it, and what else is needed. */
    private fun gotBios(m: Machine) {
        val whole = Native.hasBios(m.name)
        val maker = m.about.substringBefore(',')
        if (whole) { prefs.edit().putBoolean("theirs ${m.name}", true).apply(); Native.preferBios(m.name, true) }
        withNothing(m) {
            panelBack = { closePanel() }
            showPanel(if (whole) "$maker's own BIOS is in" else "That's half of it", if (whole) "The ${m.name} uses it from now on. You can go back to the one that's built in, in the menu" else "It's part of $maker's own BIOS for the ${m.name}, and it's been kept. The ${m.name} uses the one that's built in till the other half is here too.\n\n${m.more}",
                listOf(Row("Open") { browse(gamesFolder()) }, Row("Close") { closePanel() }))
        }
    }

    private fun finished() {
        told = true
        val why = Native.problem()
        panelBack = { openMenu() }
        val rows = listOf(Row("Start it again") { reset() }, Row("Load state") { openStates(false) }, Row("Open something else") { browse(gamesFolder()) }, Row("Change console") { hidePanel(); openShelf() })
        val said = Native.lastWords()
        val missing = Native.missingFiles()
        val notes = listOf(if (why.isEmpty()) "" else "Something it needed is missing from Kilobyte Console, or it went wrong:\n$why", if (missing.isEmpty()) "" else "It couldn't find: $missing\n${whereFiles(Native.missingFolder())}", if (said.isEmpty()) "" else "The last thing it said:\n$said")
        showPanel(if (why.isEmpty()) "$card has finished" else "$card stopped", notes.filter { it.isNotEmpty() }.joinToString("\n\n"), rows)
    }

    /** What to do about a GP2X program's missing files. */
    private fun whereFiles(folder: String) = if (folder.isEmpty()) "" else "If those are a game's own files, copy them into this folder, then start it again:\n${folders.short(folder)}"

    /** Says why a program that was started from the GP2X's menu went straight back there. */
    private fun notice() {
        val (said, folder) = Native.takeNotice()
        if (said.isEmpty()) return
        panelBack = { closePanel() }
        showPanel("That didn't last", "$said\n${whereFiles(folder)}".trim(), listOf(Row("Back to the GP2X menu") { closePanel() }, Row("Start the GP2X again", "Once you've copied any files it needs") { reset() }))
    }

    private fun reset() {
        val g = gp2x
        val c = cart
        if (c != null) insertCart(c, true) else if (g != null) insertGp2x(g, true) else if (system === Machine.GP32) { restart(); closePanel() }
        else if (system?.alone == true) withNothing(system!!) { closePanel() }
    }

    /** The GP2X's own menu, with every program on this device in it. */
    private fun gp2xMenu() = Item("GP2X", Kind.MENU, folders.root)

    /** The menu starts with the programs found last time. This finds what's changed since, for next time. */
    private fun lookAgain(known: List<Item>) = thread {
        fun key(i: Item) = i.file.path + "\n" + i.entry
        val now = runCatching { folders.findGp2x { !started } }.getOrNull() ?: return@thread
        val had = known.map(::key).toSet()
        val more = now.count { key(it) !in had }
        if (more == 0 && now.size == known.size) return@thread
        folders.rememberGp2x(now)
        if (more > 0) runOnUiThread { if (gp2x?.kind == Kind.MENU) toast(if (more == 1) "Found another GP2X program. Reset the GP2X to put it in the menu" else "Found $more more GP2X programs. Reset the GP2X to put them in the menu") }
    }

    private fun insertGp2x(item: Item, again: Boolean = false, resume: Boolean = false, then: () -> Unit = { closePanel() }) {
        val before = if (again) "" else leaving()
        val looking = item.kind == Kind.MENU && folders.knownGp2x() == null
        if (looking) { panelBack = {}; showPanel("GP2X", "Looking for GP2X programs on this device...", emptyList()) }
        busy = true
        updateRunning()
        thread {
            placeKept()
            val ok = runCatching {
                val libraries = folders.libraries().path
                if (item.kind == Kind.MENU) {
                    val known = folders.knownGp2x()
                    val all = known ?: folders.findGp2x { false }.also { folders.rememberGp2x(it) }
                    if (known != null) lookAgain(known)
                    return@runCatching Native.startMenu(all.map { it.file.path }.toTypedArray(), all.map { it.entry?.replace('\\', '/') ?: "" }.toTypedArray(), folders.gp2xSaves("").path.trimEnd('/'), libraries, folders.menu().path)
                }
                val name = if (item.entry != null) item.file.name.substringBeforeLast('.') else item.file.parentFile!!.name
                Native.startGp2x(item.file.path, item.entry?.replace('\\', '/') ?: "", folders.gp2xSaves(name).path, libraries)
            }.getOrDefault(false)
            runOnUiThread {
                busy = false
                gp2x = item
                cart = null
                now(Machine.GP2X)
                told = false
                switchedOn = true
                card = item.name.substringBeforeLast('.')
                reshape()
                remember(item)
                left(before)
                if (looking) closePanel()
                if (ok) { then(); if (resume) carryOn() else forgetPlace() } else finished()
                updateRunning()
            }
        }
    }

    /** From a list of what's in a zip: to where it was chosen. */
    private fun backTo(item: Item): () -> Unit = if (browsing != null) ({ browse(item.file.parentFile ?: folders.root) }) else ({ if (switchedOn && !shelfOn && aim == null) closePanel() else hidePanel() })

    private fun choose(item: Item) {
        when (item.kind) {
            Kind.UP, Kind.FOLDER -> browse(item.file)
            Kind.ZIP -> {
                val inside = Folders.inside(item.file)
                val forGp2x = inside.filter { it.kind == Kind.GP2X }
                val others = inside.filter { it.kind != Kind.PROGRAM }
                val programs = inside.size > others.size
                when {
                    inside.isEmpty() -> { val why = Folders.whyEmpty(item.file); if (panel.visibility == View.VISIBLE) panel.setNote(why) else toast(why) }
                    forGp2x.size == 1 -> choose(forGp2x[0])
                    forGp2x.isNotEmpty() -> {
                        panelBack = backTo(item)
                        showPanel(item.name, "Choose one", forGp2x.map { i -> Row(i.name, i.entry?.substringBeforeLast('/', "") ?: "") { choose(i) } })
                    }
                    others.isEmpty() -> insert(item)
                    others.size == 1 && !programs -> choose(others[0])
                    else -> {
                        panelBack = backTo(item)
                        showPanel(item.name, "Choose one", others.map { i -> Row(i.name, label(i)) { choose(i) } } +
                            if (programs) listOf(Row("The programs in this zip", "Put on a card together") { insert(item) }) else emptyList())
                    }
                }
            }
            Kind.FIRMWARE -> firmwareOrCart(item)
            Kind.CARD, Kind.PROGRAM, Kind.GP2X, Kind.MENU, Kind.CART, Kind.MAYBE -> insert(item)
        }
    }

    /** Some cartridges are the same size as the GP32's firmware, and what's in them tells. */
    private fun firmwareOrCart(item: Item) {
        val source = runCatching { if (item.entry != null) folders.extract(item.file, item.entry) else item.file }.getOrNull()
        if (source != null && Native.isCart(source.path, item.name)) insertCart(item) else installFirmware(item)
    }

    private fun installFirmware(item: Item) {
        val ok = runCatching {
            val source = if (item.entry != null) folders.extract(item.file, item.entry) else item.file
            if (!Native.loadFirmware(source.path)) return@runCatching false
            if (source.canonicalPath != folders.firmware.canonicalPath) source.copyTo(folders.firmware, overwrite = true)
            true
        }.getOrDefault(false)
        if (!ok) { toast("Couldn't use that firmware"); return }
        haveOriginal = true
        if (system !== Machine.GP32) { withNothing(Machine.GP32) { closePanel(); toast("GamePark firmware installed") }; return }
        restart()
        toast("GamePark firmware installed. GPem uses it for the games that need it")
        closePanel()
    }

    /** Says just what's missing, and what to do about it. */
    private fun needsFirmware() {
        panelBack = { closePanel() }
        showPanel("$card needs a BIOS", "It's one of GamePark's own games, which only run with GamePark's firmware. That isn't included, so you need a copy:\n\nA GP32 firmware: a .bin file of exactly 512 KB (524,288 bytes), zipped or not\n\nPut it anywhere on this device, and choose it with Open. It's only needed once", listOf(Row("Open") { browse(gamesFolder()) }, Row("Close") { closePanel() }))
    }

    /** Puts in a game: from its beginning, unless it's to be resumed. */
    private fun insert(item: Item, resume: Boolean = false) {
        if (item.kind == Kind.GP2X || item.kind == Kind.MENU) { insertGp2x(item, resume = resume); return }
        if (item.kind == Kind.CART || item.kind == Kind.MAYBE) { insertCart(item, resume = resume); return }
        val before = leaving()
        busy = true
        updateRunning()
        val saved = File(folders.saves, if (item.kind == Kind.CARD) item.name else item.name + ".smc")
        thread {
            placeKept()
            val ok = runCatching {
                val source = when {
                    saved.exists() -> saved
                    item.kind != Kind.CARD -> folders.cardFrom(item) ?: return@runCatching false
                    item.entry != null -> folders.extract(item.file, item.entry)
                    else -> item.file
                }
                Native.insertCard(source.path, saved.path)
            }.getOrDefault(false)
            runOnUiThread {
                busy = false
                if (ok) {
                    card = item.name.substringBeforeLast('.')
                    restart()
                    remember(item)
                    closePanel()
                    left(before)
                    if (resume) carryOn(saved) else forgetPlace()
                    if (Native.needsFirmware()) needsFirmware()
                } else {
                    forgetPlace()
                    toast("Couldn't read ${item.name}, or it's too big for a card")
                    if (!switchedOn) openShelf()
                }
                updateRunning()
            }
        }
    }

    // ------------------------------------------------------------ menu and browser

    @Volatile private var shows = 0 // how many panels there have been, to tell when one has been replaced
    private fun showPanel(title: String, text: String, rows: List<Row>, select: Int = 0) {
        shows++
        releaseAll()
        panel.show(title, text, rows, select)
        updateRunning()
    }

    /** Whatever's under it is there again. */
    private fun hidePanel() {
        shows++
        browsing = null
        panel.visibility = View.GONE
        updateRunning()
    }

    /** Back to the game; or if there isn't one, to the shelf. */
    private fun closePanel() {
        shows++
        panel.visibility = View.GONE
        browsing = null
        if (shelfOn || !switchedOn || aim != null) closeShelf()
        readLayout()
        updateRunning()
        tellSide()
    }

    private fun openMenu(select: Int = 0) {
        if (!started) return
        panelBack = { closePanel() }
        if (panel.visibility != View.VISIBLE) save()
        if (system == null) return
        if (switchedOn) { shelfOn = false; shelf.active = false; aim = null; if (second == null) shelf.visibility = View.GONE }
        val touch = prefs.getString("touch", "auto") ?: "auto"
        val rows = mutableListOf<Row>()
        fun again() = openMenu(panel.selection)
        fun toggle(title: String, key: String, default: Boolean, detail: String = "", changed: () -> Unit = {}) {
            val on = prefs.getBoolean(key, default)
            rows += Row("$title: ${if (on) "on" else "off"}", detail) { prefs.edit().putBoolean(key, !on).apply(); changed(); again() }
        }
        rows += Row(if (card.isEmpty() || gp2x?.kind == Kind.MENU) "Close menu" else "Back to $card") { closePanel() }
        rows += Row("Console: ${machine()}", "All the consoles, and their games") { hidePanel(); openShelf(system) }
        rows += Row("Open game", "${machine()} games, and where to find them") { browse(gamesFolder()) }
        toResume()?.let { i -> rows += Row("Resume ${i.name.substringBeforeLast('.')}", "From where you left it") { insert(i, true) } }
        if (switchedOn) rows += Row("Reset the ${machine()}") { reset() }
        if (card.isNotEmpty()) {
            if (gp2x == null || Native.gp2xRunning()) rows += Row("Save state", "Keep this exact moment, to come back to") { openStates(true) }
            rows += Row("Load state") { openStates(false) }
        }
        val keypadRow = rows.size
        if (switchedOn && has() and Gp.KEYS != 0) rows += Row("Keypad", "To press one of its keys without a touchscreen. Buttons can have them too") { openKeypad(keypadRow) }
        rows += Row("Fast forward: ${if (menuFast) "on" else "off"}", "Or hold Select and R2") { menuFast = !menuFast; sendButtons(); again() }
        rows += Row("Picture: ${screen.fit.label}") {
            screen.fit = Fit.entries[(screen.fit.ordinal + 1) % Fit.entries.size]
            prefs.edit().putString(own("fit"), screen.fit.name).apply()
            again()
        }
        if (second != null) rows += Row("Swap screens", "The game on the other one, and this on the game's") { swapScreens(); again() }
        rows += Row("Touch controls: " + mapOf("auto" to "automatic", "on" to "always", "off" to "never")[touch], "Automatic hides them while you use real buttons") {
            prefs.edit().putString("touch", mapOf("auto" to "on", "on" to "off", "off" to "auto")[touch]).apply()
            updateControls()
            again()
        }
        buttonsRow = rows.size
        rows += Row("Buttons", "What each of your gamepad's does on the ${machine()}") { chooseButtons() }
        if (Native.players() > 1) rows += Row("Players: ${if (pair) "two" else "one"}", if (!pair) (if (pads.isEmpty()) "Two needs a gamepad" else "Every gamepad plays") else (when (pads.size) {
            0 -> "It needs a gamepad"
            1 -> "The gamepad is the first, and the touch controls are the second"
            else -> "The gamepad you chose this with is the first, and any other is the second"
        }) + ". Some games only look when they start, so reset if it doesn't notice") {
            pair = !pair
            padOne = lastPad
            canPair = true
            letGo2()
            updateControls()
            sendButtons()
            again()
        }
        if (Native.rumble() >= 0) toggle("Vibration", "rumble", true, "The ${machine()} has a motor that shakes it")
        toggle("Show speed", "speed", false)
        if (canRecompile) toggle("Recompiler", "recompiler", true, "Much faster. Turn it off only if something goes wrong") { Native.setRecompiler(prefs.getBoolean("recompiler", true)) }
        // What only this console has
        if (system === Machine.GP32) rows += Row("BIOS: " + if (haveOriginal) "GPem's own, and GamePark's" else "GPem's own", if (haveOriginal) "" else "GamePark's own games also need theirs: a GP32 firmware, a .bin of 512 KB. Choose it with Open game") { again() }
        else if (system != null && Native.hasBios(machine())) {
            val key = "theirs ${machine()}"
            val theirs = prefs.getBoolean(key, true)
            rows += Row("BIOS: " + if (theirs) system!!.about.substringBefore(',') + "'s own" else "the one built in", (if (theirs) "Or use the one that's built in, which some homebrew needs" else system!!.bios) + ". Changing it resets the ${machine()}") {
                prefs.edit().putBoolean(key, !theirs).apply()
                Native.preferBios(machine(), !theirs)
                reset()
            }
        }
        else rows += Row("BIOS", listOf(system?.bios ?: "", system?.more ?: "").filter { it.isNotEmpty() }.joinToString(". ")) { again() }
        if (system === Machine.GP2X) {
            rows += Row("GP2X menu", "All the GP2X programs on this device, sorted into sections") { insert(gp2xMenu()) }
            rows += Row("GP2X programs", "A plain list, to open one by itself") { findGp2x() }
        }
        if (haveOriginal && system === Machine.GP32) {
            val which = prefs.getInt("firmware", 0)
            rows += Row("Firmware: " + listOf("automatic", "GPem's own", "GamePark's")[which], "Automatic uses GamePark's only for games that need it. Resets the GP32") {
                prefs.edit().putInt("firmware", (which + 1) % 3).apply()
                restart()
                again()
            }
            toggle("Hold B at switch-on", "holdB", true, "Takes a GamePark multi-firmware past its boot selector")
        }
        val pictures = rows.size
        rows += Row("Game pictures", "Get them for your ${machine()} games, or use what's on the screen") { openPictures { openMenu(pictures) } }
        rows += Row("Button shortcuts", "With Select held, the same on every console") {
            panelBack = { openMenu(rows.size - 3) }
            showPanel("Shortcuts", "Hold Select, and press:\n\nStart: this menu\nR1: save state\nL1: load state\nLeft or Right: change the slot for them\nR2 (hold): fast forward\nL2 (hold): rewind, on consoles with cartridges\nUp: the consoles and their games\nDown: swap screens, if there are two\n\nBack opens the menu too. The touch controls send everything to the game: with those, swipe across the picture for the consoles", listOf(Row("Back") { panelBack() }))
        }
        rows += Row("About", "Whose work is in this") {
            panelBack = { openMenu(rows.size - 2) }
            showPanel("About", "Kilobyte Console\n\u00A9 2026 Pete Walton. Free software, under the GNU General Public License, version 3 or later. It comes with no warranty.\ngithub.com/pjwalton1972/KilobyteConsole\n\nMost pictures of consoles: Retro game console icons by KyleBing, CC BY 4.0, with changes.\ngithub.com/KyleBing/retro-game-console-icons\n\nFour from photographs on Wikimedia Commons, with changes: Gamate by Miguel Dur\u00E1n, CC BY-SA 2.5; GP32 by Neuroblaster, CC BY-SA 4.0; GP2X by Taras, CC BY-SA 3.0; Game.com by Evan-Amos, public domain.\n\nPictures of games that it gets are from the libretro-thumbnails project and those who have added to it, made smaller. The art itself is the work of each game's developers and publishers.\ngithub.com/libretro-thumbnails\n\nThe rest of the credits are in the README there.", listOf(Row("Back") { panelBack() }))
        }
        rows += Row("Close Kilobyte Console") { finish() }
        val v = runCatching { packageManager.getPackageInfo(packageName, 0).versionName }.getOrNull() ?: ""
        val about = listOf(card, machine() + (if (system !== Machine.GP32) "" else if (usingOriginal) ", GamePark firmware" else ", GPem firmware"), "Last speed: " + speedText()).filter { it.isNotEmpty() }.joinToString("\n")
        showPanel("Kilobyte Console $v", about, rows, select)
    }

    /** The console's keypad, for those with no touchscreen: chooses one, and it's pressed for a moment. */
    private fun openKeypad(row: Int) {
        panelBack = { openMenu(row) }
        showPanel("Keypad", "The game goes on, with the one you choose pressed", Gp.keypad.map { (s, bit) -> Row(s) {
            closePanel()
            keyTap = bit
            sendButtons()
            handler.postDelayed({ keyTap = 0; sendButtons() }, 300)
        } })
    }

    /** The pictures the shelf has of this console's games. */
    private fun openPictures(note: String = "", out: () -> Unit) {
        val m = system ?: return
        panelBack = out
        val rows = mutableListOf<Row>()
        val mine = shows + 1
        // The one that's on now
        val on = if (switchedOn && card.isNotEmpty() && gp2x?.kind != Kind.MENU) lastIn(m)?.let { Game(m, it) } else null
        val games = (library.games(m).orEmpty() + library.recent().filter { it.machine === m }).distinctBy { it.base }
        rows += Row("Get pictures for ${m.name} games", if (games.isEmpty()) "It has no games yet: Open game finds them" else "From kilobyte-emu.com, for those without one") {
            if (games.isEmpty()) panel.setNote("There are no games to get them for") else art.lacking(games) { if (mine == shows) getPictures(m, it, out) }
        }
        if (on != null) {
            rows += Row("Use this as the game's picture", "What's on the screen now, for ${on.title}") {
                val to = art.chosen(on)
                stateJob {
                    to.parentFile?.mkdirs()
                    val ok = folders.keepScreen(to);
                    { art.fresh(); if (mine == shows) openPictures(if (ok) "That's its picture now" else "Couldn't keep it: is the storage full?", out) }
                }
            }
            if (art.chosen(on).exists()) rows += Row("Go back to its other picture", "Without the one you chose for ${on.title}") {
                val ok = art.chosen(on).delete()
                art.fresh()
                openPictures(if (ok) "It's gone" else "Couldn't take it away", out)
            }
        }
        rows += Row("Back") { out() }
        showPanel("Game pictures", note.ifEmpty { "Your own go first: in KilobyteConsole/art/${m.name}, or beside the games, with the game's name. So do those that ES-DE and RetroArch have on this device" }, rows)
    }

    private fun getPictures(m: Machine, games: List<Game>, out: () -> Unit) {
        val again = { s: String -> openPictures(s, out) }
        if (games.isEmpty()) { again("Every ${m.name} game here has one already"); return }
        // Anyone can have a place of their own to get them from
        val from = runCatching { File(folders.root, "art/from.txt").readText().trim() }.getOrDefault("").ifEmpty { Pictures.FROM }
        val get = Pictures(from, m, art.fetched(m))
        panelBack = { again("Stopped. Those it had got are kept"); art.fresh() }
        showPanel("Game pictures", "Asking ${get.site}...", listOf(Row("Stop") { panelBack() }))
        val mine = shows
        val stop = { mine != shows || isDestroyed }
        thread {
            fun n(k: Int, what: String) = "$k $what${if (k == 1) "" else "s"}"
            val said = try {
                val r = get.get(games, stop) { k, all -> runOnUiThread { if (!stop()) panel.setNote("$k of $all, from ${get.site}") } }
                listOf(if (r.games > 0) "Got ${n(r.games, "picture")}" else "", if (r.without > 0) "${get.site} has none for ${n(r.without, "game")}. A game needs its usual name to be known by" else "",
                    if (r.failed > 0) "${n(r.failed, "picture")} didn't come: try again later" else "").filter { it.isNotEmpty() }.joinToString(".\n")
            } catch (e: Pictures.None) { "${get.site} has none for the ${m.name} yet"
            } catch (e: Exception) { "Couldn't get them from ${get.site}. Is there an internet connection?" }
            runOnUiThread { if (!stop()) { art.fresh(); fillShelf(true); again(said) } }
        }
    }

    private fun stateName() = if (cart != null) "$card.${machine()}" else if (gp2x != null) "$card.gp2x" else card
    private fun canSave() = switchedOn && card.isNotEmpty() && (gp2x == null || Native.gp2xRunning())
    private fun whyNot(r: Int) = if (r == -1) "That was saved with a GamePark firmware that isn't installed now" else if (r == -3) (if (cart != null) "That's from another version of this game" else "The program's own files aren't the ones it was saved with") else "That state is damaged, or from another version of Kilobyte Console"

    private fun saveTo(f: File) = Native.saveState(f.path).also { if (it) folders.savePicture(f) }

    /** Saves or loads the chosen slot, without the menu. */
    private fun quickState(saving: Boolean) {
        if (card.isEmpty() || (saving && !canSave())) { quickToast("There's nothing to save"); return }
        val slot = prefs.getInt("slot", 1)
        val f = folders.state(stateName(), slot)
        if (!saving && !f.exists()) { quickToast("Slot $slot is empty"); return }
        stateJob {
            val r = if (saving) (if (saveTo(f)) 0 else -9) else Native.loadState(f.path);
            {
                if (r >= 0 && !saving) { usingOriginal = r == 1; told = false }
                quickToast(if (r == -9) "Couldn't save: is the storage full?" else if (r < 0) whyNot(r) else if (saving) "Saved in slot $slot" else "Loaded slot $slot")
            }
        }
    }

    // Where a game was left is kept, for Resume in the menu: once, so a crash can't bring back anything
    // older than the game's own saves. In turn, on a thread of their own.
    private val keeper = Executors.newSingleThreadExecutor()
    private fun keepPlace() {
        if (!canSave() || gp2x?.kind == Kind.MENU) return
        val f = folders.left(stateName())
        val name = stateName()
        keeper.execute { Native.saveState(f.path); folders.keepLook(name) }
    }
    /** Before another game goes in. Returns this one's name, for left(). */
    private fun leaving(): String { keepPlace(); return if (card.isEmpty()) "" else (system?.name ?: "") + "\n" + stateName() }
    /** Once another has: only the last can be resumed of a GP32's or a GP2X's, so the place in the one before it can go. */
    private fun left(before: String) {
        val (s, name) = before.split('\n').takeIf { it.size == 2 } ?: return
        if (s != system?.name || name == stateName() || Machine.named(s)?.cartridges == true) return // those are small enough to keep them all
        val f = folders.left(name)
        keeper.execute { f.delete() }
    }
    /** Waits for the last to be kept, which must be before another game goes in. Not for long. */
    private fun placeKept() { keeper.submit {}.get() }
    private fun forgetPlace() {
        if (card.isEmpty()) return
        val f = folders.left(stateName())
        keeper.execute { f.delete() }
    }
    /** Goes back to where the game that's just been put in was left. Changes, if there are any, is a file of the game's own that must be older. */
    private fun carryOn(changes: File? = null) {
        val f = folders.left(stateName())
        stateJob {
            val r = keeper.submit(Callable {
                val got = if (f.exists() && (changes == null || changes.lastModified() <= f.lastModified())) Native.loadState(f.path) else -9
                f.delete()
                got
            }).get();
            { if (r >= 0) { usingOriginal = r == 1; toast("Resumed $card") } }
        }
    }

    private fun openStates(saving: Boolean) {
        val slots = (1..SLOTS).map { folders.state(stateName(), it) }
        val newest = slots.indices.filter { slots[it].exists() }.maxByOrNull { slots[it].lastModified() }
        val rows = slots.mapIndexed { i, f ->
            val used = if (f.exists()) DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT).format(Date(f.lastModified())) else "Empty"
            Row("Slot ${i + 1}", used, folders.picture(f)) {
                prefs.edit().putInt("slot", i + 1).apply()
                if (saving) stateJob { val ok = saveTo(f); { if (ok) closePanel(); toast(if (ok) "Saved in slot ${i + 1}" else "Couldn't save: is the storage full?") } }
                else if (!f.exists()) panel.setNote("Slot ${i + 1} is empty")
                else stateJob {
                    val r = Native.loadState(f.path);
                    {
                        if (r >= 0) { usingOriginal = r == 1; told = false; closePanel() }
                        else panel.setNote(whyNot(r))
                    }
                }
            }
        }
        // Start on the newest to load, or the first empty (or else oldest) to save over.
        val start = if (!saving) newest ?: 0 else slots.indexOfFirst { !it.exists() }.takeIf { it >= 0 } ?: slots.indices.minByOrNull { slots[it].lastModified() } ?: 0
        panelBack = { openMenu() }
        showPanel(if (saving) "Save state" else "Load state", if (saving) card else "$card\nThis also puts anything the game has saved back as it was", rows, start)
    }

    /** Runs the work off the main thread, then what it returns on it. */
    private fun stateJob(work: () -> () -> Unit) {
        busy = true
        updateRunning()
        thread {
            val then = work()
            runOnUiThread { busy = false; then(); updateRunning(); tellSide() }
        }
    }

    private fun label(i: Item) = when (i.kind) { Kind.MENU -> "Menu"; Kind.CARD -> "Game card"; Kind.PROGRAM -> "Program"; Kind.FIRMWARE -> "Firmware"; Kind.ZIP -> "Zip"; Kind.GP2X -> "GP2X program"; Kind.CART -> "Cartridge"; Kind.MAYBE -> "Perhaps a cartridge"; else -> "" }

    /** Lists every GP2X program on the device's storage. */
    private fun findGp2x() {
        val none = "A GP2X program is a .gpe file with its folder, or a zip with one inside."
        val out = { if (aim != null) hidePanel() else openMenu() }
        panelBack = out
        showPanel("GP2X programs", "Looking...", listOf(Row("Back") { out() }))
        val mine = shows
        thread {
            val found = runCatching { folders.findGp2x { mine != shows } }.getOrDefault(emptyList())
            runOnUiThread {
                if (mine != shows || panel.visibility != View.VISIBLE) return@runOnUiThread // it's been left
                panelBack = out
                val rows = found.map { i -> Row(i.name.substringBeforeLast('.'), folders.where(i)) { choose(i) } }
                showPanel("GP2X programs", if (found.isEmpty()) "$none\n\nNone was found. Copy some to the KilobyteConsole folder, or look for one yourself" else "", rows + Row("Look in the folders") { browse(gamesFolder(Machine.GP2X), home = { findGp2x() }) })
            }
        }
    }

    /** Where this console's games are: where the browser was last time, or else its games folder. None: the list of storage. */
    private fun gamesFolder(s: Machine? = system): File? = listOf("folder", "games").firstNotNullOfOrNull { k -> prefs.getString(own(k, s), null)?.let { File(it) }?.takeIf { it.isDirectory } }

    /**
     * The game browser, which works as Kilobyte's does: this console's games and no others. B goes up a folder, and
     * out at the top; X makes the folder shown this console's games folder.
     */
    private var browsing: (() -> Unit)? = null // where to go when it's done with
    private fun browse(dir: File?, from: String? = null, home: () -> Unit = browsing ?: { openMenu(2) }) {
        browsing = home
        val s = aim ?: system ?: return
        val volumes = folders.volumes()
        val rows = mutableListOf<Row>()
        fun up() { if (dir == null) { browsing = null; home() } else browse(if (volumes.any { it == dir }) null else dir.parentFile, dir.name) }
        fun title() = "${s.name} games" + if (prefs.getString(own("games", s), null) == null) ": find your games folder and press X" else ""
        panelBack = { up() }
        if (dir == null) {
            for (v in volumes) rows += Row(if (v == volumes[0]) "Internal storage" else "SD card  ${v.name}") { browse(v) }
            showPanel(title(), "Storage", rows, volumes.indexOfFirst { it.name == from })
            return
        }
        prefs.edit().putString(own("folder", s), dir.path).apply()
        rows += Row("..  (up a folder)") { up() }
        val last = from ?: prefs.getString(own("file", s), null)
        var select = -1
        val files = dir.listFiles()?.filter { !it.name.startsWith(".") }.orEmpty().sortedBy { it.name.lowercase() }
        for (f in files) if (f.isDirectory) { if (f.name == from) select = rows.size; rows += Row("${f.name}/") { browse(f) } }
        val firstFile = rows.size
        for (f in files) if (f.isFile) {
            val kind = if (f.name.endsWith(".zip", true)) Kind.ZIP else Folders.kind(f.name, f.length()) ?: continue
            if (!s.takes(kind, f.name)) continue
            val item = Item(f.name, kind, f)
            if (f.name == last) select = rows.size
            rows += Row(f.name, label(item)) { prefs.edit().putString(own("file", s), f.name).apply(); choose(item) }
        }
        val kinds = (s.extensions + if (s.cartridges) listOf(".bin") else emptyList()).joinToString() + " or a zip"
        showPanel(title(), folders.short(dir.path) + "\n" + kinds, rows, if (select >= 0) select else if (rows.size > firstFile) firstFile else minOf(1, rows.size - 1))
        panel.offer("Use this folder", "A open   B up a folder   L1 R1 page   X use this folder") {
            prefs.edit().putString(own("games", s), dir.path).apply()
            quickToast("${s.name} games folder: ${dir.name}")
            library.look(s, true)
            browsing = null
            hidePanel()
            openShelf(s)
        }
    }

    // ------------------------------------------------------------ screens and controls

    // Two screens work as in Kilobyte: the game on the bigger one, and everything else on the other, unless they're swapped.

    private fun displays() = getSystemService(Context.DISPLAY_SERVICE) as DisplayManager
    @Suppress("DEPRECATION") private fun ourDisplay() = windowManager.defaultDisplay
    private fun otherDisplay(): Display? {
        val mine = ourDisplay().displayId
        fun usable(d: Display) = d.displayId != mine && d.state != Display.STATE_OFF
        return displays().getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION).firstOrNull(::usable)
            ?: displays().displays.firstOrNull { usable(it) && it.flags and Display.FLAG_PRIVATE == 0 }
    }
    /** From corner to corner. */
    private fun inches(d: Display): Float {
        val m = DisplayMetrics()
        @Suppress("DEPRECATION") d.getRealMetrics(m)
        return hypot(m.widthPixels / m.xdpi, m.heightPixels / m.ydpi)
    }

    // After sleep, the second screen comes on a little after the first.
    private val screenCheck = Runnable { if (!isFinishing) placeScreen() }
    private val displayListener = object : DisplayManager.DisplayListener {
        private fun look() { handler.removeCallbacks(screenCheck); handler.postDelayed(screenCheck, 300) }
        override fun onDisplayAdded(displayId: Int) = look()
        override fun onDisplayRemoved(displayId: Int) = look()
        override fun onDisplayChanged(displayId: Int) = look()
    }

    private fun apart() {
        second?.dismiss()
        second = null
        for (v in listOf(screen, empty, controls, speed, shelf, panel, side, gameBox, sideBox)) (v.parent as? ViewGroup)?.removeView(v)
    }
    private val whole get() = FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
    private val atTop get() = FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT, Gravity.TOP or Gravity.CENTER_HORIZONTAL)

    private fun oneScreen() {
        apart()
        root.addView(screen, whole)
        root.addView(empty, whole)
        root.addView(controls, whole)
        root.addView(speed, atTop)
        root.addView(shelf, whole)
        root.addView(panel, whole)
        shelf.alone = true
        shelf.visibility = if (shelfOn) View.VISIBLE else View.GONE
        if (!shelfOn) aim = null
        screen.onTouch = null
        keepClear()
        updateControls()
    }

    /** Puts everything where it goes for the screens there are now. */
    private fun placeScreen() {
        val display = otherDisplay()
        if (display == null) { if (second != null) oneScreen(); return }
        if (second?.isShowing == true && second?.display?.displayId == display.displayId) return
        val gameThere = prefs.getBoolean("swapScreens", false) != (inches(display) > inches(ourDisplay()) * 1.2f)
        apart()
        gameBox.addView(screen, whole)
        gameBox.addView(empty, whole)
        gameBox.addView(speed, atTop)
        side.hold(controls)
        side.holdShelf(shelf)
        shelf.alone = false
        shelf.visibility = View.VISIBLE
        if (shelfOn) sideTab = SidePanel.CONSOLES else if (started) { shelf.go(aim ?: system); fillShelf(false) }
        sideBox.addView(side, whole)
        sideBox.addView(panel, whole)
        root.addView(if (gameThere) sideBox else gameBox, whole)
        val s = SecondScreen(this, display, if (gameThere) gameBox else sideBox, ::dispatchKeyEvent, ::dispatchGenericMotionEvent)
        try { s.show() } catch (e: WindowManager.InvalidDisplayException) { oneScreen(); return }
        second = s
        screen.onTouch = { x, y, down -> touchGame(x, y, down) }
        // With no buttons of its own (a phone on a television, say), it needs the touch ones
        sideControls = prefs.getString("touch", "auto").let { it == "on" || it != "off" && !padSeen && !hasButtons() }
        keepClear()
        updateControls()
        tellSide()
    }
    private fun hasButtons() = InputDevice.getDeviceIds().any { id -> InputDevice.getDevice(id)?.supportsSource(InputDevice.SOURCE_GAMEPAD) == true }

    private fun swapScreens() {
        prefs.edit().putBoolean("swapScreens", !prefs.getBoolean("swapScreens", false)).apply()
        releaseAll()
        apart()
        placeScreen()
    }

    /** Keeps things clear of a camera hole, on the screen that has one. */
    private var cutout = Rect()
    private fun keepClear() {
        fun on(v: View) = if (v.parent === root || v.parent?.parent === root) cutout else Rect()
        screen.safe = on(screen)
        for (v in listOf<View>(panel, side, shelf)) on(v).let { v.setPadding(it.left, it.top, it.right, it.bottom) }
        arrange()
    }

    private var sideTab = SidePanel.GAME // what's showing there
    private var sideControls
        get() = sideTab == SidePanel.TOUCH
        set(on) { if (on) sideTab = SidePanel.TOUCH else if (sideTab == SidePanel.TOUCH) sideTab = SidePanel.GAME }
    private val does = object : SidePanel.Does {
        // While the menu is over it, none of this can be reached
        override fun slot(n: Int) { prefs.edit().putInt("slot", n).apply(); tellSide() }
        override fun save() = shortcut(Shortcuts.Act.SAVE, true)
        override fun load() = shortcut(Shortcuts.Act.LOAD, true)
        override fun rewind(on: Boolean) = shortcut(Shortcuts.Act.REWIND, on)
        override fun fast() { menuFast = !menuFast; sendButtons(); tellSide() }
        override fun menu() = openMenu()
        override fun open() { if (system != null) { aim = null; browse(gamesFolder(), home = { closePanel() }) } }
        override fun swap() = swapScreens()
        override fun tab(n: Int) {
            if (n != SidePanel.CONSOLES && !switchedOn) return // there's nothing else yet
            if (shelfOn && n != SidePanel.CONSOLES) { closeShelf() }
            if (n == SidePanel.CONSOLES && sideTab != n) { aim = system; shelf.go(system); library.look(system); fillShelf(false) }
            sideTab = n
            updateControls()
        }
    }

    private fun tellSide() {
        val s = system
        if (second == null || s == null) return
        val name = if (card.isEmpty()) s.name else card
        val slots = if (card.isEmpty()) emptyList() else (1..SLOTS).map { n ->
            val f = folders.state(stateName(), n)
            Slot(folders.picture(f), if (f.exists()) DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT).format(Date(f.lastModified())) else "Empty")
        }
        side.tell(name, (if (card.isEmpty()) "" else s.name + ", ") + s.about, if (switchedOn) speedText() else "Nothing in it. Open game has your games", slots, prefs.getInt("slot", 1), cart != null, menuFast)
    }

    /** Touches on the picture go to the console's touchscreen. Returns whether it has one that's in use. */
    private fun touchGame(x: Float, y: Float, down: Boolean): Boolean {
        if (!down) { Native.setTouch(-1, 0); return true }
        val p = screen.picture
        if (p.isEmpty || panel.visibility == View.VISIBLE || !Native.usesTouch()) return false
        Native.setTouch(((x - p.left) * dotsWide / p.width()).toInt().coerceIn(0, dotsWide - 1), ((y - p.top) * dotsHigh / p.height()).toInt().coerceIn(0, dotsHigh - 1))
        return true
    }

    private fun arrange() {
        if (!::controls.isInitialized || !::screen.isInitialized) return
        if (second != null) controls.arrange(Rect(0, 0, controls.width, controls.height), Rect())
        else if (root.width > 0) { val s = cutout; controls.arrange(Rect(s.left, s.top, root.width - s.right, root.height - s.bottom), screen.picture) }
        val p = screen.picture // the words go where the picture would
        if (!p.isEmpty) empty.setPadding(p.left, p.top, maxOf(0, screen.width - p.right), maxOf(0, screen.height - p.bottom))
    }

    private fun updateControls() {
        side.show(sideTab)
        controls.shown = second != null || touchIsTwo() || when (prefs.getString("touch", "auto")) { "on" -> true; "off" -> false; else -> !padSeen }
        screen.room = second == null && controls.shown
    }

    private fun usedPad() {
        if (padSeen) return
        padSeen = true
        if (prefs.getString("touch", "auto") == "auto") sideControls = false
        updateControls()
    }

    private fun sendButtons() {
        fun of(held: Set<Pad>) = held.fold(0) { all, p -> all or (layout[p] ?: 0) }
        val one = keyButtons or stickButtons or of(padHeld) or keyTap
        Native.setButtons((if (touchIsTwo()) one else one or touchButtons) and has())
        Native.setSecond(pair && canPair && pads.isNotEmpty(), (if (touchIsTwo()) touchButtons else keyButtons2 or stickButtons2 or of(padHeld2)) and has())
        Native.setFast(heldFast || menuFast)
    }

    private fun releaseAll() {
        touchButtons = 0
        keyButtons = 0
        stickButtons = 0
        padHeld.clear()
        letGo2()
        heldFast = false
        Native.setRewind(false)
        shortcuts.clear()
        hats.clear()
        taken.clear()
        controls.liftGame()
        Native.setTouch(-1, 0)
        sendButtons()
    }

    // Two players.  The first has the gamepad that it was turned on with, or was the first to be used since; and any others are the
    // second's.  With only one, the second has the touch controls.  Android numbers its gamepads from 1; keyboards and the like have 0
    private var pair = false
    private var canPair = false  // on this console
    private var pads = setOf<Int>()
    private var padOne = 0
    private var lastPad = 0
    private var keyButtons2 = 0
    private var stickButtons2 = 0
    private val padHeld2 = mutableSetOf<Pad>()
    private fun letGo2() { keyButtons2 = 0; stickButtons2 = 0; padHeld2.clear() }
    private fun touchIsTwo() = pair && canPair && pads.size == 1
    private fun isTwo(device: InputDevice?): Boolean {
        val n = device?.controllerNumber ?: 0
        if (n == 0) return false
        lastPad = n
        if (!pair || !canPair) return false
        if (padOne !in pads) padOne = n
        return n != padOne
    }
    private val padWatch = object : InputManager.InputDeviceListener {
        override fun onInputDeviceAdded(id: Int) = countPads()
        override fun onInputDeviceRemoved(id: Int) = countPads()
        override fun onInputDeviceChanged(id: Int) = countPads()
    }
    private fun countPads() {
        val now = InputDevice.getDeviceIds().map { InputDevice.getDevice(it)?.controllerNumber ?: 0 }.filter { it > 0 }.toSet()
        if (now == pads) return
        pads = now
        letGo2()
        if (started) { updateControls(); sendButtons() }
    }
    private fun keyOfTwo(e: KeyEvent): Boolean {
        val down = e.action == KeyEvent.ACTION_DOWN
        val p = Pad.entries.firstOrNull { it.code == e.keyCode }
        val b = when (e.keyCode) {
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN, KeyEvent.KEYCODE_BUTTON_SELECT -> keyFor(e.keyCode)
            else -> 0
        }
        if (p != null) { if (down) padHeld2 += p else padHeld2 -= p }
        else if (b != 0) keyButtons2 = if (down) keyButtons2 or b else keyButtons2 and b.inv()
        else return false
        usedPad()
        sendButtons()
        return true
    }

    private fun withSelect(code: Int) = when (code) {
        KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_ENTER -> Shortcuts.With.START
        KeyEvent.KEYCODE_BUTTON_R1 -> Shortcuts.With.R1
        KeyEvent.KEYCODE_BUTTON_L1 -> Shortcuts.With.L1
        KeyEvent.KEYCODE_BUTTON_R2 -> Shortcuts.With.R2
        KeyEvent.KEYCODE_BUTTON_L2 -> Shortcuts.With.L2
        KeyEvent.KEYCODE_DPAD_LEFT -> Shortcuts.With.LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> Shortcuts.With.RIGHT
        KeyEvent.KEYCODE_DPAD_UP -> Shortcuts.With.UP
        KeyEvent.KEYCODE_DPAD_DOWN -> Shortcuts.With.DOWN
        else -> null
    }

    private fun shortcut(a: Shortcuts.Act, down: Boolean) {
        if (busy && down) return
        when (a) {
            Shortcuts.Act.MENU -> openMenu()
            Shortcuts.Act.SHELF -> openShelf(system)
            Shortcuts.Act.SWAP -> if (second != null) swapScreens() else quickToast("There's only one screen")
            Shortcuts.Act.SAVE -> quickState(true)
            Shortcuts.Act.LOAD -> quickState(false)
            Shortcuts.Act.SLOT_DOWN, Shortcuts.Act.SLOT_UP -> {
                val slot = (prefs.getInt("slot", 1) + (if (a == Shortcuts.Act.SLOT_UP) 0 else SLOTS - 2)) % SLOTS + 1
                prefs.edit().putInt("slot", slot).apply()
                tellSide()
                quickToast("Slot $slot" + if (card.isNotEmpty() && !folders.state(stateName(), slot).exists()) ", empty" else "")
            }
            Shortcuts.Act.FAST -> { heldFast = down; sendButtons() }
            Shortcuts.Act.REWIND -> if (cart != null) Native.setRewind(down) else if (down) quickToast("The ${machine()} can't rewind: it has too much memory to keep")
        }
    }

    private var lastToast: Toast? = null
    /** For things that can be said again before the last one has gone. */
    private fun quickToast(s: String) {
        lastToast?.cancel()
        lastToast = Toast.makeText(this, s, Toast.LENGTH_SHORT).also { it.show() }
    }

    /** The gamepad's buttons, which can each be any of the console's. Its D-pad and stick are always the D-pad, and Select is always Select. */
    private enum class Pad(val label: String, val code: Int) {
        A("A", KeyEvent.KEYCODE_BUTTON_A), B("B", KeyEvent.KEYCODE_BUTTON_B), X("X", KeyEvent.KEYCODE_BUTTON_X), Y("Y", KeyEvent.KEYCODE_BUTTON_Y),
        L1("L1", KeyEvent.KEYCODE_BUTTON_L1), R1("R1", KeyEvent.KEYCODE_BUTTON_R1), L2("L2", KeyEvent.KEYCODE_BUTTON_L2), R2("R2", KeyEvent.KEYCODE_BUTTON_R2),
        L3("Left stick, pressed", KeyEvent.KEYCODE_BUTTON_THUMBL), R3("Right stick, pressed", KeyEvent.KEYCODE_BUTTON_THUMBR), START("Start", KeyEvent.KEYCODE_BUTTON_START)
    }
    private val padHeld = mutableSetOf<Pad>()
    private var layout = mapOf<Pad, Int>() // what they do on this console, or in this game

    private fun usual(): Map<Pad, Int> {
        val swap = prefs.getBoolean(own("swapAB"), prefs.getBoolean("swapAB", false)) // a setting there was before these
        val m = mapOf(Pad.A to (if (swap) Gp.B else Gp.A), Pad.B to (if (swap) Gp.A else Gp.B), Pad.X to (if (swap) Gp.Y else Gp.X), Pad.Y to (if (swap) Gp.X else Gp.Y),
            Pad.L1 to Gp.L, Pad.R1 to Gp.R, Pad.L3 to Gp.STICK, Pad.START to Gp.START) +
            // Most of the ColecoVision's games start with a key, and * and # are play again, or choose again
            if (has() and Gp.KEYS != 0) mapOf(Pad.START to Gp.KEY0.shl(1), Pad.X to Gp.KEY0.shl(2), Pad.Y to Gp.KEY0.shl(3), Pad.L1 to Gp.STAR, Pad.R1 to Gp.HASH) else emptyMap()
        return m.filterValues { it and has() != 0 }
    }
    private fun has() = controls.has or if (system === Machine.GP2X) Gp.STICK or Gp.VOLUP or Gp.VOLDOWN else 0
    private fun forGame() = "buttons in ${stateName()} ${system?.name}"
    private fun justThisGame() = card.isNotEmpty() && gp2x?.kind != Kind.MENU && prefs.contains(forGame())
    private fun readLayout() {
        val could = canPair
        canPair = Native.players() > 1
        if (could != canPair) { letGo2(); updateControls() }
        val kept = prefs.getString(if (justThisGame()) forGame() else own("buttons"), null)
        layout = if (kept == null) usual() else kept.split(' ').filter { ':' in it }.mapNotNull { p -> Pad.entries.firstOrNull { it.name == p.substringBefore(':') }?.let { it to (p.substringAfter(':').toIntOrNull() ?: 0) } }.toMap()
    }
    private fun keepLayout() = prefs.edit().putString(if (justThisGame()) forGame() else own("buttons"), layout.entries.joinToString(" ") { "${it.key.name}:${it.value}" } + " ").apply()

    private fun nameOf(bit: Int) = controls.names[bit] ?: BUTTONS.firstOrNull { it.second == bit }?.first ?: "Nothing"
    private fun chooseButtons(select: Int = 0) {
        readLayout()
        val rows = Pad.entries.map { p -> Row("${p.label}:  ${nameOf(layout[p] ?: 0)}") { chooseFor(p) } }.toMutableList()
        if (card.isNotEmpty() && gp2x?.kind != Kind.MENU) rows += Row("Just for $card: ${if (justThisGame()) "on" else "off"}", "Its own layout, apart from the ${machine()}'s") {
            if (justThisGame()) prefs.edit().remove(forGame()).apply()
            else prefs.edit().putString(forGame(), "").apply().also { keepLayout() }
            chooseButtons(panel.selection)
        }
        rows += Row("Restore defaults") {
            layout = usual()
            if (justThisGame()) keepLayout() else prefs.edit().remove(own("buttons")).apply()
            chooseButtons(panel.selection)
        }
        panelBack = { openMenu(buttonsRow) }
        showPanel("Buttons: " + if (justThisGame()) card else machine(), "Yours, and what they do. With Select held they're the shortcuts, whatever they do here", rows, select)
    }
    private fun chooseFor(p: Pad) {
        val now = layout[p] ?: 0
        val all = listOf("Nothing" to 0) + BUTTONS.filter { it.second and has() != 0 }
        panelBack = { chooseButtons(p.ordinal) }
        showPanel("${p.label} is", "", all.map { (name, bit) -> Row((if (bit == now) "\u2713 " else "") + if (bit == 0) name else nameOf(bit)) { layout = layout + (p to bit); keepLayout(); chooseButtons(p.ordinal) } }, all.indexOfFirst { it.second == now })
    }

    private fun keyFor(code: Int): Int = when (code) {
        KeyEvent.KEYCODE_DPAD_LEFT -> Gp.LEFT
        KeyEvent.KEYCODE_DPAD_RIGHT -> Gp.RIGHT
        KeyEvent.KEYCODE_DPAD_UP -> Gp.UP
        KeyEvent.KEYCODE_DPAD_DOWN -> Gp.DOWN
        KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_DEL -> Gp.SELECT
        // A keyboard's
        KeyEvent.KEYCODE_X -> Gp.A
        KeyEvent.KEYCODE_Z -> Gp.B
        KeyEvent.KEYCODE_C -> Gp.X
        KeyEvent.KEYCODE_V -> Gp.Y
        KeyEvent.KEYCODE_A -> Gp.L
        KeyEvent.KEYCODE_S -> Gp.R
        KeyEvent.KEYCODE_ENTER -> Gp.START
        in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> Gp.KEY0 shl (code - KeyEvent.KEYCODE_0)
        in KeyEvent.KEYCODE_NUMPAD_0..KeyEvent.KEYCODE_NUMPAD_9 -> Gp.KEY0 shl (code - KeyEvent.KEYCODE_NUMPAD_0)
        KeyEvent.KEYCODE_STAR, KeyEvent.KEYCODE_NUMPAD_MULTIPLY, KeyEvent.KEYCODE_MINUS -> Gp.STAR
        KeyEvent.KEYCODE_POUND, KeyEvent.KEYCODE_EQUALS -> Gp.HASH
        else -> 0
    }

    private fun press(p: Pad, down: Boolean) {
        usedPad()
        if (down) { if (padHeld.add(p)) shortcuts.other() } else padHeld -= p
        sendButtons()
    }

    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        val down = e.action == KeyEvent.ACTION_DOWN
        val first = down && e.repeatCount == 0
        if (panel.visibility == View.VISIBLE) {
            isTwo(e.device)
            when (e.keyCode) {
                KeyEvent.KEYCODE_DPAD_UP -> if (down) panel.move(-1)
                KeyEvent.KEYCODE_DPAD_DOWN -> if (down) panel.move(1)
                KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_PAGE_UP -> if (down) panel.move(-8)
                KeyEvent.KEYCODE_BUTTON_R1, KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.KEYCODE_PAGE_DOWN -> if (down) panel.move(8)
                KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_BUTTON_START -> if (first && !busy) panel.choose()
                KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE -> if (first && !busy) panel.back()
                KeyEvent.KEYCODE_BUTTON_X -> if (first && !busy) panel.extra()
                else -> return super.dispatchKeyEvent(e)
            }
            return true
        }
        if (shelfOn) {
            isTwo(e.device)
            if (e.device?.supportsSource(InputDevice.SOURCE_GAMEPAD) == true || e.keyCode == KeyEvent.KEYCODE_DPAD_DOWN) shelf.pads = true
            when (e.keyCode) {
                KeyEvent.KEYCODE_DPAD_UP -> if (down) shelf.move(0, -1)
                KeyEvent.KEYCODE_DPAD_DOWN -> if (down) shelf.move(0, 1)
                KeyEvent.KEYCODE_DPAD_LEFT -> if (down) shelf.move(-1, 0)
                KeyEvent.KEYCODE_DPAD_RIGHT -> if (down) shelf.move(1, 0)
                KeyEvent.KEYCODE_BUTTON_L1 -> if (down) shelf.side(-1)
                KeyEvent.KEYCODE_BUTTON_R1 -> if (down) shelf.side(1)
                KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_PAGE_UP -> if (down) shelf.page(-1)
                KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_PAGE_DOWN -> if (down) shelf.page(1)
                KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER -> if (first && !busy) shelf.choose()
                KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE -> if (first && !busy) shelfBack()
                KeyEvent.KEYCODE_BUTTON_X, KeyEvent.KEYCODE_F -> if (first && !busy) shelf.find()
                KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_S -> if (first && !busy) shelf.settings()
                KeyEvent.KEYCODE_BUTTON_SELECT, KeyEvent.KEYCODE_TAB -> if (first) shelf.all()
                KeyEvent.KEYCODE_BUTTON_START, KeyEvent.KEYCODE_BUTTON_MODE, KeyEvent.KEYCODE_MENU, KeyEvent.KEYCODE_F1 -> if (first && !busy) { if (system != null && switchedOn) openMenu() else shelf.settings() }
                else -> return super.dispatchKeyEvent(e)
            }
            return true
        }
        if (isTwo(e.device) && keyOfTwo(e)) return true
        val b = keyFor(e.keyCode)
        if (b == Gp.SELECT) { usedPad(); if (first || !down) shortcuts.select(down); return true }
        withSelect(e.keyCode)?.let { w -> if (shortcuts.press(w, down)) { usedPad(); return true } }
        Pad.entries.firstOrNull { it.code == e.keyCode }?.let { p -> if (first || !down) press(p, down); return true }
        if (b != 0) {
            usedPad()
            if (first) shortcuts.other()
            keyButtons = if (down) keyButtons or b else keyButtons and b.inv()
            sendButtons()
            return true
        }
        when (e.keyCode) {
            KeyEvent.KEYCODE_BACK, KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BUTTON_MODE, KeyEvent.KEYCODE_MENU -> if (first) openMenu()
            // A keyboard's, as RetroArch has them
            KeyEvent.KEYCODE_F1 -> if (first) openMenu()
            KeyEvent.KEYCODE_F2 -> if (first) shortcut(Shortcuts.Act.SAVE, true)
            KeyEvent.KEYCODE_F4 -> if (first) shortcut(Shortcuts.Act.LOAD, true)
            KeyEvent.KEYCODE_F6 -> if (first) shortcut(Shortcuts.Act.SLOT_DOWN, true)
            KeyEvent.KEYCODE_F7 -> if (first) shortcut(Shortcuts.Act.SLOT_UP, true)
            KeyEvent.KEYCODE_R -> if (first || !down) shortcut(Shortcuts.Act.REWIND, down)
            KeyEvent.KEYCODE_SPACE, KeyEvent.KEYCODE_TAB -> if (first || !down) shortcut(Shortcuts.Act.FAST, down)
            else -> return super.dispatchKeyEvent(e)
        }
        return true
    }

    override fun dispatchGenericMotionEvent(e: MotionEvent): Boolean {
        if (e.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK || e.action != MotionEvent.ACTION_MOVE) return super.dispatchGenericMotionEvent(e)
        var b = 0
        fun read(ax: Int, ay: Int) {
            val x = e.getAxisValue(ax)
            val y = e.getAxisValue(ay)
            if (x < -0.45f) b = b or Gp.LEFT
            if (x > 0.45f) b = b or Gp.RIGHT
            if (y < -0.45f) b = b or Gp.UP
            if (y > 0.45f) b = b or Gp.DOWN
        }
        read(MotionEvent.AXIS_HAT_X, MotionEvent.AXIS_HAT_Y)
        val hat = b
        read(MotionEvent.AXIS_X, MotionEvent.AXIS_Y)
        val two = isTwo(e.device)
        if (panel.visibility == View.VISIBLE || shelfOn) {
            if (b != menuStick) {
                menuStick = b
                handler.removeCallbacks(menuRepeat)
                if (b != 0) { menuMove(); handler.postDelayed(menuRepeat, 400) }
            }
            return true
        }
        menuStick = 0
        if (b != 0) usedPad()
        val right = maxOf(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)) > 0.5f
        val left = maxOf(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)) > 0.5f
        if (two) {
            stickButtons2 = b
            if (right) padHeld2 += Pad.R2 else padHeld2 -= Pad.R2
            if (left) padHeld2 += Pad.L2 else padHeld2 -= Pad.L2
            sendButtons()
            return true
        }
        // On many gamepads the D-pad and triggers are axes, not buttons
        fun axis(w: Shortcuts.With, down: Boolean): Boolean {
            if (down == (w in hats)) return down && w in taken
            val p = if (w == Shortcuts.With.R2) Pad.R2 else if (w == Shortcuts.With.L2) Pad.L2 else null
            if (down) { hats += w; if (shortcuts.press(w, true)) taken += w else if (p != null) press(p, true) }
            else { hats -= w; taken -= w; shortcuts.press(w, false); if (p != null) press(p, false) }
            return w in taken
        }
        if (axis(Shortcuts.With.LEFT, hat and Gp.LEFT != 0)) b = b and Gp.LEFT.inv()
        if (axis(Shortcuts.With.RIGHT, hat and Gp.RIGHT != 0)) b = b and Gp.RIGHT.inv()
        if (axis(Shortcuts.With.UP, hat and Gp.UP != 0)) b = b and Gp.UP.inv()
        if (axis(Shortcuts.With.DOWN, hat and Gp.DOWN != 0)) b = b and Gp.DOWN.inv()
        axis(Shortcuts.With.R2, right)
        axis(Shortcuts.With.L2, left)
        if (b and stickButtons.inv() != 0) shortcuts.other()
        if (b != stickButtons) { stickButtons = b; sendButtons() }
        return true
    }
    private val hats = mutableSetOf<Shortcuts.With>()  // held, of those that are axes
    private val taken = mutableSetOf<Shortcuts.With>() // and that a shortcut took

    private fun menuMove() {
        if (panel.visibility != View.VISIBLE) {
            shelf.move(if (menuStick and Gp.LEFT != 0) -1 else if (menuStick and Gp.RIGHT != 0) 1 else 0, if (menuStick and Gp.UP != 0) -1 else if (menuStick and Gp.DOWN != 0) 1 else 0)
            return
        }
        if (menuStick and Gp.UP != 0) panel.move(-1)
        else if (menuStick and Gp.DOWN != 0) panel.move(1)
        else if (menuStick and Gp.LEFT != 0) panel.move(-8)
        else if (menuStick and Gp.RIGHT != 0) panel.move(8)
    }
    private val menuRepeat: Runnable = object : Runnable {
        override fun run() {
            if (menuStick == 0 || (panel.visibility != View.VISIBLE && !shelfOn)) return
            menuMove()
            handler.postDelayed(this, 110)
        }
    }
}
