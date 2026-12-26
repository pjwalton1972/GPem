# Libraries for GP2X programs

Many GP2X programs share libraries that were in the console's firmware. `lib` has GPem's own builds of them,
so no firmware is needed. There are two sets, because programs come in two kinds: `soft` is for ones that return
floating-point results in the ARM's registers, `hard` for ones that use the FPA's. GPem picks by a flag in each program.

They were built on 25 December 2026 with the scripts in `build`, using the compiler and C library sources that the Open2x
project collected (github.com/lheckemann/open2x, commit 6dca2669). The exact source is in this repo too,
on the `gp2x-libs-source` branch. SDL differs a little from Open2x's: it shares `SDL_videofd` and `SDL_SYS_JoystickGp2xSys`, which some programs use.
To build them again on Linux (x86-64, with gcc, bison, flex, gawk, perl and automake):

    export OPEN2X=/path/to/open2x WORK=/path/to/build
    for K in soft hard; do for s in toolchain libs collect test; do gp2x/build/$s.sh $K; done; done

| Library | Licence |
|---|---|
| glibc 2.3.5 | LGPL 2.1 or later |
| libgcc_s, libstdc++ (GCC 4.0.2) | GPL 2 or later, with the runtime exception |
| SDL 1.2.13, SDL_image 1.2.6, SDL_mixer 1.2.8, SDL_ttf 2.0.9, SDL_gfx 2.0.16 | LGPL 2.1 or later |
| libmikmod 3.1.11, smpeg 0.4.4 | LGPL 2 or later |
| libmad 0.15.1b | GPL 2 or later |
| zlib 1.2.3, libpng 1.2.25 | their own, permissive |
| libjpeg 6b | IJG. This software is based in part on the work of the Independent JPEG Group |
| FreeType 2.3.5 | FreeType Licence (or GPL 2). Portions copyright The FreeType Project (www.freetype.org) |
| libogg 1.1.3, libvorbis 1.2.0, Tremor | BSD |
| libunicodefont, libSDL_inifile | GPem's own stand-ins, GPL 3 or later |

The texts are in `licences`. These versions are old on purpose, to match the programs. They only ever run inside the emulated console.

# The menu

`share/menu` is GMenu2X, by Massimiliano Torromeo: the menu most GP2X owners put on theirs. GPem starts it with a link to
every program it's given. It's under the GPL, version 2 or later (`COPYING` beside it), built from github.com/mtorromeo/gmenu2x,
commit 98a2251, with the small changes in `build/gmenu2x.patch`: for an older SDL_ttf and SDL_gfx, and without the TV and USB
items, which would do nothing here. Its font is replaced by DejaVu Sans Condensed (`licences/dejavu.txt`). To build it again,
after the libraries:

    WORK=/path/to/build gp2x/build/gmenu2x.sh /path/to/gmenu2x

Its source is on the `gp2x-libs-source` branch as well.

# The instruments

`share/timidity` has the General MIDI instruments that games play their music with: SDL_mixer's Timidity looks for them in
`/etc/timidity.cfg`, `/usr/local/lib/timidity` or `/mnt/sd/timidity`, and GPem puts them there unless the card has its own.
They were made from TimGM6mb, a SoundFont by Tim Brechbill (GPL, version 2: `licences/timgm6mb.txt`), by
`build/instruments.py`, which is also how to make them again, from this or another font:

    python3 gp2x/build/instruments.py TimGM6mb.sf2 gp2x/share/timidity

The font as it came is in Debian's `timgm6mb-soundfont` package, and on the `gp2x-libs-source` branch.
