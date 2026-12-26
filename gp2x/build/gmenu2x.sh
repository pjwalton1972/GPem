#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# usage: gmenu2x.sh <GMenu2X source>   Builds the GP2X's menu, with the soft toolchain, into gp2x/share/menu.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); S=$(cd "$1" && pwd); C=${WORK:?a folder to build in}/soft/cross
O=$WORK/gmenu2x; M=$HERE/../share/menu
rm -rf "$O" "$M"; mkdir -p "$O" "$M"
cp -r "$S/src" "$O/src"
patch -d "$O" -p1 < "$HERE/gmenu2x.patch"
for f in "$O"/src/*.cpp; do
  echo "'$C/bin/arm-gp2x-linux-g++' -I'$C/arm-gp2x-linux/include' -I'$C/arm-gp2x-linux/include/SDL' -DPATH_MAX=4096 -DLOG_LEVEL=2 -DTARGET_GP2X -DTARGET=gp2x -O2 -fomit-frame-pointer -fno-exceptions -w -c '$f' -o '${f%.cpp}.o'"
done | xargs -P4 -I{} sh -c '{}'
"$C/bin/arm-gp2x-linux-g++" "$O"/src/*.o -o "$M/gmenu2x" -Wl,-rpath-link,"$C/arm-gp2x-linux/lib" -lSDL_image-1.2 -lSDL_ttf-2.0 -lSDL_gfx -lSDL -lfreetype -ljpeg -lpng12 -lz -lpthread -lm -Wl,-z,muldefs # this compiler gives the C++ library's own constants one name in every file
"$C/bin/arm-gp2x-linux-strip" "$M/gmenu2x"
cp -r "$S/assets/translations" "$M/"
mkdir "$M/skins"; cp -r "$S/assets/skins/Default" "$S/assets/skins/Black Gloss" "$M/skins/"
cp "$S/assets/gp2x/input.conf" "$S/COPYING" "$S/AUTHORS" "$S/CONTRIBUTORS" "$M/"
# The font it came with isn't free software; this one is.
cp "${FONT:-/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf}" "$M/skins/Default/font.ttf"
sed -i 's/^fontSize=.*/fontSize=9/; s/^linkWidth=.*/linkWidth=76/' "$M/skins/Default/skin.conf"
