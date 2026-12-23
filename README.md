# GPem

An emulator for the GamePark GP32 handheld (2001), written to be portable. The GP2X is planned.

You need a 512 KB GP32 firmware dump and `.smc` SmartMedia images; neither is included.
Drop the firmware on the window (or press F1), then a card.

| GP32 | Keyboard | Gamepad |
|---|---|---|
| D-pad | Arrows | D-pad / left stick |
| A / B | X / Z | East / South |
| L / R | A / S | Shoulders |
| Start / Select | Enter / Backspace | Start / Back |

F1 open file, F5 reset, P pause, F11 full screen, hold Tab to fast-forward.
Multi-firmwares may want a button held at power-on: hold it while pressing F5.

Changes to a card are saved to a copy in GPem's own settings folder. Your original image is never modified.

## Android

Every push to `main` builds `GPem.apk` and puts it on the repo's `latest` release.
Put your firmware and games (zips are fine) in a `GPem` folder on the device, or anywhere else, and choose them in the app.
Saves are kept in `GPem/saves`. Back or L2 opens the menu, R2 fast-forwards.

## Building

    cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build

`-DGPEM_APP=OFF` builds the core and tests alone. SDL3 is downloaded automatically.

## Layout

- `core/arm9.*` ARM920T/ARM940T CPU, MMU and MPU. No globals, so the GP2X can use two.
- `core/gp32.*` the console: S3C2400 peripherals, LCD, sound, EEPROM.
- `core/smartmedia.*` the memory card.
- `android/` Android app. `desktop/` SDL3 app. `tests/` CPU tests, a headless runner and a fuzzer that compares against Unicorn/QEMU.

## Not done yet

Cycle-accurate timing (instructions have one average cost), USB PC-Link, RF multiplayer, serial
port, save states, loading `.fxe`/`.gxb` files directly, a recompiler.

## Credits

Register layout and pin wiring were checked against MAME's GP32 driver and SmartMedia device
(BSD-3-Clause, Tim Schuerewegen, Raphael Nabet). CPU tests by Julian Smolka (MIT), in `tests/gba-tests`.

## Licence

Copyright (C) 2026 Pete Walton. GPem is free software under the GNU General Public License,
version 3 or later (see `LICENSE`). `tests/gba-tests` is under its own MIT licence.
No GP32 firmware or games are included.
