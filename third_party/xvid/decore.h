/* Decoder-only front of Xvid 1.3.7, for GPem. GPL, version 2 or later: see LICENSE. */
#ifndef GPEM_DECORE_H
#define GPEM_DECORE_H
#include "xvid.h"
#ifdef __cplusplus
extern "C" {
#endif
void xvid_decoder_init(void); /* once, before the rest. xvid_decore is as Xvid's own */
#ifdef __cplusplus
}
#endif
#endif
