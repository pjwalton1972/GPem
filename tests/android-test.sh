#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Runs the APK in an Android emulator with GPem's own test program as firmware.
set -ex
mkdir -p shots
trap 'adb logcat -d > shots/logcat.txt || true' EXIT
# no "Viewing full screen" tip over the pictures
adb shell settings put secure immersive_mode_confirmations confirmed
adb install -r "$1"
adb shell am start -W -n uk.kilobyte.console/.MainActivity
sleep 4
adb exec-out screencap -p > shots/1-welcome.png
# from when it was called GPem
adb shell "mkdir -p /sdcard/GPem/states; echo kept > /sdcard/GPem/states/old.1.state"
adb shell appops set uk.kilobyte.console MANAGE_EXTERNAL_STORAGE allow
adb shell am force-stop uk.kilobyte.console
adb shell am start -W -n uk.kilobyte.console/.MainActivity
sleep 4
adb exec-out screencap -p > shots/2-consoles.png
down() { for i in $(seq $1); do adb shell input keyevent KEYCODE_DPAD_DOWN; done; }
up() { for i in $(seq $1); do adb shell input keyevent KEYCODE_DPAD_UP; done; }
left() { for i in $(seq $1); do adb shell input keyevent KEYCODE_BUTTON_L1; done; sleep 1; }
right() { for i in $(seq $1); do adb shell input keyevent KEYCODE_BUTTON_R1; done; sleep 1; }
# the shelf: Recent, then the consoles, oldest first. turn goes from one of them to another, whichever way's shorter
ALL=("Recent" "Atari 2600" "ColecoVision" "SG-1000" "NES" "Master System" "PC Engine" "Mega Drive" "Atari Lynx" "Game Boy" "Super Nintendo" "Gamate" "Game Gear" "Watara Supervision" "Mega Duck" "Game.com" "Neo Geo Pocket" "Game Boy Color" "WonderSwan" "Neo Geo Pocket Color" "WonderSwan Color" "Game Boy Advance" "Pokemon Mini" "GP32" "GP2X")
at() { for i in "${!ALL[@]}"; do [ "${ALL[$i]}" != "$1" ] || echo $i; done; }
turn() { local n=${#ALL[@]} by; by=$(( ($(at "$2") - $(at "$1") + n) % n )); if [ $((by * 2)) -gt $n ]; then left $((n - by)); else right $by; fi; }
turn "Atari 2600" "Mega Drive"; adb exec-out screencap -p > shots/2-shelf-megadrive.png
adb shell input keyevent KEYCODE_BUTTON_SELECT; sleep 1; adb exec-out screencap -p > shots/2-shelf-all.png
adb shell input keyevent KEYCODE_BACK; sleep 1
turn "Mega Drive" GP32; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 2
adb exec-out screencap -p > shots/2-no-firmware.png
# its menu came up, at Console. Find its games folder, from the list of storage, and use it
down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
adb exec-out screencap -p > shots/2x-storage.png
adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
down $(( $(adb shell "cd /sdcard; ls -d */" | sort -f | grep -n KilobyteConsole | cut -d: -f1) - 1 ))
adb exec-out screencap -p > shots/2y-folders.png
adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
adb shell input keyevent KEYCODE_BUTTON_X; sleep 2
adb exec-out screencap -p > shots/2z-games-folder.png
games() { adb shell input keyevent KEYCODE_BUTTON_X; sleep 1; } # from the shelf to the browser
adb shell cat /sdcard/KilobyteConsole/states/old.1.state | grep kept
adb shell am force-stop uk.kilobyte.console
# firmware from inside zips, chosen with the buttons: first one with nothing in it
python3 - <<'PY'
import zipfile
inc = open("core/firmware_image.inc").read().split("\n", 1)[1]
rom = bytes(int(x) for x in inc.replace("\n", "").split(",") if x)
rom += b"\xff" * (0x80000 - len(rom))
open("original.rom", "wb").write(rom)
program = open("tests/testrom/gpem-test.gxb", "rb").read()
with zipfile.ZipFile("a.zip", "w", zipfile.ZIP_DEFLATED) as z: z.writestr("notes/read me.txt", "nothing here")
with zipfile.ZipFile("b.zip", "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("read me.txt", "x"); z.writestr("one.bin", rom); z.writestr("two.bin", rom)
PY
adb push a.zip /sdcard/KilobyteConsole/a.zip
adb push b.zip /sdcard/KilobyteConsole/b.zip
adb shell am start -W -n uk.kilobyte.console/.MainActivity
sleep 4
games
adb shell input keyevent KEYCODE_BUTTON_A
sleep 1
adb exec-out screencap -p > shots/2a-empty-zip.png
adb shell input keyevent KEYCODE_DPAD_DOWN
adb shell input keyevent KEYCODE_BUTTON_A
sleep 1
adb exec-out screencap -p > shots/2b-zip-list.png
adb shell input keyevent KEYCODE_BUTTON_A
sleep 2
adb exec-out screencap -p > shots/2c-installed.png
adb shell ls -l /sdcard/KilobyteConsole
adb pull /sdcard/KilobyteConsole/firmware.bin got.bin
cmp got.bin original.rom
adb shell am force-stop uk.kilobyte.console
# a homebrew zip: a program with its data in a folder around both
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("0game.zip", "w") as z:
    z.write("tests/testrom/gpem-test.gxb", "Test Game v1/test game.gxb"); z.writestr("Test Game v1/data/level one.dat", b"x" * 70000)
PY
adb push 0game.zip /sdcard/KilobyteConsole/0game.zip
adb logcat -c
adb shell am start -W -n uk.kilobyte.console/.MainActivity
sleep 4
games; up 2 # it was at b.zip last
adb shell input keyevent KEYCODE_BUTTON_A
sleep 6
adb exec-out screencap -p > shots/3-portrait.png
adb shell settings put system accelerometer_rotation 0
adb shell settings put system user_rotation 1
sleep 4
adb exec-out screencap -p > shots/4-landscape.png
for i in $(seq 12); do adb shell input keyevent --longpress KEYCODE_DPAD_RIGHT; done
adb exec-out screencap -p > shots/5-after-keys.png
adb shell input keyevent KEYCODE_BACK
sleep 2
adb exec-out screencap -p > shots/6-menu.png
# save a state (menu: Resume, Console, Open, Reset, Save, Load... Shortcuts, Close; before those, the GP2X has its menu and programs), move left, load it: the box comes back
down 4; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
adb exec-out screencap -p > shots/7-states.png
adb shell input keyevent KEYCODE_BUTTON_A; sleep 4
adb exec-out screencap -p > shots/8-saved.png
adb shell ls -l /sdcard/KilobyteConsole/states | grep "0game.1.state"
for i in $(seq 8); do adb shell input keyevent --longpress KEYCODE_DPAD_LEFT; done
adb exec-out screencap -p > shots/9-moved.png
adb shell input keyevent KEYCODE_BACK; sleep 1
down 5; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
adb shell input keyevent KEYCODE_BUTTON_A; sleep 4
adb exec-out screencap -p > shots/a-loaded.png
# a GP2X program, in a folder in a zip: it runs, answers the buttons, and what it saves is kept
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("gp2x test.zip", "w", zipfile.ZIP_DEFLATED) as z:
    z.write("tests/testrom2x/gpem-test.gpe", "Test 2X/gpem-test.gpe"); z.writestr("Test 2X/readme.txt", "x")
PY
adb push "gp2x test.zip" /sdcard/KilobyteConsole/gp2xtest.zip
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/gp2xtest.zip -t application/zip -n uk.kilobyte.console/.MainActivity
sleep 6
adb exec-out screencap -p > shots/b-gp2x.png
for i in $(seq 8); do adb shell input keyevent --longpress KEYCODE_DPAD_RIGHT; done
adb exec-out screencap -p > shots/c-gp2x-keys.png
adb shell input keyevent KEYCODE_BACK; sleep 2
adb exec-out screencap -p > shots/d-gp2x-menu.png
adb shell input keyevent KEYCODE_BACK; sleep 1
adb shell input tap 1200 200; sleep 1
adb exec-out screencap -p > shots/e-gp2x-touch.png
adb shell input keyevent KEYCODE_HOME; sleep 3
adb shell "ls -lR /sdcard/KilobyteConsole/gp2x"
adb shell "cat '/sdcard/KilobyteConsole/gp2x/gp2xtest/Test 2X/test dir/Save.DAT'" | grep "hello card"
# one that shares libraries: the screen is green if every check in it passed
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("libs.zip", "w", zipfile.ZIP_DEFLATED) as z: z.write("tests/testrom2x/libs-hard.gpe", "libs-hard.gpe")
PY
adb push libs.zip /sdcard/KilobyteConsole/libs.zip
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/libs.zip -t application/zip -n uk.kilobyte.console/.MainActivity
sleep 8
adb exec-out screencap -p > shots/f-gp2x-libs.png
# the touchscreen, on a screen shaped like an unfolded phone's: the controls clear of the picture,
# taps and a line on it; then the list of GP2X programs, and one opened from there
adb shell mkdir -p /sdcard/KilobyteConsole/Paint
adb push tests/testrom2x/touch.gpe /sdcard/KilobyteConsole/Paint/touch.gpe
adb shell settings put system user_rotation 0
adb shell wm size 1248x1972; adb shell wm density 411; sleep 4
adb shell input keyevent KEYCODE_BACK; sleep 1
up 5; adb shell input keyevent KEYCODE_BUTTON_A; sleep 5
adb exec-out screencap -p > shots/g-gp2x-list.png
down 2; adb shell input keyevent KEYCODE_BUTTON_A; sleep 6
adb shell input tap 624 1900; sleep 1
adb shell input tap 312 300; sleep 1
adb shell input tap 936 300; sleep 1
adb shell input swipe 200 600 1000 800 800; sleep 1
adb exec-out screencap -p > shots/h-gp2x-paint.png
# save that, draw a second line, close it altogether, and load it: only the first is there
adb shell input keyevent KEYCODE_BACK; sleep 1
down 4; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 4
adb shell ls -l /sdcard/KilobyteConsole/states | grep "touch.gp2x.1.state"
adb shell input tap 624 1900; sleep 1
adb shell input swipe 200 900 1000 700 800; sleep 1
adb exec-out screencap -p > shots/i-gp2x-more.png
adb shell am force-stop uk.kilobyte.console
adb shell am start -W -n uk.kilobyte.console/.MainActivity; sleep 14
adb shell input keyevent KEYCODE_BUTTON_A; sleep 6 # the shelf has the program that was in it first, to carry on with
adb exec-out screencap -p > shots/j-gp2x-fresh.png
adb shell input keyevent KEYCODE_BACK; sleep 1
down 5; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 4
adb exec-out screencap -p > shots/k-gp2x-loaded.png
# a program that quits says why; and from there, over to the GP32 with its last card
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("duke.zip", "w", zipfile.ZIP_DEFLATED) as z:
    z.write("tests/testrom2x/touch.gpe", "duke/duke"); z.writestr("duke/duke.gpe", "#!/bin/sh\n./duke go\n")
PY
adb push duke.zip /sdcard/KilobyteConsole/duke.zip
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/duke.zip -t application/zip -n uk.kilobyte.console/.MainActivity; sleep 7
adb exec-out screencap -p > shots/l-gp2x-ended.png
down 3; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; left 1; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 3
adb exec-out screencap -p > shots/m0-gp32-chosen.png
down 2; adb shell input keyevent KEYCODE_BUTTON_A; sleep 5 # resume its game
adb exec-out screencap -p > shots/m-back-to-gp32.png
# the GP2X's menu, with all of those in it; it's what comes up again after closing it; one that lacks a file says where to put it
adb shell input keyevent KEYCODE_BACK; sleep 1
# one that's had nothing in it: its settings, and a dark screen behind
down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; turn GP32 Gamate; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 3
adb exec-out screencap -p > shots/m1-gamate-nothing.png
adb shell input keyevent KEYCODE_BACK; sleep 1
adb exec-out screencap -p > shots/m2-gamate-dark.png
turn Gamate GP2X; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 14 # the GP2X, past Recent
adb exec-out screencap -p > shots/m3-gp2x-chosen.png
adb shell input keyevent KEYCODE_BACK; sleep 3
adb exec-out screencap -p > shots/n-menu.png
adb shell am force-stop uk.kilobyte.console
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("lacking.zip", "w", zipfile.ZIP_DEFLATED) as z: z.writestr("games/aaa/aaa.gpe", "#!/bin/sh\n./nothing < data.grp\n")
PY
adb push lacking.zip /sdcard/KilobyteConsole/lacking.zip
adb shell rm /sdcard/KilobyteConsole/gp2x/.programs
adb shell am start -W -n uk.kilobyte.console/.MainActivity; sleep 4
adb exec-out screencap -p > shots/o-gp2x-shelf.png
down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 12 # its menu
adb exec-out screencap -p > shots/o-menu-again.png
adb shell input keyevent --longpress KEYCODE_BUTTON_B # what the GP2X uses to choose
sleep 4
adb exec-out screencap -p > shots/p-lacking.png
adb shell "find /sdcard/KilobyteConsole/gp2x/GMenu2X/sections -type f; ls -d /sdcard/KilobyteConsole/gp2x/lacking/games/aaa"
# cartridges: one by its name; one in a zip, by what's in it, with a state saved; and back to the first from the list of files
adb push tests/consoles/supervision.sv /sdcard/KilobyteConsole/supervision.sv
python3 - <<'PY'
import zipfile
with zipfile.ZipFile("cart.zip", "w", zipfile.ZIP_DEFLATED) as z: z.write("tests/consoles/gamate.gam", "tester.bin"); z.writestr("read me.txt", "x")
PY
adb push cart.zip /sdcard/KilobyteConsole/cart.zip
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/supervision.sv -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/q-supervision.png
# the shortcuts, all with Select held: none is one alone
S=/sdcard/KilobyteConsole/states
with() { adb shell input keycombination -t $2 KEYCODE_BUTTON_SELECT $1; sleep 2; }
for k in L1 R1 L2 R2; do adb shell input keyevent KEYCODE_BUTTON_$k; done; sleep 1
[ -z "$(adb shell ls $S | grep 'supervision.Watara')" ]
adb exec-out screencap -p > shots/q1-none-alone.png
with KEYCODE_BUTTON_R1 150
adb shell ls $S | grep "supervision.Watara Supervision.1.state"
with KEYCODE_DPAD_RIGHT 600
with KEYCODE_BUTTON_R1 600
adb exec-out screencap -p > shots/q2-slot-2.png
adb shell ls $S | grep "supervision.Watara Supervision.2.state"
with KEYCODE_BUTTON_L2 1500
with KEYCODE_BUTTON_L1 150
adb exec-out screencap -p > shots/q3-loaded.png
with KEYCODE_DPAD_LEFT 150
with KEYCODE_BUTTON_START 150
adb exec-out screencap -p > shots/q4-menu.png
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/cart.zip -t application/zip -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/r-gamate.png
adb push tests/consoles/megaduck.duck /sdcard/KilobyteConsole/megaduck.duck
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/megaduck.duck -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/r2-megaduck.png
adb push tests/consoles/lynx.lnx /sdcard/KilobyteConsole/lynx.lnx
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/lynx.lnx -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/r3-lynx.png
adb shell input tap 624 1900; sleep 2
adb exec-out screencap -p > shots/r4-lynx-touch.png
adb push tests/consoles/wonderswan.wsc /sdcard/KilobyteConsole/swan.wsc
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/swan.wsc -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/r5-swan.png
adb push tests/consoles/neogeopocket.ngc /sdcard/KilobyteConsole/pocket.ngc
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/pocket.ngc -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/r7-pocket.png
adb shell input keyevent KEYCODE_BACK; sleep 3
adb shell ls -l "/sdcard/KilobyteConsole/saves/Neo\ Geo\ Pocket\ Color/pocket.sav"
adb shell input keyevent KEYCODE_BACK; sleep 1
adb push tests/consoles/pokemonmini.min /sdcard/KilobyteConsole/mini.min
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/mini.min -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/r8-mini.png
(sleep 1; adb exec-out screencap -p > shots/r9-mini-shaking.png; adb shell dumpsys vibrator_manager > shots/vibrator.txt) & adb shell input keycombination -t 4000 KEYCODE_BUTTON_A KEYCODE_BUTTON_THUMBR; wait
adb shell input keyevent KEYCODE_BACK; sleep 3
adb exec-out screencap -p > shots/r9a-mini-menu.png
adb shell ls -l "/sdcard/KilobyteConsole/saves/Pokemon\ Mini/mini.sav"
adb shell input keyevent KEYCODE_BACK; sleep 1
# the Game.com, with a touch at its top left; then with nothing in it, where it has a menu
adb push tests/consoles/gamecom.tgc /sdcard/KilobyteConsole/game.tgc
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/game.tgc -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 10
adb exec-out screencap -p > shots/ra-gamecom.png
(sleep 1; adb exec-out screencap -p > shots/rb-gamecom-touched.png) & adb shell input swipe 30 170 32 172 3000; wait
adb shell input keyevent KEYCODE_BACK; sleep 3
adb exec-out screencap -p > shots/rc-gamecom-menu.png
adb shell ls -l "/sdcard/KilobyteConsole/saves/Game.com/game.sav"
down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; right 1; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 1
adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; left 1; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 2
adb shell input keyevent KEYCODE_BACK; sleep 7
adb exec-out screencap -p > shots/rd-gamecom-alone.png
# the Game Boys: one that's for a Color goes to that, whatever its file's called
for g in gb gbc; do
  adb push tests/consoles/gameboy.$g /sdcard/KilobyteConsole/boy$g.gb
  adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/boy$g.gb -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
  adb exec-out screencap -p > shots/re-$g.png
  adb shell input keyevent KEYCODE_BACK; sleep 3
  adb exec-out screencap -p > shots/rf-$g-menu.png
  adb shell input keyevent KEYCODE_BACK; sleep 1
done
adb shell ls -l "/sdcard/KilobyteConsole/saves/Game\ Boy/boygb.sav" "/sdcard/KilobyteConsole/saves/Game\ Boy\ Color/boygbc.sav"
# and Sega's, the NES and the PC Engine
for g in sms gg nes pce md sg; do
  adb push tests/consoles/$(case $g in nes) echo nes;; pce) echo pcengine;; md) echo megadrive;; sg) echo sg1000;; *) echo sega;; esac).$g /sdcard/KilobyteConsole/sega.$g
  adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/sega.$g -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
  adb exec-out screencap -p > shots/rg-$g.png
  adb shell input keyevent KEYCODE_BACK; sleep 3
  adb exec-out screencap -p > shots/rh-$g-menu.png
  adb shell input keyevent KEYCODE_BACK; sleep 1
done
adb shell ls -l "/sdcard/KilobyteConsole/saves/Master\ System/sega.sav" "/sdcard/KilobyteConsole/saves/Game\ Gear/sega.sav" "/sdcard/KilobyteConsole/saves/NES/sega.sav" "/sdcard/KilobyteConsole/saves/PC\ Engine/sega.sav" "/sdcard/KilobyteConsole/saves/Mega\ Drive/sega.sav"
# The Atari 2600, by what's in a .bin; and its touch controls
adb push tests/consoles/atari2600.a26 /sdcard/KilobyteConsole/vcs.bin
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/vcs.bin -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb shell input tap 540 1800; sleep 1
adb exec-out screencap -p > shots/rk-atari.png
adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
# The Super Nintendo, as a .smc, which is also a GP32's card
adb push tests/consoles/snes.sfc /sdcard/KilobyteConsole/super.smc
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/super.smc -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb shell input tap 540 1800; sleep 1
adb exec-out screencap -p > shots/rm-snes.png
adb shell input keyevent KEYCODE_BACK; sleep 3
adb shell ls -l "/sdcard/KilobyteConsole/saves/Super\ Nintendo/super.sav"
adb shell input keyevent KEYCODE_BACK; sleep 1
# The Game Boy Advance
adb push tests/consoles/advance.gba /sdcard/KilobyteConsole/advance.gba
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/advance.gba -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/rl-advance.png
adb shell input keyevent KEYCODE_BACK; sleep 3
adb shell ls -l "/sdcard/KilobyteConsole/saves/Game\ Boy\ Advance/advance.sav"
adb shell input keyevent KEYCODE_BACK; sleep 1
# The ColecoVision: by what's in a .rom, a key held, its keypad to touch and in the menu; and what a game that needs Coleco's BIOS is told
adb push tests/consoles/coleco.col /sdcard/KilobyteConsole/vision.rom
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/vision.rom -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
(sleep 1; adb exec-out screencap -p > shots/rj-coleco-5.png) & adb shell input keycombination -t 3000 KEYCODE_5 KEYCODE_BUTTON_THUMBR; wait
adb shell input tap 540 1800; sleep 1
adb exec-out screencap -p > shots/rj-coleco-touch.png
adb shell input keyevent KEYCODE_BACK; sleep 1; adb exec-out screencap -p > shots/rj-coleco-menu.png
down 6; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; adb exec-out screencap -p > shots/rj-coleco-keypad.png
adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
python3 -c "d=bytearray(open('tests/consoles/coleco.col','rb').read()); a=d[10]+d[11]*256-0x8000; d[a:a+3]=b'\xC3\xFA\x1F'; open('/tmp/needs.col','wb').write(d)"
adb push /tmp/needs.col /sdcard/KilobyteConsole/needs.col
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/needs.col -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb shell settings put system user_rotation 1; adb shell settings put system accelerometer_rotation 0; sleep 3
adb shell input tap 1200 500; sleep 1
adb exec-out screencap -p > shots/rj-coleco-needs.png
adb shell settings put system user_rotation 0; sleep 2
adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
# The touch controls: the Mega Drive's three buttons and six, and the PC Engine's two
python3 -c "d=bytearray(open('tests/consoles/megadrive.md','rb').read()); d[0x191]=ord('6'); open('/tmp/six.md','wb').write(d)"
adb push /tmp/six.md /sdcard/KilobyteConsole/six.md
for g in sega.md six.md sega.pce; do
  adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/$g -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 4
  adb shell input tap 540 1800; sleep 1 # which brings them up
  adb exec-out screencap -p > shots/ri-touch-$g.png
  adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
done
adb shell settings put system user_rotation 1; adb shell settings put system accelerometer_rotation 0; sleep 2
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/six.md -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb shell input tap 1200 500; sleep 1
adb exec-out screencap -p > shots/ri-touch-wide.png
adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
adb shell settings put system user_rotation 0; sleep 2
# Two players, on two gamepads that aren't there: the eighth box is the first's, and the ninth the second's.  Then with one unplugged
cat > /tmp/pads.py <<'PY'
import json, sys, time
def out(**k): print(json.dumps(k), flush=True)
shape = [5, 1, 9, 5, 0xA1, 1, 5, 9, 0x19, 1, 0x29, 16, 0x15, 0, 0x25, 1, 0x75, 1, 0x95, 16, 0x81, 2, 5, 1, 9, 0x30, 9, 0x31, 0x15, 0x81, 0x25, 0x7F, 0x75, 8, 0x95, 2, 0x81, 2, 0xC0]
def plug(n): out(id=n, command="register", name="Pretend pad %d" % n, vid=0x1209, pid=n, bus="usb", descriptor=shape); time.sleep(4)
def press(n, *buttons): v = sum(1 << b - 1 for b in buttons); out(id=n, command="report", report=[v & 255, v >> 8, 0, 0]); time.sleep(.3)
def tap(n, *b): press(n, *b); press(n)
A = 1
plug(1)
time.sleep(1); tap(1, A)        # the menu's row is chosen by whoever's running this, and it's then that pad 1 is the first
time.sleep(6)
plug(2)
time.sleep(1); press(1, A); time.sleep(3); press(1); press(2, A); time.sleep(3); press(2)
time.sleep(4)
PY
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/sega.md -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb shell input keyevent KEYCODE_BACK; sleep 1
down 10 # Players
adb exec-out screencap -p > shots/ri-players.png
(python3 /tmp/pads.py | adb shell hid -) > shots/pads.txt 2>&1 &
sleep 7; adb exec-out screencap -p > shots/ri-players-two.png
adb shell dumpsys input | grep -A3 "Pretend pad" | head -20 | tee -a shots/pads.txt
adb shell input keyevent KEYCODE_BACK; sleep 2; adb exec-out screencap -p > shots/ri-touch-is-two.png
for i in 1 2 3 4 5 6 7 8 9 a b c; do sleep .7; adb exec-out screencap -p > shots/ri-pads-$i.png; done
wait; sleep 1
adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
adb shell pidof uk.kilobyte.console
# and the WonderSwan on its end, where the picture and the controls turn
python3 -c "d=bytearray(open('tests/consoles/wonderswan.ws','rb').read()); d[-4]|=1; open('/tmp/tall.ws','wb').write(d)"
adb push /tmp/tall.ws /sdcard/KilobyteConsole/tall.ws
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/tall.ws -t application/octet-stream -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/r6-swan-tall.png
adb shell input keyevent KEYCODE_BACK; sleep 3 # which writes what it keeps
adb shell 'cd /sdcard/KilobyteConsole/saves && ls -l WonderSwan*' | tee shots/swan-saves.txt
[ "$(adb shell 'cd /sdcard/KilobyteConsole/saves && ls WonderSwan/tall.sav "WonderSwan Color/swan.sav" | wc -l' | tr -d '\r')" = 2 ]
adb shell input keyevent KEYCODE_BACK; sleep 1
adb shell am start -W -a android.intent.action.VIEW -d file:///sdcard/KilobyteConsole/cart.zip -t application/zip -n uk.kilobyte.console/.MainActivity; sleep 5
adb shell ls $S | grep "supervision.Watara Supervision.left.state" # where it was left, for next time
adb shell input keyevent KEYCODE_BACK; sleep 1
adb exec-out screencap -p > shots/s-cart-menu.png
down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
adb exec-out screencap -p > shots/s1-consoles.png
right 2; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 2; down 2; adb shell input keyevent KEYCODE_BUTTON_A; sleep 4 # to the Supervision, resume its game, and back
adb exec-out screencap -p > shots/s2-supervision-again.png
adb shell input keyevent KEYCODE_BACK; sleep 1; down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; left 2; adb shell input keyevent KEYCODE_BUTTON_Y; sleep 2; down 2; adb shell input keyevent KEYCODE_BUTTON_A; sleep 4
adb shell input keyevent KEYCODE_BACK; sleep 1
down 4; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 3
adb shell ls -l /sdcard/KilobyteConsole/states | grep "tester.Gamate.1.state"
adb shell input keyevent KEYCODE_HOME; sleep 3
adb shell ls $S | grep "tester.Gamate.left.state"
adb shell wm size reset; adb shell wm density reset; sleep 3
adb shell am force-stop uk.kilobyte.console
adb shell am start -W -n uk.kilobyte.console/.MainActivity; sleep 5
adb exec-out screencap -p > shots/t1-gamate-started.png
adb shell input keyevent KEYCODE_BUTTON_A; sleep 5
adb exec-out screencap -p > shots/t2-gamate-resumed.png
# the gamepad's X made to be A: the last box is black while it's held
adb shell input keyevent KEYCODE_BACK; sleep 1
down 9; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; down 2; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1; down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
adb exec-out screencap -p > shots/t3-buttons.png
adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
(sleep 1; adb exec-out screencap -p > shots/t4-x-is-a.png) & adb shell input keycombination -t 3000 KEYCODE_BUTTON_X KEYCODE_BUTTON_THUMBR; wait
# the shelf: by a swipe across the picture and by its icon, by Select and Up, what's been played lately, turned by a swipe, on its side; and a game chosen from it by touch
mkdir -p /tmp/roms; python3 - <<'PY'
import struct, zlib
def png(f, w, h, at):
    raw = b"".join(b"\0" + b"".join(bytes(at(x, y)) for x in range(w)) for y in range(h))
    c = lambda k, d: struct.pack(">I", len(d)) + k + d + struct.pack(">I", zlib.crc32(k + d))
    open(f, "wb").write(b"\x89PNG\r\n\x1a\n" + c(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + c(b"IDAT", zlib.compress(raw)) + c(b"IEND", b""))
png("/tmp/roms/cover.png", 200, 280, lambda x, y: (200 - y // 3, 60 + x // 3, 140) if (x - 100) ** 2 + (y - 120) ** 2 > 2500 else (250, 220, 90))
PY
adb shell mkdir -p /sdcard/ROMs/megadrive /sdcard/ROMs/genesis "/sdcard/ES-DE/downloaded_media/megadrive/covers"
for n in "Test Cart (Europe)" "Another Test (Japan) (Rev A)" "Zebra Test (USA, Europe)" "Middle of the List"; do adb push tests/consoles/megadrive.md "/sdcard/ROMs/megadrive/$n.md"; done
adb shell mkdir -p /sdcard/KilobyteConsole/art/icons; adb push /tmp/roms/cover.png /sdcard/KilobyteConsole/art/icons/GP32.png
adb push /tmp/roms/cover.png "/sdcard/ES-DE/downloaded_media/megadrive/covers/Test Cart (Europe).png"
adb shell input swipe 200 400 900 420 200; sleep 2
adb exec-out screencap -p > shots/v1-shelf-swiped.png
adb shell input keyevent KEYCODE_BACK; sleep 1
with KEYCODE_DPAD_UP 150
turn Gamate "Mega Drive"; sleep 2 # round to the Mega Drive
down 2; adb exec-out screencap -p > shots/v2-shelf-megadrive.png
adb shell settings put system user_rotation 1; sleep 3
adb exec-out screencap -p > shots/v3-shelf-wide.png
adb shell settings put system user_rotation 0; sleep 3
adb shell input swipe 200 1500 900 1520 200; sleep 1
adb exec-out screencap -p > shots/v4-swiped-back.png
adb shell input swipe 900 1500 200 1520 200; sleep 1
adb shell uiautomator dump /sdcard/ui.xml; read x y <<< $(adb shell cat /sdcard/ui.xml | python3 -c "
import re, sys
m = re.search(r'text=\"Test Cart\".*?bounds=\"\[(\d+),(\d+)\]\[(\d+),(\d+)\]', sys.stdin.read()); a = [int(v) for v in m.groups()]; print((a[0] + a[2]) // 2, (a[1] + a[3]) // 2)")
adb shell input tap $x $y; sleep 5
adb exec-out screencap -p > shots/v5-played.png
# pictures of its games: two from a web site that's really here, one by its whole name and one by its title; and one of what's on the screen
python3 - <<'PY'
import os, shutil
os.makedirs("/tmp/site/mega-drive", exist_ok=True)
open("/tmp/site/mega-drive/list.txt", "w").write("0123456789abcdef\tMiddle of the List\nfedcba9876543210\tZebra Test (Japan)\n00000000000000aa\tZebra Test (USA) (Proto)\n1111111111111111\tSomething Else (USA)\n")
for n in ("0123456789abcdef", "fedcba9876543210"): shutil.copy("/tmp/roms/cover.png", "/tmp/site/mega-drive/" + n + ".webp")
PY
(cd /tmp/site; exec python3 -m http.server 8099 > /tmp/site.log 2>&1) & site=$!
adb reverse tcp:8099 tcp:8099
adb shell "echo http://localhost:8099/ > /sdcard/KilobyteConsole/art/from.txt"
adb shell input keyevent KEYCODE_BACK; sleep 1
up 4; adb shell input keyevent KEYCODE_BUTTON_A; sleep 1
adb exec-out screencap -p > shots/v5a-pictures.png
adb shell input keyevent KEYCODE_BUTTON_A; sleep 5
adb exec-out screencap -p > shots/v5b-got.png
adb shell ls /sdcard/KilobyteConsole/art/fetched/Mega\\ Drive | tee shots/fetched.txt
grep "Middle of the List.webp" shots/fetched.txt; grep "Zebra Test (USA, Europe).webp" shots/fetched.txt
down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 2
adb exec-out screencap -p > shots/v5c-chosen.png
adb shell ls /sdcard/KilobyteConsole/art/chosen/Mega\\ Drive | grep "Test Cart (Europe).png"
kill $site; cat /tmp/site.log; adb shell rm /sdcard/KilobyteConsole/art/from.txt
adb shell input keyevent KEYCODE_BACK; sleep 1; adb shell input keyevent KEYCODE_BACK; sleep 1
with KEYCODE_DPAD_UP 150; down 1
adb exec-out screencap -p > shots/v5d-shelf-pictures.png
adb shell settings put system user_rotation 1; sleep 3
adb exec-out screencap -p > shots/v5e-shelf-cover.png
adb shell settings put system user_rotation 0; sleep 3
adb shell input keyevent KEYCODE_BACK; sleep 1
with KEYCODE_DPAD_UP 150
turn "Mega Drive" Recent; sleep 1
adb exec-out screencap -p > shots/v6-recent.png
turn Recent GP32; sleep 1; adb exec-out screencap -p > shots/v6b-gp32.png; adb shell input keyevent KEYCODE_BUTTON_SELECT; sleep 1; adb exec-out screencap -p > shots/v6c-all.png; adb shell input keyevent KEYCODE_BUTTON_SELECT; sleep 1; turn GP32 Recent
down 1; adb shell input keyevent KEYCODE_BUTTON_A; sleep 5 # back to the Gamate's
adb exec-out screencap -p > shots/v7-gamate-again.png
adb shell ls $S | grep "Test Cart (Europe).Mega Drive.left.state"
# a second screen comes: the game stays on the bigger, and the other has its slots, with a picture of one saved; its menu; swapped; and gone again
adb shell settings put global overlay_display_devices 1240x1080/360; sleep 5
other=$(adb shell dumpsys SurfaceFlinger --display-id | grep -i overlay | grep -o "[0-9]\{6,\}" | head -1)
adb shell dumpsys SurfaceFlinger --display-id
both() { adb exec-out screencap -p > shots/$1.png; [ -z "$other" ] || adb exec-out screencap -p -d $other > shots/$1-other.png; }
both u1-two-screens
with KEYCODE_BUTTON_R1 150
adb shell ls /sdcard/KilobyteConsole/states | grep "tester.Gamate.*png"
both u2-slot
adb shell input keyevent KEYCODE_BACK; sleep 1
both u3-menu
down 8; adb shell input keyevent KEYCODE_BUTTON_A; sleep 3; adb shell input keyevent KEYCODE_BACK; sleep 2
both u4-swapped
adb shell input keyevent KEYCODE_BACK; sleep 1; down 8; adb shell input keyevent KEYCODE_BUTTON_A; sleep 3; adb shell input keyevent KEYCODE_BACK; sleep 2
with KEYCODE_DPAD_UP 150
both w1-shelf
turn Gamate "Mega Drive"; down 2; sleep 1
both w2-shelf-megadrive
adb shell input keyevent KEYCODE_BUTTON_SELECT; sleep 1; both w2b-shelf-all; adb shell input keyevent KEYCODE_BUTTON_SELECT; sleep 1
adb shell input keyevent KEYCODE_BACK; sleep 1
with KEYCODE_DPAD_DOWN 150; sleep 3
both w3-swapped
with KEYCODE_DPAD_UP 150
both w4-shelf-swapped
adb shell input keyevent KEYCODE_BACK; sleep 1
with KEYCODE_DPAD_DOWN 150; sleep 3
adb shell settings delete global overlay_display_devices; sleep 4
adb exec-out screencap -p > shots/u5-one-again.png
[ -z "$(adb shell ls $S | grep 'tester.Gamate.left')" ]
adb shell pidof uk.kilobyte.console
adb logcat -d | grep -E "FATAL EXCEPTION|Fatal signal" && exit 1
# the picture: blue at the top left corner of the gradient, and not a black screen
python3 - <<'PY'
import struct, subprocess, sys, zlib
d = open("shots/4-landscape.png", "rb").read()
w, h, depth, colour = struct.unpack(">IIBB", d[16:26])
n = {2: 3, 6: 4}[colour]
raw = b""; i = 8
while i < len(d):
    size, kind = struct.unpack(">I4s", d[i:i + 8])
    if kind == b"IDAT": raw += d[i + 8:i + 8 + size]
    i += size + 12
raw = zlib.decompress(raw); stride = w * n; prev = bytearray(stride); rows = []
for y in range(h):
    f = raw[y * (stride + 1)]; line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
    for x in range(stride):
        a = line[x - n] if x >= n else 0; b = prev[x]; c = prev[x - n] if x >= n else 0
        if f == 1: p = a
        elif f == 2: p = b
        elif f == 3: p = (a + b) // 2
        elif f == 4: p = min((abs(b - c), 0, a), (abs(a - c), 1, b), (abs(a + b - 2 * c), 2, c))[2]
        else: p = 0
        line[x] = (line[x] + p) & 255
    rows.append(line); prev = line
pw = h * 4 // 3; left = (w - pw) // 2
def px(fx, fy): x = left + int(pw * fx); y = int(h * fy); return tuple(rows[y][x * n:x * n + 3])
a, b = px(.35, .03), px(.97, .5)
print("left", a, "right", b)
sys.exit(not (w > h and a[2] > a[0] and b[0] > 200 and b[2] < 60))
PY
