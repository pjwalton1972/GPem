#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# usage: libs.sh soft|hard   Builds the libraries GP2X programs share, with that toolchain.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); OPEN2X=${OPEN2X:?the open2x source}; WORK=${WORK:?a folder to build in}
K=$1; S=$OPEN2X/libs-new; W=$WORK/$K; T=arm-gp2x-linux; P=$W/cross/$T
export PATH=$HERE:$W/cross/bin:$PATH CC=$T-gcc CXX=$T-g++ AR=$T-ar RANLIB=$T-ranlib STRIP=$T-strip LD=$T-ld NM=$T-nm AS=$T-as
export CFLAGS="-DPATH_MAX=4096 -O2 -fomit-frame-pointer -fPIC -I$P/include/SDL" CXXFLAGS="-O2 -fPIC" ac_cv_c_bigendian=no
unset SDL_CONFIG
mkdir -p $W/l; cd $W/l
get() { rm -rf $2; cp -r $S/$1 $2; cd $2; find . -xtype l -delete; find . -type f | xargs -d '\n' touch -d 2006-01-01; for f in aclocal.m4 configure Makefile.in '*.h.in' 'config.in'; do find . -name "$f" | xargs -r -d '\n' touch -d "2006-01-02 $((n=n%9+10)):00"; done
  find . -name configure -o -name '*.sh' -o -name 'config.*' -o -name install-sh -o -name missing -o -name depcomp -o -name mkinstalldirs | xargs -r -d '\n' chmod +x; find . \( -name config.sub -o -name config.guess \) -exec cp /usr/share/misc/{} {} \; 2>/dev/null || true
  for f in config.sub config.guess; do find . -name $f | while read -r x; do cp /usr/share/misc/$f "$x"; done; done; find . -name '*.o' -o -name '*.lo' -o -name '*.la' | xargs -r -d '\n' rm -f; rm -f config.cache config.status libtool; }
A="AUTOCONF=true AUTOMAKE=true ACLOCAL=true AUTOHEADER=true"
conf() { ./configure --prefix=$P --host=$T --build=x86_64-pc-linux-gnu --enable-shared --disable-static "$@"; make -j2 $A; make install $A; cd ..; }
step() { [ -e .$1 ] && return 0; echo "== $1"; "do_$1"; cd $W/l; touch .$1; }
so() { o=$1; name=$2; shift 2; $CC -shared -Wl,-soname,$name -o $P/lib/$o "$@"; [ $o = $name ] || ln -sf $o $P/lib/$name; ln -sf $o $P/lib/${name%%.so*}.so; }

do_zlib() { get zlib/zlib-1.2.3 zlib; for f in adler32 compress crc32 gzio uncompr deflate trees zutil inflate infback inftrees inffast; do $CC $CFLAGS -c $f.c; done; so libz.so.1.2.3 libz.so.1 *.o; cp zlib.h zconf.h $P/include/; }
do_jpeg() { get libjpeg/libjpeg-0.6b jpeg; cp jconfig.cfg jconfig.h 2>/dev/null || true
  [ -e jconfig.h ] && grep -q HAVE_PROTOTYPES jconfig.h && ! grep -q '@' jconfig.h || printf '#define HAVE_PROTOTYPES\n#define HAVE_UNSIGNED_CHAR\n#define HAVE_UNSIGNED_SHORT\n#define HAVE_STDDEF_H\n#define HAVE_STDLIB_H\n' > jconfig.h
  sed -i -e 's/^#undef HAVE_PROTOTYPES/#define HAVE_PROTOTYPES/;s/^#undef HAVE_UNSIGNED/#define HAVE_UNSIGNED/;s/^#undef HAVE_STD/#define HAVE_STD/' jconfig.h
  J="jcapimin jcapistd jctrans jcparam jdatadst jcinit jcmaster jcmarker jcmainct jcprepct jccoefct jccolor jcsample jchuff jcphuff jcdctmgr jfdctfst jfdctflt jfdctint jdapimin jdapistd jdtrans jdatasrc jdmaster jdinput jdmarker jdhuff jdphuff jdmainct jdcoefct jdpostct jddctmgr jidctfst jidctflt jidctint jidctred jdsample jdcolor jquant1 jquant2 jdmerge jcomapi jutils jerror jmemmgr jmemnobs"
  for f in $J; do $CC $CFLAGS -c $f.c; done; so libjpeg.so.62.0.0 libjpeg.so.62 *.o; cp jpeglib.h jconfig.h jmorecfg.h jerror.h $P/include/; }
do_png() { get libpng/libpng-1.2.25 png; for f in png pngset pngget pngrutil pngtrans pngwutil pngread pngrio pngwio pngwrite pngrtran pngwtran pngmem pngerror pngpread; do $CC $CFLAGS -DPNG_NO_MMX_CODE -c $f.c; done
  so libpng12.so.0.25.0 libpng12.so.0 *.o -lz -lm; $CC -shared -Wl,-soname,libpng.so.3 -o $P/lib/libpng.so.3 *.o -lz -lm; ln -sf libpng12.so.0 $P/lib/libpng.so; cp png.h pngconf.h $P/include/; }
do_freetype() { get freetype/freetype-2.3.5 freetype; unset LD; (export CC_BUILD=gcc; cd builds/unix; chmod +x configure; ./configure --prefix=$P --host=$T --build=x86_64-pc-linux-gnu --enable-shared --disable-static); cat > config.mk.x <<'X'
X
  rm -f config.mk.x; F="src/base/ftsystem.c src/base/ftinit.c src/base/ftdebug.c src/base/ftbase.c src/base/ftbbox.c src/base/ftglyph.c src/base/ftbitmap.c src/base/ftmm.c src/base/ftpfr.c src/base/ftstroke.c src/base/ftsynth.c src/base/fttype1.c src/base/ftwinfnt.c src/base/ftbdf.c src/base/ftxf86.c src/base/ftgxval.c src/base/ftotval.c src/autofit/autofit.c src/bdf/bdf.c src/cff/cff.c src/cid/type1cid.c src/gzip/ftgzip.c src/lzw/ftlzw.c src/pcf/pcf.c src/pfr/pfr.c src/psaux/psaux.c src/pshinter/pshinter.c src/psnames/psmodule.c src/raster/raster.c src/sfnt/sfnt.c src/smooth/smooth.c src/truetype/truetype.c src/type1/type1.c src/type42/type42.c src/winfonts/winfnt.c src/cache/ftcache.c src/gxvalid/gxvalid.c src/otvalid/otvalid.c"
  rm -f *.o; for f in $F; do [ -e $f ] && $CC $CFLAGS -DFT2_BUILD_LIBRARY -Iinclude -c $f; done; so libfreetype.so.6.3.16 libfreetype.so.6 *.o; cp -r include/ft2build.h include/freetype $P/include/
  mkdir -p $W/cross/bin; printf '#!/bin/sh\nfor a; do case $a in --version) echo 9.17.11;; --cflags) echo -I%s/include;; --libs) echo -lfreetype;; esac; done\n' $P > $W/cross/bin/freetype-config; chmod +x $W/cross/bin/freetype-config; }
# Programs use two things in the console's own SDL that this one keeps to itself: SDL_videofd, which
# is the framebuffer it has open, and what sets the processor's speed and the battery light.
do_sdl() { get sdl/sdl/SDL-1.2.13 sdl; X='__attribute__((visibility("default")))'
  sed -i -e '/data->fbcon_fd = open/s/data->fbcon_fd/SDL_videofd = &/' -e "/#include <unistd.h>/a $X int SDL_videofd = -1;" src/video/gp2x/SDL_gp2xvideo.c
  sed -i "s/^void SDL_SYS_JoystickGp2xSys/$X &/" src/joystick/linux/SDL_sysjoystick.c
  conf --enable-pthreads --enable-pthread-sem --enable-threads --disable-video-directfb --disable-video-x11 --disable-video-fbcon --disable-video-opengl --enable-cdrom --disable-arts --disable-esd --disable-alsa --disable-nas --enable-video --enable-video-gp2x --disable-rpath; }
do_unicodefont() { mkdir -p gph; cd gph; $CC $CFLAGS -std=gnu99 -I$HERE/../../firmware -c $HERE/unicodefont.c; $CC -shared -Wl,-soname,libunicodefont.so -o $P/lib/libunicodefont.so unicodefont.o; }
do_inifile() { mkdir -p gph; cd gph; $CC $CFLAGS -std=gnu99 -c $HERE/inifile.c; $CC -shared -Wl,-soname,libSDL_inifile.so -o $P/lib/libSDL_inifile.so inifile.o; }
do_ogg() { get libogg/libogg-1.1.3 ogg; conf; }
do_vorbis() { get libvorbis/libvorbis-1.2.0 vorbis; sed -i 's/ -mfused-madd//g; s/-O20/-O2/g' configure; conf --disable-oggtest --with-ogg=$P; }
do_tremor() { get tremor/tremor-19102007 tremor; F="mdct block window synthesis info floor1 floor0 vorbisfile res012 mapping0 registry codebook sharedbook framing bitwise"
  for f in $F; do $CC $CFLAGS -D_ARM_ASSEM_ -D_LOW_ACCURACY_X -c $f.c; done; so libvorbisidec.so.1.0.2 libvorbisidec.so.1 *.o; mkdir -p $P/include/tremor; cp ivorbiscodec.h ivorbisfile.h ogg.h config_types.h os_types.h $P/include/tremor/ 2>/dev/null || true; }
do_mad() { get libmad/libmad-0.15.1b mad; conf --enable-fpm=arm; }
do_smpeg() { get smpeg/smpeg-0.4.4 smpeg; rm -f *.o; F="-O2 -fPIC -fpermissive -w -DTHREADED_AUDIO -DNDEBUG -DNOCONTROLS -DUSE_TIMESTAMP_SYNC -DPACKAGE=\"smpeg\" -DVERSION=\"0.4.4\" -I. -Iaudio -Ivideo -I$P/include/SDL"
  for f in MPEG.cpp MPEGlist.cpp MPEGring.cpp MPEGstream.cpp MPEGsystem.cpp smpeg.cpp audio/*.cpp video/*.cpp; do case $f in *mmx*|*Mmx*) ;; *) $CXX $F -c $f;; esac; done; $CC $CFLAGS -I. -c MPEGfilter.c
  $CXX -shared -Wl,-soname,libsmpeg-0.4.so.0 -o $P/lib/libsmpeg-0.4.so.0 *.o -lSDL; ln -sf libsmpeg-0.4.so.0 $P/lib/libsmpeg.so; mkdir -p $P/include/smpeg; cp *.h $P/include/smpeg/; }
do_mikmod() { get libmikmod/libmikmod-3.1.11 mikmod; conf --disable-esd --disable-alsa --disable-dl; }
do_image() { get sdl/sdl_image/SDL_image-1.2.6 image; $CC $CFLAGS -I$P/include/SDL -DLOAD_BMP -DLOAD_GIF -DLOAD_LBM -DLOAD_PCX -DLOAD_PNM -DLOAD_TGA -DLOAD_XPM -DLOAD_XV -DLOAD_JPG -DLOAD_PNG -c IMG.c IMG_bmp.c IMG_gif.c IMG_jpg.c IMG_lbm.c IMG_pcx.c IMG_png.c IMG_pnm.c IMG_tga.c IMG_tif.c IMG_xcf.c IMG_xpm.c IMG_xv.c IMG_xxx.c
  so libSDL_image-1.2.so.0.1.5 libSDL_image-1.2.so.0 *.o -lSDL -ljpeg -lpng12 -lz; cp SDL_image.h $P/include/SDL/; }
do_ttf() { get sdl/sdl_ttf/SDL_ttf-2.0.9 ttf; $CC $CFLAGS -c SDL_ttf.c; so libSDL_ttf-2.0.so.0.6.3 libSDL_ttf-2.0.so.0 SDL_ttf.o -lSDL -lfreetype; cp SDL_ttf.h $P/include/SDL/; }
do_gfx() { get sdl/sdl_gfx/SDL_gfx-2.0.16 gfx; for f in SDL_framerate SDL_gfxPrimitives SDL_imageFilter SDL_rotozoom; do $CC $CFLAGS -c $f.c; done; so libSDL_gfx.so.13.0.0 libSDL_gfx.so.13 *.o -lSDL -lm; cp *.h $P/include/SDL/; }
do_mixer() { get sdl/sdl_mixer/SDL_mixer-1.2.8 mixer; $CC $CFLAGS -I. -I$P/include/tremor -Itimidity -Inative_midi -DWAV_MUSIC -DMOD_MUSIC -DLIBMIKMOD_MUSIC -DOGG_MUSIC -DOGG_USE_TREMOR -DMP3_MUSIC -DMID_MUSIC -DUSE_TIMIDITY_MIDI -I$P/include/smpeg -c mixer.c music.c music_cmd.c wavestream.c effect_position.c effect_stereoreverse.c effects_internal.c load_aiff.c load_ogg.c load_voc.c dynamic_*.c music_*.c timidity/*.c
  so libSDL_mixer-1.2.so.0.2.6 libSDL_mixer-1.2.so.0 *.o -lSDL -lvorbisidec -lsmpeg -lmikmod -lm; cp SDL_mixer.h $P/include/SDL/; }
for s in ${2:-zlib jpeg png freetype sdl unicodefont inifile ogg vorbis tremor mad smpeg mikmod image ttf gfx mixer}; do step $s; done
echo LIBS DONE
