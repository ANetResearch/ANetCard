/* Programs of the Game Boy Advance as programs of this chip. See translate.c.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef ANETCARD_TRANSLATE_H
#define ANETCARD_TRANSLATE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
struct ARMCore;
struct GBA;
#define TRANSLATE_SLACK 512          /* behind the work memories: a translated block transfer may reach over their end */

#if defined(ANETCARD_RUN) && defined(__XTENSA__) && !defined(NO_TRANSLATE)
#define TRANSLATE
/* Where the program may go on in translated form. A key may lie in four places, which are one line of the cache. */
struct TranslatePlace {
	uint32_t key;             /* the address; bit 0: Thumb; bits 28–30: how far the cartridge has fetched ahead; bit 31: see `sight` */
	const uint8_t* code;      /* NULL: not yet */
	int16_t need;             /* it is entered only when more time than this is left before the next event */
	uint16_t heat;
	uint32_t sight;           /* 0; or what its first instruction must see, when another way begins there already */
};
#define TRANSLATE_PLACES 4096
#define TRANSLATE_HOT 16
#define TRANSLATE_NEVER 0xFFFF
#define TRANSLATE_ONCE 0xFFFE        /* begins with an instruction for mGBA */
#define TRANSLATE_INDEX(KEY) (((KEY) >> 1 ^ (KEY) >> 11 ^ (KEY) >> 27) << 2 & (TRANSLATE_PLACES - 4))
extern struct TranslatePlace* translatePlaces;       /* NULL: there is no memory for it */
/* Lines of work memory that hold what has been translated */
struct TranslateMarks { uint8_t inner[256], outer[256]; };
extern struct TranslateMarks translateMarks;
#define TRANSLATE_WROTE_INNER(A) do { if (__builtin_expect(translateMarks.inner[((A) & 0x7FFF) >> 7], 0)) TranslateForget(A); } while (0)
#define TRANSLATE_WROTE_OUTER(A) do { if (__builtin_expect(translateMarks.outer[((A) & 0x3FFFF) >> 10], 0)) TranslateForget(A); } while (0)

bool TranslateStart(struct GBA* gba);                /* with `gba` reset; again for the next game */
void TranslateTimes(struct GBA* gba);                /* the waits may have changed */
void TranslateStop(void);
void TranslateFlush(void);                           /* everything: the times of the memory have changed, or the memory itself */
void TranslateForget(uint32_t address);              /* the program there is no longer the same */
/* Goes on in translated form. False: this place is for the other core (run.c), at least one instruction. */
bool TranslateRun(struct ARMCore* cpu);
void TranslateSearch(struct GBA* gba);               /* before every picture: when mGBA looks for the loop that only waits */

extern struct TranslateCount { uint32_t ways, guest, bytes, flushes, forgotten, failed, doors[5]; } translateCount;

/* of the system (port/) */
void* TranslateMemory(size_t size);
void TranslateGive(void* p);
ptrdiff_t TranslateReady(void* p, size_t size);      /* the program there has been written; how far away it is executed */
#else
#define TRANSLATE_WROTE_INNER(A)
#define TRANSLATE_WROTE_OUTER(A)
#define TranslateFlush()
#define TranslateTimes(G)
#endif
#endif
