/* Cartridges in pages. See pages.c.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef ANETCARD_PAGES_H
#define ANETCARD_PAGES_H
#include <mgba/internal/gba/memory.h>

#define PAGE_BITS 15
#define PAGE_SIZE (1u << PAGE_BITS)
#define PAGE_ROOM (PAGE_SIZE + 32)
#define PAGE_END 0xEE00E800u     /* unknown to both kinds of instructions */
typedef void* (*PagesTake)(size_t);
typedef void (*PagesGive)(void*);
struct GBA;
struct VFile;

uint8_t* PagesFetch(struct GBAMemory* memory, uint32_t address);
void PagesRun(struct GBAMemory* memory, uint32_t address);           /* the program is there now: this page must stay */
void PagesFrame(struct GBAMemory* memory);                           /* once a picture */
int PagesFetched(const struct GBAMemory* memory);
void PagesWhole(struct GBAMemory* memory);
/* takes the file; `most` pages at a time, fewer when take() has no more */
bool PagesOpen(struct GBA* gba, struct VFile* vf, int most, PagesTake take, PagesGive give);
void PagesClose(struct GBAMemory* memory);

/* the page of an address inside the cartridge */
static inline __attribute__((always_inline)) const uint8_t* PagesOf(struct GBAMemory* memory, uint32_t address) {
	const uint8_t* p = memory->pages[(address & 0x01FFFFFF) >> PAGE_BITS];
	return __builtin_expect(p != NULL, 1) ? p : PagesFetch(memory, address);
}
#define PAGES_AT(M, A) (PagesOf(M, A) + ((A) & (PAGE_SIZE - 1)))
#endif
