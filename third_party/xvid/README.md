Xvid 1.3.7's MPEG-4 decoder (https://www.xvid.com), version 2 or later of the GNU GPL: see LICENSE.

This is only the part that decodes, in C, with nothing for the encoder and no assembly language.
Changed for GPem in December 2026:

- `init.c` and `decore.h` are new. They're Xvid's own set-up from `xvid.c`, less what isn't needed.
- Standard C throughout, with no threads, so that it builds anywhere and needs nothing from the system (`portab.h`, `motion/gmc.c`, `decoder.c`, `image/postprocessing.*`, `motion/motion_smp.h`).
- Pictures over 1024 by 1024 are refused (`bitstream/bitstream.c`).
