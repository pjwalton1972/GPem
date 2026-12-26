#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# the files GPem ships, by the names programs look for
HERE=$(cd "$(dirname "$0")" && pwd); OPEN2X=${OPEN2X:?the open2x source}; WORK=${WORK:?a folder to build in}
K=$1; P=$WORK/$K/cross/arm-gp2x-linux; O=$WORK/out/$K; rm -rf $O; mkdir -p $O
for f in ld-linux.so.2 libc.so.6 libm.so.6 libpthread.so.0 libdl.so.2 librt.so.1 libcrypt.so.1 libnsl.so.1 libresolv.so.2 libutil.so.1 libnss_files.so.2 libgcc_s.so.1 libstdc++.so.6 \
 libz.so.1 libjpeg.so.62 libpng12.so.0 libfreetype.so.6 libSDL-1.2.so.0 libSDL_image-1.2.so.0 libSDL_ttf-2.0.so.0 libSDL_mixer-1.2.so.0 libSDL_gfx.so.13 libunicodefont.so libSDL_inifile.so \
 libogg.so.0 libvorbis.so.0 libvorbisfile.so.3 libvorbisidec.so.1 libmad.so.0 libsmpeg-0.4.so.0 libmikmod.so.2; do cp -L $P/lib/$f $O/$f || echo "MISSING $f"; done
$WORK/$K/cross/bin/arm-gp2x-linux-strip --strip-unneeded $O/*
cp $O/libpng12.so.0 $O/libpng.so.3
du -sh $O | cut -f1; (cd $O; zip -q -9 -r - . | wc -c)
