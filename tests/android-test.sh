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
adb shell am start -W -n uk.gpem/.MainActivity
sleep 4
adb exec-out screencap -p > shots/1-welcome.png
adb shell appops set uk.gpem MANAGE_EXTERNAL_STORAGE allow
adb shell am force-stop uk.gpem
adb shell am start -W -n uk.gpem/.MainActivity
sleep 4
adb exec-out screencap -p > shots/2-no-firmware.png
adb shell am force-stop uk.gpem
# firmware from inside zips, chosen with the buttons: first one with only a program in it
python3 - <<'PY'
import zipfile
rom = open("tests/testrom/gpem-test.rom", "rb").read()
with zipfile.ZipFile("a.zip", "w", zipfile.ZIP_DEFLATED) as z: z.writestr("up/firmware.fxe", b"fxe " + rom[:9000])
with zipfile.ZipFile("b.zip", "w", zipfile.ZIP_DEFLATED) as z:
    z.writestr("read me.txt", "x"); z.writestr("one.bin", rom); z.writestr("two.bin", rom)
PY
adb push a.zip /sdcard/GPem/a.zip
adb push b.zip /sdcard/GPem/b.zip
adb shell am start -W -n uk.gpem/.MainActivity
sleep 4
adb shell input keyevent KEYCODE_DPAD_DOWN # past saves/, to a.zip
adb shell input keyevent KEYCODE_BUTTON_A
sleep 1
adb exec-out screencap -p > shots/2a-program-zip.png
adb shell input keyevent KEYCODE_DPAD_DOWN
adb shell input keyevent KEYCODE_BUTTON_A
sleep 1
adb exec-out screencap -p > shots/2b-zip-list.png
adb shell input keyevent KEYCODE_BUTTON_A
sleep 2
adb exec-out screencap -p > shots/2c-installed.png
adb shell ls -l /sdcard/GPem
adb pull /sdcard/GPem/firmware.bin got.bin
cmp got.bin tests/testrom/gpem-test.rom
adb shell am force-stop uk.gpem
adb logcat -c
adb shell am start -W -n uk.gpem/.MainActivity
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
adb shell pidof uk.gpem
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
