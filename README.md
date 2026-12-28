# Kilobyte Console

An emulator for lots of consoles, for Android, Windows, macOS and Linux, the rarer handhelds first, and some that aren't:

| Console | | Files |
|---|---|---|
| Atari 2600 | 1977 | `.a26`, `.bin` |
| ColecoVision | 1982 | `.col`, `.rom`, `.bin` |
| Sega SG-1000 | 1983 | `.sg` |
| Nintendo NES, or Famicom | 1985 | `.nes`, `.bin` |
| Sega Master System | 1986 | `.sms`, `.bin` |
| NEC PC Engine, or TurboGrafx-16 | 1987 | `.pce`, `.bin` |
| Sega Mega Drive, or Genesis | 1988 | `.md`, `.gen`, `.smd`, `.bin` |
| Atari Lynx | 1989 | `.lnx`, `.lyx`, `.o` |
| Nintendo Game Boy | 1989 | `.gb`, `.bin` |
| Super Nintendo, or Super Famicom | 1990 | `.sfc`, `.smc`, `.fig`, `.swc`, `.bin` |
| Bit Corporation Gamate | 1990 | `.gam`, `.bin` |
| Sega Game Gear | 1990 | `.gg`, `.bin` |
| Watara Supervision | 1992 | `.sv`, `.bin` |
| Mega Duck, or Cougar Boy | 1993 | `.duck`, `.md1`, `.md2`, `.bin` |
| Tiger Game.com | 1997 | `.tgc`, `.bin` |
| SNK Neo Geo Pocket | 1998 | `.ngp` |
| Nintendo Game Boy Color | 1998 | `.gbc`, `.cgb`, `.gb` |
| Bandai WonderSwan | 1999 | `.ws` |
| SNK Neo Geo Pocket Color | 1999 | `.ngc`, `.ngpc` |
| Bandai WonderSwan Color | 2000 | `.wsc` |
| Nintendo Game Boy Advance | 2001 | `.gba`, `.agb`, `.bin` |
| Nintendo Pokémon Mini | 2001 | `.min` |
| GamePark GP32 | 2001 | `.smc`, `.fxe`, `.gxb` |
| GamePark Holdings GP2X | 2005 | `.gpe` |

All of them can be in zips. A `.bin` is recognised by what's in it. None needs a start-up ROM from the console: those here are our own, but for the Pokémon Mini's,
which is Team Pokemé's free one, and the Game.com's, which is COMplete's. The Game.com can use Tiger's own too, if you have it: `.bin` files of 4 KB and 256 KB,
zipped or not. The Game Boy Advance can use Nintendo's (16 KB), though it doesn't need to. The ColecoVision's is enough for homebrew, but most of the games that were sold need Coleco's own: a file of 8 KB, often called `coleco.rom`. Open each once (on Android; not on computers yet), and they're kept in the `bios` folder.
No games are included, nor any firmware or ROMs of the makers'.

This began as GPem, a GP32 and GP2X emulator, and that's still what those two parts are called.

| | Keyboard | Gamepad |
|---|---|---|
| D-pad | Arrows | D-pad / left stick |
| A / B | X / Z | East / South |
| L / R | A / S | Shoulders |
| Start / Select | Enter / Backspace | Start / Back |

On a gamepad, shortcuts are always with Select held: R1 save state, L1 load it, Left and Right change the slot, R2 fast forward, L2 rewind
(consoles with cartridges), Start the menu (on a computer, the list of keys). No button is a shortcut by itself. See `GUIDELINES.md` for what every console does the same way.

On a keyboard: F1 open a file (the menu, on Android), F2 save state, F4 load it, F6 and F7 change the slot, R rewind, hold Tab to fast-forward. On a computer
also: F3 go back to the GP32, F5 reset, F9 the GP2X's menu, F10 choose the GP32's firmware, P pause, F11 full screen, H shows the keys.

Leaving a game keeps your place in it: for Resume in the menu, on Android, and for when you next open it on a computer.

## GP32

GPem has its own free firmware (in `firmware/`), so homebrew runs with nothing else needed. Open:

- a program: `.fxe` or `.gxb` or a zip of one with its data files
- a card image: `.smc`, zipped or not
- a GamePark firmware dump, if you have one: a 512 KB `.bin`

GamePark's own games are copy-protected: each is tied to its card by the original firmware, so those
need a dump of it. GPem then uses it for those games by itself. No firmware dumps or games are included.

A GamePark multi-firmware may want a button held at power-on: hold it while pressing F5.

Changes to a card are saved to a copy in Kilobyte Console's own settings folder. Your original image is never modified.

## GP2X

Choose the GP2X under Console in the menu (F9 on a computer, which asks for the folder your programs are in; Shift+F9 to change it). It starts
at GMenu2X, with every GP2X program found, zipped or not, sorted into games, emulators, interpreters (game engines) and
applications. Quitting a program goes back there. The links are yours to change: Select has the options, and what you delete
stays deleted. Zips are read as they are, without unpacking.

To run one program by itself, open its `.gpe` (or a tool's `.gpu`), on its own (its whole folder goes with it) or in a zip. No firmware is needed: the GP2X runs Linux, and
GPem answers its programs' system calls itself. What programs save goes in a `gp2x` folder, and the originals aren't touched.
C and V are X and Y, Space the stick's click, = and - the volume. The picture is the F200's touchscreen: touch it, or use the
mouse on a computer. (Its clock can start up to 20 minutes out, as SDL for the GP2X can't read the touchscreen at some times.)

If the program is part of a whole memory card, or of a pack laid out as one (at least three of `roms`, `games`, `emulators`,
`interpreters`, `tools` and `autorun.gpu` at the top), all of that is on the card too, so emulators find the `roms` folder and
menus such as GMenu2X can start other programs. Ports of commercial games need the game's own files beside them, such as
`duke3d.grp` or `hexen.wad`: if a program stops because it couldn't find something, GPem says what it was looking for and where to
put it: a file in its place in the `gp2x` folder appears beside the program, even if the program is in a zip.

Games that play MIDI music, such as Duke Nukem 3D and Doom, have instruments to play it with. The menu starts the 3D ones at
266 MHz, as their owners tended to; its Edit option changes that.

Video players such as Mp2x work: the console's video chip is emulated, with Xvid's decoder in place of its maker's. It plays AVI files
with DivX 4 or 5 or XviD pictures and MP3 sound, as the GP2X did; not DivX 3 yet (sound only), nor newer kinds such as H.264. Films can
go in the player's own folder, or its place in the `gp2x` folder.

Terminals such as Termula2x work too, with GPem's own shell to type at: `help` lists what it can do.

This is new. Working: programs on their own and with shared libraries (GPem has its own builds of SDL and the rest: see
`gp2x`), threads, sound, the frame buffer, the second processor (ARM940T), video layers, basic 2D graphics hardware,
the touchscreen, video decoding and scaling, pseudo-terminals, shell scripts, cramfs disc images and save states. A state holds what the program has changed, but not its own files: keep those as they are.

## Playing together

The GP32's wireless link works, for games that had it, such as Little Wizard (Multi Play, RF Mode). Start the game on two devices
on the same network, phones, handhelds or computers, and choose wireless on both: they find each other by themselves.
Nothing goes beyond your own network, and nothing is listening until a game asks. Computers may ask whether to let Kilobyte Console through the firewall.
Commercial games need GamePark's own firmware.

## Windows, macOS and Linux

Android comes first for now, so these builds, on the repo's `desktop` release, may be behind it. They aren't signed.
On a Mac, if it won't open: System Settings, Privacy & Security, Open Anyway. On Windows: More info, Run anyway.

## Android

Every push to `main` builds `KilobyteConsole.apk` and puts it on the repo's `latest` release.
It opens on a shelf of all the consoles: tabs along the top, or L1 and R1, with each one's games beneath, and Recent for what's been played lately on any of them. A game
carries on from where it was left. Settings (Y) has a console's own, including any BIOS it needs. Games are found by themselves in folders named as ES-DE and others name them, such as
`ROMs/megadrive`; for any others, Find games (X), go to the folder and press Use this folder. To get to the shelf from a game, hold Select and press Up, swipe across the picture,
touch the four squares, or use Console in the menu.
Games' pictures come from `KilobyteConsole/art/<console>/<game>.png`, from beside the games, or from what ES-DE or RetroArch have fetched on the same device. Game pictures, in the menu, gets the rest from our own web site,
but only when you choose Get pictures; the site's asked for its list and for those pictures, and nothing about you or your games is sent. You can also use what's on the screen as a game's picture. Failing all of those, it's how the game
looked when you left it, or a plain cover with its name on. To get them from a site of your own, run `tools/console_art.py` on it, and put its address in `KilobyteConsole/art/from.txt`.
For another picture of a console, put one in `KilobyteConsole/art/icons`, named as it is in the app: `Game Boy.png`.
With two screens, the game is on the bigger one, and the other has the shelf, the game's save slots with pictures and the touch controls, each on a tab. The shelf can be looked
through there by touch while a game goes on. Select and Down swaps the screens. A game opened from another app, or a file manager, goes to its console by itself. Everything is kept in a `KilobyteConsole` folder. Saves are kept in its `saves`, and save states (five for each game) in `states`. A `GPem` folder from before the change of name is renamed, with everything in it. Back opens the menu.
Players, in the menu, has two on the Atari 2600, ColecoVision, SG-1000, NES, Master System, PC Engine, Mega Drive and Super Nintendo: the gamepad that you choose it with is the first, and any other is the second. With only one gamepad, the touch controls are the second.

## Building

    cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build

`-DGPEM_APP=OFF` builds the core and tests alone. SDL3 is downloaded automatically.

## Layout

- `android/` the app. `Shelf.kt` is the consoles and their games, `Library.kt` finds those and their pictures, `Pictures.kt` fetches more, and `Looks.kt` has the consoles' colours and pictures.
- `core/console.*` what every console that takes cartridges looks like to the apps, and the list of them. Adding one is a class in
  `core/consoles/` and a line in that list. `core/consoles/m6502.*` is Kilobyte's 6502 and 65C02, `z80.*` its Z80 and `m68000.*` its 68000.
  `tests/consoles/` has test cartridges of our own (`build.sh`, with cc65, SDCC, NASM, GNU's binutils for the 68000, and Python), which `console_test` checks.
- `core/arm9.*` ARM920T/ARM940T CPU, MMU and MPU. No globals, so the GP2X can use two.
- `core/linux.*` the GP2X's Linux; `core/shell.cpp` its shell and small commands; `core/terminal.cpp` typing at it, and terminals; `core/video.*` video decoding and scaling; `core/cramfs.*` disc images; `core/zip.*` zips;
  `core/gp2x_menu.cpp` what goes in the menu, and where.
- `core/jit.h`, `core/jit_arm64.inc` the recompiler, for 64-bit ARM: most Android devices, Apple silicon and Raspberry Pi.
  It turns programs into the device's own code, and matches the interpreter to the clock. PCs and 32-bit devices use the
  interpreter. If it ever goes wrong, turn it off in the Android app's menu, or start the desktop app with `--interpret`.
- `core/gp32.*` the console: S3C2400 peripherals, LCD, sound, serial ports, EEPROM. `core/radio.*` the wireless link.
- `core/gp2x.*` the GP2X's chips. `core/linux.*` stands in for its Linux kernel, and `core/fpa.cpp` for the floating-point
  instructions that kernel emulated.
- `core/smartmedia.*` the memory card. `core/cardimage.*` makes cards from files.
- `firmware/` GPem's own GP32 firmware, written from the published call names and observed behaviour.
  `firmware/build.sh` (clang and lld) turns it into `core/firmware_image.inc`.
- `android/` Android app. `desktop/` SDL3 app. `tests/` CPU tests, headless runners, a fuzzer that compares against
  Unicorn/QEMU, and `recompiler_test`, which compares the recompiler with the interpreter on random programs.

## Not done yet

Exact memory timing (instructions and caches are timed, memory speeds are estimates), USB (PC-Link). The firmware's card functions for programs cover reading and writing
through the SDK's own library; USB calls answer "not connected".

The Supervision, Gamate and Mega Duck have been tried with our own test cartridges, and programs made with cc65 and GBDK, and not much else yet.
The WonderSwan's processor passes all of Fredrik Ahlström's CPU test, whose answers are from real ones, and its hardware test but for one part, a factory
test mode of the sound. Its pictures are the same, dot for dot, as Mednafen's on ten thousand made-up screens. Games that are played on its end are turned
upright; then the D-pad is its Y buttons, and the other four its X ones. Held flat, those four and L and R are Y1 to Y4, A and B. What games save is kept in
`saves`, in a folder for each console, as plain `.sav` files (on Android; not on computers yet). Its link cable isn't there, nor cartridges with flash memory.
The Neo Geo Pocket's processor gives the same answers as Mednafen's on millions of random instructions, its pictures are the same on thousands of random screens but for two slips of Mednafen's, and homebrew
games play the same in both. How long things take comes from tests that the NgpCraft project ran on real ones: on the 26 results that they published for five of
their cartridges, it's within 1.5%, and 0.7% on average. The games that SNK sold haven't been tried. Its start-up ROM's jobs are done by code of our own, so it asks for no language or clock at first: it's in
English, and the time is your device's. What games save is kept in the way that other emulators keep it, but as a `.sav`. The link cable isn't there. Option is Start.
The Game Boy Advance passes all of Julian Smolka's gba-tests, and the arithmetic of ArmWrestler, and is within a few clocks on most of the NanoBoyAdvance team's tests of the hardware's timing. Thirty homebrew games from the gbadev community's
collection run and look right, among them Apotris, Feline, Varooom 3D, Skyland, Butano Fighter and µCity Advance. No commercial games have been tried yet. Saves of every kind work, and so does the clock that a few games have. Nintendo's BIOS isn't needed, but it can be used: a file of 16 KB,
often called `gba_bios.bin`. The link cable isn't there, nor rumble, tilting, or the light sensor.
The Super Nintendo passes all of Peter Lemon's tests of its two processors, and his test pictures, high-resolution and Mode 7 ones among them, look right, as do Brad Smith's. No commercial games have been tried yet. What games save is kept. Games with another chip in
the cartridge say which they need, as none is here yet: the DSP (Super Mario Kart, Pilotwings), Super FX (Star Fox, Yoshi's Island), SA-1 (Super Mario RPG, Kirby Super Star), CX4, S-DD1, SPC7110, OBC1 and ST ones. Nor are the mouse, Super Scope or Multitap.
The Pokémon Mini's pictures are the same, dot for dot, as PokeMini's on a thousand made-up ones, its processor gives the same answers as PokeMini's but for a few rare
cases, mostly sums in decimal, where it follows minimon, and homebrew plays the same in both. The games that Nintendo sold haven't been tried. C is R, shaking it is L, and its power button is Start. Your device vibrates when it does.
The LCD takes four of its pictures to change, which gives the greys that games flicker to get. The infra-red link isn't there, nor PokeMini's own colour files.
The Game.com's processor gives the same answers as MAME's on six million random instructions, but for the overflow flag and a few forms where MAME's authors say that they
were guessing, or have since been shown to be wrong; and how fast its timers and sound go is from what COMplete's authors measured in films of real ones. It's been tried with both BIOSes, our own
test cartridge and COMplete's two demonstrations. The games that Tiger sold haven't been tried. Tiger's own BIOS turns away homebrew that doesn't have the marks it looks for: for that, choose the
built-in one, in the menu. Touch the picture for its touchscreen. C is X, D is Y, Sound is L, Pause is Start and Menu is Select. With no cartridge in, it's got a menu of its own. It turns itself off
when it's left alone, and any button turns it on again. Its link cable and modem aren't there, nor its second slot, and its clock starts from nothing each time.
The Lynx's sprites are the same, dot for dot, as Handy's on tens of thousands of made-up ones. Games that are played with it on its side are turned upright.
Its link cable isn't there, nor saving to a cartridge's memory (which only homebrew has). Its option buttons are L and R, and Pause is Start.
The Mega Drive runs our own test cartridge, all of the samples that come with Stephane Dallongeville's SGDK (one of which needed two mistakes of its own put right), and Nightwolf-47's
KłełeAtoms, which plays well. No commercial games have been tried yet. Its 68000 is Kilobyte's, which has been checked against SingleStepTests' 68000 suite there.
Cartridges with a battery keep their saves, and those of more than 4 MB work. A six-button pad is plugged in for games whose header asks for one, and one with three for the rest:
Y, B and A are its A, B and C, L, X and R its X, Y and Z, and Select is Mode. Games that are only for Europe run at the European speed. There are no CDs, 32X or
light gun, nor the kind of save that some sports games and a few others had, in a serial chip; and Master System games are for the Master System here.
The PC Engine's processor does just as all 640,000 of SingleStepTests' cases say, cycle for cycle, but for nine that turn on something the tests don't tell. Neptuno Ataca, Beer Girl Stadium and yhzmr442's 3-D shooter play, and R. Galland's test cards
look right; no commercial games have been tried yet. Japan's and America's HuCards both start, and what's saved in the memory that the CD drive or Tennokoe Bank
added is kept. A second player's pad is plugged in with NEC's Multitap. There are no CDs, SuperGrafx games or six-button pads.
The NES passes 130 of the 147 checks in AccuracyCoin, which is about as hard as they come, and all of Blargg's for its processor, picture, sound and interrupts. One about samples stopping the
processor, and one of the MMC3's timing on the last line, it doesn't. Some sixty kinds of cartridge board are here, with saves, among them all of Nintendo's own that were widely used, and the extra sound of Konami's VRC6, Namco's, Sunsoft's and the MMC5; fourteen kinds,
those of most games, pass Holy Mapperel's tests of them; the rest have mostly been tried with nothing but random data. BladeBuster, Streemerz and dozens of old demos run; no commercial games have been tried. European games run at the European speed if their file says that they
are. The eight lines at the top and bottom that televisions hid aren't shown. There's no light gun, disk system, VRC7 music, or saving in Bandai's games.
The Atari 2600 has been tried with our own test cartridge, and no games yet. Start is Reset and Select is Select; L and R are its two difficulty switches, and X changes between joysticks and paddles, which it picks by how the game looks for them.
Paddles turn with Left and Right, more finely with Up or Down held. Cartridges that change parts in the ways of Atari, Parker Brothers, Tigervision, Activision, M Network, CBS and UA work, and so does the chip in Pitfall II. The Supercharger, keypads and driving controllers aren't there, nor new cartridges with an ARM processor in.
The ColecoVision has been tried with our own test cartridge, and 24 of the examples that come with Oscar Toledo G.'s CVBasic, among them the games Viboritas, Space Attack and Brinquitos. No commercial games have been tried yet, nor Coleco's own BIOS. Its keypad is with the touch controls, on the number keys of a keyboard (with - and = for * and #), and in the menu; on a gamepad, Start is 1, X and Y are 2 and 3,
and L1 and R1 are * and #, unless you choose others. The BIOS that's built in (`core/consoles/coleco_bios.s`) has Coleco's calls for the picture, controllers, timers and random numbers, but not its music or moving objects: a game that calls for those is silent, or says that it needs Coleco's.
Cartridges of up to 1 MB work. Opcode Games' Super Game Module is always plugged in, with its 32 KB of memory and its sound chip, and has been tried with the same examples built for it, but no games of its own. The roller controller, steering wheel and Super Action Controllers aren't there, nor the memory that a few cartridges keep things in.
The SG-1000 has been tried with our own test cartridge and a program made with sverx's SGlib, and no games yet. Cartridges with memory in them work, as do some of the ones made from MSX games.
The SC-3000 computer's keyboard isn't there, nor its cartridges.
The Master System and Game Gear pass all of FluBBa's VDPTest for the Master System, which checks the picture chip and its timing, to the dot, against the real thing; and all
of the ZEXALL processor test. Three open-source games play well: Haroldo's
Dragon Blaster, Grz-'s 2048, and Liam Hays's Tunnel for the Game Gear. No commercial games have been tried yet. Sega's cartridges, Codemasters' and most Korean ones work, with saves, and Game Gear cartridges that are really Master System games
are played as those. Codemasters' Master System games run at the European speed, as they were made for it; everything else runs at the American and Japanese one. There's no FM sound,
light gun, paddle, 3-D glasses or link cable, nor the few baseball games' own kind of save.
The Game Boy and Game Boy Color pass all of Blargg's tests that were tried, for the processor, timing and sound; every one of Mooneye's for the Game Boys that they are; and both of Matt
Currie's acid tests, dot for dot. Of Gambatte's four and a half thousand or so, which are about things that hardly any game depends on, they pass 70%. Two open-source
games have been played on them too: Antonio Niño Díaz's µCity, saving and loading a city, and Tangram's Tobu Tobu Girl. No commercial games have been tried yet. A `.gb` that has colours starts as a Color's, unless you've chosen the Game Boy. Plain Game Boy games are in four greens, as on the first ones. Saves are kept as other emulators
keep them, clock and all, and the clock goes on while you're away. Rumble cartridges shake your device. There's no link cable, infra-red, printer, camera or Super Game Boy, nor Kirby Tilt 'n' Tumble's tilting.
The Mega Duck's processor, timing and sound pass all of Blargg's tests for the Game Boy, which it nearly is. The Supervision's link cable isn't there.

## Credits

The pictures of games that it gets are gathered by the [libretro-thumbnails](https://github.com/libretro-thumbnails/libretro-thumbnails) project and its contributors, and made smaller. None of them are in this repository. The art is the work of each game's developers and publishers.
The consoles' pictures are from KyleBing's [Retro game console icons](https://github.com/KyleBing/retro-game-console-icons) (CC BY 4.0), but for four from photographs on Wikimedia Commons: the Gamate by Miguel Durán (CC BY-SA 2.5), the GP32 by Neuroblaster (CC BY-SA 4.0), the GP2X by Taras (CC BY-SA 3.0) and the Game.com by Evan-Amos (public domain). All have been changed: see `notices/licences/console_icons.txt`.
The WonderSwan follows the WStech document by Judge and Dox, MAME, Mednafen as libretro keeps it, the WSdev wiki, and the tests of Fredrik Ahlström, Robert Peip and asie.
The Neo Geo Pocket follows MAME, Mednafen as libretro keeps it (which was NeoPop), and the measurements of real ones by Tixul and Napsterix, for NgpCraft. Its lettering is
Daniel Hepper's, and Num Kadoma's Misaki Gothic for the kana.
The Pokémon Mini follows the documents that Team Pokemé and others worked out, JustBurn's PokeMini, and Bryon Vandiver's minimon (ISC licence), whose table of the processor's
times it uses. Its start-up ROM is FreeBIOS, which Team Pokemé put in the public domain.
The Game.com follows Sharp's manual, Wilbert Pol and Robbbert's work for MAME (BSD-3-Clause), and what jonknibbs' COMplete and Jamie Blanks' MiSTer core have since found out.
Its BIOS is COMplete's open one, by jonknibbs (MIT licence), with a voice made by Carnegie Mellon University's Flite: see `notices/licences/gamecom_bios.txt`.
The Lynx follows Epyx and Atari's own documents, as Keith Wilkins' Handy (zlib licence) and MAME worked them out in practice.
The PC Engine follows Hudson's manuals, as others have put them online, and Charles MacDonald's notes; its processor's tests are SingleStepTests', from Sour's Mesen.
The NES follows the NESdev wiki, and the tests of Shay Green, 100thCoin and others there.
The Mega Drive follows Sega's own manual, and what Charles MacDonald, Nemesis, Kabuto, Sauraen and Nuke.YKT found out about its chips from real ones.
The Atari 2600's picture and sound follow Andrew Towers' notes on the TIA, and what the Stella team have found out since.
The Super Nintendo follows Anomie's documents, Martin Korth's fullsnes, the SNESdev wiki, and what Shay Green and the ares team found out about its sound. The 64 bytes that start its sound processor aren't here: code of our own does what they did.
The Game Boy Advance follows Martin Korth's GBATEK.
The ColecoVision follows what's been written of Coleco's own notes for programmers; its built-in BIOS has the same letters as the Neo Geo Pocket's, by Daniel Hepper.
The SG-1000 follows Texas Instruments' TMS9918A manual and Sean Young's notes on it.
The Master System and Game Gear follow Charles MacDonald's and SMS Power's notes, and FluBBa's VDPTest, whose measurements the timing is set by.
The Game Boys follow the Pan Docs and Lior Halphon's SameBoy (Expat licence), and the tests of Shay Green, Joonas Javanainen, Matt Currie and Sindre Aamås.
What's known of the Supervision and Gamate comes from Kevin Horton, Peter Trauner, Groepaz and MAME's drivers for them;
and of the Mega Duck, from GBDK-2020's authors and MAME.
Register layout and pin wiring were checked against MAME's GP32 driver and SmartMedia device
(BSD-3-Clause, Tim Schuerewegen, Raphael Nabet). The firmware's font is Daniel Hepper's public-domain
font8x8. Firmware call numbers come from the GP32 SDK and Mirko Roller's libmirko. CPU tests by Julian Smolka (MIT), in `tests/gba-tests`.

## Licence

Copyright (C) 2026 Pete Walton. Kilobyte Console is free software under the GNU General Public License,
version 3 or later (see `LICENSE`). `third_party/xvid` is Xvid's MPEG-4 decoder (GPL, version 2 or later). `tests/gba-tests` is under its own MIT licence.
No GP32 firmware or games are included.

The desktop app uses SDL3 (zlib licence) and miniz (MIT), downloaded when building.
