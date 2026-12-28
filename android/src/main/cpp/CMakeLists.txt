# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
cmake_minimum_required(VERSION 3.22)
project(gpem_android C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CORE ${CMAKE_SOURCE_DIR}/../../../../core)
add_library(gpem SHARED native.cpp ${CORE}/arm9.cpp ${CORE}/gp32.cpp ${CORE}/smartmedia.cpp ${CORE}/cardimage.cpp
    ${CORE}/gp2x.cpp ${CORE}/linux.cpp ${CORE}/shell.cpp ${CORE}/cramfs.cpp ${CORE}/zip.cpp ${CORE}/gp2x_state.cpp ${CORE}/fpa.cpp ${CORE}/gp2x_files.cpp ${CORE}/gp2x_menu.cpp ${CORE}/video.cpp ${CORE}/terminal.cpp ${CORE}/radio.cpp ${CORE}/console.cpp ${CORE}/consoles/m6502.cpp ${CORE}/consoles/supervision.cpp ${CORE}/consoles/v30mz.cpp ${CORE}/consoles/wonderswan.cpp ${CORE}/consoles/tlcs900.cpp ${CORE}/consoles/z80.cpp ${CORE}/consoles/neogeopocket.cpp ${CORE}/consoles/sm8500.cpp ${CORE}/consoles/gamecom.cpp ${CORE}/consoles/s1c88.cpp ${CORE}/consoles/pokemonmini.cpp ${CORE}/consoles/gamate.cpp ${CORE}/consoles/sm83.cpp ${CORE}/consoles/dmgsound.cpp ${CORE}/consoles/dmgscreen.cpp ${CORE}/consoles/gbcart.cpp ${CORE}/consoles/dmg.cpp ${CORE}/consoles/lynx.cpp ${CORE}/consoles/atari2600.cpp ${CORE}/consoles/arm7.cpp ${CORE}/consoles/gba.cpp ${CORE}/consoles/w65c816.cpp ${CORE}/consoles/spc700.cpp ${CORE}/consoles/snes.cpp ${CORE}/consoles/coleco.cpp ${CORE}/consoles/segavdp.cpp ${CORE}/consoles/sega8.cpp ${CORE}/consoles/m68000.cpp ${CORE}/consoles/megavdp.cpp ${CORE}/consoles/ym2612.cpp ${CORE}/consoles/megadrive.cpp ${CORE}/consoles/huc6270.cpp ${CORE}/consoles/huc6280.cpp ${CORE}/consoles/pcengine.cpp ${CORE}/consoles/nes.cpp ${CORE}/consoles/nesapu.cpp ${CORE}/consoles/nescart.cpp ${CORE}/consoles/nesppu.cpp)
include(${CORE}/../third_party/xvid/xvid.cmake)
target_compile_options(gpem PRIVATE -O3 -Wall -Wextra)
target_link_options(gpem PRIVATE -Wl,-z,max-page-size=16384)
target_link_libraries(gpem xvid android aaudio log)
