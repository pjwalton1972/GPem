#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# usage: test.sh soft|hard   Builds the program that checks the libraries.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); WORK=${WORK:?a folder to build in}; K=$1
T=$HERE/../../tests/testrom2x; C=$WORK/$K/cross
"$C/bin/arm-gp2x-linux-g++" -O2 -DPATH_MAX=4096 -I"$C/arm-gp2x-linux/include/SDL" "$T/libs.cpp" -o "$T/libs-$K.gpe" -Wl,-rpath-link,"$C/arm-gp2x-linux/lib" \
  -lSDL_mixer-1.2 -lSDL_image-1.2 -lSDL_ttf-2.0 -lSDL_inifile -lunicodefont -lSDL -lfreetype -ljpeg -lpng12 -lz -lpthread -lm
"$C/bin/arm-gp2x-linux-strip" "$T/libs-$K.gpe"
[ "$K" = hard ] && "$C/bin/arm-gp2x-linux-g++" -O2 -DPATH_MAX=4096 -I"$C/arm-gp2x-linux/include/SDL" "$T/touch.cpp" -o "$T/touch.gpe" -Wl,-rpath-link,"$C/arm-gp2x-linux/lib" -lSDL -lpthread && "$C/bin/arm-gp2x-linux-strip" "$T/touch.gpe"
for x in soft hard; do [ "$K" = $x ] && "$C/bin/arm-gp2x-linux-g++" -O2 -DPATH_MAX=4096 -I"$C/arm-gp2x-linux/include/SDL" "$T/music.cpp" -o "$T/music-$x.gpe" -Wl,-rpath-link,"$C/arm-gp2x-linux/lib" -lSDL_mixer-1.2 -lSDL -lpthread && "$C/bin/arm-gp2x-linux-strip" "$T/music-$x.gpe"; done
[ "$K" = soft ] && "$C/bin/arm-gp2x-linux-g++" -O2 -DPATH_MAX=4096 "$T/terminal.cpp" -o "$T/terminal.gpe" -lutil && "$C/bin/arm-gp2x-linux-strip" "$T/terminal.gpe"
[ "$K" = hard ] && "$C/bin/arm-gp2x-linux-g++" -O2 -DPATH_MAX=4096 "$T/video.cpp" -o "$T/video.gpe" && "$C/bin/arm-gp2x-linux-strip" "$T/video.gpe"
exit 0
