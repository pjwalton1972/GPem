#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Builds the compiler and C library that GP2X programs were made with, from the Open2x source.
# usage: toolchain.sh soft|hard
set -e
HERE=$(cd "$(dirname "$0")" && pwd); OPEN2X=${OPEN2X:?the open2x source}; WORK=${WORK:?a folder to build in}
K=$1; S=$OPEN2X/toolchain; W=$WORK/$K; P=$W/cross; T=arm-gp2x-linux
export PATH=$HERE:$P/bin:$PATH MAKEINFO=makeinfo CC="gcc -std=gnu89 -fcommon -w -U_FORTIFY_SOURCE -fno-stack-protector" CFLAGS="-O1 -w" 
mkdir -p $W/src $W/b $P/$T; cd $W
if [ ! -e src/.ok ]; then
  cp -r $S/binutils-2.16.1 $S/gcc-4.0.2 $S/glibc-2.3.5 src/
  # everything in a fresh checkout has one date: put generated files after what they come from
  (cd src && find . -type f | xargs -d '\n' touch -d 2006-01-01
   find . -name aclocal.m4 | xargs -d '\n' touch -d 2006-01-02
   find . \( -name configure -o -name 'config.in' -o -name 'config.h.in' -o -name 'Makefile.in' -o -name '*.info' \) | xargs -d '\n' touch -d 2006-01-03
   find . \( -name 'c-parse.c' -o -name 'c-parse.h' -o -name 'gengtype-yacc.[ch]' -o -name 'gengtype-lex.c' -o -name '*.y' -prune \) -type f | xargs -r -d '\n' touch -d 2006-01-04
   find . -name '*.sh' -o -name configure -o -name 'config.*' -o -name 'move-if-change' -o -name mkinstalldirs -o -name install-sh -o -name 'missing' -o -name 'mkinstall*' -o -name 'mklibgcc.in' | xargs -d '\n' chmod +x)
  touch src/.ok
fi
if [ ! -e .binutils ]; then
  mkdir -p b/bu; cd b/bu; ../../src/binutils-2.16.1/configure --prefix=$P --target=$T --disable-nls --disable-shared --disable-werror
  A="AUTOCONF=true AUTOMAKE=true ACLOCAL=true AUTOHEADER=true"
  make -j3 all-binutils all-gas all-ld $A; make install-binutils install-gas install-ld $A; cd ../..; touch .binutils
fi
echo "BINUTILS DONE"
SYS=$P/$T
if [ ! -e .headers ]; then
  mkdir -p $SYS/include/asm $SYS/include/linux
  H=$S/linux-headers-2.6.12.0/include
  cp -RL $H/asm-arm/. $SYS/include/asm/; cp -RL $H/linux/. $SYS/include/linux/; [ -d $H/asm-generic ] && cp -RL $H/asm-generic $SYS/include/
  G=src/glibc-2.3.5
  # today's make is newer than this expects, and stricter
  sed -i -e 's/3\.79\* | 3\.\[89\]\*)/3.79* | 3.[89]* | 4.*)/' -e 's/3\.79\* | 3\.\[89\]\*/3.79* | 3.[89]* | 4.*/' $G/configure
  sed -i 's/^\$(objpfx)stubs \.\.\/po\/manual\.pot \$(objpfx)stamp%:/$(objpfx)stamp%:/' $G/manual/Makefile
  sed -i 's/^if test -n "$critic_missing"/if false/; s/^test -n "$critic_missing"/false/' $G/configure
  grep -n "stamp%" $G/manual/Makefile || true
  rm -rf b/gh; mkdir -p b/gh; cd b/gh
  libc_cv_ppc_machine=yes CC=gcc ../../$G/configure --prefix= --build=x86_64-pc-linux-gnu --host=$T --disable-nls --enable-add-ons=linuxthreads --with-headers=$SYS/include --without-cvs --disable-sanity-checks $([ $K = soft ] && echo --without-fp || echo --with-fp)
  make cross-compiling=yes install_root=$SYS prefix= install-headers
  mkdir -p $SYS/include/gnu; touch $SYS/include/gnu/stubs.h; cp bits/stdio_lim.h $SYS/include/bits/ 2>/dev/null || true
  cd ../..; touch .headers
fi
echo "HEADERS DONE"
FL=$([ $K = soft ] && echo soft || echo hard)
GC="--prefix=$P --target=$T --build=x86_64-pc-linux-gnu --host=x86_64-pc-linux-gnu --disable-libmudflap --disable-libssp --disable-libstdcxx-pch --disable-multilib --disable-nls --enable-__cxa_atexit --enable-symvers=gnu --with-cpu=arm920t --with-float=$FL --with-gnu-as --with-gnu-ld"
if [ ! -e .gcc1 ]; then
  mkdir -p b/g1; cd b/g1; ../../src/gcc-4.0.2/configure $GC --disable-shared --disable-threads --enable-languages=c
  make -j3 all-gcc; make install-gcc; cd ../..; touch .gcc1
fi
echo "GCC1 DONE"
touch -d 2006-01-05 src/glibc-2.3.5/intl/plural.c # ready-made: today's bison would break it
if [ ! -e .glibc ]; then
  mkdir -p b/gl; cd b/gl; [ -e config.make ] ||
  CFLAGS="-O2 -w" CC=$T-gcc BUILD_CC="gcc" AR=$T-ar RANLIB=$T-ranlib ../../src/glibc-2.3.5/configure --prefix= --build=x86_64-pc-linux-gnu --host=$T --disable-nls --disable-profile --enable-add-ons=linuxthreads --enable-shared --without-tls --without-__thread --without-cvs --without-gd --with-headers=$SYS/include $([ $K = soft ] && echo --without-fp || echo --with-fp)
  make -j3 BUILD_CFLAGS="-O1 -w -std=gnu89"
  : > ../../src/glibc-2.3.5/manual/Makefile; printf 'all lib others subdir_lib subdir_install subdir_objs subdir_install-headers subdir_stubs subdir_others stubs:\n' > ../../src/glibc-2.3.5/manual/Makefile
  mkdir -p manual; touch manual/stubs; make install_root=$SYS install
  cd $SYS/lib; for f in libc.so libpthread.so; do [ -e $f ] && sed -i -e "s# /lib/# $SYS/lib/#g" $f; done
  cd $W; touch .glibc
fi
echo "GLIBC DONE"
if [ ! -e .gcc2 ]; then
  rm -rf b/g2; mkdir -p b/g2; cd b/g2; ../../src/gcc-4.0.2/configure $GC --enable-shared --enable-threads=posix --enable-languages=c,c++
  make -j3 all-gcc all-target-libstdc++-v3; make install-gcc install-target-libstdc++-v3; cd ../..; touch .gcc2
fi
echo "ALL DONE"
