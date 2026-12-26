/* Cartridges that are larger than the memory: pages of 32 KB, read when they are needed.
 *
 * A page is followed by the first 16 bytes of the next one, so that an instruction and what is fetched ahead of it lie together, and then by
 * an instruction that no processor knows: a program that runs over the edge ends there, and the core turns the page (run.c).
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "gba/pages.h"
#include <mgba/internal/gba/gba.h>
#include <mgba-util/math.h>
#include <mgba-util/memory.h>
#include <mgba-util/vfs.h>

#define COUNT (GBA_SIZE_ROM0 >> PAGE_BITS)
struct Pages {
	uint8_t* table[COUNT];        /* what the core sees; empty at the start of every picture, so that the use of a page is noticed */
	uint8_t* place[COUNT];        /* where a page lies, if it is here */
	uint32_t used[COUNT];
	uint32_t clock;
	int have, most, running, fetched;
	size_t file;                  /* its length */
	struct VFile* vf;
	PagesTake take;
	PagesGive give;
};

uint8_t* PagesFetch(struct GBAMemory* memory, uint32_t address) {
	struct Pages* p = memory->paged;
	unsigned n = (address & (GBA_SIZE_ROM0 - 1)) >> PAGE_BITS;
	uint8_t* at = p->place[n];
	if (!at) {
		if (p->have < p->most && (at = p->take(PAGE_ROOM))) {
			++p->have;
		} else {
			int oldest = -1;
			for (int i = 1; i < COUNT; ++i) {
				if (p->place[i] && i != p->running && (oldest < 0 || (int32_t) (p->used[i] - p->used[oldest]) < 0)) {
					oldest = i;
				}
			}
			at = p->place[oldest];
			p->place[oldest] = p->table[oldest] = NULL;
			p->most = p->have;
		}
		size_t from = ((size_t) n << PAGE_BITS) % p->file, want = PAGE_SIZE + 16, got = 0;
		if (from + want > p->file) {
			want = p->file - from;
		}
		p->vf->seek(p->vf, from, SEEK_SET);
		while (got < want) {
			ssize_t r = p->vf->read(p->vf, at + got, want - got);
			if (r <= 0) {
				break;
			}
			got += r;
		}
		if (got < PAGE_SIZE + 16) {
			memset(at + got, 0xFF, PAGE_SIZE + 16 - got);
		}
		for (int i = 0; i < 4; ++i) {
			((uint32_t*) (at + PAGE_SIZE + 16))[i] = PAGE_END;
		}
		p->place[n] = at;
		++p->fetched;
	}
	p->used[n] = ++p->clock;
	p->table[n] = at;
	return at;
}

void PagesRun(struct GBAMemory* memory, uint32_t address) {
	if (memory->paged) {
		((struct Pages*) memory->paged)->running = (address & (GBA_SIZE_ROM0 - 1)) >> PAGE_BITS;
	}
}

void PagesFrame(struct GBAMemory* memory) {
	struct Pages* p = memory->paged;
	if (p) {
		memset(p->table, 0, sizeof(p->table));
		p->table[0] = p->place[0];
	}
}

int PagesFetched(const struct GBAMemory* memory) {
	return memory->paged ? ((struct Pages*) memory->paged)->fetched : 0;
}

/* The whole cartridge lies in one piece: the table only says where. */
void PagesWhole(struct GBAMemory* memory) {
	if (!memory->pages) {
		memory->pages = anonymousMemoryMap(sizeof(uint8_t*) * COUNT);
	}
	for (unsigned i = 0; i < COUNT; ++i) {
		memory->pages[i] = i << PAGE_BITS < memory->romSize ? (uint8_t*) memory->rom + ((size_t) i << PAGE_BITS) : NULL;
	}
}

bool PagesOpen(struct GBA* gba, struct VFile* vf, int most, PagesTake take, PagesGive give) {
	struct GBAMemory* m = &gba->memory;
	GBAUnloadROM(gba);
	struct Pages* p = anonymousMemoryMap(sizeof(struct Pages));
	p->file = vf->size(vf);
	if (p->file > GBA_SIZE_ROM0) {
		p->file = GBA_SIZE_ROM0;
	}
	p->vf = vf;
	p->most = most < 4 ? 4 : most;
	p->running = -1;
	p->take = take;
	p->give = give;
	m->paged = p;
	if (m->pages) {
		mappedMemoryFree(m->pages, sizeof(uint8_t*) * COUNT);
	}
	m->pages = p->table;
	m->rom = (uint32_t*) PagesFetch(m, 0);      /* the first page stays: the title, the clock and the sensors of a cartridge are there */
	gba->romVf = vf;
	gba->isPristine = false;
	gba->yankedRomSize = 0;
	gba->pristineRomSize = p->file;
	m->romSize = p->file == 0x00100000 ? 0x00400000 : p->file;       /* 1 MB is seen four times */
	m->romMask = toPow2(m->romSize) - 1;
	gba->romCrc32 = 0;
	GBAHardwareInit(&m->hw, &((uint16_t*) m->rom)[GPIO_REG_DATA >> 1]);
	return true;
}

void PagesClose(struct GBAMemory* memory) {
	struct Pages* p = memory->paged;
	if (p) {
		for (int i = 0; i < COUNT; ++i) {
			if (p->place[i]) {
				p->give(p->place[i]);
			}
		}
		mappedMemoryFree(p, sizeof(struct Pages));
		memory->paged = NULL;
		memory->pages = NULL;
		memory->rom = NULL;
	}
}
