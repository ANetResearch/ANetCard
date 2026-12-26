/* Programs of the Game Boy Advance as programs of this chip (Xtensa LX7).
 *
 * run.c decodes every instruction each time it comes along. What comes along often is translated here instead: the way the program has just
 * taken (a "way": up to MOST instructions, through jumps) becomes one piece of code for this chip. Nothing is guessed about time: a way costs
 * the same cycles as in mGBA, it is entered only when it ends before the next event, and whatever does not go as it went the first time leaves
 * it through a door. A door leads to another way, once there is one, or back to run.c.
 *
 *   - The registers of the guest that a way needs live in registers here; behind every door they are in memory (cpu->gprs, cpu->run).
 *   - Flags are computed only where somebody may read them.
 *   - Loads and stores remember in which memory they were; another memory is a door. Registers of the hardware, sound and pictures are left to
 *     mGBA, one instruction at a time ("step").
 *   - Work memory that holds a translated program is marked, and a store there ends all translations.
 *   - Only while mGBA no longer looks for waiting loops (idleOptimization): that search wants to see every jump. It ends within seconds.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "translate.h"
#ifdef TRANSLATE
#include <mgba/internal/arm/arm.h>
#include <mgba/internal/arm/isa-inlines.h>
#include <mgba/internal/gba/gba.h>
#include "gba/pages.h"
#include <stdio.h>
#include <string.h>

void ARMStepSlowly(struct ARMCore* cpu);
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#define SLOW EXT_RAM_BSS_ATTR        /* outside: the memory inside is scarce */
#else
#define SLOW
#endif

#define MOST 48                     /* instructions of a way */
#define CODE_SIZE (384 * 1024)
#define REACH (120 * 1024)          /* of a jump */
#define DOORS 20000
#define NONE 255

enum Kind { RARE, ALU, MUL, MULL, MEM, MANY, JUMP, DYN };
enum { AND, EOR, SUB, RSB, ADD, ADC, SBC, RSC, TST, TEQ, CMP, CMN, ORR, MOV, BIC, MVN };
enum { LSL, LSR, ASR, ROR };
enum { EQ, NE, CS, CC, MI, PL, VS, VC, HI, LS, GE, LT, GT, LE, AL };
enum { FN = 1, FC = 2, FV = 4 };

struct Op {
	uint32_t pc, imm, target;
	uint16_t list;
	uint8_t kind, cond, alu, d, n, m, s, shift, by;
	bool sets, reg2, byreg, turned;                  /* turned: an immediate that sets C */
	uint8_t size;
	bool sign, load, up, pre, back, acc, link, exchange;
	uint8_t region, went, wait;                      /* seen when it was recorded */
};

/* What is behind a door */
enum { AT, STEP, WAY, OTHER, DYNAMIC };              /* run.c goes on; one instruction of mGBA; a way from there; the same place another way; a jump to run[4] */
struct Door {
	uint32_t pc, last;
	uint32_t at;                                     /* the place in the code where a jump to a way can be put */
	uint8_t kind, thumb, extra, jump;                /* jump: what a jump within the same memory costs */
};

static struct Work {
	struct Op ops[MOST + 1];
	int8_t src[MOST + 1];                            /* the comparison whose operands are still there */
	uint8_t live[MOST + 1];                          /* flags somebody may read after it */
	struct Door doors[DOORS];
	uint8_t out[6144];
} *work;
static uint8_t* code;                                /* where it is written */
static ptrdiff_t away;                               /* and how far from there it is executed */
static int used, doorCount, wayOut;                  /* wayOut: the last copy of the jump to TranslateLeave */
static uint32_t generation;
static struct GBA* theGba;
struct TranslatePlace* translatePlaces;
SLOW struct TranslateMarks translateMarks;
static SLOW struct { uint8_t inner[256], outer[256]; } burnt;      /* lines that change again and again: never translated */
struct TranslateCount translateCount;
#ifdef TRANSLATE_DEBUG
uint64_t translateSpent[8];
uint32_t translateLimit = ~0u, translateFails[2048];
void TranslateShow(const uint8_t* to, const uint8_t* from, int size, int n, int end, uint32_t next, int need);
#endif

/* ---- the guest ---- */
static const uint8_t* At(struct GBAMemory* memory, uint32_t a) {
	switch (a >> 24) {
	case GBA_REGION_BIOS: return a < GBA_SIZE_BIOS ? (const uint8_t*) memory->bios + a : NULL;
	case GBA_REGION_EWRAM: return (const uint8_t*) memory->wram + (a & 0x3FFFF);
	case GBA_REGION_IWRAM: return (const uint8_t*) memory->iwram + (a & 0x7FFF);
	case 8: case 9: case 10: case 11: case 12: case 13: return (a & 0x01FFFFFF) < memory->romSize ? PAGES_AT(memory, a) : NULL;
	}
	return NULL;
}
static bool Runs(int region) { return region == GBA_REGION_BIOS || region == GBA_REGION_EWRAM || region == GBA_REGION_IWRAM || (region >= 8 && region <= 13); }
static bool Known(int region) { return region == GBA_REGION_EWRAM || region == GBA_REGION_IWRAM || (region >= 8 && region <= 13); }

static void DecodeThumb(uint32_t pc, uint32_t op, struct Op* o) {
	const uint32_t here = pc + 4;
	int d = op & 7, n = op >> 3 & 7, m = op >> 6 & 7;
	o->d = d; o->n = n; o->m = m;
#define SAME(...) do { __VA_ARGS__; } while (0)
	switch (op >> 12) {
	case 0: case 1:
		o->kind = ALU; o->sets = true;
		if (op < 0x1800) {
			SAME(o->alu = MOV, o->m = n, o->n = NONE, o->reg2 = true, o->shift = op >> 11, o->by = op >> 6 & 31);
		} else {
			o->alu = op & 0x200 ? SUB : ADD;
			o->reg2 = !(op & 0x400);
			o->imm = m;
		}
		break;
	case 2: case 3:
		SAME(o->kind = ALU, o->sets = true, o->d = o->n = op >> 8 & 7, o->imm = op & 0xFF);
		o->alu = (const uint8_t[]) {MOV, CMP, ADD, SUB}[op >> 11 & 3];
		if (o->alu == MOV) {
			o->n = NONE;
		}
		break;
	case 4:
		if (op & 0x800) {
			SAME(o->kind = MEM, o->load = true, o->size = 4, o->d = op >> 8 & 7, o->n = NONE, o->up = o->pre = true, o->imm = (here & ~3u) + ((op & 0xFF) << 2));
		} else if (op & 0x400) {
			d |= op >> 4 & 8;
			m = op >> 3 & 15;
			SAME(o->kind = ALU, o->reg2 = true, o->d = d, o->n = d, o->m = m);
			switch (op >> 8 & 3) {
			case 0: o->alu = ADD; if (d == 15) o->kind = RARE; break;
			case 1: o->alu = CMP; o->sets = true; break;
			case 2: o->alu = MOV; o->n = NONE; if (d == 15) SAME(o->kind = DYN, o->exchange = false); break;
			case 3: SAME(o->kind = DYN, o->exchange = true); break;
			}
			if (o->kind == DYN && m == 15) {
				o->kind = RARE;
			}
		} else {
			static const uint8_t what[16] = {AND, EOR, MOV, MOV, MOV, ADC, SBC, MOV, TST, RSB, CMP, CMN, ORR, NONE, BIC, MVN};
			int k = op >> 6 & 15;
			SAME(o->kind = ALU, o->sets = true, o->reg2 = true, o->alu = what[k], o->n = d, o->m = n);
			if (k == 2 || k == 3 || k == 4 || k == 7) {
				SAME(o->n = NONE, o->m = d, o->s = n, o->byreg = true, o->shift = k == 7 ? ROR : k - 2);
			} else if (k == 9) {
				SAME(o->n = n, o->reg2 = false, o->imm = 0);
			} else if (k == 13) {
				SAME(o->kind = MUL, o->s = d, o->m = n);
			} else if (k == 15) {
				o->n = NONE;
			}
		}
		break;
	case 5:
		SAME(o->kind = MEM, o->up = o->pre = o->reg2 = true);
		{
			static const uint8_t what[8] = {4, 2, 1, 1 | 32 | 16, 4 | 16, 2 | 16, 1 | 16, 2 | 32 | 16};
			int k = what[op >> 9 & 7];
			o->size = k & 7; o->load = k & 16; o->sign = k & 32;
		}
		break;
	case 6: SAME(o->kind = MEM, o->up = o->pre = true, o->size = 4, o->imm = (op >> 6 & 31) * 4, o->load = op & 0x800); break;
	case 7: SAME(o->kind = MEM, o->up = o->pre = true, o->size = 1, o->imm = op >> 6 & 31, o->load = op & 0x800); break;
	case 8: SAME(o->kind = MEM, o->up = o->pre = true, o->size = 2, o->imm = (op >> 6 & 31) * 2, o->load = op & 0x800); break;
	case 9: SAME(o->kind = MEM, o->up = o->pre = true, o->size = 4, o->n = 13, o->d = op >> 8 & 7, o->imm = (op & 0xFF) * 4, o->load = op & 0x800); break;
	case 10:
		SAME(o->kind = ALU, o->d = op >> 8 & 7);
		if (op & 0x800) SAME(o->alu = ADD, o->n = 13, o->imm = (op & 0xFF) << 2);
		else SAME(o->alu = MOV, o->n = NONE, o->imm = (here & ~3u) + ((op & 0xFF) << 2));
		break;
	case 11:
		if ((op & 0xF00) == 0) {
			SAME(o->kind = ALU, o->alu = op & 0x80 ? SUB : ADD, o->d = o->n = 13, o->imm = (op & 0x7F) << 2);
		} else if ((op & 0x600) == 0x400) {
			SAME(o->kind = MANY, o->n = 13, o->back = true, o->load = op & 0x800, o->up = o->load, o->pre = !o->load);
			o->list = (op & 0xFF) | (op & 0x100 ? o->load ? 0x8000 : 0x4000 : 0);
		}
		break;
	case 12: SAME(o->kind = MANY, o->n = op >> 8 & 7, o->back = o->up = true, o->load = op & 0x800, o->list = op & 0xFF); break;
	case 13:
		if ((op >> 8 & 15) < 14) {
			SAME(o->kind = JUMP, o->cond = op >> 8 & 15, o->target = here + ((int32_t) (int8_t) op << 1));
		}
		break;
	case 14:
		if (!(op & 0x800)) {
			SAME(o->kind = JUMP, o->target = here + ((int32_t) (op << 21) >> 20));
		}
		break;
	case 15:
		if (!(op & 0x800)) {
			SAME(o->kind = ALU, o->alu = MOV, o->n = NONE, o->d = 14, o->imm = here + ((int32_t) (op << 21) >> 9));
		} else {
			SAME(o->kind = JUMP, o->link = true, o->target = 1, o->imm = (op & 0x7FF) << 1);      /* the first half is needed: Record() */
		}
		break;
	}
}

static void DecodeArm(uint32_t pc, uint32_t op, struct Op* o) {
	o->cond = op >> 28;
	if (o->cond == 15) {
		return;
	}
	o->d = op >> 12 & 15; o->n = op >> 16 & 15; o->m = op & 15; o->s = op >> 8 & 15;
	o->shift = op >> 5 & 3; o->by = op >> 7 & 31;
	switch (op >> 25 & 7) {
	case 0:
		if ((op & 0x90) == 0x90) {
			if (op & 0x60) {
				o->load = op & 1u << 20;
				if (!o->load && op & 0x40) {
					break;
				}
				SAME(o->kind = MEM, o->up = op >> 23 & 1, o->pre = op >> 24 & 1, o->back = (op >> 21 & 1) || !(op >> 24 & 1));
				SAME(o->size = op & 0x20 ? 2 : 1, o->sign = op & 0x40, o->reg2 = !(op >> 22 & 1), o->imm = (op >> 4 & 0xF0) | (op & 15), o->shift = 0, o->by = 0);
				if (!o->pre && op & 1u << 21) {
					o->kind = RARE;
				}
			} else if (!(op & 1u << 24)) {
				SAME(o->acc = op >> 21 & 1, o->sets = op >> 20 & 1);
				if (op & 1u << 23) {
					SAME(o->kind = MULL, o->sign = op >> 22 & 1);
					if (o->n == o->d) {
						o->kind = RARE;
					}
				} else if (!(op & 1u << 22)) {
					int x = o->d;
					SAME(o->kind = MUL, o->d = o->n, o->n = x);
				}
				if (o->d == 15 || o->m == 15 || o->s == 15 || ((o->acc || o->kind == MULL) && o->n == 15)) {
					o->kind = RARE;
				}
			}
			break;
		}
		if ((op & 0x01900000) == 0x01000000) {
			if ((op & 0x0FFFFFF0) == 0x012FFF10 && o->m != 15) {
				SAME(o->kind = DYN, o->exchange = true);
			}
			break;
		}
		SAME(o->kind = ALU, o->reg2 = true, o->byreg = op >> 4 & 1);
		if (o->byreg && (o->n == 15 || o->m == 15 || o->s == 15)) {
			o->kind = RARE;
			break;
		}
		goto alu;
	case 1:
		if ((op & 0x01900000) == 0x01000000) {
			break;
		}
		o->kind = ALU;
		o->imm = op & 0xFF;
		if (op & 0xF00) {
			int by = op >> 7 & 30;
			SAME(o->imm = o->imm >> by | o->imm << (32 - by), o->turned = true);
		}
		SAME(o->shift = 0, o->by = 0);
	alu:
		SAME(o->alu = op >> 21 & 15, o->sets = op >> 20 & 1);
		if (o->alu == MOV || o->alu == MVN) {
			o->n = NONE;
		}
		if (o->d == 15 && (o->alu & 12) != 8) {
			o->kind = o->alu == MOV && o->reg2 && !o->sets && !o->byreg && !o->shift && !o->by && o->m != 15 ? DYN : RARE;
		}
		break;
	case 3:
		if (op & 0x10) {
			break;
		}
		o->reg2 = true;
		/* fallthrough */
	case 2:
		SAME(o->kind = MEM, o->load = op >> 20 & 1, o->up = op >> 23 & 1, o->pre = op >> 24 & 1, o->back = (op >> 21 & 1) || !(op >> 24 & 1));
		SAME(o->size = op & 1u << 22 ? 1 : 4, o->imm = op & 0xFFF);
		if (!o->reg2) SAME(o->shift = 0, o->by = 0);
		if (!o->pre && op & 1u << 21) {
			o->kind = RARE;
		}
		break;
	case 4:
		if (op & 1u << 22) {
			break;
		}
		SAME(o->kind = MANY, o->load = op >> 20 & 1, o->back = op >> 21 & 1, o->up = op >> 23 & 1, o->pre = op >> 24 & 1, o->list = op);
		break;
	case 5: SAME(o->kind = JUMP, o->link = op >> 24 & 1, o->target = pc + 8 + ((int32_t) (op << 8) >> 6), o->imm = pc + 4); break;
	}
	if (o->kind == MEM && (o->d == 15 || (o->reg2 && o->m == 15) || (o->n == 15 && (o->back || o->reg2)))) {
		o->kind = RARE;
	}
	if (o->kind == MANY && (o->n == 15 || (!o->load && o->list & 0x8000))) {
		o->kind = RARE;
	}
	if (o->kind == MEM && o->n == 15) {
		SAME(o->n = NONE, o->imm = pc + 8 + (o->up ? o->imm : -o->imm));
	}
}
static bool Decode(struct GBAMemory* memory, uint32_t pc, bool thumb, struct Op* o) {
	memset(o, 0, sizeof(*o));
	SAME(o->pc = pc, o->cond = AL);
	const uint8_t* p = At(memory, pc);
	if (!p) {
		return false;
	}
	if (thumb) {
		DecodeThumb(pc, *(const uint16_t*) p, o);
	} else {
		DecodeArm(pc, *(const uint32_t*) p, o);
	}
	if (o->kind == MANY && !o->list) {
		o->kind = RARE;
	}
	if (o->kind == ALU && !o->reg2) {      /* fewer kinds */
		if (o->alu == MVN) SAME(o->alu = MOV, o->imm = ~o->imm);      /* C comes from the immediate before it is turned over */
		if (o->alu == BIC) SAME(o->alu = AND, o->imm = ~o->imm);
	}
	return o->kind != RARE;
}

static bool Logic(int alu) { return 0xF303 >> alu & 1; }      /* AND EOR TST TEQ ORR MOV BIC MVN */
static bool Test(int alu) { return (alu & 12) == 8; }
static bool Shifts(const struct Op* o) { return o->reg2 && (o->byreg || o->shift || o->by); }
static int Uses(const struct Op* o) {
	static const uint8_t of[15] = {FN, FN, FC, FC, FN, FN, FV, FV, FN | FC, FN | FC, FN | FV, FN | FV, FN | FV, FN | FV, 0};
	int u = of[o->cond];
	if (o->kind == ALU) {
		if (o->alu == ADC || o->alu == SBC || o->alu == RSC || (o->reg2 && !o->byreg && o->shift == ROR && !o->by) || (o->byreg && o->sets && Logic(o->alu))) {
			u |= FC;
		}
	} else if (o->kind == MEM && o->reg2 && o->shift == ROR && !o->by) {
		u |= FC;
	}
	return u;
}
/* An instruction with a condition that is simply jumped over */
static bool Hops(const struct Op* o) { return o->kind == ALU && !o->sets && !o->byreg && !(o->reg2 && o->shift == ROR && !o->by); }
static int Kills(const struct Op* o) {
	if (!o->sets || o->cond != AL) {
		return 0;
	}
	if (o->kind != ALU) {
		return FN;
	}
	return Logic(o->alu) ? FN | (o->turned || (Shifts(o) && !o->byreg) ? FC : 0) : FN | FC | FV;
}
/* The flags that may be read by the program from here on */
static int LiveAt(struct GBAMemory* memory, uint32_t pc, bool thumb) {
	int uses = 0, kills = 0;
	for (int i = 0; i < 10; ++i) {
		struct Op o;
		if (!Decode(memory, pc, thumb, &o)) {
			break;
		}
		uses |= Uses(&o) & ~kills;
		if (o.kind == DYN || (o.kind == JUMP && (o.cond != AL || o.target == 1)) || (o.kind == MANY && o.list & 0x8000)) {
			break;
		}
		kills |= Kills(&o);
		if ((uses | kills) == 7) {
			return uses;
		}
		if (o.kind == JUMP) {
			if ((o.target ^ pc) >> 24) {
				break;
			}
			pc = o.target;
		} else {
			pc += thumb ? 2 : 4;
		}
	}
	return uses | (7 & ~kills);
}

/* ---- the code of this chip ---- */
static SLOW struct {
	int at;                                 /* in work->out */
	int fail;                               /* the line where */
	int paid;                               /* cycles of the instructions before, still to be taken from `left` */
	uint32_t last;                          /* how far the cartridge has fetched, 0: not */
	uint32_t literal[96];
	int literals;
	struct { uint16_t at; uint8_t index; } uses[160];
	int useCount;
	struct { uint16_t at; } ends[64];       /* jumps to the way out */
	int endCount;
	uint32_t clock, stamp;
	bool ahead;
	int seq, jump, apart;
	int s, d;                               /* for Wait(): of the memory the program is in, 16 bits */
	bool thumb;
} g;

#define CPU 2
#define LEFT 3
#define T0 8
#define T1 9
#define T2 10
#define POOL 10
static const uint8_t HOST[POOL] = {4, 5, 6, 7, 0, 11, 12, 13, 14, 15};
enum { EMPTY = -1, NZ = 16, C = 17, V = 18, PLACE = 32, CONST = 64 };      /* what a register holds: 0–15 a register of the guest; PLACE + n: where the memory lies that it points to */
static SLOW struct Slot { int8_t v; bool dirty, pin, lock; uint32_t value, when; } pool[POOL];
static SLOW struct { uint8_t region, align; int16_t bias, drift; } known[16];   /* of what a register points to, as long as the way lasts */

#define RUN(N) (offsetof(struct ARMCore, run) + 4 * (N))
static int Offset(int v) { return v < 16 ? 4 * v : (int) RUN(v - 16); }

static void E3(uint32_t w) {
	if (g.at + 3 > (int) sizeof(work->out)) { g.fail = __LINE__; return; }
	work->out[g.at] = w; work->out[g.at + 1] = w >> 8; work->out[g.at + 2] = w >> 16;
	g.at += 3;
}
static void E2(uint32_t w) {
	if (g.at + 2 > (int) sizeof(work->out)) { g.fail = __LINE__; return; }
	work->out[g.at] = w; work->out[g.at + 1] = w >> 8;
	g.at += 2;
}
static void RRR(uint32_t op, int r, int s, int t) { E3(op | r << 12 | s << 8 | t << 4); }
#define AND_(r, s, t) RRR(0x100000, r, s, t)
#define OR_(r, s, t) RRR(0x200000, r, s, t)
#define XOR_(r, s, t) RRR(0x300000, r, s, t)
#define ADD_(r, s, t) E2(0xA | (r) << 12 | (s) << 8 | (t) << 4)
#define SUB_(r, s, t) RRR(0xC00000, r, s, t)
#define ADDX_(k, r, s, t) RRR(0x800000 | (k) << 20, r, s, t)               /* s << k + t */
#define NEG_(r, t) RRR(0x600000, r, 0, t)
#define SALTU_(r, s, t) RRR(0x620000, r, s, t)
#define MINU_(r, s, t) RRR(0x630000, r, s, t)
#define SRC_(r, s, t) RRR(0x810000, r, s, t)
#define SRL_(r, t) RRR(0x910000, r, 0, t)
#define SLL_(r, s) RRR(0xA10000, r, s, 0)
#define SRA_(r, t) RRR(0xB10000, r, 0, t)
#define SSR_(s) RRR(0x400000, 0, s, 0)
#define SSL_(s) RRR(0x400000, 1, s, 0)
#define SSAI_(n) RRR(0x400000, 4, (n) & 15, (n) >> 4)
#define NSA_(t, s) RRR(0x400000, 14, s, t)
#define NSAU_(t, s) RRR(0x400000, 15, s, t)
#define MULL_(r, s, t) RRR(0x820000, r, s, t)
#define MULUH_(r, s, t) RRR(0xA20000, r, s, t)
#define MULSH_(r, s, t) RRR(0xB20000, r, s, t)
#define MOVEQZ_(r, s, t) RRR(0x830000, r, s, t)
#define MOVNEZ_(r, s, t) RRR(0x930000, r, s, t)
#define SEXT_(r, s, bit) RRR(0x230000, r, s, (bit) - 7)
static void MOVE(int t, int s) { if (t != s) E2(0xD | t << 4 | s << 8); }
static void SLLI_(int r, int s, int n) { int x = 32 - n; E3(0x010000 | (x >> 4) << 20 | r << 12 | s << 8 | (x & 15) << 4); }
static void EXTUI_(int r, int t, int from, int bits) { E3(0x040000 | (bits - 1) << 20 | (from >> 4) << 16 | r << 12 | (from & 15) << 8 | t << 4); }
static void SRLI_(int r, int t, int n) { if (n < 16) E3(0x410000 | r << 12 | n << 8 | t << 4); else EXTUI_(r, t, n, 32 - n); }
static void SRAI_(int r, int t, int n) { E3(0x210000 | (n >> 4) << 20 | r << 12 | (n & 15) << 8 | t << 4); }
static void ADDI_(int t, int s, int n) {
	if (!n) MOVE(t, s);
	else if (n == -1 || (n > 0 && n < 16)) E2(0xB | t << 12 | s << 8 | (n < 0 ? 0 : n) << 4);
	else E3(0x00C002 | t << 4 | s << 8 | (n & 255) << 16);
}
static void Literal(int t, uint32_t value) {
	int i = 0;
	while (i < g.literals && g.literal[i] != value) ++i;
	if (i == g.literals) {
		if (i == 96) { g.fail = __LINE__; return; }
		g.literal[g.literals++] = value;
	}
	if (g.useCount == 160) { g.fail = __LINE__; return; }
	g.uses[g.useCount].at = g.at; g.uses[g.useCount++].index = i;
	E3(1 | t << 4);
}
static void Load(int t, uint32_t value) {
	int32_t x = value;
	if (x >= -32 && x < 96) E2(0xC | t << 8 | (x & 0x70) | (x & 15) << 12);
	else if (x >= -2048 && x < 2048) E3(0x00A002 | t << 4 | (x & 255) << 16 | (x & 0xF00));
	else Literal(t, value);
}
static void L32(int t, int s, int off) {
	if (off < 0 || off > 1020 || off & 3) { g.fail = __LINE__; return; }
	if (off < 64) E2(8 | t << 4 | s << 8 | (off / 4) << 12); else E3(0x002002 | t << 4 | s << 8 | (off / 4) << 16);
}
static void S32(int t, int s, int off) {
	if (off < 0 || off > 1020 || off & 3) { g.fail = __LINE__; return; }
	if (off < 64) E2(9 | t << 4 | s << 8 | (off / 4) << 12); else E3(0x006002 | t << 4 | s << 8 | (off / 4) << 16);
}

/* Registers */
static void Wipe(int i) { if (pool[i].dirty) ++g.stamp; SAME(pool[i].v = EMPTY, pool[i].dirty = pool[i].pin = pool[i].lock = false); }
static int Find(int v) { for (int i = 0; i < POOL; ++i) if (pool[i].v == v) return i; return -1; }
static void Unlock(void) { for (int i = 0; i < POOL; ++i) pool[i].lock = false; }
static void Clean(int i) { if (pool[i].dirty) { S32(HOST[i], CPU, Offset(pool[i].v)); pool[i].dirty = false; ++g.stamp; } }
static int Take(int v) {
	int best = -1;
	for (int i = 0; i < POOL; ++i) {
		if (pool[i].lock || pool[i].pin) continue;
		if (pool[i].v == EMPTY) { best = i; break; }
		if (best < 0 || pool[i].when < pool[best].when) best = i;
	}
	if (best < 0) { g.fail = __LINE__; best = 0; }
	Clean(best);
	Wipe(best);
	SAME(pool[best].v = v, pool[best].lock = true, pool[best].when = ++g.clock);
	return best;
}
static int Use(int v) {
	int i = Find(v);
	if (i < 0) { i = Take(v); L32(HOST[i], CPU, Offset(v)); }
	SAME(pool[i].lock = true, pool[i].when = ++g.clock);
	return HOST[i];
}
static void Changed(int v) {
	if (v < 16) {
		known[v].region = known[v].align = 0;
		int i = Find(PLACE + v);
		if (i >= 0) { bool lock = pool[i].lock; Wipe(i); pool[i].lock = lock; }
	}
}
static int Def(int v) {
	Changed(v);
	int i = Find(v);
	if (i < 0) i = Take(v);
	if (!pool[i].dirty) { pool[i].dirty = true; ++g.stamp; }
	SAME(pool[i].lock = true, pool[i].when = ++g.clock);
	return HOST[i];
}
static int Const(uint32_t value) {
	for (int i = 0; i < POOL; ++i) if (pool[i].v == CONST && pool[i].value == value) { SAME(pool[i].lock = true, pool[i].when = ++g.clock); return HOST[i]; }
	int i = Take(CONST);
	pool[i].value = value;
	Load(HOST[i], value);
	return HOST[i];
}
static void AddTo(int t, int s, int32_t n) {
	if (n >= -128 && n < 128) { ADDI_(t, s, n); return; }
	if (n >= -32768 && n < 32512) {
		int low = (int8_t) n, high = (n - low) >> 8;
		E3(0x00D002 | t << 4 | s << 8 | (high & 255) << 16);
		if (low) ADDI_(t, t, low);
		return;
	}
	if (t != s) { Load(t, n); ADD_(t, s, t); return; }
	ADD_(t, s, Const(n));
}

/* Doors */
enum { NEAR, FAR, JUMP18 };
static SLOW struct Out {
	struct { uint16_t at; uint8_t type; } refs[6];
	uint8_t refCount, kind, count, extra;
	int16_t cost;
	uint32_t pc, last, stamp;
	struct { int8_t v; uint8_t host; } keep[POOL];
} outs[80];
static int outCount;
static void Patch(int at, int type, int to) {
	int off = to - (at + 4);
	uint8_t* p = work->out + at;
	if (type == NEAR) {
		if (off < -128 || off > 127) g.fail = __LINE__;
		p[2] = off;
	} else if (type == FAR) {
		if (off < -2048 || off > 2047) g.fail = __LINE__;
		p[1] = (p[1] & 15) | (off & 15) << 4; p[2] = off >> 4;
	} else {
		p[0] = (p[0] & 63) | (off & 3) << 6; p[1] = off >> 2; p[2] = off >> 10;
	}
}
static struct Out* Door(int kind, uint32_t pc, int cost, uint32_t last) {
	struct Out* o = outCount ? &outs[outCount - 1] : NULL;
	if (o && o->kind == kind && o->pc == pc && o->cost == cost && o->last == last && o->stamp == g.stamp && o->refCount < 5) {
		return o;
	}
	if (outCount == 80) { g.fail = __LINE__; return &outs[79]; }
	o = &outs[outCount++];
	SAME(o->refCount = 0, o->kind = kind, o->pc = pc, o->cost = cost, o->last = last, o->stamp = g.stamp, o->count = 0, o->extra = 0);
	for (int i = 0; i < POOL; ++i) if (pool[i].dirty) { o->keep[o->count].v = pool[i].v; o->keep[o->count++].host = HOST[i]; }
	return o;
}
static void Refer(struct Out* o, int type) {
	if (o->refCount == 6) { g.fail = __LINE__; return; }
	o->refs[o->refCount].at = g.at; o->refs[o->refCount++].type = type;
}
/* A short branch reaches 128 bytes: on the way there is a jump for those who cannot see the end */
static void Bridges(bool over) {
	bool need = false;
	for (int i = 0; i < outCount; ++i) for (int k = 0; k < outs[i].refCount; ++k) if (outs[i].refs[k].type == NEAR && g.at - outs[i].refs[k].at > 40) need = true;
	if (!need) return;
	const int from = g.at;
	if (over) E3(6);
	for (int i = 0; i < outCount; ++i) {
		struct Out* o = &outs[i];
		bool put = false;
		int here = g.at;
		for (int k = 0; k < o->refCount; ++k) if (o->refs[k].type == NEAR && g.at - o->refs[k].at > 20) {
			Patch(o->refs[k].at, NEAR, here);
			if (!put) { put = true; o->refs[k].at = here; o->refs[k].type = JUMP18; }
			else { o->refs[k] = o->refs[--o->refCount]; --k; }
		}
		if (put) E3(6);
	}
	if (over) Patch(from, JUMP18, g.at);
}
static void Bridge(void) { Bridges(true); }
/* A jump over a few instructions */
struct Skip { int at[4], type[4], count; };

struct Aim { struct Out* out; struct Skip* skip; };
static void Aim(struct Aim a, int type) {
	if (a.out) Refer(a.out, type);
	else { a.skip->at[a.skip->count] = g.at; a.skip->type[a.skip->count++] = type; }
}
static void Land(struct Skip* s) { for (int i = 0; i < s->count; ++i) Patch(s->at[i], s->type[i], g.at); }
enum { BEQZ = 0x16, BNEZ = 0x56, BLTZ = 0x96, BGEZ = 0xD6 };
enum { BEQ = 1, BLT = 2, BLTU = 3, BNE = 9, BGE = 10, BGEU = 11 };
static void Bz(int op, int s, struct Aim a) { Aim(a, FAR); E3(op | s << 8); }
static void Bb(int op, int s, int t, struct Aim a) { Aim(a, NEAR); E3(7 | t << 4 | s << 8 | op << 12); }
static int Small(int32_t x) { static const int16_t of[16] = {-1, 1, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 32, 64, 128, 256}; for (int i = 0; i < 16; ++i) if (of[i] == x) return i; return -1; }
static int SmallU(uint32_t x) { static const uint32_t of[16] = {32768, 65536, 2, 3, 4, 5, 6, 7, 8, 10, 12, 16, 32, 64, 128, 256}; for (int i = 0; i < 16; ++i) if (of[i] == x) return i; return -1; }
/* a branch if s OP constant */
static void Bi(int op, int s, uint32_t x, struct Aim a) {
	int k = op == BLTU || op == BGEU ? SmallU(x) : Small(x);
	static const uint8_t to[12] = {0, 0x26, 0xA6, 0xB6, 0, 0, 0, 0, 0, 0x66, 0xE6, 0xF6};
	if (!x) {
		if (op == BEQ) { Bz(BEQZ, s, a); return; }
		if (op == BNE) { Bz(BNEZ, s, a); return; }
		if (op == BLT) { Bz(BLTZ, s, a); return; }
		if (op == BGE) { Bz(BGEZ, s, a); return; }
		if (op == BLTU) return;                                        /* never */
		Aim(a, JUMP18); E3(6); return;                                 /* always */
	}
	if (x == 1 && op == BLTU) { Bz(BEQZ, s, a); return; }
	if (x == 1 && op == BGEU) { Bz(BNEZ, s, a); return; }
	if (k >= 0) { Aim(a, NEAR); E3(to[op] | s << 8 | k << 12); return; }
	Bb(op, s, Const(x), a);
}

/* A jump if the condition holds. The registers are loaded before the door is made: its list of what to save must be true at the jump. */
static void If(int i, int cond, struct Out* (*door)(const struct Op*), struct Skip* skip) {
	const int j = work->src[i];
	const struct Op* o = &work->ops[i];
#define TO ((struct Aim) {skip ? NULL : door(o), skip})
	if (j >= 0) {
		const struct Op* c = &work->ops[j];
		if (c->alu != CMP && cond <= PL && cond != CS && cond != CC) {
			int h = Use(c->d);
			static const uint8_t of[6] = {BEQZ, BNEZ, 0, 0, BLTZ, BGEZ};
			Bz(of[cond], h, TO);
			return;
		}
		int a, b = 0;
		if (c->alu == CMP || c->d != c->n) a = Use(c->n);
		else {
			a = T0;
			if (c->reg2) { int x = Use(c->d); ADD_(T0, x, Use(c->m)); } else AddTo(T0, Use(c->d), c->imm);
		}
		static const struct { uint8_t op; bool turn; } of[14] = {[EQ] = {BEQ, 0}, [NE] = {BNE, 0}, [CS] = {BGEU, 0}, [CC] = {BLTU, 0}, [HI] = {BLTU, 1}, [LS] = {BGEU, 1},
			[GE] = {BGE, 0}, [LT] = {BLT, 0}, [GT] = {BLT, 1}, [LE] = {BGE, 1}};
		if (cond == MI || cond == PL) {
			if (c->reg2) { b = Use(c->m); SUB_(T1, a, b); } else AddTo(T1, a, -(int32_t) c->imm);
			Bz(cond == MI ? BLTZ : BGEZ, T1, TO);
			return;
		}
		if (c->reg2) {
			b = Use(c->m);
			if (of[cond].turn) Bb(of[cond].op, b, a, TO); else Bb(of[cond].op, a, b, TO);
			return;
		}
		uint32_t x = c->imm;
		int op = of[cond].op;
		if (of[cond].turn) {                 /* a > x: not a < x + 1 */
			if (x == (op == BLT ? 0x7FFFFFFFu : op == BGE ? 0x7FFFFFFFu : 0xFFFFFFFFu)) { g.fail = __LINE__; return; }
			++x;
			op = op == BLTU ? BGEU : op == BGEU ? BLTU : op == BLT ? BGE : BLT;
		}
		if (x && Small(x) < 0 && SmallU(x) < 0) Const(x);
		else if (x && x != 1 && (op == BLTU || op == BGEU ? SmallU(x) : Small(x)) < 0) Const(x);
		Bi(op, a, x, TO);
		return;
	}
	switch (cond) {
	case EQ: case NE: case MI: case PL: { int h = Use(NZ); Bz(cond == EQ ? BEQZ : cond == NE ? BNEZ : cond == MI ? BLTZ : BGEZ, h, TO); break; }
	case CS: case CC: { int h = Use(C); Bz(cond == CS ? BNEZ : BEQZ, h, TO); break; }
	case VS: case VC: { int h = Use(V); Bz(cond == VS ? BLTZ : BGEZ, h, TO); break; }
	case HI: {
		int h = Use(C), z = Use(NZ);
		struct Skip s = {.count = 0};
		Bz(BEQZ, h, (struct Aim) {NULL, &s});
		Bz(BNEZ, z, TO);
		Land(&s);
		break;
	}
	case LS: { int h = Use(C), z = Use(NZ); Bz(BEQZ, h, TO); Bz(BEQZ, z, TO); break; }
	case GE: case LT: { int h = Use(V), z = Use(NZ); XOR_(T0, h, z); Bz(cond == GE ? BGEZ : BLTZ, T0, TO); break; }
	case GT: {
		int h = Use(V), z = Use(NZ);
		struct Skip s = {.count = 0};
		Bz(BEQZ, z, (struct Aim) {NULL, &s});
		XOR_(T0, h, z);
		Bz(BGEZ, T0, TO);
		Land(&s);
		break;
	}
	case LE: { int h = Use(V), z = Use(NZ); Bz(BEQZ, z, TO); XOR_(T0, h, z); Bz(BLTZ, T0, TO); break; }
	}
#undef TO
}

/* What a wait costs (run.c, WAIT) */
static int Wait(const struct Op* o, int wait) {
	if (!g.ahead) {
		return wait;
	}
	const uint32_t here = o->pc + (g.thumb ? 4 : 8), far = g.last - here;
	const int s = g.s, d = g.d;
	int before = far < 16 ? far >> 1 : 0, most = 8 - before, stall = s + 1, loads = 1;
	while (stall < wait && loads < most) {
		stall += s;
		++loads;
	}
	g.last = here + 2 * (loads + before - 1);
	return (stall > wait ? stall : wait) - d - stall;
}

static struct Out* DoorOther(const struct Op* o) { return Door(OTHER, o->pc, g.paid, g.last); }
/* A page that is not here, a line with a program in it, an odd address: this once by the core of mGBA. Never tied to another way, which would send it back. */
static struct Out* DoorOnce(const struct Op* o) { return Door(STEP, o->pc, g.paid, g.last); }
static struct Out* DoorNext(const struct Op* o) { return Door(WAY, o->pc + (g.thumb ? 2 : 4), g.paid + g.seq, g.last); }
static struct Out* DoorThere(const struct Op* o) { return Door(WAY, o->target, g.paid + g.jump, 0); }
#define OUT(F, O) ((struct Aim) {F(O), NULL})

/* The second operand in a register. `to`: where it may be put; the result may be another register, which must not be written. */
static int Operand(const struct Op* o, int to, bool carry) {
	if (!o->reg2) return Const(o->imm);
	int m = o->m == 15 ? Const(o->pc + (g.thumb ? 4 : 8)) : Use(o->m);
	if (o->byreg) {
		int s = Use(o->s);
		switch (o->shift) {
		case LSL: SSL_(s); SLL_(to, m); goto zero;
		case LSR: SSR_(s); SRL_(to, m);
		zero:
			EXTUI_(T1, s, 5, 3); Load(T2, 0); MOVNEZ_(to, T2, T1);
			break;
		case ASR: EXTUI_(T1, s, 0, 8); Load(T2, 31); MINU_(T1, T1, T2); SSR_(T1); SRA_(to, m); break;
		case ROR: SSR_(s); SRC_(to, m, m); break;
		}
		return to;
	}
	const int by = o->by;
	if (!o->shift && !by) return m;
	if (carry && !(o->shift == ROR && !by)) EXTUI_(Def(C), m, o->shift == LSL ? 32 - by : by ? by - 1 : 31, 1);
	switch (o->shift) {
	case LSL: SLLI_(to, m, by); break;
	case LSR: if (by) SRLI_(to, m, by); else Load(to, 0); break;
	case ASR: SRAI_(to, m, by ? by : 31); break;
	case ROR:
		if (by) { SSAI_(by); SRC_(to, m, m); }
		else {
			int c = Use(C);
			SLLI_(T1, c, 31);
			SRLI_(to, m, 1);
			OR_(to, to, T1);
			if (carry) EXTUI_(Def(C), m, 0, 1);
		}
		break;
	}
	return to;
}

/* r[n] += by, and what is known about it stays true */
static void Bump(int n, int32_t by) {
	int h = Use(n), i = Find(n);
	AddTo(h, h, by);
	if (!pool[i].dirty) { pool[i].dirty = true; ++g.stamp; }
	known[n].drift += by < 0 ? -by : by;
	known[n].bias += by;
	if (by & 3) known[n].align = by & 1 ? 0 : known[n].align ? 2 : 0;
	if (by < -252 || by > 252 || known[n].drift > 252) Changed(n);
}

static void DoAlu(int i) {
	const struct Op* o = &work->ops[i];
	const int live = o->sets ? work->live[i] : 0;
	const int alu = o->alu;
	const bool both = o->cond != AL;       /* the old value may stay: everything has been loaded already */
	if (Test(alu) && !live) return;
	if (Logic(alu)) {
		const bool carry = live & FC && (Shifts(o) || o->turned);
		if (alu == MOV) {
			if (!o->reg2) {
				if (carry) Load(Def(C), work->ops[i].wait);
				int d = Def(o->d);
				Load(d, o->imm);
				if (live & FN) MOVE(Def(NZ), d);
				return;
			}
			if (!Shifts(o)) {
				if (o->m == o->d) { if (live & FN) { int d = Use(o->d); MOVE(Def(NZ), d); } return; }
				int m = o->m == 15 ? -1 : Use(o->m), d = Def(o->d);
				if (m < 0) Load(d, o->pc + (g.thumb ? 4 : 8));
				else {
					MOVE(d, m);
					if (!both) { known[o->d] = known[o->m]; known[o->d].bias = 0; }
				}
				if (live & FN) MOVE(Def(NZ), d);
				return;
			}
			int x = Operand(o, T0, carry), d = Def(o->d);
			/* the shift can go straight to its place: the last instruction wrote T0 */
			MOVE(d, x);
			if (live & FN) MOVE(Def(NZ), d);
			return;
		}
		int n = alu == MVN ? 0 : o->n == 15 ? Const(o->pc + 8) : Use(o->n), d, x;
		if (carry && !o->reg2) Load(Def(C), o->wait);
		if (!o->reg2 && (alu == AND || alu == TST)) {
			int bits = 0;
			while (bits < 17 && o->imm >> bits & 1) ++bits;
			if (bits && bits < 17 && o->imm == (1u << bits) - 1) {
				if (alu == TST) { EXTUI_(Def(NZ), n, 0, bits); return; }
				d = Def(o->d);
				EXTUI_(d, n, 0, bits);
				if (live & FN) MOVE(Def(NZ), d);
				return;
			}
		}
		x = Operand(o, T0, carry);
		if (Test(alu)) {
			if (live & FN) { d = Def(NZ); if (alu == TST) AND_(d, n, x); else XOR_(d, n, x); }
			return;
		}
		d = Def(o->d);
		switch (alu) {
		case AND: AND_(d, n, x); break;
		case EOR: XOR_(d, n, x); break;
		case ORR: OR_(d, n, x); break;
		case BIC: OR_(T1, n, x); XOR_(d, T1, x); break;
		case MVN: NEG_(T1, x); ADDI_(d, T1, -1); break;
		}
		if (live & FN) MOVE(Def(NZ), d);
		return;
	}
	const bool more = live & (FC | FV);
	if (!more && !o->reg2 && (alu == ADD || alu == SUB) && o->n != 15) {
		const int32_t by = alu == ADD ? o->imm : -o->imm;
		if (o->d == o->n && !both) Bump(o->d, by);
		else {
			int n = Use(o->n), d = Def(o->d);
			AddTo(d, n, by);
			if (!both && by >= -252 && by <= 252 && known[o->n].region && o->d != o->n) {
				known[o->d] = known[o->n];
				known[o->d].bias = 0;
				known[o->d].drift += by < 0 ? -by : by;
				if (by & 3) known[o->d].align = 0;
				if (known[o->d].drift > 252) known[o->d].region = 0;
			}
		}
		if (live & FN) { int d = Use(o->d); MOVE(Def(NZ), d); }
		return;
	}
	if (!more && alu == ADD && o->reg2 && !o->byreg && o->shift == LSL && o->by >= 1 && o->by <= 3 && o->n != 15 && o->m != 15) {
		int m = Use(o->m), n = Use(o->n), d = Def(o->d);
		ADDX_(o->by, d, m, n);
		if (live & FN) MOVE(Def(NZ), d);
		return;
	}
	int n = o->n == 15 ? Const(o->pc + (g.thumb ? 4 : 8)) : Use(o->n);
	if (!more && (alu == CMP) && !o->reg2) {
		AddTo(Def(NZ), n, -(int32_t) o->imm);
		return;
	}
	if (!more && alu == RSB && !o->reg2 && !o->imm) {
		int d = Def(o->d);
		NEG_(d, n);
		if (live & FN) MOVE(Def(NZ), d);
		return;
	}
	int x = Operand(o, T0, false), c = alu == ADC || alu == SBC || alu == RSC ? Use(C) : 0;
	int r = more ? T2 : Test(alu) ? Def(NZ) : Def(o->d);
	int a = n, b = x;                                  /* a + b, or a - b */
	bool minus = false;
	switch (alu) {
	case ADD: case CMN: ADD_(r, n, x); break;
	case SUB: case CMP: SUB_(r, n, x); minus = true; break;
	case RSB: SUB_(r, x, n); minus = true; a = x; b = n; break;
	case ADC: ADD_(T1, n, x); ADD_(r, T1, c); break;
	case SBC: SUB_(T1, n, x); ADDI_(T1, T1, -1); ADD_(r, T1, c); minus = true; break;
	case RSC: SUB_(T1, x, n); ADDI_(T1, T1, -1); ADD_(r, T1, c); minus = true; a = x; b = n; break;
	}
	if (more) {
		if (live & FC) {
			if (c) {                                   /* with a carry: ((a & b) | ((a | b) & ~r)) >> 31, for a difference with ~b */
				if (minus) { NEG_(T1, b); ADDI_(T0, T1, -1); } else if (b != T0) MOVE(T0, b);
				int h = Def(C);
				OR_(h, a == T0 ? x : a, T0);
				if (a == T0) g.fail = __LINE__;
				OR_(h, h, r); XOR_(h, h, r);
				AND_(T1, a, T0); OR_(h, h, T1);
				EXTUI_(h, h, 31, 1);
				if (live & FV) {                       /* ~(a ^ b') & (a ^ r) */
					int v = Def(V);
					XOR_(v, a, r); XOR_(T1, a, T0); OR_(v, v, T1); XOR_(v, v, T1);
				}
				goto done;
			}
			int h = Def(C);
			if (minus) { Load(T1, 1); SALTU_(h, a, b); XOR_(h, h, T1); } else SALTU_(h, r, a);
		}
		if (live & FV) {
			int v = Def(V);
			XOR_(v, a, r);
			XOR_(T1, a, b);
			if (minus) AND_(v, v, T1); else { OR_(v, v, T1); XOR_(v, v, T1); }
		}
	done:
		if (live & FN) MOVE(Def(NZ), r);
		if (!Test(alu)) MOVE(Def(o->d), r);
	} else if (live & FN && !Test(alu)) MOVE(Def(NZ), r);
}

/* One to four cycles of a multiplication: charged with the most, given back here. T0: what is given back. */
static void GiveBack(const struct Op* o, int s, bool sign) {
	if (sign) { NSA_(T0, s); Load(T1, 30); MINU_(T0, T0, T1); ADDI_(T0, T0, 1); }
	else { Load(T1, 1); OR_(T0, s, T1); NSAU_(T0, T0); }
	SRLI_(T0, T0, 3);
	if (!g.ahead) ADD_(LEFT, LEFT, T0);
	else Bi(BNE, T0, o->wait, OUT(DoorOther, o));
}
static void DoMul(int i) {
	const struct Op* o = &work->ops[i];
	const int live = o->sets ? work->live[i] : 0;
	int s = Use(o->s), m = Use(o->m);
	GiveBack(o, s, o->kind == MUL || o->sign);
	const int most = g.ahead ? 3 - o->wait : 3;
	if (o->kind == MUL) {
		int a = o->acc ? Use(o->n) : 0;
		g.paid += Wait(o, 1 + most + o->acc) + g.apart;
		if (o->acc) { MULL_(T0, m, s); int d = Def(o->d); ADD_(d, T0, a); } else MULL_(Def(o->d), m, s);
		if (live & FN) { int d = Use(o->d); MOVE(Def(NZ), d); }
		return;
	}
	g.paid += Wait(o, 2 + most + o->acc) + g.apart;
	MULL_(T0, m, s);
	if (o->sign) MULSH_(T1, m, s); else MULUH_(T1, m, s);
	if (o->acc) {
		int lo = Use(o->d), hi = Use(o->n);
		ADD_(T0, T0, lo);
		SALTU_(T2, T0, lo);
		ADD_(T1, T1, hi);
		ADD_(T1, T1, T2);
	}
	MOVE(Def(o->d), T0);
	MOVE(Def(o->n), T1);
	if (live & FN) { int h = Def(NZ); Load(T2, 1); MOVEQZ_(T2, T0, T0); OR_(h, T1, T2); }
}

/* The memory register n points to: checked once, then remembered. Returns the register with the place; known[n].bias is to be added. */
static int Place(const struct Op* o, int n, int align) {
	const int region = o->region;
	int h = Use(n);
	if (known[n].region != region) {
		known[n].region = 0;
		EXTUI_(T0, h, 24, 8);
		Bi(BNE, T0, region, OUT(DoorOther, o));
	}
	if (align > 1 && known[n].align < align) {
		EXTUI_(T0, h, 0, align == 4 ? 2 : 1);
		Bz(BNEZ, T0, OUT(DoorOnce, o));
		known[n].align = align;
	}
	if (known[n].region != region) SAME(known[n].region = region, known[n].bias = 0, known[n].drift = 0);
	int i = Find(PLACE + n);
	if (i < 0) {
		int base = Const((uintptr_t) (region == GBA_REGION_IWRAM ? theGba->memory.iwram : theGba->memory.wram));
		i = Take(PLACE + n);
		if (region == GBA_REGION_IWRAM) EXTUI_(HOST[i], h, 0, 15);
		else { SLLI_(HOST[i], h, 14); SRLI_(HOST[i], HOST[i], 14); }
		ADD_(HOST[i], HOST[i], base);
		known[n].bias = 0;
	}
	SAME(pool[i].lock = true, pool[i].when = ++g.clock);
	return HOST[i];
}
/* A store into a line with a program in it is for run.c. h: the address. */
static void Marked(const struct Op* o, int h, int off, int region) {
	if (off) { AddTo(T0, h, off); h = T0; }
	int marks = Const((uintptr_t) (region == GBA_REGION_IWRAM ? translateMarks.inner : translateMarks.outer));
	EXTUI_(T0, h, region == GBA_REGION_IWRAM ? 7 : 10, 8);
	ADD_(T0, T0, marks);
	E3(0x000002 | T0 << 4 | T0 << 8);
	Bz(BNEZ, T0, OUT(DoorOnce, o));
}
static void Access(const struct Op* o, int base, int off) {
	static const uint32_t loads[3] = {0x000002, 0x001002, 0x002002}, stores[3] = {0x004002, 0x005002, 0x006002};
	const int k = o->size >> 1;
	if (off < 0 || off > 255 * o->size || off & (o->size - 1)) { g.fail = __LINE__; return; }
	int d = o->load ? Def(o->d) : Use(o->d);
	if (o->size == 4) { if (o->load) L32(d, base, off); else S32(d, base, off); }
	else E3((o->load ? o->size == 2 && o->sign ? 0x009002 : loads[k] : stores[k]) | d << 4 | base << 8 | (off >> k) << 16);
	if (o->load && o->size == 1 && o->sign) SEXT_(d, d, 7);
}
static void DoMem(int i) {
	const struct Op* o = &work->ops[i];
	const struct GBAMemory* memory = &theGba->memory;
	const int region = o->region, more = (o->size == 4 ? memory->waitstatesNonseq32 : memory->waitstatesNonseq16)[region];
	int cost;
	if (region >= 8) cost = 2 + more; else cost = -1;
#define PAY() (g.paid += (cost >= 0 ? cost : Wait(o, (o->load ? 2 : 1) + (region == GBA_REGION_IWRAM ? 0 : more))) + g.apart)
	if (o->n == NONE) {                      /* beside the program */
		if (region >= 8) {
			const uint8_t* p = At((struct GBAMemory*) memory, o->imm);
			uint32_t x = o->size == 4 ? *(const uint32_t*) p : o->size == 2 ? *(const uint16_t*) p : *p;
			if (o->sign) x = o->size == 2 ? (int16_t) x : (int8_t) x;
			Load(Def(o->d), x);
		} else {
			if (!o->load) { Load(T1, o->imm); Marked(o, T1, 0, region); }
			Load(T1, (uintptr_t) At((struct GBAMemory*) memory, o->imm));
			Access(o, T1, 0);
		}
		PAY();
		return;
	}
	const int32_t off = o->up ? o->imm : -o->imm, at = o->pre ? off : 0;
	if (!o->reg2 && region < 8 && !(at & (o->size - 1)) && at >= -252 && at <= 252) {
		int h = Place(o, o->n, o->size), b = known[o->n].bias + at;
		if (!o->load && o->n != 13) Marked(o, Use(o->n), at, region);
		if (b < 0 || b > 255 * o->size || b & (o->size - 1)) {
			AddTo(h, h, known[o->n].bias);
			known[o->n].bias = 0;
			b = at;
			if (b < 0) { AddTo(T1, h, b); h = T1; b = 0; }
		}
		if (!o->load) {
			Access(o, h, b);
			if (o->back && off) Bump(o->n, off);
		} else if (o->back && off && o->d != o->n) {
			Access(o, h, b);
			Bump(o->n, off);
		} else Access(o, h, b);
		PAY();
		return;
	}
	/* the general way: the address in T0 or in a register of the guest */
	int n = Use(o->n), a = n, x = 0;
	if (o->reg2) {
		if (o->pre && o->up && !o->back && o->shift == LSL && o->by <= 3) {
			int m = Use(o->m);
			if (o->by) ADDX_(o->by, T0, m, n); else ADD_(T0, m, n);
			a = T0;
		} else {
			x = o->shift == LSR && !o->by ? Const(0) : Operand(o, T2, false);
			if (o->pre) { if (o->up) ADD_(T0, n, x); else SUB_(T0, n, x); a = T0; }
		}
	} else if (at) { AddTo(T0, n, at); a = T0; }
	EXTUI_(T1, a, 24, 8);
	Bi(BNE, T1, region, OUT(DoorOther, o));
	if (o->size > 1 && !(at & (o->size - 1) || o->reg2 ? false : known[o->n].align >= o->size)) {
		EXTUI_(T1, a, 0, o->size >> 1);
		Bz(BNEZ, T1, OUT(DoorOnce, o));
	}
	int place = T1;
	Bridge();
	if (region >= 8) {
		int pages = Const((uintptr_t) memory->pages);
		if (memory->romSize & (PAGE_SIZE - 1)) { g.fail = __LINE__; return; }
		EXTUI_(T1, a, PAGE_BITS, 10);
		ADDX_(2, T1, T1, pages);
		L32(T1, T1, 0);
		Bz(BEQZ, T1, OUT(DoorOnce, o));
		int h = a == T0 ? T0 : -1;
		if (h < 0 || o->back) { int f = Take(EMPTY); h = HOST[f]; EXTUI_(h, a, 0, PAGE_BITS); ADD_(T1, T1, h); }
		else {                      /* T0 is not needed any more */
			EXTUI_(T0, a, 0, PAGE_BITS);
			ADD_(T1, T1, T0);
		}
	} else {
		int base = Const((uintptr_t) (region == GBA_REGION_IWRAM ? memory->iwram : memory->wram));
		if (!o->load) {
			int marks = Const((uintptr_t) (region == GBA_REGION_IWRAM ? translateMarks.inner : translateMarks.outer));
			EXTUI_(T1, a, region == GBA_REGION_IWRAM ? 7 : 10, 8);
			ADD_(T1, T1, marks);
			E3(0x000002 | T1 << 4 | T1 << 8);
			Bz(BNEZ, T1, OUT(DoorOnce, o));
		}
		if (region == GBA_REGION_IWRAM) EXTUI_(T1, a, 0, 15);
		else { SLLI_(T1, a, 14); SRLI_(T1, T1, 14); }
		ADD_(T1, T1, base);
	}
	if (!o->load) Access(o, place, 0);
	if (o->back && !(o->load && o->d == o->n)) {
		int h = Use(o->n);
		if (o->pre) MOVE(h, T0);
		else if (o->reg2) { if (o->up) ADD_(h, h, x); else SUB_(h, h, x); }
		else AddTo(h, h, off);
		Def(o->n);
	}
	if (o->load) Access(o, place, 0);
	PAY();
}

static void DoMany(int i) {
	const struct Op* o = &work->ops[i];
	const int count = __builtin_popcount(o->list), region = o->region;
	const int each = region == GBA_REGION_IWRAM ? 1 : 1 + theGba->memory.waitstatesSeq32[GBA_REGION_EWRAM];
	const int start = o->up ? o->pre ? 4 : 0 : -4 * count + (o->pre ? 0 : 4);
	int h = Place(o, o->n, 4);
	if (!o->load && o->n != 13) {
		Marked(o, Use(o->n), start, region);
		if (count > 1) Marked(o, Use(o->n), start + 4 * (count - 1), region);
	}
	int off = known[o->n].bias + start;
	if (off < 0) { AddTo(T1, h, off); h = T1; off = 0; }
	for (int k = 0; k < 16; ++k) {
		if (!(o->list >> k & 1)) continue;
		if (k == 15) L32(T2, h, off);
		else if (o->load) { int d = Def(k); L32(d, h, off); pool[Find(k)].lock = false; }
		else {
			int f = Find(k);
			if (f >= 0) S32(HOST[f], h, off); else { L32(T0, CPU, 4 * k); S32(T0, h, off); }
		}
		off += 4;
		Bridge();
	}
	if (o->back && !(o->load && o->list >> o->n & 1)) Bump(o->n, o->up ? 4 * count : -4 * count);
	g.paid += Wait(o, (o->load ? 1 : 0) + count * each) + g.apart;
	if (o->load && o->list & 0x8000) S32(T2, CPU, RUN(4));
}

void TranslateLeave(void);

/* ---- a way ---- */
static struct TranslatePlace* Seek(uint32_t key, uint32_t sight, bool make) {
	if (sight) key |= 1u << 31;
	struct TranslatePlace* const p = &translatePlaces[TRANSLATE_INDEX(key ^ sight << 1)];
	for (int i = 0; i < 4; ++i) if (p[i].key == key && p[i].sight == sight) return p + i;
	if (!make) return NULL;
	/* the coldest gives way; when all four are translated, one after the other: what is tied to a way keeps it */
	static uint8_t turn;
	int best = -1;
	for (int i = 0; i < 4; ++i) if (!p[i].code && p[i].heat != TRANSLATE_NEVER && (best < 0 || p[i].heat < p[best].heat)) best = i;
	if (best < 0) best = turn++ & 3;
	SAME(p[best].key = key, p[best].sight = sight, p[best].code = NULL, p[best].heat = 0, p[best].need = 0x7FFF);
	return p + best;
}
static uint32_t KeyOf(uint32_t pc, bool thumb, uint32_t last) {
	const uint32_t far = last - (pc + (thumb ? 4 : 8));
	return pc | thumb | (far < 16 ? far >> 1 : 0) << 28;
}
enum { END_WAY, END_LOOP, END_STEP, END_DYN };

/* Which memory an instruction reaches, seen before it is executed. False: it is for mGBA. */
static bool See(struct ARMCore* cpu, struct Op* o, bool thumb) {
	const struct GBAMemory* memory = &theGba->memory;
	const uint32_t* r = (const uint32_t*) cpu->gprs;
	const uint32_t packed = cpu->cpsr.packed;
	const bool n = packed >> 31, z = packed >> 30 & 1, c = packed >> 29 & 1, v = packed >> 28 & 1;
	const bool yes[15] = {z, !z, c, !c, n, !n, v, !v, c && !z, !c || z, n == v, n != v, !z && n == v, z || n != v, true};
	o->went = yes[o->cond];
	if (!o->went) return true;
	if (o->kind == MUL || o->kind == MULL) {
		const uint32_t s = r[o->s], t = o->kind == MUL || o->sign ? s ^ (int32_t) s >> 31 : s;
		o->wait = 3 - (t >> 8 != 0) - (t >> 16 != 0) - (t >> 24 != 0);
		return true;
	}
	if (o->kind == MEM) {
		uint32_t a = o->n == NONE ? o->imm : r[o->n], off = o->imm;
		if (o->n != NONE) {
			if (o->reg2) {
				off = r[o->m];
				const int by = o->by;
				off = o->shift == LSL ? off << by : o->shift == LSR ? by ? off >> by : 0 : o->shift == ASR ? (uint32_t) ((int32_t) off >> (by ? by : 31)) : by ? off >> by | off << (32 - by) : (uint32_t) c << 31 | off >> 1;
			}
			if (o->pre) a += o->up ? off : -off;
		}
		o->region = a >> 24;
		if (!Known(o->region) || a & (o->size - 1)) return false;
		if (o->n != NONE && !o->reg2 && r[o->n] >> 24 != o->region) return false;      /* 0x04000000 - 4: the ways look at the base (Place) */
		if (o->region >= 8) return o->load && (a & 0x01FFFFFF) < memory->romSize && !(memory->romSize & (PAGE_SIZE - 1));
		return true;
	}
	if (o->kind == MANY) {
		const uint32_t a = r[o->n];
		const int count = __builtin_popcount(o->list), start = o->up ? o->pre ? 4 : 0 : -4 * count + (o->pre ? 0 : 4);
		o->region = a >> 24;
		if ((o->region != 2 && o->region != 3) || a & 3 || (a + start) >> 24 != o->region) return false;
		const uint32_t size = o->region == 3 ? 0x8000 : 0x40000;
		return ((a + start) & (size - 1)) + 4 * count <= size && (!g.ahead || (o->load ? 1 : 0) + count * (o->region == 3 ? 1 : 1 + memory->waitstatesSeq32[2]) < 32);
	}
	(void) thumb;
	return true;
}

static void Sync(struct ARMCore* cpu, uint32_t pc, bool thumb) {      /* as if the instruction before pc had just been executed */
	struct GBAMemory* memory = &theGba->memory;
	const int w = thumb ? 2 : 4;
	cpu->gprs[ARM_PC] = pc + w;
	for (int i = 0; i < 2; ++i) {
		const uint8_t* p = At(memory, pc + i * w);
		if (p) cpu->prefetch[i] = thumb ? *(const uint16_t*) p : *(const uint32_t*) p;
	}
	if (memory->activeRegion >= GBA_REGION_ROM0 && (pc & (GBA_SIZE_ROM0 - 1)) < memory->romSize) {      /* the page the core reads from */
		cpu->memory.activeRegion = (uint32_t*) (PagesOf(memory, pc) - (pc & (GBA_SIZE_ROM0 - PAGE_SIZE)));
		PagesRun(memory, pc);
	}
}

static const uint8_t* Compile(int n, int end, uint32_t start, uint32_t next, uint32_t last, int* outNeed);

static bool only;                 /* nothing could be written down because the first instruction is one for mGBA */
/* Goes on with the core of mGBA and writes down the way. NULL: nothing came of it; the program has gone on all the same. */
static const uint8_t* Record(struct ARMCore* cpu, int* need) {
	struct GBAMemory* memory = &theGba->memory;
	const bool thumb = cpu->executionMode == MODE_THUMB;
	const int w = thumb ? 2 : 4;
	const uint32_t start = cpu->gprs[ARM_PC] - w, last = memory->lastPrefetchedPc, born = generation;
	uint32_t pc = start;
	int n = 0, end = END_WAY;
	bool cut = false;
	only = false;
	g.thumb = thumb;
	SAME(g.s = cpu->memory.activeSeqCycles16, g.d = cpu->memory.activeNonseqCycles16 - g.s);
	g.ahead = memory->activeRegion >= GBA_REGION_ROM0 && memory->prefetch;
	if (thumb) SAME(g.seq = 1 + cpu->memory.activeSeqCycles16, g.jump = g.seq + 2 + cpu->memory.activeNonseqCycles16 + cpu->memory.activeSeqCycles16, g.apart = cpu->memory.activeNonseqCycles16 - cpu->memory.activeSeqCycles16);
	else SAME(g.seq = 1 + cpu->memory.activeSeqCycles32, g.jump = g.seq + 2 + cpu->memory.activeNonseqCycles32 + cpu->memory.activeSeqCycles32, g.apart = cpu->memory.activeNonseqCycles32 - cpu->memory.activeSeqCycles32);
	while (n < MOST) {
		struct Op* o = &work->ops[n];
		if ((pc >> 24 == 3 && burnt.inner[(pc & 0x7FFF) >> 7]) || (pc >> 24 == 2 && burnt.outer[(pc & 0x3FFFF) >> 10])) { cut = !n; break; }
		if (!Decode(memory, pc, thumb, o) || !See(cpu, o, thumb)) { end = END_STEP; break; }
		if (o->kind == ALU && !o->reg2 && o->turned) {      /* C of a turned immediate, in `wait` */
			o->wait = *(const uint32_t*) At(memory, pc) >> 7 & 30;
			const uint32_t x = *(const uint32_t*) At(memory, pc) & 0xFF;
			o->wait = (x >> o->wait | x << (32 - o->wait)) >> 31;
		}
		uint32_t to = pc + w;
		if (o->went && o->kind == JUMP) {
			if (o->target == 1) {
				if (!n || work->ops[n - 1].pc != pc - 2 || work->ops[n - 1].alu != MOV || work->ops[n - 1].d != 14 || work->ops[n - 1].reg2) { end = END_STEP; break; }
				SAME(o->target = work->ops[n - 1].imm + o->imm, o->imm = (pc + 2) | 1);
			}
			to = o->target;
			if ((to ^ pc) >> 24 || to == theGba->idleLoop || to & (w - 1) || !At(memory, to)) { end = END_STEP; break; }
		}
		++n;
		ARMStepSlowly(cpu);
		if (born != generation) return NULL;
		if (o->went && (o->kind == DYN || (o->kind == MANY && o->load && o->list & 0x8000))) { end = END_DYN; break; }
		if ((cpu->executionMode == MODE_THUMB) != thumb || (uint32_t) cpu->gprs[ARM_PC] - w != to) return NULL;
		pc = to;
		const bool over = cpu->cycles >= cpu->nextEvent;
		if (o->went && o->kind == JUMP) {
			if (to == start && last - (start + 2 * w) >= 16) { end = END_LOOP; break; }
			const struct TranslatePlace* p = Seek(KeyOf(to, thumb, 0), 0, false);
			bool seen = p && p->code;
			for (int i = 0; i < n && !seen; ++i) seen = work->ops[i].pc == to;
			if (seen) break;
		}
		else if (n > 2) {                /* here another way begins */
			const struct TranslatePlace* p = Seek(KeyOf(pc, thumb, memory->lastPrefetchedPc), 0, false);
			if (p && p->code) break;
		}
		if (over) { cut = n < 12; break; }
	}
#ifdef TRANSLATE_DEBUG
	if (translateCount.ways >= translateLimit) return NULL;
#endif
	if (cut) {
		static uint8_t patience;
		if (!n || ++patience & 3) return NULL;
	}
	if (!n) { only = end == END_STEP; return NULL; }
	return Compile(n, end, start, pc, last, need);
}

#ifdef TRANSLATE_DEBUG
#define FAILED (++translateCount.failed, ++translateFails[g.fail & 2047])
#else
#define FAILED (++translateCount.failed)
#endif
/* A jump to TranslateLeave: all doors that are closed lead there */
static void WayOut(void) {
	*(uint32_t*) (code + used) = (uintptr_t) TranslateLeave;
	const uint32_t load = 1 | T1 << 4 | 0xFFFF << 8, go = 0xA0 | T1 << 8;      /* the literal is one word back */
	wayOut = used + 4;
	for (int i = 0; i < 3; ++i) code[wayOut + i] = load >> 8 * i, code[wayOut + 3 + i] = go >> 8 * i;
	away = TranslateReady(code + used, 12);
	used += 12;
}
/* A way made for what its first instruction sees (`sight`) is not tied to another one for something else: with three answers to a question two such
 * ways would send the program to each other forever. */
static bool sighted;
static int stuck, most;          /* the instruction that did not fit; how many registers a loop may keep */
static const uint8_t* Write(int n, int end, uint32_t start, uint32_t next, uint32_t last, int* outNeed) {
	struct GBAMemory* memory = &theGba->memory;
	const bool thumb = g.thumb;
	const int w = thumb ? 2 : 4;
	struct Op* ops = work->ops;
	const bool ahead = g.ahead;
	const int seq = g.seq, jump = g.jump, apart = g.apart, s = g.s, d = g.d;
	memset(&g, 0, sizeof(g));
	SAME(g.ahead = ahead, g.seq = seq, g.jump = jump, g.apart = apart, g.s = s, g.d = d, g.thumb = thumb, g.last = last - (start + 2 * w) < 16 ? last : 0);
	outCount = 0;
	/* Whose comparison is it? */
	int src = -1;
	for (int i = 0; i < n; ++i) {
		struct Op* o = &ops[i];
		work->src[i] = -1;
		if (o->byreg && o->sets && Logic(o->alu) && o->went && LiveAt(memory, o->pc + w, thumb) & FC) {
			SAME(end = END_STEP, next = o->pc, n = i);
			break;
		}
		if (o->cond != AL && src >= 0) {
			const struct Op* c = &ops[src];
			const bool whole = c->alu == CMP || c->alu == SUB, sign = o->cond == EQ || o->cond == NE || o->cond == MI || o->cond == PL;
			if (c->alu == CMP ? o->cond != VS && o->cond != VC : sign || (whole && o->cond != VS && o->cond != VC && !(c->reg2 && (c->m == c->d)))) {
				if (!(c->alu == CMP || c->alu == SUB) || !c->reg2 || !Shifts(c) || sign) work->src[i] = src;
				if (c->alu == CMP && Shifts(c)) work->src[i] = -1;
				if (work->src[i] >= 0 && !c->reg2 && (c->imm == 0x7FFFFFFF || c->imm == 0xFFFFFFFF)) work->src[i] = -1;
			}
		}
		if (!o->went) continue;
		if (o->sets && o->cond == AL && o->kind == ALU && !Test(o->alu)) src = i;
		else if (o->sets && o->cond == AL && o->alu == CMP && o->kind == ALU && o->n != 15 && !(o->reg2 && o->m == 15)) src = i;
		else if (o->sets) src = -1;
		else if (src >= 0) {      /* is one of its operands written? */
			const struct Op* c = &ops[src];
			uint32_t writes = 0;
			if (o->kind == ALU && !Test(o->alu)) writes |= 1u << o->d;
			if (o->kind == MUL) writes |= 1u << o->d;
			if (o->kind == MULL) writes |= 1u << o->d | 1u << o->n;
			if (o->kind == MEM) writes |= (o->load ? 1u << o->d : 0) | (o->back ? 1u << o->n : 0);
			if (o->kind == MANY) writes |= (o->load ? o->list : 0) | (o->back ? 1u << o->n : 0);
			if (o->kind == JUMP && o->link) writes |= 1u << 14;
			uint32_t reads = (c->n == NONE ? 0 : 1u << c->n) | (c->reg2 ? 1u << c->m : 0) | (Test(c->alu) ? 0 : 1u << c->d);
			if (writes & reads) src = -1;
		}
	}
	if (!n) return NULL;
	int live = end == END_WAY || end == END_LOOP || end == END_STEP ? LiveAt(memory, end == END_LOOP ? start : next, thumb) : 7;
	if (end == END_STEP) live = 7;
	for (int i = n - 1; i >= 0; --i) {
		const struct Op* o = &ops[i];
		if (o->cond != AL && o->kind == JUMP) live |= LiveAt(memory, o->went ? o->pc + w : o->target == 1 ? o->pc : o->target, thumb);
		if (o->cond != AL && o->kind == DYN) live = 7;
		work->live[i] = live;
		if (o->went) live &= ~Kills(o);
		int uses = o->went ? Uses(o) : 0;
		struct Op just = {.kind = JUMP, .cond = o->cond};
		const bool over = o->kind == JUMP || Hops(o);         /* behind a door of the others the condition is asked again */
		if (work->src[i] >= 0 && over) { uses &= ~Uses(&just); struct Op plain = *o; plain.cond = AL; uses |= o->went ? Uses(&plain) : 0; }
		else uses |= Uses(&just);
		live |= uses;
	}

	for (int i = 0; i < POOL; ++i) Wipe(i);
	memset(known, 0, sizeof(known));
	/* The way in. How much time it needs is known at the end. */
	struct Out* const early = Door(AT, start, 0, g.last);
	const int earlyAt = g.at;
	Literal(T0, (uintptr_t) &work->doors[doorCount]);
	g.ends[g.endCount++].at = g.at;
	E3(6);
	const int wayIn = g.at;
	E3(0x00A002 | T0 << 4);
	E3(7 | LEFT << 4 | T0 << 8 | BGE << 12);
	Patch(wayIn + 3, NEAR, earlyAt);
	int head = 0;
	if (end == END_LOOP) {      /* what is used most stays in its register all the time */
		uint8_t count[19] = {0};
		uint32_t writes = 0;
		bool inner = false, stores = false;
		for (int i = 0; i < n; ++i) {
			const struct Op* o = &ops[i];
			if (!o->went && o->cond == AL) continue;
			if (o->kind == ALU) { if (o->n < 15) ++count[o->n]; if (o->reg2 && o->m < 15) ++count[o->m]; if (o->byreg) ++count[o->s]; if (!Test(o->alu)) { ++count[o->d]; writes |= 1u << o->d; } }
			if (o->kind == MUL || o->kind == MULL) { ++count[o->m]; ++count[o->s]; ++count[o->d]; writes |= 1u << o->d; if (o->acc || o->kind == MULL) ++count[o->n]; if (o->kind == MULL) writes |= 1u << o->n; }
			if (o->kind == MEM) { if (o->n < 15) ++count[o->n]; if (o->reg2) ++count[o->m]; ++count[o->d]; if (o->load) writes |= 1u << o->d; if (o->back) writes |= 1u << o->n; inner |= o->region == 3; stores |= !o->load && o->region == 3; }
			if (o->kind == MANY) { count[o->n] += 2; for (int k = 0; k < 15; ++k) if (o->list >> k & 1) { ++count[k]; if (o->load) writes |= 1u << k; } if (o->back) writes |= 1u << o->n; inner |= o->region == 3; stores |= !o->load && o->n != 13 && o->region == 3; }
			if (o->kind == JUMP && o->link) writes |= 1u << 14;
		}
		int pins = 0;
		if (inner) { Const((uintptr_t) memory->iwram); ++pins; }
		if (stores) { Const((uintptr_t) translateMarks.inner); ++pins; }
		for (; pins < most; ++pins) {
			int best = 0;
			for (int k = 1; k < 15; ++k) if (count[k] > count[best]) best = k;
			if (count[best] < 2) break;
			count[best] = 0;
			Use(best);
			pool[Find(best)].dirty = writes >> best & 1;
		}
		for (int i = 0; i < POOL; ++i) if (pool[i].v != EMPTY) pool[i].pin = true;
		++g.stamp;
		head = g.at;
	}
	Unlock();
	int need = 0;
	bool gone = false;
	for (int i = 0; i < n; ++i) {
		const struct Op* o = &ops[i];
		need = g.paid;
		if (g.fail) { stuck = i ? i - 1 : 0; FAILED; return NULL; }
		Bridge();
		Unlock();
		if (o->kind == JUMP) {
			if (o->cond != AL) If(i, o->went ? o->cond ^ 1 : o->cond, o->went ? DoorNext : DoorThere, NULL);
			if (o->went) {
				if (o->link) Load(Def(14), o->imm);
				g.paid += g.jump;
				g.last = 0;
			} else g.paid += g.seq;
			continue;
		}
		struct Skip skip = {.count = 0};
		if (o->cond != AL) {
			if (Hops(o)) {      /* a few instructions that may be jumped over */
				if (o->n < 15) Use(o->n);
				if (o->reg2 && o->m < 15) Use(o->m); else if (!o->reg2 && o->alu != MOV) Const(o->imm);
				if (o->alu == ADC || o->alu == SBC || o->alu == RSC) Use(C);
				Use(o->d);
				Def(o->d);
				struct Slot before[POOL];
				for (int k = 0, free = 0; k < POOL && free < 2; ++k) if (!pool[k].lock && !pool[k].pin) { Clean(k); Wipe(k); ++free; }
				If(i, o->cond ^ 1, NULL, &skip);
				memcpy(before, pool, sizeof(pool));
				DoAlu(i);
				Land(&skip);
				for (int k = 0; k < POOL; ++k) if (pool[k].v != before[k].v || (pool[k].v == CONST && pool[k].value != before[k].value)) { if (before[k].v != EMPTY) g.fail = __LINE__; Wipe(k); }
				Changed(o->d);
				g.paid += g.seq;
				continue;
			}
			If(i, o->went ? o->cond ^ 1 : o->cond, DoorOther, NULL);
			Unlock();
			if (!o->went) { g.paid += g.seq; continue; }
		}
		switch (o->kind) {
		case ALU: DoAlu(i); g.paid += o->byreg; break;
		case MUL: case MULL: DoMul(i); break;
		case MEM: DoMem(i); break;
		case MANY: DoMany(i); if (o->load && o->list & 0x8000) gone = true; break;
		case DYN: S32(Use(o->m), CPU, RUN(4)); gone = true; break;
		}
		if (!gone) g.paid += g.seq;
	}
	Unlock();
	stuck = g.fail ? n - 1 : n / 2;
	if (need > 2000 || g.paid > 30000) return NULL;
	work->out[wayIn + 2] = need; work->out[wayIn + 1] |= need >> 8;
	int fall = -1;
	if (end == END_LOOP) {
		for (int i = 0; i < POOL; ++i) if (pool[i].v != EMPTY && !pool[i].pin) { Clean(i); Wipe(i); }
		AddTo(LEFT, LEFT, -g.paid);
		g.paid = 0;
		Load(T0, need);
		Bridge();
		Bb(BGE, T0, LEFT, (struct Aim) {Door(AT, start, 0, g.last), NULL});
		E3(6);
		Patch(g.at - 3, JUMP18, head);
	} else {
		fall = outCount;
		struct Out* o = Door(end == END_WAY ? WAY : end == END_STEP ? STEP : DYNAMIC, end == END_DYN ? ops[n - 1].pc : next, g.paid, g.last);
		if (o - outs != fall) { fall = -1; Refer(o, JUMP18); E3(6); }
		o->extra = end == END_DYN ? ops[n - 1].exchange : 0;
	}
	if (doorCount + outCount + 1 > DOORS || g.fail) { if (!g.fail) TranslateFlush(); FAILED; return NULL; }
	{
		struct Door* d = &work->doors[doorCount++];
		SAME(d->pc = start, d->last = early->last, d->kind = AT, d->at = 0);
	}
	/* the doors: the one the way ends at comes first */
	int doorAt[80];
	for (int k = 0; k < outCount; ++k) {
		const int i = fall < 0 ? k : k == 0 ? fall : k <= fall ? k - 1 : k;
		struct Out* o = &outs[i];
		if (!o->refCount && i != fall) { doorAt[i] = -1; continue; }
		if (i != fall) Bridges(false);
		for (int r = 0; r < o->refCount; ++r) Patch(o->refs[r].at, o->refs[r].type, g.at);
		o->refCount = 0;
		for (int r = 0; r < o->count; ++r) S32(o->keep[r].host, CPU, Offset(o->keep[r].v));
		if (o->cost) {
			if (o->cost <= 128) ADDI_(LEFT, LEFT, -o->cost); else { Load(T0, -o->cost); ADD_(LEFT, LEFT, T0); }
		}
		struct Door* d = &work->doors[doorCount];
		SAME(d->pc = o->pc, d->last = o->last, d->kind = o->kind, d->thumb = g.thumb, d->jump = g.jump, d->extra = o->extra || (sighted && o->kind == OTHER && o->pc == start));
		doorAt[i] = g.at;
		d->at = g.at;
		++doorCount;
		if (g.useCount == 160 || g.endCount == 64 || g.literals == 96) { g.fail = __LINE__; break; }
		Literal(T0, (uintptr_t) d);
		g.ends[g.endCount++].at = g.at;
		E3(6);
	}
	if (used - wayOut > REACH - 8192) WayOut();
	const int total = 4 * g.literals + ((g.at + 3) & ~3);
	if (g.fail) { FAILED; return NULL; }
	if (used + total > CODE_SIZE) { TranslateFlush(); return NULL; }
	uint8_t* const to = code + used;
	memcpy(to, g.literal, 4 * g.literals);
	const int base = used + 4 * g.literals, in = base + wayIn;
	for (int i = 0; i < g.useCount; ++i) {
		const int at = base + g.uses[i].at, off = (used + 4 * g.uses[i].index - ((at + 3) & ~3)) >> 2;
		work->out[g.uses[i].at + 1] = off; work->out[g.uses[i].at + 2] = off >> 8;
	}
	for (int i = 0; i < g.endCount; ++i) Patch(g.ends[i].at, JUMP18, wayOut - base);
	for (int i = doorCount - 1, k = 0; k < outCount; ++k) if (doorAt[k] >= 0) { work->doors[i].at += base; --i; }
	memcpy(to + 4 * g.literals, work->out, g.at);
	away = TranslateReady(to, total);
	used += total;
	++translateCount.ways;
	translateCount.guest += n;
	translateCount.bytes = used;
	/* where it came from is marked: a program in work memory may change */
	for (int i = 0; i < n; ++i) {
		if (ops[i].pc >> 24 == 3) translateMarks.inner[(ops[i].pc & 0x7FFF) >> 7] = 1;
		if (ops[i].pc >> 24 == 2) translateMarks.outer[(ops[i].pc & 0x3FFFF) >> 10] = 1;
	}
	for (uint32_t a = next; a < next + 40 && next >> 24 < 4; a += 4) {      /* and what was read to see which flags are needed */
		if (a >> 24 == 3) translateMarks.inner[(a & 0x7FFF) >> 7] = 1;
		if (a >> 24 == 2) translateMarks.outer[(a & 0x3FFFF) >> 10] = 1;
	}
#ifdef TRANSLATE_DEBUG
	if (0) printf("W %08x n %d end %d last %x sight %x\n", start, n, end, last, ops[0].region + ops[0].went * 16 + ops[0].wait * 32);
	if (translateCount.ways == translateLimit) TranslateShow(to, to + 4 * g.literals + wayIn, total, n, end, next, need);
#endif
	*outNeed = need;
	return code + in;
}

#ifdef TRANSLATE_DEBUG
void TranslateShow(const uint8_t* to, const uint8_t* from, int size, int n, int end, uint32_t next, int need) {
	static const char* const kinds[] = {"rare", "alu", "mul", "mull", "mem", "many", "jump", "dyn"};
	static const char* const alus[] = {"and", "eor", "sub", "rsb", "add", "adc", "sbc", "rsc", "tst", "teq", "cmp", "cmn", "orr", "mov", "bic", "mvn"};
	printf("way end %d next %08x need %d ahead %d seq %d jump %d apart %d\n", end, next, need, g.ahead, g.seq, g.jump, g.apart);
	for (int i = 0; i < n; ++i) {
		const struct Op* o = &work->ops[i];
		printf("%2d %08x %s %s cond %d went %d d%d n%d m%d s%d reg2 %d byreg %d shift %d by %d sets %d imm %x size %d load %d sign %d up %d pre %d back %d region %d list %x target %x wait %d live %d src %d\n", i, o->pc, kinds[o->kind], o->kind == ALU ? alus[o->alu] : "",
			o->cond, o->went, o->d, o->n, o->m, o->s, o->reg2, o->byreg, o->shift, o->by, o->sets, o->imm, o->size, o->load, o->sign, o->up, o->pre, o->back, o->region, o->list, o->target, o->wait, work->live[i], work->src[i]);
	}
	for (int i = doorCount - 12 < 0 ? 0 : doorCount - 12; i < doorCount; ++i) printf("door %p %08x last %x at %p kind %d\n", &work->doors[i], work->doors[i].pc, work->doors[i].last, code + work->doors[i].at, work->doors[i].kind);
	FILE* f = fopen("way.bin", "wb");
	fwrite(to, 1, size, f);
	fclose(f);
	printf("code %p after %d\n", to, (int) (from - to));
}
#endif

/* ---- in and out ---- */
struct { uint32_t idle; const struct TranslatePlace* places; ptrdiff_t away; } translateNow;
int32_t TranslateEnter(struct ARMCore* cpu, int32_t left, const uint8_t* where);
void TranslateLeave(void);
#ifdef ESP_PLATFORM
#define SECTION ".section .iram1.translate, \"ax\"\n"
#else
#define SECTION ".text\n"
#endif
/* What does not fit is made shorter: first a loop keeps fewer registers, then the way ends before the instruction that was too much. */
static const uint8_t* Compile(int n, int end, uint32_t start, uint32_t next, uint32_t last, int* need) {
	const uint32_t born = generation;
	const uint8_t* to = NULL;
	most = 6;
	while (n > 0) {
		to = Write(n, end, start, next, last, need);
		if (to || !g.fail || born != generation) break;
		if (end == END_LOOP && most) { most = most > 3 ? 3 : 0; continue; }
		if (stuck >= n) stuck = n - 1;
		SAME(n = stuck, end = END_WAY, next = work->ops[n].pc);
	}
	return to;
}

__asm__(SECTION
	".align 4\n .global TranslateEnter\n .type TranslateEnter, @function\n"
	"TranslateEnter:\n entry a1, 64\n s32i a0, a1, 0\n jx a4\n"
	/* a8: the door. A jump to run[4] within the same memory and state goes on at once when there is a translation (Seek, and what TranslateRun does) */
	".align 4\n .Lnow: .word translateNow\n"
	".global TranslateLeave\n .type TranslateLeave, @function\n"
	"TranslateLeave:\n l8ui a9, a8, 12\n beqi a9, 4, .Ldynamic\n"
	".Lout: s32i a8, a2, 96\n l32i a0, a1, 0\n mov a2, a3\n retw\n"
	".Ldynamic:\n l32i a10, a2, 100\n l8ui a11, a8, 13\n l8ui a12, a8, 14\n"
	" beqz a12, .Lsame\n extui a12, a10, 0, 1\n bne a12, a11, .Lout\n"
	".Lsame: srli a10, a10, 1\n slli a10, a10, 1\n l32i a12, a8, 0\n xor a12, a12, a10\n extui a12, a12, 24, 8\n bnez a12, .Lout\n"
	" l32r a12, .Lnow\n l32i a13, a12, 0\n beq a13, a10, .Lout\n or a10, a10, a11\n"
	" srli a13, a10, 1\n srli a14, a10, 11\n xor a13, a13, a14\n extui a14, a10, 27, 5\n xor a13, a13, a14\n extui a13, a13, 0, 10\n slli a13, a13, 6\n"
	" l32i a14, a12, 4\n add a13, a13, a14\n l32i a14, a13, 0\n beq a14, a10, .Lfound\n"
	" addi a13, a13, 16\n l32i a14, a13, 0\n beq a14, a10, .Lfound\n"
	" addi a13, a13, 16\n l32i a14, a13, 0\n beq a14, a10, .Lfound\n"
	" addi a13, a13, 16\n l32i a14, a13, 0\n bne a14, a10, .Lout\n"
	".Lfound: l32i a14, a13, 4\n beqz a14, .Lout\n l8ui a15, a8, 15\n sub a15, a3, a15\n l16si a13, a13, 8\n bge a13, a15, .Lout\n"
	" mov a3, a15\n l32i a12, a12, 8\n add a14, a14, a12\n jx a14\n"
	".text\n");
_Static_assert(offsetof(struct Door, kind) == 12 && DYNAMIC == 4 && sizeof(struct TranslatePlace) == 16 && offsetof(struct TranslatePlace, need) == 8 && TRANSLATE_PLACES == 4096, "and how a door and a place look");
_Static_assert(offsetof(struct ARMCore, run) == 84, "the assembler part knows where run[3] is");

void TranslateFlush(void) {
	if (!code) return;
	++generation;
	++translateCount.flushes;
	memset(translatePlaces, 0, TRANSLATE_PLACES * sizeof(*translatePlaces));
	memset(&translateMarks, 0, sizeof(translateMarks));
	doorCount = 0;
	used = 0;
	WayOut();
}
void TranslateTimes(struct GBA* gba) {
	static struct { char wait[4][16]; bool prefetch; } was;
	struct GBAMemory* m = &gba->memory;
	__typeof__(was) now;
	memset(&now, 0, sizeof(now));
	memcpy(now.wait[0], m->waitstatesNonseq16, 16); memcpy(now.wait[1], m->waitstatesSeq16, 16);
	memcpy(now.wait[2], m->waitstatesNonseq32, 16); memcpy(now.wait[3], m->waitstatesSeq32, 16);
	now.prefetch = m->prefetch;
	if (memcmp(&was, &now, sizeof(now))) { was = now; TranslateFlush(); }
}
void TranslateForget(uint32_t a) {
	uint8_t* b = a >> 24 == 3 ? &burnt.inner[(a & 0x7FFF) >> 7] : &burnt.outer[(a & 0x3FFFF) >> 10];
	static SLOW uint8_t times[512];
	uint8_t* t = &times[a >> 24 == 3 ? (a & 0x7FFF) >> 7 : 256 + ((a & 0x3FFFF) >> 10)];
	if (++*t >= 4) *b = 1;
	++translateCount.forgotten;
	TranslateFlush();
}
static unsigned searched;                            /* pictures since the start */
bool TranslateStart(struct GBA* gba) {
	theGba = gba;
	memset(&burnt, 0, sizeof(burnt));
	memset(&translateCount, 0, sizeof(translateCount));
	searched = 0;
	if (!code) {
		work = TranslateMemory(sizeof(*work));
		translatePlaces = TranslateMemory(TRANSLATE_PLACES * sizeof(*translatePlaces));
		code = TranslateMemory(CODE_SIZE);
		if (!work || !translatePlaces || !code) { TranslateStop(); return false; }
	}
	TranslateFlush();
	return true;
}
void TranslateStop(void) {
	TranslateGive(work); TranslateGive(translatePlaces); TranslateGive(code);
	work = NULL; translatePlaces = NULL; code = NULL;
	memset(&translateMarks, 0, sizeof(translateMarks));
}

/* The search for the loop that only waits wants to see every jump, so nothing is translated meanwhile. Some games have no such loop, others only in
 * some places: after the first second the search goes on for two pictures out of 128. */
void TranslateSearch(struct GBA* gba) {
	const unsigned picture = ++searched;
	if (!code || gba->idleLoop != GBA_IDLE_LOOP_NONE || gba->idleOptimization == IDLE_LOOP_REMOVE) return;
	const bool look = picture < 60 || (picture & 127) < 2;
	if (look && gba->idleOptimization == IDLE_LOOP_IGNORE && picture >= 60) SAME(gba->idleOptimization = IDLE_LOOP_DETECT, gba->idleDetectionStep = 0, gba->lastJump = 0);
	else if (!look) gba->idleOptimization = IDLE_LOOP_IGNORE;
}

static void Unpack(struct ARMCore* cpu) {
	const uint32_t p = cpu->cpsr.packed;
	cpu->run[0] = p >> 31 ? -1 : !(p >> 30 & 1);
	cpu->run[1] = p >> 29 & 1;
	cpu->run[2] = p << 3;
}
static void Pack(struct ARMCore* cpu) {
	const int32_t nz = cpu->run[0];
	cpu->cpsr.packed = (cpu->cpsr.packed & 0x0FFFFFFF) | (nz & 0x80000000) | (nz ? 0 : 1u << 30) | cpu->run[1] << 29 | ((uint32_t) cpu->run[2] >> 31) << 28;
}
static void Link(struct Door* d, const uint8_t* to) {
	uint8_t* p = code + d->at;
	const int off = (int) (to - p) - 4;
	if (off > -REACH && off < REACH) {
		const uint32_t j = 6 | (uint32_t) off << 6;
		p[0] = j; p[1] = j >> 8; p[2] = j >> 16;
		TranslateReady(p, 3);
		return;
	}
	/* too far: what is loaded there is the address instead of the door, and the jump to the way out becomes one to it */
	uint32_t* const literal = (uint32_t*) (((uintptr_t) p + 3 & ~3) + (int32_t) (0xFFFC0000u | (p[1] | p[2] << 8) << 2));
	*literal = (uintptr_t) to + away;
	p[3] = 0xA0; p[4] = T0; p[5] = 0;
	TranslateReady(literal, 4);
	TranslateReady(p, 6);
}

bool TranslateRun(struct ARMCore* cpu) {
	struct GBA* const gba = theGba;
	struct GBAMemory* const memory = &gba->memory;
	if (!code || gba->idleOptimization >= IDLE_LOOP_DETECT || cpu->cpsr.packed >> 30 == 3) return false;
	static uint32_t loop;
	if (loop != gba->idleLoop) { loop = gba->idleLoop; TranslateFlush(); }
	SAME(translateNow.idle = loop, translateNow.places = translatePlaces, translateNow.away = away);
	bool thumb = cpu->executionMode == MODE_THUMB;
	int w = thumb ? 2 : 4;
	uint32_t pc = cpu->gprs[ARM_PC] - w;
	if (!Runs(pc >> 24) || pc & (w - 1)) return false;
	struct Door* from = NULL;
	struct TranslatePlace* place;
	const uint8_t* to;
	int need = 0;
	bool gone = false;                              /* something has been executed */
again:
	/* Everything is in cpu; from: the door that led here */
	place = Seek(KeyOf(pc, thumb, memory->lastPrefetchedPc), 0, true);
	if (!place) return gone;
	if (!place->code) {
		if (place->heat == TRANSLATE_ONCE) {
			if (cpu->cycles >= cpu->nextEvent) return true;
			from = NULL;                  /* what comes after it is not where that door leads */
			goto once;
		}
		if (place->heat == TRANSLATE_NEVER || ++place->heat < TRANSLATE_HOT) return gone && cpu->cycles >= cpu->nextEvent;
		if (cpu->cycles >= cpu->nextEvent) return true;
		const uint32_t born = generation;
		to = Record(cpu, &need);
		if (born != generation) return true;
		if (!to && only) { place->heat = TRANSLATE_ONCE; return true; }
		if (!to) { if (++place->heat > TRANSLATE_HOT + 12) place->heat = TRANSLATE_NEVER; return true; }
		SAME(place->code = to, place->need = need, place->heat = 1);
		if (from) Link(from, to);
		return true;
	}
	to = place->code;
	if (from) Link(from, to);
	from = NULL;
	if (cpu->nextEvent - cpu->cycles <= place->need) return gone && cpu->cycles >= cpu->nextEvent;
	Unpack(cpu);
	int32_t left = cpu->nextEvent - cpu->cycles;
	for (;;) {
#ifdef TRANSLATE_DEBUG
		uint32_t t0_, t1_; __asm__ volatile("rsr.ccount %0" : "=a"(t0_));
#endif
		left = TranslateEnter(cpu, left, to + away);
#ifdef TRANSLATE_DEBUG
		__asm__ volatile("rsr.ccount %0" : "=a"(t1_)); translateSpent[0] += t1_ - t0_; ++translateSpent[4];
#endif
		gone = true;
		struct Door* d = (struct Door*) (uintptr_t) cpu->run[3];
		++translateCount.doors[d->kind];
		memory->lastPrefetchedPc = d->last;
		pc = d->pc;
		cpu->cycles = cpu->nextEvent - left;
		if (d->kind == DYNAMIC) {
			const uint32_t t = cpu->run[4];
			const bool other = d->extra && !(t & 1) == thumb;
			const uint32_t clear = t & ~1u;
			if (!other && !((clear ^ pc) >> 24) && !(clear & (w - 1)) && clear != gba->idleLoop && (pc >> 24 < 8 || (clear & 0x01FFFFFF) < memory->romSize)) {
				left -= d->jump;
				memory->lastPrefetchedPc = 0;
				pc = clear;
				place = Seek(KeyOf(pc, thumb, 0), 0, false);
				if (place && place->code && left > place->need) { to = place->code; continue; }
				Pack(cpu);
				cpu->cycles = cpu->nextEvent - left;
				Sync(cpu, pc, thumb);
				if (left <= 0) return true;
				goto again;
			}
			/* into another memory or the other state, as run.c does it */
			Pack(cpu);
			Sync(cpu, pc + w, thumb);
			int cost = 1 + (thumb ? cpu->memory.activeSeqCycles16 : cpu->memory.activeSeqCycles32);
			if (other) {
				const int32_t event = cpu->nextEvent;
				_ARMSetMode(cpu, thumb ? MODE_ARM : MODE_THUMB);
				cpu->nextEvent = event;
				thumb = !thumb;
			}
			cpu->gprs[ARM_PC] = clear;
			cost += thumb ? ThumbWritePC(cpu) : ARMWritePC(cpu);
			cpu->cycles += cost;
			if (cpu->cycles >= cpu->nextEvent) return true;
			w = thumb ? 2 : 4;
			pc = cpu->gprs[ARM_PC] - w;
			if (!Runs(pc >> 24) || pc & (w - 1)) return true;
			goto again;
		}
		if (d->kind == WAY) {
			place = Seek(KeyOf(pc, thumb, d->last), 0, false);
			if (place && place->code) {
				Link(d, place->code);
				if (left > place->need) { to = place->code; continue; }
			}
			Pack(cpu);
			Sync(cpu, pc, thumb);
			if (left <= 0) return true;
			from = d;
			goto again;
		}
		if (d->kind == OTHER && left > 0) {
			struct Op o;
			Pack(cpu);
			Sync(cpu, pc, thumb);
			g.ahead = memory->activeRegion >= GBA_REGION_ROM0 && memory->prefetch;
			if (!Decode(memory, pc, thumb, &o) || !See(cpu, &o, thumb)) return false;
			place = Seek(KeyOf(pc, thumb, d->last), 1 + o.region + o.went * 16 + o.wait * 32, true);
			if (!place || place->heat == TRANSLATE_NEVER) return false;
			if (place->code) {
				if (!d->extra) Link(d, place->code);
				if (left <= place->need) return false;
				to = place->code;
				Unpack(cpu);
				continue;
			}
			if (++place->heat < TRANSLATE_HOT) return false;
			const uint32_t born = generation;
			sighted = true;
			to = Record(cpu, &need);
			sighted = false;
			if (born != generation) return true;
			if (to) SAME(place->code = to, place->need = need, place->heat = 1);
			else if (++place->heat > TRANSLATE_HOT + 12) place->heat = TRANSLATE_NEVER;
			if (to && !d->extra) Link(d, to);
			return true;
		}
		Pack(cpu);
		Sync(cpu, pc, thumb);
		if (left <= 0) return true;
		if (d->kind == AT) return false;
once:
		gone = true;
		ARMStepSlowly(cpu);
		if (cpu->cycles >= cpu->nextEvent) return true;
		thumb = cpu->executionMode == MODE_THUMB;
		w = thumb ? 2 : 4;
		pc = cpu->gprs[ARM_PC] - w;
		if (!Runs(pc >> 24) || pc & (w - 1) || cpu->cpsr.packed >> 30 == 3) return true;
		goto again;
	}
}
#endif
