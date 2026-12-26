/* The processor of the Game Boy Advance for the ESP32-S3: takes the place of ARMRunLoop() of mGBA.
 *
 * It keeps the timing of mGBA to the cycle (isa-thumb.c, isa-arm.c and memory.c are the reference, and host/ compares every picture), and is
 * fast for four reasons: one function per state with the program counter, the flags and the time to the next event in registers; the
 * instruction is read where it lies, there is no copy of a prefetch; work memory is reached without a call; a jump inside the running block
 * costs a few instructions. What is rare goes to the function mGBA has for it.
 *
 * Copyright (c) 2013-2014 Jeffrey Pfau (mGBA), changes by the authors of ANet Card
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include <mgba/internal/arm/arm.h>
void ARMStepSlowly(struct ARMCore* cpu);      /* arm.c: one step of the core of mGBA */
#include <mgba/internal/arm/isa-arm.h>
#include <mgba/internal/arm/isa-inlines.h>
#include <mgba/internal/arm/isa-thumb.h>
#include <mgba/internal/gba/gba.h>
#include "gba/pages.h"
#include "translate.h"

#ifdef ESP_PLATFORM
#include <esp_attr.h>
#ifdef OUTSIDE_CODE
#define CODE
#else
#define CODE IRAM_ATTR
#endif
#define TABLE DRAM_ATTR
#define QUICK DRAM_ATTR
#else
#define CODE
#define TABLE
#define QUICK
#endif
#define HOT __attribute__((optimize("no-gcse", "no-crossjumping")))
#define RARE(x) __builtin_expect(!!(x), 0)
#define OFTEN(x) __builtin_expect(!!(x), 1)

/* What a wait costs while the cartridge goes on being fetched (GBAMemoryStall), worked out for every short wait. */
struct Stall { int8_t wait, ahead; };
static TABLE struct Stall stalls[8][32];
static uint32_t stallKey = ~0u;

static void Stalls(const struct ARMCore* cpu) {
	int s = cpu->memory.activeSeqCycles16, d = cpu->memory.activeNonseqCycles16 - s;
	uint32_t key = s | d << 8;
	if (key == stallKey) {
		return;
	}
	stallKey = key;
	for (int before = 0; before < 8; ++before) {
		for (int wait = 0; wait < 32; ++wait) {
			int most = 8 - before, stall = s + 1, loads = 1;
			while (stall < wait && loads < most) {
				stall += s;
				++loads;
			}
			stalls[before][wait].wait = (stall > wait ? stall : wait) - d - stall;
			stalls[before][wait].ahead = 2 * (loads + before - 1);
		}
	}
}

struct Block {              /* where the program runs */
	uintptr_t bias;           /* its place here minus its place there */
	uint32_t start, size;     /* there */
	bool paged;               /* it is a page of a cartridge: the next one lies elsewhere */
	int seq;                  /* one instruction in a row */
	int jump;                 /* a jump inside the block */
	int apart;                /* what a load or store adds, because the next instruction is no longer in a row */
	bool ahead;               /* the cartridge fetches ahead */
};

static inline __attribute__((always_inline)) bool Enter(struct ARMCore* cpu, struct GBA* gba, struct Block* b, bool thumb) {
	uint32_t mask = cpu->memory.activeMask | 3;
	int region = gba->memory.activeRegion;
	if (RARE(region < 0 || mask < 0x3FF)) {
		return false;
	}
	uint32_t pc = cpu->gprs[ARM_PC] - (thumb ? 2 : 4);
	b->bias = (uintptr_t) cpu->memory.activeRegion + (pc & mask) - pc - (thumb ? 2 : 4);      /* so that the next instruction lies at the counter */
	b->start = pc & ~mask;
	b->size = mask + 1;
	b->paged = region >= GBA_REGION_ROM0;
	if (b->paged) {
		b->start = pc & ~(PAGE_SIZE - 1);
		b->size = PAGE_SIZE;
		b->bias = (uintptr_t) PagesOf(&gba->memory, pc) - b->start - (thumb ? 2 : 4);
		PagesRun(&gba->memory, pc);
	}
	if (thumb) {
		b->seq = 1 + cpu->memory.activeSeqCycles16;
		b->jump = b->seq + 2 + cpu->memory.activeNonseqCycles16 + cpu->memory.activeSeqCycles16;
		b->apart = cpu->memory.activeNonseqCycles16 - cpu->memory.activeSeqCycles16;
	} else {
		b->seq = 1 + cpu->memory.activeSeqCycles32;
		b->jump = b->seq + 2 + cpu->memory.activeNonseqCycles32 + cpu->memory.activeSeqCycles32;
		b->apart = cpu->memory.activeNonseqCycles32 - cpu->memory.activeSeqCycles32;
	}
	b->ahead = region >= GBA_REGION_ROM0 && gba->memory.prefetch;
	if (b->ahead) {
		Stalls(cpu);
	}
	return true;
}

/* The registers of the two functions below */
#define R(n) (r[n])
#define U(n) ((uint32_t) r[n])
#define FLAGS_IN \
	uint32_t packed = cpu->cpsr.packed; \
	int32_t nz = packed >> 31 ? -1 : !(packed >> 30 & 1); \
	uint32_t c = packed >> 29 & 1; \
	int32_t v = packed << 3;            /* the sign is V */
#define FLAGS_OUT \
	cpu->cpsr.packed = (cpu->cpsr.packed & 0x0FFFFFFF) | (nz & 0x80000000) | (nz ? 0 : 1u << 30) | c << 29 | ((uint32_t) v >> 31) << 28

/* Out to mGBA and back; `left` is the time to the next event before this instruction is paid for */
#define TELL \
	r[ARM_PC] = HERE; \
	cpu->prefetch[0] = AHEAD(0); \
	cpu->prefetch[1] = AHEAD(1); \
	cpu->cycles = cpu->nextEvent - left
#define HEAR left = cpu->nextEvent - cpu->cycles

/* A jump to another page of the same cartridge */
#define TURN(STEP) \
	if (b.paged && (target ^ pc) < 1u << 24 && target - b.start >= b.size && (target & 0x01FFFFFF) < memory->romSize) { \
		b.start = target & ~(PAGE_SIZE - 1); \
		bias = b.bias = (uintptr_t) PagesOf(memory, target) - b.start - (STEP); \
		PagesRun(memory, target); \
		JUMP(target); \
	}
/* The end of a page, after which there is an instruction nobody knows. Between the two everything is as if nothing had happened. */
#define EDGE(STEP) \
	if (b.paged && pc - (STEP) - b.start >= b.size) { \
		pc -= (STEP); \
		b.start = pc & ~(PAGE_SIZE - 1); \
		bias = b.bias = (uintptr_t) PagesOf(memory, pc) - b.start - (STEP); \
		PagesRun(memory, pc); \
		pc += (STEP); \
		op = STEP == 2 ? *(const uint16_t*) (uintptr_t) (pc - 2 + bias) : *(const uint32_t*) (uintptr_t) (pc - 4 + bias); \
		AGAIN; \
	}

/* Memory that is more than memory: registers, the picture, the save. */
struct Far { uint32_t value; int32_t left; };
static __attribute__((noinline)) void Tell(struct ARMCore* cpu, uint32_t pc, uintptr_t bias, int32_t left) {
	cpu->gprs[ARM_PC] = pc;
	if (cpu->executionMode == MODE_THUMB) {
		cpu->prefetch[0] = ((const uint16_t*) (uintptr_t) (pc + bias))[0];
		cpu->prefetch[1] = ((const uint16_t*) (uintptr_t) (pc + bias))[1];
	} else {
		cpu->prefetch[0] = ((const uint32_t*) (uintptr_t) (pc + bias))[0];
		cpu->prefetch[1] = ((const uint32_t*) (uintptr_t) (pc + bias))[1];
	}
	cpu->cycles = cpu->nextEvent - left;
}
static __attribute__((noinline)) struct Far FarLoad(struct ARMCore* cpu, uint32_t a, uint32_t pc, uintptr_t bias, int32_t left, int bits) {
	int spent = 0;
	Tell(cpu, pc, bias, left);
	uint32_t x = (bits == 32 ? cpu->memory.load32 : bits == 16 ? cpu->memory.load16 : cpu->memory.load8)(cpu, a, &spent);
	return (struct Far) {x, cpu->nextEvent - cpu->cycles - spent};
}
static __attribute__((noinline)) int32_t FarStore(struct ARMCore* cpu, uint32_t a, uint32_t x, uint32_t pc, uintptr_t bias, int32_t left, int bits) {
	int spent = 0;
	Tell(cpu, pc, bias, left);
	if (bits == 32) {
		cpu->memory.store32(cpu, a, x, &spent);
	} else if (bits == 16) {
		cpu->memory.store16(cpu, a, x, &spent);
	} else {
		cpu->memory.store8(cpu, a, x, &spent);
	}
	return cpu->nextEvent - cpu->cycles - spent;
}
/* Waits while the cartridge fetches ahead; the result is what they still cost */
static __attribute__((noinline)) int LongWait(struct ARMCore* cpu, uint32_t pc, int wait) {
	cpu->gprs[ARM_PC] = pc;
	return cpu->memory.stall(cpu, wait);
}

#define WAIT(W) WAIT_AT(W, HERE)
#define WAIT_AT(W, PC) do { \
		int w_ = (W); \
		if (b.ahead) { \
			if (RARE(w_ >= 32)) { \
				w_ = LongWait(cpu, PC, w_); \
			} else { \
				uint32_t pc_ = (PC), far_ = memory->lastPrefetchedPc - pc_; \
				const struct Stall* s_ = &stalls[far_ < 16 ? far_ >> 1 : 0][w_]; \
				memory->lastPrefetchedPc = pc_ + s_->ahead; \
				w_ = s_->wait; \
			} \
		} \
		left -= w_; \
	} while (0)

#define IS_ROM(A) ((A) - (8u << 24) < (5u << 24) && ((A) & 0x01FFFFFF) < memory->romSize)

#define LOAD(BITS, OUT, A, TURN) do { \
		uint32_t a_ = (A), x_; \
		if (OFTEN(a_ >> 24 == GBA_REGION_IWRAM)) { \
			x_ = *(const uint ## BITS ## _t*) (iwram + (a_ & (0x8000 - BITS / 8))); \
			WAIT(2); \
		} else if (IS_ROM(a_)) { \
			x_ = *(const uint ## BITS ## _t*) (PagesOf(memory, a_) + (a_ & (PAGE_SIZE - BITS / 8))); \
			left -= 2 + (BITS == 32 ? memory->waitstatesNonseq32 : memory->waitstatesNonseq16)[a_ >> 24]; \
		} else if (a_ >> 24 == GBA_REGION_EWRAM) { \
			x_ = *(const uint ## BITS ## _t*) ((const uint8_t*) memory->wram + (a_ & (0x40000 - BITS / 8))); \
			WAIT(2 + (BITS == 32 ? memory->waitstatesNonseq32 : memory->waitstatesNonseq16)[GBA_REGION_EWRAM]); \
		} else { \
			struct Far f_ = FarLoad(cpu, a_, pc, bias, left, BITS); \
			left = f_.left; \
			OUT = f_.value; \
			break; \
		} \
		if (RARE(a_ & (TURN))) { \
			unsigned by_ = (a_ & (TURN)) << 3; \
			x_ = x_ >> by_ | x_ << (32 - by_); \
		} \
		OUT = x_; \
	} while (0)

#define STORE(BITS, A, X) do { \
		uint32_t a_ = (A); \
		if (OFTEN(a_ >> 24 == GBA_REGION_IWRAM)) { \
			*(uint ## BITS ## _t*) (iwram + (a_ & (0x8000 - BITS / 8))) = (X); \
			TRANSLATE_WROTE_INNER(a_); \
			WAIT(1); \
		} else if (a_ >> 24 == GBA_REGION_EWRAM) { \
			*(uint ## BITS ## _t*) ((uint8_t*) memory->wram + (a_ & (0x40000 - BITS / 8))) = (X); \
			TRANSLATE_WROTE_OUTER(a_); \
			WAIT(1 + (BITS == 32 ? memory->waitstatesNonseq32 : memory->waitstatesNonseq16)[GBA_REGION_EWRAM]); \
		} else { \
			left = FarStore(cpu, a_, (X), pc, bias, left, BITS); \
			if (RARE((a_ & 0xFFFFFFFC) == 0x04000204)) {   /* the waits may have changed: this instruction still pays the old one */ \
				Enter(cpu, gba, &b, THUMB); \
				left += b.seq - seq; \
				seq = b.seq; \
			} \
		} \
	} while (0)

/* Has a store of several registers met a program that has been translated? */
#ifdef TRANSLATE
#define WROTE(A, N) do { \
		uint32_t end_ = (A) + 4 * (N) - 4; \
		if ((A) >> 24 == GBA_REGION_IWRAM) { \
			TRANSLATE_WROTE_INNER(A); \
			TRANSLATE_WROTE_INNER(end_); \
		} else { \
			TRANSLATE_WROTE_OUTER(A); \
			TRANSLATE_WROTE_OUTER(end_); \
		} \
	} while (0)
/* Is there, or could there be, a translation of the place a jump leads to? */
#define ELSEWHERE(T) do { \
		if (places) { \
			const uint32_t key_ = (T) | THUMB; \
			const struct TranslatePlace* p_ = &places[TRANSLATE_INDEX(key_)]; \
			if ((p_->key != key_ && (++p_)->key != key_ && (++p_)->key != key_ && (++p_)->key != key_) \
			    || (p_->code ? left > p_->need : p_->heat != TRANSLATE_NEVER)) { \
				goto out; \
			} \
		} \
	} while (0)
#define PLACES struct TranslatePlace* const places = gba->idleOptimization < IDLE_LOOP_DETECT ? translatePlaces : NULL
#else
#define WROTE(A, N)
#define ELSEWHERE(T)
#define PLACES
#endif

/* Several registers from or to work memory. A is the lowest address. */
#define WORK(A) ((A) >> 24 == GBA_REGION_IWRAM ? iwram + ((A) & 0x7FFC) : (uint8_t*) memory->wram + ((A) & 0x3FFFC))
#define IN_WORK(A, N) (((A) >> 24 == GBA_REGION_IWRAM && ((A) & 0x7FFC) + 4 * (N) <= 0x8000) || ((A) >> 24 == GBA_REGION_EWRAM && ((A) & 0x3FFFC) + 4 * (N) <= 0x40000))
#define EACH(A) ((A) >> 24 == GBA_REGION_IWRAM ? 1 : 1 + memory->waitstatesSeq32[GBA_REGION_EWRAM])

/* ---- Thumb ---- */
#define HERE pc
#define AHEAD(N) ((const uint16_t*) (uintptr_t) (pc + bias))[N]
#define THUMB true
#define AGAIN goto *jumps[op >> 6]
#define GO do { \
		if (RARE(left <= 0)) { \
			goto out; \
		} \
		op = *(const uint16_t*) (uintptr_t) (pc + bias); \
		pc += 2; \
		goto *jumps[op >> 6]; \
	} while (0)
#define NEXT do { \
		left -= seq; \
		GO; \
	} while (0)
#define RD (op & 7)
#define RN (op >> 3 & 7)
#define RM (op >> 6 & 7)
#define R8 (op >> 8 & 7)
#define IMM5 (op >> 6 & 31)
#define ADDS(D, M, N) do { \
		uint32_t m_ = (M), n_ = (N), d_ = m_ + n_; \
		D = d_; \
		nz = d_; \
		c = d_ < m_; \
		v = ~(m_ ^ n_) & (m_ ^ d_); \
	} while (0)
#define SUBS(D, M, N) do { \
		uint32_t m_ = (M), n_ = (N), d_ = m_ - n_; \
		D = d_; \
		nz = d_; \
		c = m_ >= n_; \
		v = (m_ ^ n_) & (m_ ^ d_); \
	} while (0)
/* A jump to T. The search for loops that only wait (GBASetActiveRegion) sees the same jumps as before. */
#define JUMP(T) do { \
		uint32_t t_ = (T) & ~1u; \
		if (OFTEN(t_ - b.start < b.size && t_ != gba->idleLoop && !inBios)) { \
			if (t_ != gba->lastJump) { \
				gba->lastJump = t_; \
				gba->idleDetectionStep = 0; \
			} else if (gba->idleOptimization >= IDLE_LOOP_DETECT && gba->idleDetectionStep >= 0) { \
				target = t_; \
				goto far; \
			} \
			memory->lastPrefetchedPc = 0; \
			pc = t_ + 2; \
			left -= b.jump; \
			ELSEWHERE(t_); \
			GO; \
		} \
		target = t_; \
		goto far; \
	} while (0)
#define BRANCH(NAME, IF) NAME: \
	if (IF) { \
		JUMP(HERE + ((int32_t) (int8_t) op << 1)); \
	} \
	NEXT;

static HOT CODE void RunThumb(struct ARMCore* cpu) {
	static const TABLE void* const jumps[1024] = {
		[0x000 ... 0x01F] = &&lsl, [0x020 ... 0x03F] = &&lsr, [0x040 ... 0x05F] = &&asr, [0x060 ... 0x067] = &&add3, [0x068 ... 0x06F] = &&sub3,
		[0x070 ... 0x077] = &&add1, [0x078 ... 0x07F] = &&sub1, [0x080 ... 0x09F] = &&mov1, [0x0A0 ... 0x0BF] = &&cmp1, [0x0C0 ... 0x0DF] = &&add2,
		[0x0E0 ... 0x0FF] = &&sub2, [0x100] = &&and, [0x101] = &&eor, [0x102] = &&lsl2, [0x103] = &&lsr2, [0x104] = &&asr2, [0x105] = &&adc,
		[0x106] = &&sbc, [0x107] = &&ror, [0x108] = &&tst, [0x109] = &&neg, [0x10A] = &&cmp2, [0x10B] = &&cmn, [0x10C] = &&orr, [0x10D] = &&mul,
		[0x10E] = &&bic, [0x10F] = &&mvn, [0x110 ... 0x113] = &&add4, [0x114 ... 0x117] = &&cmp3, [0x118 ... 0x11B] = &&mov3, [0x11C ... 0x11F] = &&bx,
		[0x120 ... 0x13F] = &&ldr3, [0x140 ... 0x147] = &&str2, [0x148 ... 0x14F] = &&strh2, [0x150 ... 0x157] = &&strb2, [0x158 ... 0x15F] = &&ldrsb,
		[0x160 ... 0x167] = &&ldr2, [0x168 ... 0x16F] = &&ldrh2, [0x170 ... 0x177] = &&ldrb2, [0x178 ... 0x17F] = &&ldrsh,
		[0x180 ... 0x19F] = &&str1, [0x1A0 ... 0x1BF] = &&ldr1, [0x1C0 ... 0x1DF] = &&strb1, [0x1E0 ... 0x1FF] = &&ldrb1,
		[0x200 ... 0x21F] = &&strh1, [0x220 ... 0x23F] = &&ldrh1, [0x240 ... 0x25F] = &&str3, [0x260 ... 0x27F] = &&ldr4,
		[0x280 ... 0x29F] = &&add5, [0x2A0 ... 0x2BF] = &&add6, [0x2C0 ... 0x2C1] = &&add7, [0x2C2 ... 0x2C3] = &&sub4, [0x2C4 ... 0x2CF] = &&rare,
		[0x2D0 ... 0x2D7] = &&push, [0x2D8 ... 0x2EF] = &&rare, [0x2F0 ... 0x2F7] = &&pop, [0x2F8 ... 0x2FF] = &&rare,
		[0x300 ... 0x31F] = &&stmia, [0x320 ... 0x33F] = &&ldmia,
		[0x340 ... 0x343] = &&beq, [0x344 ... 0x347] = &&bne, [0x348 ... 0x34B] = &&bcs, [0x34C ... 0x34F] = &&bcc, [0x350 ... 0x353] = &&bmi,
		[0x354 ... 0x357] = &&bpl, [0x358 ... 0x35B] = &&bvs, [0x35C ... 0x35F] = &&bvc, [0x360 ... 0x363] = &&bhi, [0x364 ... 0x367] = &&bls,
		[0x368 ... 0x36B] = &&bge, [0x36C ... 0x36F] = &&blt, [0x370 ... 0x373] = &&bgt, [0x374 ... 0x377] = &&ble, [0x378 ... 0x37F] = &&rare,
		[0x380 ... 0x39F] = &&bal, [0x3A0 ... 0x3BF] = &&rare, [0x3C0 ... 0x3DF] = &&bl1, [0x3E0 ... 0x3FF] = &&bl2,
	};
	struct GBA* gba = (struct GBA*) cpu->master;
	struct GBAMemory* memory = &gba->memory;
	PLACES;
	struct Block b;
	int32_t* const r = cpu->gprs;
	if (RARE(!Enter(cpu, gba, &b, true) || cpu->cpsr.packed >> 30 == 3)) {      /* N and Z at once: only a program that writes the flags by hand */
		ARMStepSlowly(cpu);
		return;
	}
	uint8_t* const iwram = (uint8_t*) memory->iwram;
	bool inBios = memory->activeRegion == GBA_REGION_BIOS;
	uint32_t pc = r[ARM_PC];
	uintptr_t bias = b.bias;
	int32_t left = cpu->nextEvent - cpu->cycles;
	int seq = b.seq;
	uint32_t op, target;
	FLAGS_IN;
	GO;

lsl:
	{
		uint32_t x = U(RN), n = IMM5;
		if (n) {
			c = x >> (32 - n) & 1;
			x <<= n;
		}
		R(RD) = nz = x;
	}
	NEXT;
lsr:
	{
		uint32_t x = U(RN), n = IMM5;
		if (n) {
			c = x >> (n - 1) & 1;
			x >>= n;
		} else {
			c = x >> 31;
			x = 0;
		}
		R(RD) = nz = x;
	}
	NEXT;
asr:
	{
		int32_t x = R(RN);
		uint32_t n = IMM5;
		if (n) {
			c = x >> (n - 1) & 1;
			x >>= n;
		} else {
			x >>= 31;
			c = x & 1;
		}
		R(RD) = nz = x;
	}
	NEXT;
add3: ADDS(R(RD), R(RN), R(RM)); NEXT;
sub3: SUBS(R(RD), R(RN), R(RM)); NEXT;
add1: ADDS(R(RD), R(RN), RM); NEXT;
sub1: SUBS(R(RD), R(RN), RM); NEXT;
mov1: R(R8) = nz = op & 0xFF; NEXT;
cmp1: { uint32_t none; SUBS(none, R(R8), op & 0xFF); (void) none; } NEXT;
add2: ADDS(R(R8), R(R8), op & 0xFF); NEXT;
sub2: SUBS(R(R8), R(R8), op & 0xFF); NEXT;
and: R(RD) = nz = R(RD) & R(RN); NEXT;
eor: R(RD) = nz = R(RD) ^ R(RN); NEXT;
orr: R(RD) = nz = R(RD) | R(RN); NEXT;
bic: R(RD) = nz = R(RD) & ~R(RN); NEXT;
mvn: R(RD) = nz = ~R(RN); NEXT;
tst: nz = R(RD) & R(RN); NEXT;
neg: SUBS(R(RD), 0, R(RN)); NEXT;
cmp2: { uint32_t none; SUBS(none, R(RD), R(RN)); (void) none; } NEXT;
cmn: { uint32_t none; ADDS(none, R(RD), R(RN)); (void) none; } NEXT;
lsl2:
	{
		uint32_t x = U(RD), n = R(RN) & 0xFF;
		if (n) {
			if (n < 32) {
				c = x >> (32 - n) & 1;
				x <<= n;
			} else {
				c = n == 32 ? x & 1 : 0;
				x = 0;
			}
		}
		R(RD) = nz = x;
	}
	--left;
	NEXT;
lsr2:
	{
		uint32_t x = U(RD), n = R(RN) & 0xFF;
		if (n) {
			if (n < 32) {
				c = x >> (n - 1) & 1;
				x >>= n;
			} else {
				c = n == 32 ? x >> 31 : 0;
				x = 0;
			}
		}
		R(RD) = nz = x;
	}
	--left;
	NEXT;
asr2:
	{
		int32_t x = R(RD);
		uint32_t n = R(RN) & 0xFF;
		if (n) {
			if (n < 32) {
				c = x >> (n - 1) & 1;
				x >>= n;
			} else {
				x >>= 31;
				c = x & 1;
			}
		}
		R(RD) = nz = x;
	}
	--left;
	NEXT;
ror:
	{
		uint32_t x = U(RD), n = R(RN) & 0xFF;
		if (n) {
			n &= 31;
			if (n) {
				c = x >> (n - 1) & 1;
				x = x >> n | x << (32 - n);
			} else {
				c = x >> 31;
			}
		}
		R(RD) = nz = x;
	}
	--left;
	NEXT;
adc:
	{
		uint32_t m = U(RD), n = U(RN), d = m + n + c;
		R(RD) = nz = d;
		c = ((m & n) | ((m | n) & ~d)) >> 31;
		v = ~(m ^ n) & (m ^ d);
	}
	NEXT;
sbc:
	{
		uint32_t m = U(RD), n = U(RN), d = m - n - !c;
		R(RD) = nz = d;
		c = c ? m >= n : m > n;
		v = (m ^ n) & (m ^ d);
	}
	NEXT;
mul:
	{
		int32_t x = R(RD), top = x ^ x >> 31;
		WAIT(1 + (top >> 8 != 0) + (top >> 16 != 0) + (top >> 24 != 0));
		R(RD) = nz = x * R(RN);
		left -= b.apart;
	}
	NEXT;
add4:
	{
		int d = RD | (op >> 4 & 8), s = op >> 3 & 15;
		r[ARM_PC] = HERE;
		R(d) += R(s);
		if (RARE(d == ARM_PC)) {
			goto wrote;
		}
	}
	NEXT;
mov3:
	{
		int d = RD | (op >> 4 & 8), s = op >> 3 & 15;
		r[ARM_PC] = HERE;
		R(d) = R(s);
		if (RARE(d == ARM_PC)) {
			goto wrote;
		}
	}
	NEXT;
cmp3:
	{
		uint32_t none;
		r[ARM_PC] = HERE;
		SUBS(none, R(RD | (op >> 4 & 8)), R(op >> 3 & 15));
		(void) none;
	}
	NEXT;
bx:
	r[ARM_PC] = HERE;
	target = U(op >> 3 & 15);
	if (OFTEN(target & 1)) {
		JUMP(target);
	}
	/* into the other state: the caller goes on there */
	{
		int32_t next = cpu->nextEvent;
		FLAGS_OUT;
		TELL;
		_ARMSetMode(cpu, MODE_ARM);
		cpu->nextEvent = next;
		r[ARM_PC] = target & ~1u;
		int cost = seq;
		cost += ARMWritePC(cpu);
		cpu->cycles += cost;
	}
	return;

ldr3: LOAD(32, R(R8), (HERE & ~3u) + ((op & 0xFF) << 2), 3); left -= b.apart; NEXT;
ldr4: LOAD(32, R(R8), U(ARM_SP) + ((op & 0xFF) << 2), 3); left -= b.apart; NEXT;
str3: STORE(32, U(ARM_SP) + ((op & 0xFF) << 2), R(R8)); left -= b.apart; NEXT;
ldr1: LOAD(32, R(RD), U(RN) + IMM5 * 4, 3); left -= b.apart; NEXT;
ldrb1: LOAD(8, R(RD), U(RN) + IMM5, 0); left -= b.apart; NEXT;
ldrh1: LOAD(16, R(RD), U(RN) + IMM5 * 2, 1); left -= b.apart; NEXT;
str1: STORE(32, U(RN) + IMM5 * 4, R(RD)); left -= b.apart; NEXT;
strb1: STORE(8, U(RN) + IMM5, R(RD)); left -= b.apart; NEXT;
strh1: STORE(16, U(RN) + IMM5 * 2, R(RD)); left -= b.apart; NEXT;
ldr2: LOAD(32, R(RD), U(RN) + U(RM), 3); left -= b.apart; NEXT;
ldrb2: LOAD(8, R(RD), U(RN) + U(RM), 0); left -= b.apart; NEXT;
ldrh2: LOAD(16, R(RD), U(RN) + U(RM), 1); left -= b.apart; NEXT;
ldrsb: { uint32_t x; LOAD(8, x, U(RN) + U(RM), 0); R(RD) = (int8_t) x; } left -= b.apart; NEXT;
ldrsh:
	{
		uint32_t at = U(RN) + U(RM), x;
		LOAD(16, x, at, 1);
		R(RD) = at & 1 ? (int8_t) x : (int16_t) x;
	}
	left -= b.apart;
	NEXT;
str2: STORE(32, U(RN) + U(RM), R(RD)); left -= b.apart; NEXT;
strb2: STORE(8, U(RN) + U(RM), R(RD)); left -= b.apart; NEXT;
strh2: STORE(16, U(RN) + U(RM), R(RD)); left -= b.apart; NEXT;
add5: R(R8) = (HERE & ~3u) + ((op & 0xFF) << 2); NEXT;
add6: R(R8) = U(ARM_SP) + ((op & 0xFF) << 2); NEXT;
add7: R(ARM_SP) += (op & 0x7F) << 2; NEXT;
sub4: R(ARM_SP) -= (op & 0x7F) << 2; NEXT;

push:
	{
		uint32_t list = (op & 0xFF) | (op & 0x100) << 6, n = __builtin_popcount(list), a = U(ARM_SP) - 4 * n;
		if (RARE(!IN_WORK(a, n) || !n || (a & 3))) {
			goto rare;
		}
		int32_t* p = (int32_t*) WORK(a);
		for (uint32_t l = list; l; l &= l - 1) {
			*p++ = R(__builtin_ctz(l));
		}
		WROTE(a, n);
		WAIT(n * EACH(a));
		R(ARM_SP) = a;
		left -= b.apart;
	}
	NEXT;
pop:
	{
		uint32_t list = op & 0xFF, all = __builtin_popcount(list) + (op >> 8 & 1), a = U(ARM_SP);
		if (RARE(!IN_WORK(a, all) || !all || (a & 3))) {
			goto rare;
		}
		const int32_t* p = (const int32_t*) WORK(a);
		for (; list; list &= list - 1) {
			R(__builtin_ctz(list)) = *p++;
		}
		WAIT_AT(1 + all * EACH(a), op & 0x100 ? (uint32_t) *p : HERE);      /* mGBA reckons from where it leads */
		R(ARM_SP) = a + 4 * all;
		left -= b.apart;
		if (op & 0x100) {
			JUMP((uint32_t) *p);
		}
	}
	NEXT;
stmia:
	{
		uint32_t list = op & 0xFF, n = __builtin_popcount(list), a = U(R8);
		if (RARE(!IN_WORK(a, n) || !n || (a & 3))) {
			goto rare;
		}
		int32_t* p = (int32_t*) WORK(a);
		for (; list; list &= list - 1) {
			*p++ = R(__builtin_ctz(list));
		}
		WROTE(a, n);
		WAIT(n * EACH(a));
		R(R8) = a + 4 * n;
		left -= b.apart;
	}
	NEXT;
ldmia:
	{
		uint32_t list = op & 0xFF, n = __builtin_popcount(list), a = U(R8);
		if (RARE(!IN_WORK(a, n) || !n || (a & 3))) {
			goto rare;
		}
		const int32_t* p = (const int32_t*) WORK(a);
		R(R8) = a + 4 * n;       /* a register of the list wins over it */
		for (; list; list &= list - 1) {
			R(__builtin_ctz(list)) = *p++;
		}
		WAIT(1 + n * EACH(a));
		left -= b.apart;
	}
	NEXT;

BRANCH(beq, !nz)
BRANCH(bne, nz)
BRANCH(bcs, c)
BRANCH(bcc, !c)
BRANCH(bmi, nz < 0)
BRANCH(bpl, nz >= 0)
BRANCH(bvs, v < 0)
BRANCH(bvc, v >= 0)
BRANCH(bhi, c && nz)
BRANCH(bls, !c || !nz)
BRANCH(bge, (nz ^ v) >= 0)
BRANCH(blt, (nz ^ v) < 0)
BRANCH(bgt, nz && (nz ^ v) >= 0)
BRANCH(ble, !nz || (nz ^ v) < 0)
wrote: JUMP(U(ARM_PC));
bal: JUMP(HERE + ((int32_t) (op << 21) >> 20));
bl1: R(ARM_LR) = HERE + ((int32_t) (op << 21) >> 9); NEXT;
bl2:
	{
		uint32_t to = U(ARM_LR) + ((op & 0x7FF) << 1);
		R(ARM_LR) = HERE - 1;
		JUMP(to);
	}

far:                       /* a jump that leaves the block, or one the search for waiting loops wants to see */
	TURN(2)
	{
		int cost = seq;
		TELL;
		FLAGS_OUT;
		r[ARM_PC] = target;
		cost += ThumbWritePC(cpu);
		HEAR;
		left -= cost;
		if (RARE(!Enter(cpu, gba, &b, true))) {
			cpu->cycles = cpu->nextEvent - left;
			return;
		}
		seq = b.seq;
		inBios = memory->activeRegion == GBA_REGION_BIOS;
		pc = r[ARM_PC];
		bias = b.bias;
	}
	if (!inBios) {
		ELSEWHERE(pc - 2);
	}
	GO;

rare:
	EDGE(2)
	FLAGS_OUT;
	TELL;
	_thumbTable[op >> 6](cpu, op);
	return;

out:
	FLAGS_OUT;
	r[ARM_PC] = HERE;
	cpu->prefetch[0] = AHEAD(0);
	cpu->prefetch[1] = AHEAD(1);
	cpu->cycles = cpu->nextEvent - left;
}
#undef HERE
#undef AHEAD
#undef THUMB
#undef AGAIN
#undef GO
#undef JUMP
#undef RD
#undef RN

/* ---- ARM ---- */
#define HERE pc
#define AHEAD(N) ((const uint32_t*) (uintptr_t) (pc + bias))[N]
#define THUMB false
#define AGAIN do { if (op >> 29 != 7) { goto *conditions[op >> 28]; } DISPATCH; } while (0)
#define DISPATCH goto *jumps[op >> 20 & 0xFF]
#define GO do { \
		if (RARE(left <= 0)) { \
			goto out; \
		} \
		op = *(const uint32_t*) (uintptr_t) (pc + bias); \
		pc += 4; \
		r[ARM_PC] = pc; \
		if (RARE(op >> 29 != 7)) { \
			goto *conditions[op >> 28]; \
		} \
		DISPATCH; \
	} while (0)
#define SOON goto paid                 /* like NEXT, for what is not so frequent: smaller */
#define RD (op >> 12 & 15)
#define RN (op >> 16 & 15)
#define JUMP(T) do { \
		uint32_t t_ = (T) & ~1u; \
		if (OFTEN(t_ - b.start < b.size && !(t_ & 2) && t_ != gba->idleLoop && !inBios)) { \
			if (t_ != gba->lastJump) { \
				gba->lastJump = t_; \
				gba->idleDetectionStep = 0; \
			} else if (gba->idleOptimization >= IDLE_LOOP_DETECT && gba->idleDetectionStep >= 0) { \
				target = t_; \
				goto far; \
			} \
			memory->lastPrefetchedPc = 0; \
			pc = t_ + 4; \
			left -= b.jump; \
			ELSEWHERE(t_); \
			GO; \
		} \
		target = t_; \
		goto far; \
	} while (0)

/* The second operand x and the bit k that falls out of the shift. Most registers are not shifted at all. */
#define BY (op >> 7 & 31)
#define FORM_reg uint32_t x = U(op & 15), k = c, n = U(RN)
#define FORM_imm uint32_t by = op >> 7 & 30, x = op & 0xFF, k = c, n = U(RN); if (by) { x = x >> by | x << (32 - by); k = x >> 31; }
#define FORM_moved \
	uint32_t x, k = c, n = U(RN); \
	if (OFTEN(!(op & 0x10))) { \
		uint32_t by = BY; \
		x = U(op & 15); \
		if (!(op & 0x60)) { \
			k = x >> (32 - by) & 1;           /* by is not 0: that is the plain register */ \
			x <<= by; \
		} else if (OFTEN(by)) { \
			k = x >> (by - 1) & 1; \
			x = op & 0x40 ? op & 0x20 ? x >> by | x << (32 - by) : (uint32_t) ((int32_t) x >> by) : x >> by; \
		} else { \
			k = op & 0x60 ^ 0x60 ? x >> 31 : x & 1; \
			x = op & 0x40 ? op & 0x20 ? c << 31 | x >> 1 : (uint32_t) ((int32_t) x >> 31) : 0; \
		} \
	} else { \
		if (op & 0x80) { \
			goto special; \
		} \
		x = ByRegister(r, op, c, &k); \
		n += (op >> 16 & 15) == ARM_PC ? 4 : 0; \
		--left; \
	}

static uint32_t ByRegister(const int32_t* r, uint32_t op, uint32_t c, uint32_t* out) {
	uint32_t x = U(op & 15) + ((op & 15) == ARM_PC ? 4 : 0), by = U(op >> 8 & 15) & 0xFF, kind = op >> 5 & 3;
	if (!by) {
		*out = c;
		return x;
	}
	if (kind == 3) {
		by &= 31;
		if (!by) {
			*out = x >> 31;
			return x;
		}
	}
	if (by < 32) {
		*out = (kind ? x >> (by - 1) : x >> (32 - by)) & 1;
		return kind == 0 ? x << by : kind == 1 ? x >> by : kind == 2 ? (uint32_t) ((int32_t) x >> by) : x >> by | x << (32 - by);
	}
	if (kind == 2) {
		*out = x >> 31;
		return -(x >> 31);
	}
	*out = by == 32 ? (kind ? x >> 31 : x & 1) : 0;
	return 0;
}

#define PUT(D, TAIL) do { \
		int d_ = RD; \
		r[d_] = (D); \
		if (RARE(d_ == ARM_PC)) { \
			goto wrote; \
		} \
		TAIL; \
	} while (0)
#define ONE(NAME, FORM, TAIL, EXPR, FLAGS) \
	{ \
		FORM_ ## FORM; \
		(void) n; (void) k; \
		PUT(EXPR, TAIL); \
	}
#define ONE_S(NAME, FORM, TAIL, EXPR, FLAGS) \
	{ \
		if (RARE((op & 0xF000) == 0xF000)) { \
			goto rare; \
		} \
		FORM_ ## FORM; \
		uint32_t d = EXPR; \
		(void) n; (void) k; \
		FLAGS; \
		nz = d; \
		r[RD] = d; \
	} \
	TAIL;
#define ONE_TEST(NAME, FORM, TAIL, EXPR, FLAGS) \
	{ \
		FORM_ ## FORM; \
		uint32_t d = EXPR; \
		(void) n; (void) k; \
		FLAGS; \
		nz = d; \
	} \
	TAIL;
#define THREE(ONE, NAME, EXPR, FLAGS) \
NAME ## _reg: \
	if (OFTEN(!(op & 0xFF0))) { \
		ONE(NAME, reg, NEXT, EXPR, FLAGS) \
	} \
	ONE(NAME, moved, SOON, EXPR, FLAGS) \
NAME ## _imm: \
	ONE(NAME, imm, NEXT, EXPR, FLAGS)
#define ALU(NAME, EXPR, FLAGS) THREE(ONE, NAME, EXPR, FLAGS) THREE(ONE_S, NAME ## s, EXPR, FLAGS)
#define TEST(NAME, EXPR, FLAGS) THREE(ONE_TEST, NAME, EXPR, FLAGS)
#define F_LOGIC c = k
#define F_ADD c = ((n & x) | ((n | x) & ~d)) >> 31; v = ~(n ^ x) & (n ^ d)
#define F_ADDS c = d < n; v = ~(n ^ x) & (n ^ d)
#define F_SUB c = n >= x; v = (n ^ x) & (n ^ d)
#define F_RSB c = x >= n; v = (x ^ n) & (x ^ d)
#define F_SBC c = c ? n >= x : n > x; v = (n ^ x) & (n ^ d)
#define F_RSC c = c ? x >= n : x > n; v = (x ^ n) & (x ^ d)

/* A single load or store: up or down from the base, or (any) with a new base */
#define OFFSET_i (op & 0xFFF)
#define OFFSET_r (OFTEN(!(op & 0xFE0)) ? U(op & 15) : Shift2(op, U(op & 15), c))
#define REACH_up(OFFSET) uint32_t a = U(RN) + (OFFSET)
#define REACH_down(OFFSET) uint32_t a = U(RN) - (OFFSET)
#define REACH_any(OFFSET) \
	uint32_t off = OFFSET, a = U(RN), base_ = op & 1u << 23 ? a + off : a - off; \
	if (op & 1u << 24) { \
		a = base_; \
	} else if (RARE(op & 1u << 21)) { \
		goto rare; \
	} \
	if (RARE(RN == ARM_PC)) { \
		goto rare; \
	}
#define KEEP_up
#define KEEP_down
#define KEEP_any if (!(op & 1u << 24) || op & 1u << 21) r[RN] = base_
#define SINGLE(OFF, WAY, TAIL) \
ldr_ ## OFF ## _ ## WAY: \
	{ \
		uint32_t x; \
		REACH_ ## WAY(OFFSET_ ## OFF); \
		KEEP_ ## WAY; \
		LOAD(32, x, a, 3); \
		left -= b.apart; \
		PUT(x, TAIL); \
	} \
ldrb_ ## OFF ## _ ## WAY: \
	{ \
		uint32_t x; \
		REACH_ ## WAY(OFFSET_ ## OFF); \
		KEEP_ ## WAY; \
		LOAD(8, x, a, 0); \
		left -= b.apart; \
		PUT(x, TAIL); \
	} \
str_ ## OFF ## _ ## WAY: \
	{ \
		REACH_ ## WAY(OFFSET_ ## OFF); \
		uint32_t x = U(RD) + (RD == ARM_PC ? 4 : 0); \
		STORE(32, a, x); \
		KEEP_ ## WAY; \
		left -= b.apart; \
	} \
	TAIL; \
strb_ ## OFF ## _ ## WAY: \
	{ \
		REACH_ ## WAY(OFFSET_ ## OFF); \
		uint32_t x = U(RD) + (RD == ARM_PC ? 4 : 0); \
		STORE(8, a, x); \
		KEEP_ ## WAY; \
		left -= b.apart; \
	} \
	TAIL;
#define HALF (op & 1u << 22 ? (op >> 4 & 0xF0) | (op & 15) : U(op & 15))

static inline __attribute__((always_inline)) uint32_t Shift2(uint32_t op, uint32_t x, uint32_t c) {
	uint32_t by = op >> 7 & 31, kind = op >> 5 & 3;
	if (kind == 0) {
		return x << by;
	}
	if (kind == 1) {
		return by ? x >> by : 0;
	}
	if (kind == 2) {
		return (int32_t) x >> (by ? by : 31);
	}
	return by ? x >> by | x << (32 - by) : c << 31 | x >> 1;
}

static HOT CODE void RunArm(struct ARMCore* cpu) {
	static const TABLE void* const conditions[16] = {&&eq, &&ne, &&cs, &&cc, &&mi, &&pl, &&vs, &&vc, &&hi, &&ls, &&ge, &&lt, &&gt, &&le, &&yes, &&paid};
#define BOTH(NAME, FORM) &&NAME ## _ ## FORM, &&NAME ## s_ ## FORM
#define ROW(FORM) \
		BOTH(and, FORM), BOTH(eor, FORM), BOTH(sub, FORM), BOTH(rsb, FORM), BOTH(add, FORM), BOTH(adc, FORM), BOTH(sbc, FORM), BOTH(rsc, FORM), \
		&&misc, &&tst_ ## FORM, &&misc, &&teq_ ## FORM, &&misc, &&cmp_ ## FORM, &&misc, &&cmn_ ## FORM, \
		BOTH(orr, FORM), BOTH(mov, FORM), BOTH(bic, FORM), BOTH(mvn, FORM)
	/* rows of 8: down, down with a new base …, up …; before (P) or after the access */
#define AFTER(O) &&str_ ## O ## _any, &&ldr_ ## O ## _any, &&str_ ## O ## _any, &&ldr_ ## O ## _any, &&strb_ ## O ## _any, &&ldrb_ ## O ## _any, &&strb_ ## O ## _any, &&ldrb_ ## O ## _any
#define BEFORE(O, W) &&str_ ## O ## _ ## W, &&ldr_ ## O ## _ ## W, &&str_ ## O ## _any, &&ldr_ ## O ## _any, &&strb_ ## O ## _ ## W, &&ldrb_ ## O ## _ ## W, &&strb_ ## O ## _any, &&ldrb_ ## O ## _any
#define MANY &&stm, &&ldm, &&stm, &&ldm, &&rare, &&rare, &&rare, &&rare
	static const TABLE void* const jumps[256] = {
		ROW(reg), ROW(imm),
		AFTER(i), AFTER(i), BEFORE(i, down), BEFORE(i, up), AFTER(r), AFTER(r), BEFORE(r, down), BEFORE(r, up),
		MANY, MANY, MANY, MANY,
		[0xA0 ... 0xAF] = &&branch, [0xB0 ... 0xBF] = &&link, [0xC0 ... 0xFF] = &&rare
	};
	struct GBA* gba = (struct GBA*) cpu->master;
	struct GBAMemory* memory = &gba->memory;
	PLACES;
	struct Block b;
	int32_t* const r = cpu->gprs;
	if (RARE(!Enter(cpu, gba, &b, false) || cpu->cpsr.packed >> 30 == 3 || (r[ARM_PC] & 3))) {
		ARMStepSlowly(cpu);
		return;
	}
	uint8_t* const iwram = (uint8_t*) memory->iwram;
	bool inBios = memory->activeRegion == GBA_REGION_BIOS;
	uint32_t pc = r[ARM_PC];
	uintptr_t bias = b.bias;
	int32_t left = cpu->nextEvent - cpu->cycles;
	int seq = b.seq;
	uint32_t op, target;
	FLAGS_IN;
	GO;

#define IF(NAME, WHAT) NAME: if (WHAT) DISPATCH; NEXT;
IF(eq, !nz)
IF(ne, nz)
IF(cs, c)
IF(cc, !c)
IF(mi, nz < 0)
IF(pl, nz >= 0)
IF(vs, v < 0)
IF(vc, v >= 0)
IF(hi, c && nz)
IF(ls, !c || !nz)
IF(ge, (nz ^ v) >= 0)
IF(lt, (nz ^ v) < 0)
IF(gt, nz && (nz ^ v) >= 0)
IF(le, !nz || (nz ^ v) < 0)
yes: DISPATCH;
paid: NEXT;
wrote: JUMP(U(ARM_PC));

ALU(and, n & x, F_LOGIC)
ALU(eor, n ^ x, F_LOGIC)
ALU(sub, n - x, F_SUB)
ALU(rsb, x - n, F_RSB)
ALU(add, n + x, F_ADDS)
ALU(adc, n + x + c, F_ADD)
ALU(sbc, n - x - !c, F_SBC)
ALU(rsc, x - n - !c, F_RSC)
ALU(orr, n | x, F_LOGIC)
ALU(mov, x, F_LOGIC)
ALU(bic, n & ~x, F_LOGIC)
ALU(mvn, ~x, F_LOGIC)
TEST(tst, n & x, F_LOGIC)
TEST(teq, n ^ x, F_LOGIC)
TEST(cmp, n - x, F_SUB)
TEST(cmn, n + x, F_ADDS)

SINGLE(i, up, NEXT)
SINGLE(i, down, SOON)
SINGLE(i, any, NEXT)
SINGLE(r, up, NEXT)
SINGLE(r, down, SOON)
SINGLE(r, any, SOON)

ldrh:
	{
		uint32_t x;
		REACH_any(HALF);
		KEEP_any;
		LOAD(16, x, a, 1);
		left -= b.apart;
		PUT(x, SOON);
	}
ldrsb:
	{
		uint32_t x;
		REACH_any(HALF);
		KEEP_any;
		LOAD(8, x, a, 0);
		left -= b.apart;
		PUT((int8_t) x, NEXT);
	}
ldrsh:
	{
		uint32_t x;
		REACH_any(HALF);
		KEEP_any;
		LOAD(16, x, a, 1);
		left -= b.apart;
		PUT(a & 1 ? (int8_t) x : (int16_t) x, SOON);
	}
strh:
	{
		REACH_any(HALF);
		uint32_t x = U(RD) + (RD == ARM_PC ? 4 : 0);
		STORE(16, a, x);
		KEEP_any;
		left -= b.apart;
	}
	SOON;

misc:
	if ((op & 0x02000090) != 0x90) {
		if ((op & 0x0FFFFFF0) == 0x012FFF10) {
			goto bx;
		}
		goto rare;
	}
special:
	if (op & 0x60) {
		if (op & 1u << 20) {
			if (!(op & 0x40)) {
				goto ldrh;
			}
			if (op & 0x20) {
				goto ldrsh;
			}
			goto ldrsb;
		}
		if (op & 0x40) {
			goto rare;
		}
		goto strh;
	}
	if (op & 1u << 24) {
		goto rare;
	}
	if (op & 1u << 23) {
		goto mull;
	}
	if (op & 1u << 22) {
		goto rare;
	}
	{
		int32_t s = R(op >> 8 & 15), t = s ^ s >> 31;
		uint32_t d = U(op & 15) * (uint32_t) s;
		int wait = 1 + (t >> 8 != 0) + (t >> 16 != 0) + (t >> 24 != 0);
		if (RARE(RN == ARM_PC || (RD == ARM_PC && op & 1u << 21))) {
			goto rare;
		}
		if (op & 1u << 21) {
			++wait;
			d += U(RD);
		}
		WAIT(wait);
		r[RN] = d;
		if (op & 1u << 20) {
			nz = d;                  /* C has no meaning after it */
		}
		left -= b.apart;
	}
	NEXT;
mull:
	{
		int32_t s = R(op >> 8 & 15);
		uint32_t t = op & 1u << 22 ? s ^ s >> 31 : s, m = U(op & 15), hi = RN, lo = RD;
		if (RARE(hi == ARM_PC || lo == ARM_PC)) {
			goto rare;
		}
		WAIT(1 + (t >> 8 != 0) + (t >> 16 != 0) + (t >> 24 != 0) + (op & 1u << 21 ? 2 : 1));
		uint64_t d = op & 1u << 22 ? (uint64_t) ((int64_t) (int32_t) m * s) : (uint64_t) m * (uint32_t) s;
		if (op & 1u << 21) {
			d += (uint64_t) U(hi) << 32 | U(lo);
		}
		r[lo] = d;
		r[hi] = d >> 32;
		if (op & 1u << 20) {
			nz = (d >> 32) | !!(uint32_t) d;
		}
		left -= b.apart;
	}
	SOON;
bx:
	target = U(op & 15);
	if (!(target & 1)) {
		r[ARM_PC] = target;
		goto wrote;
	}
	{
		int32_t next = cpu->nextEvent;
		FLAGS_OUT;
		TELL;
		_ARMSetMode(cpu, MODE_THUMB);
		cpu->nextEvent = next;
		r[ARM_PC] = target & ~1u;
		int cost = seq;
		cost += ThumbWritePC(cpu);
		cpu->cycles += cost;
	}
	return;

ldm:
	{
		uint32_t list = op & 0xFFFF, n = __builtin_popcount(list), start = U(RN), a = start, end = start + 4 * n;
		if (!(op & 1u << 23)) {
			end = start - 4 * n;
			a = end;
		}
		if (!!(op & 1u << 24) == !!(op & 1u << 23)) {
			a += 4;
		}
		if (RARE(!IN_WORK(a, n) || !n || (a & 3) || RN == ARM_PC)) {
			goto rare;
		}
		const int32_t* p = (const int32_t*) WORK(a);
		if (op & 1u << 21) {
			r[RN] = end;           /* a register of the list wins over it */
		}
		for (uint32_t l = list; l; l &= l - 1) {
			R(__builtin_ctz(l)) = *p++;
		}
		target = U(ARM_PC);
		WAIT_AT(1 + n * EACH(a), list & 0x8000 ? target : HERE);
		left -= b.apart;
		if (list & 0x8000) {
			JUMP(target);
		}
	}
	NEXT;
stm:
	{
		uint32_t list = op & 0xFFFF, n = __builtin_popcount(list), start = U(RN), a = start, end = start + 4 * n;
		if (!(op & 1u << 23)) {
			end = start - 4 * n;
			a = end;
		}
		if (!!(op & 1u << 24) == !!(op & 1u << 23)) {
			a += 4;
		}
		if (RARE(!IN_WORK(a, n) || !n || (a & 3) || RN == ARM_PC || (list & 0x8000))) {
			goto rare;
		}
		int32_t* p = (int32_t*) WORK(a);
		for (uint32_t l = list; l; l &= l - 1) {
			*p++ = R(__builtin_ctz(l));
		}
		WROTE(a, n);
		WAIT(n * EACH(a));
		if (op & 1u << 21) {
			r[RN] = end;
		}
		left -= b.apart;
	}
	NEXT;

link: r[ARM_LR] = pc - 4;
branch: JUMP(HERE + ((int32_t) (op << 8) >> 6));

far:
	TURN(4)
	{
		int cost = seq;
		TELL;
		FLAGS_OUT;
		r[ARM_PC] = target;
		cost += ARMWritePC(cpu);
		HEAR;
		left -= cost;
		if (RARE(!Enter(cpu, gba, &b, false) || (r[ARM_PC] & 3))) {
			cpu->cycles = cpu->nextEvent - left;
			return;
		}
		seq = b.seq;
		inBios = memory->activeRegion == GBA_REGION_BIOS;
		pc = r[ARM_PC];
		bias = b.bias;
	}
	if (!inBios) {
		ELSEWHERE(pc - 4);
	}
	GO;

rare:
	EDGE(4)
	FLAGS_OUT;
	TELL;
	_armTable[(op >> 16 & 0xFF0) | (op >> 4 & 0x00F)](cpu, op);
	return;

out:
	FLAGS_OUT;
	r[ARM_PC] = HERE;
	cpu->prefetch[0] = AHEAD(0);
	cpu->prefetch[1] = AHEAD(1);
	cpu->cycles = cpu->nextEvent - left;
}

#ifdef MEASURE
#include <xtensa_perfmon_access.h>
unsigned long long measured[6];
#endif
#ifdef TRANSLATE_DEBUG
extern uint64_t translateSpent[8];
#endif
#ifdef TRANSLATE_STAYS
struct Stay { uint32_t pc, n; uint64_t spent, guest; } stays[4096];
#endif
CODE void ARMRunLoop(struct ARMCore* cpu) {
	while (cpu->cycles < cpu->nextEvent) {
#ifdef MEASURE
		uint32_t i0, c0, i1, c1, k = cpu->executionMode == MODE_THUMB;
		i0 = xtensa_perfmon_value(1); __asm__ volatile("rsr.ccount %0" : "=a"(c0));
		if (k) RunThumb(cpu); else RunArm(cpu);
		__asm__ volatile("rsr.ccount %0" : "=a"(c1)); i1 = xtensa_perfmon_value(1);
		measured[k * 3] += c1 - c0; measured[k * 3 + 1] += i1 - i0; ++measured[k * 3 + 2];
#else
#ifdef TRANSLATE_DEBUG
#define TIMED(N, WHAT) do { uint32_t t0_, t1_; __asm__ volatile("rsr.ccount %0" : "=a"(t0_)); WHAT; __asm__ volatile("rsr.ccount %0" : "=a"(t1_)); translateSpent[N] += t1_ - t0_; ++translateSpent[N + 4]; } while (0)
#else
#define TIMED(N, WHAT) WHAT
#endif
#ifdef TRANSLATE
		if (translatePlaces) {
			bool on;
			TIMED(1, on = TranslateRun(cpu));
			if (on) {
				continue;
			}
		}
#endif
#ifdef TRANSLATE_STAYS
		const uint32_t pc0_ = cpu->gprs[ARM_PC]; const int32_t cy0_ = cpu->cycles; const uint64_t sp0_ = translateSpent[2] + translateSpent[3];
#endif
		if (cpu->executionMode == MODE_THUMB) {
			TIMED(2, RunThumb(cpu));
		} else {
			TIMED(3, RunArm(cpu));
		}
#ifdef TRANSLATE_STAYS
		{ int h_ = (pc0_ >> 1 ^ pc0_ >> 12) & 4095, i_ = 0; while (stays[h_].pc && stays[h_].pc != pc0_ && ++i_ < 4096) h_ = (h_ + 1) & 4095; stays[h_].pc = pc0_; ++stays[h_].n; stays[h_].spent += translateSpent[2] + translateSpent[3] - sp0_; stays[h_].guest += cpu->cycles - cy0_; }
#endif
#endif
	}
	cpu->irqh.processEvents(cpu);
}
