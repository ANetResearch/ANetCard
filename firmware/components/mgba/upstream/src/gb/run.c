/* The processor of the Game Boy, a whole instruction at a time (an addition of ANet Card to mGBA).
 *
 * This Source Code Form is subject to the terms of the Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * SM83Run moves in quarters of a machine cycle: every access of the bus is a step of its own, so that an event falls between the right two.
 * That is needed only where something can happen in between. Here an instruction runs in one piece when no event is due before its end and all it
 * touches is plain memory. Anything else (registers, the mapper, locked memory, the tail before an event, interrupts, HALT) is left, untouched,
 * to the steps of SM83Tick. State, time and the point at which GBRun returns are those of SM83Run; only cartBus may be behind
 * between two instructions, and the next fetch sets it before the program can read it (for the copy of the GBC see _pages). */
#ifdef ANETCARD_RUN
#include <mgba/internal/gb/gb.h>
#include <mgba/internal/gb/memory.h>
#include <mgba/internal/gb/video.h>
#include <mgba/internal/defines.h>
#include <mgba/internal/gb/renderers/software.h>
#include <mgba/internal/sm83/sm83.h>

bool SM83Step(struct SM83Core* cpu);

#ifdef ESP_PLATFORM
#include <esp_attr.h>
#define FAST_CODE IRAM_ATTR
#define FAST_DATA DRAM_ATTR
#else
#define FAST_CODE
#define FAST_DATA
#endif

#define Z_ 0x80
#define N_ 0x40
#define H_ 0x20
#define C_ 0x10

/* machine cycles of each instruction, the longer way of the conditional ones; 0: always by steps */
static const FAST_DATA uint8_t _length[256] = {
	1, 3, 2, 2, 1, 1, 2, 1, 5, 2, 2, 2, 1, 1, 2, 1,
	0, 3, 2, 2, 1, 1, 2, 1, 3, 2, 2, 2, 1, 1, 2, 1,
	3, 3, 2, 2, 1, 1, 2, 1, 3, 2, 2, 2, 1, 1, 2, 1,
	3, 3, 2, 2, 3, 3, 3, 1, 3, 2, 2, 2, 1, 1, 2, 1,
	1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
	1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
	1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
	2, 2, 2, 2, 2, 2, 0, 2, 1, 1, 1, 1, 1, 1, 2, 1,
	1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
	1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
	1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
	1, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 2, 1,
	5, 3, 4, 4, 6, 4, 2, 4, 5, 4, 4, 4, 6, 6, 2, 4,
	5, 3, 4, 0, 6, 4, 2, 4, 5, 0, 4, 0, 6, 0, 2, 4,
	3, 3, 2, 0, 0, 4, 2, 4, 4, 1, 4, 0, 0, 0, 2, 4,
	3, 3, 2, 0, 0, 4, 2, 4, 3, 2, 4, 0, 0, 0, 2, 4
};

/* where a page of 4 KB can be read and written at once: pointer minus address, 0 where it cannot */
struct Pages {
	const uint8_t* read[16];
	uint8_t* write[16];
	bool keep;        /* the cartridge's own memory may be written */
};

static FAST_CODE bool _pages(struct GB* gb, struct Pages* p) {
	struct GBMemory* m = &gb->memory;
	if (m->dmaRemaining || m->mbcReadBank0 || m->mbcReadBank1 || m->mbcReadHigh || m->mbcWriteHigh || m->romSize < 0x8000 || m->mbcType == GB_MBC6 || m->mbcType == GB_UNL_NT_NEW) {
		return false;
	}
	if ((m->isHdma || m->hdmaRemaining) && m->hdmaSource >> 13 == 5) {
		return false;      /* from cartridge memory that is switched off this copies the last byte on the bus, which only the steps keep */
	}
	const uint8_t* bank = m->romBank - 0x4000;
	p->write[0] = p->write[1] = p->write[2] = p->write[3] = p->write[4] = p->write[5] = p->write[6] = p->write[7] = 0;
	p->write[10] = p->write[11] = p->write[15] = 0;
	p->read[15] = 0;
	p->read[0] = p->read[1] = p->read[2] = p->read[3] = m->romBase;
	p->read[4] = p->read[5] = p->read[6] = p->read[7] = bank;
	uint8_t* vram = gb->video.mode != 3 ? gb->video.vramBank - 0x8000 : 0;
	p->read[8] = p->read[9] = vram;
	p->write[8] = p->write[9] = gb->video.renderer->cache ? 0 : vram;
	const bool own = m->sramAccess && m->sram && !m->rtcAccess;
	p->read[10] = p->read[11] = own && !m->mbcRead ? m->sramBank - 0xA000 : 0;
	p->keep = own && m->directSramAccess;
	p->read[12] = p->write[12] = m->wram - 0xC000;
	p->read[13] = p->write[13] = m->wramBank - 0xD000;
	p->read[14] = p->write[14] = m->wram - 0xE000;
	return true;
}

#define A cpu->a
#define F cpu->f.packed
#define ZERO(X) ((uint8_t) (X) ? 0 : Z_)

/* a place that can be read at once -> Q, else the steps take over; code that runs outside the cartridge leaves it to them to note what the bus
 * of the cartridge carried last (GBLoad8) */
#define PLACE(AT, Q) \
	const uint8_t* Q = pages.read[(AT) >> 12]; \
	if (LIKELY(Q != 0)) { \
		Q += (AT); \
		if (UNLIKELY(!cart) && ((AT) < 0x8000 || (AT) >> 13 == 5)) goto steps; \
	} else if ((AT) >= 0xFF80 && (AT) != 0xFFFF) Q = &memory->hram[(AT) & 0x7F]; \
	else goto steps;
#define KEEP(AT, V) { \
	uint8_t* w_ = pages.write[(AT) >> 12]; \
	if (LIKELY(w_ != 0)) w_[AT] = (V); \
	else if ((AT) >= 0xFF80 && (AT) != 0xFFFF) memory->hram[(AT) & 0x7F] = (V); \
	else if ((AT) >> 13 == 5 && pages.keep) { \
		uint8_t* s_ = &memory->sramBank[(AT) & 0x1FFF]; \
		if (*s_ != (uint8_t) (V)) { *s_ = (V); gb->sramDirty |= mSAVEDATA_DIRT_NEW; } \
	} else goto steps; }
/* two bytes on the stack, S the lower one */
#define STACK(S, Q) \
	uint8_t* Q; \
	{ const unsigned s_ = (S); \
	if (s_ - 0xC000u < 0x1FFF && s_ != 0xCFFF) Q = pages.write[s_ >> 12] + s_; \
	else if (s_ - 0xFF80u < 0x7E) Q = &memory->hram[s_ & 0x7F]; \
	else goto steps; }

#define DONE(N) { left -= (N) * whole; goto next; }
/* code goes on elsewhere; LAST is the byte that was fetched last */
#define GO(TO, LAST, N) { \
	const unsigned to_ = (uint16_t) (TO); \
	left -= (N) * whole; \
	if (LIKELY(to_ - low < span)) { pc = to_; if (UNLIKELY(!cart)) memory->cartBus = 0xFF; goto next; } \
	if (cart) { memory->cartBusPc = (LAST); memory->cartBus = code[LAST]; } \
	pc = to_; cpu->pc = to_; cpu->memory.setActiveRegion(cpu, to_); goto region; }

#define WORD(I) (code[pc + (I)] | code[pc + (I) + 1] << 8)

#define ADD_(V, C) { const unsigned v_ = (V), a_ = A, r_ = a_ + v_ + (C); F = ((a_ ^ v_ ^ r_) & 0x10) << 1 | (r_ >> 4 & C_) | ZERO(r_); A = r_; }
#define SUB_(V, C) { const unsigned v_ = (V), a_ = A, r_ = a_ - v_ - (C); F = N_ | ((a_ ^ v_ ^ r_) & 0x10) << 1 | (r_ >> 4 & C_) | ZERO(r_); A = r_; }
#define CP_(V) { const unsigned v_ = (V), a_ = A, r_ = a_ - v_; F = N_ | ((a_ ^ v_ ^ r_) & 0x10) << 1 | (r_ >> 4 & C_) | ZERO(r_); }
#define AND_(V) { A &= (V); F = H_ | ZERO(A); }
#define XOR_(V) { A ^= (V); F = ZERO(A); }
#define OR_(V) { A |= (V); F = ZERO(A); }
#define CARRY (F >> 4 & 1)
#define INC_(R) { const uint8_t r_ = (R) + 1; F = (F & C_) | ((r_ & 15) ? 0 : H_) | ZERO(r_); (R) = r_; }
#define DEC_(R) { const uint8_t r_ = (R) - 1; F = (F & C_) | N_ | ((r_ & 15) == 15 ? H_ : 0) | ZERO(r_); (R) = r_; }
#define ADDHL_(V) { const unsigned v_ = (V), h_ = cpu->hl, r_ = h_ + v_; F = (F & Z_) | ((h_ ^ v_ ^ r_) & 0x1000) >> 7 | (r_ >> 12 & C_); cpu->hl = r_; }

#define OP(X) l##X:
#define ROW(X) &&l##X##0, &&l##X##1, &&l##X##2, &&l##X##3, &&l##X##4, &&l##X##5, &&l##X##6, &&l##X##7, &&l##X##8, &&l##X##9, &&l##X##A, &&l##X##B, &&l##X##C, &&l##X##D, &&l##X##E, &&l##X##F

/* the eight registers of an instruction in their order; the seventh is the place HL points to */
#define EACH(M, X0, X1, X2, X3, X4, X5, X7) M(X0, cpu->b) M(X1, cpu->c) M(X2, cpu->d) M(X3, cpu->e) M(X4, cpu->h) M(X5, cpu->l) M(X7, cpu->a)

static FAST_CODE void _run(struct SM83Core* cpu, struct GB* gb, bool* running) {
	static const FAST_DATA void* const jump[256] = {
		ROW(0), ROW(1), ROW(2), ROW(3), ROW(4), ROW(5), ROW(6), ROW(7), ROW(8), ROW(9), ROW(A), ROW(B), ROW(C), ROW(D), ROW(E), ROW(F)
	};
	struct GBMemory* memory = &gb->memory;
	struct Pages pages;
	if (!_pages(gb, &pages)) {
		goto once;
	}
	const int whole = 4 * cpu->tMultiplier, quarter = cpu->tMultiplier, longest = 6 * whole - quarter;
	const int before = cpu->nextEvent - cpu->cycles;
	int left = before;
	unsigned pc = cpu->pc, low, span;
	const uint8_t* code;
	bool cart;

region:
	/* the page the code lies in; its last two bytes are left to the steps, an instruction may cross the edge there */
	if (pc < 0x8000) {
		low = pc & 0x4000; span = 0x4000 - 2; code = pages.read[low >> 12]; cart = true;
		if (UNLIKELY(cpu->memory.activeRegion != code + low)) goto steps;      /* still blocked by the OAM DMA that has just ended */
	}
	else if (pc - 0xC000 < 0x2000) { low = pc & 0xF000; span = 0x1000 - 2; code = pages.read[low >> 12]; cart = false; }
	else if (pc - 0xFF80 < 0x7D) { low = 0xFF80; span = 0x7D; code = memory->hram - 0xFF80; cart = false; }
	else goto steps;
next:
	if (UNLIKELY(pc - low >= span)) goto steps;
	{
		const unsigned op = code[pc];
		if (UNLIKELY(left <= longest) && (!_length[op] || left <= _length[op] * whole - quarter)) goto steps;
		goto *jump[op];
	}

	OP(00) ++pc; DONE(1)
	OP(01) cpu->bc = WORD(1); pc += 3; DONE(3)
	OP(11) cpu->de = WORD(1); pc += 3; DONE(3)
	OP(21) cpu->hl = WORD(1); pc += 3; DONE(3)
	OP(31) cpu->sp = WORD(1); pc += 3; DONE(3)
	OP(02) { const unsigned at = cpu->bc; KEEP(at, A) ++pc; DONE(2) }
	OP(12) { const unsigned at = cpu->de; KEEP(at, A) ++pc; DONE(2) }
	OP(22) { const unsigned at = cpu->hl; KEEP(at, A) cpu->hl = at + 1; ++pc; DONE(2) }
	OP(32) { const unsigned at = cpu->hl; KEEP(at, A) cpu->hl = at - 1; ++pc; DONE(2) }
	OP(0A) { const unsigned at = cpu->bc; PLACE(at, q) A = *q; ++pc; DONE(2) }
	OP(1A) { const unsigned at = cpu->de; PLACE(at, q) A = *q; ++pc; DONE(2) }
	OP(2A) { const unsigned at = cpu->hl; PLACE(at, q) A = *q; cpu->hl = at + 1; ++pc; DONE(2) }
	OP(3A) { const unsigned at = cpu->hl; PLACE(at, q) A = *q; cpu->hl = at - 1; ++pc; DONE(2) }
	OP(03) ++cpu->bc; ++pc; DONE(2)
	OP(13) ++cpu->de; ++pc; DONE(2)
	OP(23) ++cpu->hl; ++pc; DONE(2)
	OP(33) ++cpu->sp; ++pc; DONE(2)
	OP(0B) --cpu->bc; ++pc; DONE(2)
	OP(1B) --cpu->de; ++pc; DONE(2)
	OP(2B) --cpu->hl; ++pc; DONE(2)
	OP(3B) --cpu->sp; ++pc; DONE(2)
#define M(X, R) OP(X) INC_(R) ++pc; DONE(1)
	EACH(M, 04, 0C, 14, 1C, 24, 2C, 3C)
#undef M
#define M(X, R) OP(X) DEC_(R) ++pc; DONE(1)
	EACH(M, 05, 0D, 15, 1D, 25, 2D, 3D)
#undef M
#define M(X, R) OP(X) R = code[pc + 1]; pc += 2; DONE(2)
	EACH(M, 06, 0E, 16, 1E, 26, 2E, 3E)
#undef M
	OP(34) { const unsigned at = cpu->hl; PLACE(at, q) uint8_t v = *q; const uint8_t r = v + 1; KEEP(at, r) INC_(v) ++pc; DONE(3) }
	OP(35) { const unsigned at = cpu->hl; PLACE(at, q) uint8_t v = *q; const uint8_t r = v - 1; KEEP(at, r) DEC_(v) ++pc; DONE(3) }
	OP(36) { const unsigned at = cpu->hl; KEEP(at, code[pc + 1]) pc += 2; DONE(3) }
	OP(07) { const unsigned a = A; A = a << 1 | a >> 7; F = a >> 3 & C_; ++pc; DONE(1) }
	OP(0F) { const unsigned a = A; A = a >> 1 | a << 7; F = a << 4 & C_; ++pc; DONE(1) }
	OP(17) { const unsigned a = A; A = a << 1 | CARRY; F = a >> 3 & C_; ++pc; DONE(1) }
	OP(1F) { const unsigned a = A; A = a >> 1 | CARRY << 7; F = a << 4 & C_; ++pc; DONE(1) }
	OP(08) { const unsigned at = WORD(1); STACK(at, q) q[0] = cpu->sp; q[1] = cpu->sp >> 8; pc += 3; DONE(5) }
	OP(09) ADDHL_(cpu->bc) ++pc; DONE(2)
	OP(19) ADDHL_(cpu->de) ++pc; DONE(2)
	OP(29) ADDHL_(cpu->hl) ++pc; DONE(2)
	OP(39) ADDHL_(cpu->sp) ++pc; DONE(2)
	OP(18) GO(pc + 2 + (int8_t) code[pc + 1], pc + 1, 3)
#define M(X, IF) OP(X) if (IF) GO(pc + 2 + (int8_t) code[pc + 1], pc + 1, 3) pc += 2; DONE(2)
	M(20, !(F & Z_)) M(28, F & Z_) M(30, !(F & C_)) M(38, F & C_)
#undef M
	OP(27) {
		unsigned a = A, f = F;
		if (f & N_) {
			if (f & H_) a += 0xFA;
			if (f & C_) a += 0xA0;
			f &= N_ | C_;
		} else {
			if ((a & 0xF) > 9 || (f & H_)) a += 6;
			if ((a & 0x1F0) > 0x90 || (f & C_)) { a += 0x60; f = C_; } else f = 0;
		}
		A = a; F = f | ZERO(a); ++pc; DONE(1)
	}
	OP(2F) A ^= 0xFF; F |= N_ | H_; ++pc; DONE(1)
	OP(37) F = (F & Z_) | C_; ++pc; DONE(1)
	OP(3F) F = (F & (Z_ | C_)) ^ C_; ++pc; DONE(1)

#define FROM(D, X0, X1, X2, X3, X4, X5, X6, X7) \
	OP(X0) D = cpu->b; ++pc; DONE(1) OP(X1) D = cpu->c; ++pc; DONE(1) OP(X2) D = cpu->d; ++pc; DONE(1) OP(X3) D = cpu->e; ++pc; DONE(1) \
	OP(X4) D = cpu->h; ++pc; DONE(1) OP(X5) D = cpu->l; ++pc; DONE(1) OP(X7) D = cpu->a; ++pc; DONE(1) \
	OP(X6) { const unsigned at = cpu->hl; PLACE(at, q) D = *q; ++pc; DONE(2) }
	FROM(cpu->b, 40, 41, 42, 43, 44, 45, 46, 47)
	FROM(cpu->c, 48, 49, 4A, 4B, 4C, 4D, 4E, 4F)
	FROM(cpu->d, 50, 51, 52, 53, 54, 55, 56, 57)
	FROM(cpu->e, 58, 59, 5A, 5B, 5C, 5D, 5E, 5F)
	FROM(cpu->h, 60, 61, 62, 63, 64, 65, 66, 67)
	FROM(cpu->l, 68, 69, 6A, 6B, 6C, 6D, 6E, 6F)
	FROM(cpu->a, 78, 79, 7A, 7B, 7C, 7D, 7E, 7F)
#define M(X, R) OP(X) { const unsigned at = cpu->hl; KEEP(at, R) ++pc; DONE(2) }
	EACH(M, 70, 71, 72, 73, 74, 75, 77)
#undef M

#define WITH(DO, X0, X1, X2, X3, X4, X5, X6, X7, XN) \
	OP(X0) DO(cpu->b) ++pc; DONE(1) OP(X1) DO(cpu->c) ++pc; DONE(1) OP(X2) DO(cpu->d) ++pc; DONE(1) OP(X3) DO(cpu->e) ++pc; DONE(1) \
	OP(X4) DO(cpu->h) ++pc; DONE(1) OP(X5) DO(cpu->l) ++pc; DONE(1) OP(X7) DO(cpu->a) ++pc; DONE(1) \
	OP(X6) { const unsigned at = cpu->hl; PLACE(at, q) DO(*q) ++pc; DONE(2) } \
	OP(XN) DO(code[pc + 1]) pc += 2; DONE(2)
#define ADD0(V) ADD_(V, 0)
#define ADC1(V) { const unsigned c_ = CARRY; ADD_(V, c_) }
#define SUB0(V) SUB_(V, 0)
#define SBC1(V) { const unsigned c_ = CARRY; SUB_(V, c_) }
	WITH(ADD0, 80, 81, 82, 83, 84, 85, 86, 87, C6)
	WITH(ADC1, 88, 89, 8A, 8B, 8C, 8D, 8E, 8F, CE)
	WITH(SUB0, 90, 91, 92, 93, 94, 95, 96, 97, D6)
	WITH(SBC1, 98, 99, 9A, 9B, 9C, 9D, 9E, 9F, DE)
	WITH(AND_, A0, A1, A2, A3, A4, A5, A6, A7, E6)
	WITH(XOR_, A8, A9, AA, AB, AC, AD, AE, AF, EE)
	WITH(OR_, B0, B1, B2, B3, B4, B5, B6, B7, F6)
	WITH(CP_, B8, B9, BA, BB, BC, BD, BE, BF, FE)

#define RET(N) { STACK(cpu->sp, q) const unsigned to = q[0] | q[1] << 8; cpu->sp += 2; GO(to, pc, N) }
	OP(C9) RET(4)
#define M(X, IF) OP(X) if (IF) RET(5) ++pc; DONE(2)
	M(C0, !(F & Z_)) M(C8, F & Z_) M(D0, !(F & C_)) M(D8, F & C_)
#undef M
#define POP(R) { STACK(cpu->sp, q) R = q[0] | q[1] << 8; cpu->sp += 2; ++pc; DONE(3) }
	OP(C1) POP(cpu->bc)
	OP(D1) POP(cpu->de)
	OP(E1) POP(cpu->hl)
	OP(F1) { STACK(cpu->sp, q) F = q[0] & 0xF0; A = q[1]; cpu->sp += 2; ++pc; DONE(3) }
#define PUSH(L, H) { const uint16_t at = cpu->sp - 2; STACK(at, q) q[0] = (L); q[1] = (H); cpu->sp = at; ++pc; DONE(4) }
	OP(C5) PUSH(cpu->c, cpu->b)
	OP(D5) PUSH(cpu->e, cpu->d)
	OP(E5) PUSH(cpu->l, cpu->h)
	OP(F5) PUSH(F, A)
	OP(C3) GO(WORD(1), pc + 2, 4)
#define M(X, IF) OP(X) if (IF) GO(WORD(1), pc + 2, 4) pc += 3; DONE(3)
	M(C2, !(F & Z_)) M(CA, F & Z_) M(D2, !(F & C_)) M(DA, F & C_)
#undef M
	OP(E9) GO(cpu->hl, pc, 1)
#define CALL { const uint16_t at = cpu->sp - 2; STACK(at, q) const unsigned to = WORD(1), back = pc + 3; q[0] = back; q[1] = back >> 8; cpu->sp = at; GO(to, pc + 2, 6) }
	OP(CD) CALL
#define M(X, IF) OP(X) if (IF) CALL pc += 3; DONE(3)
	M(C4, !(F & Z_)) M(CC, F & Z_) M(D4, !(F & C_)) M(DC, F & C_)
#undef M
#define M(X, TO) OP(X) { const uint16_t at = cpu->sp - 2; STACK(at, q) const unsigned back = pc + 1; q[0] = back; q[1] = back >> 8; cpu->sp = at; GO(TO, pc, 4) }
	M(C7, 0x00) M(CF, 0x08) M(D7, 0x10) M(DF, 0x18) M(E7, 0x20) M(EF, 0x28) M(F7, 0x30) M(FF, 0x38)
#undef M

	OP(E0) { const unsigned at = code[pc + 1]; if (at < 0x80 || at == 0xFF) goto steps; memory->hram[at & 0x7F] = A; pc += 2; DONE(3) }
	OP(F0) { const unsigned at = code[pc + 1]; if (at < 0x80 || at == 0xFF) goto steps; A = memory->hram[at & 0x7F]; pc += 2; DONE(3) }
	OP(E2) { const unsigned at = cpu->c; if (at < 0x80 || at == 0xFF) goto steps; memory->hram[at & 0x7F] = A; ++pc; DONE(2) }
	OP(F2) { const unsigned at = cpu->c; if (at < 0x80 || at == 0xFF) goto steps; A = memory->hram[at & 0x7F]; ++pc; DONE(2) }
	OP(EA) { const unsigned at = WORD(1); KEEP(at, A) pc += 3; DONE(4) }
	OP(FA) { const unsigned at = WORD(1); PLACE(at, q) A = *q; pc += 3; DONE(4) }
#define SUM(TO) { const int d = (int8_t) code[pc + 1]; const unsigned s = cpu->sp; F = (((d & 0xFF) + (s & 0xFF)) >> 4 & C_) | (((d & 0xF) + (s & 0xF)) << 1 & H_); TO = s + d; pc += 2; }
	OP(E8) SUM(cpu->sp) DONE(4)
	OP(F8) SUM(cpu->hl) DONE(3)
	OP(F9) cpu->sp = cpu->hl; ++pc; DONE(2)

	OP(CB) {
		const unsigned op = code[pc + 1], which = op & 7, bit = op >> 3 & 7;
		unsigned v;
		const uint8_t* q = 0;
		if (which == 6) {
			const unsigned at = cpu->hl;
			PLACE(at, r)
			v = *r; q = r;
			if (op >> 6 != 1) {
				/* both ways, or neither */
				if (!(pages.write[at >> 12] || at >= 0xFF80 || (at >> 13 == 5 && pages.keep))) goto steps;
				if (UNLIKELY(left <= 4 * whole - quarter)) goto steps;
			} else if (UNLIKELY(left <= 3 * whole - quarter)) goto steps;
		} else {
			switch (which) {
			case 0: v = cpu->b; break;
			case 1: v = cpu->c; break;
			case 2: v = cpu->d; break;
			case 3: v = cpu->e; break;
			case 4: v = cpu->h; break;
			case 5: v = cpu->l; break;
			default: v = A; break;
			}
		}
		switch (op >> 6) {
		case 1:
			F = (F & C_) | H_ | (v >> bit & 1 ? 0 : Z_);
			pc += 2;
			DONE(q ? 3 : 2)
		case 2: v &= ~(1u << bit); break;
		case 3: v |= 1u << bit; break;
		default: {
			unsigned c = 0;
			switch (bit) {
			case 0: c = v >> 7; v = v << 1 | c; break;
			case 1: c = v & 1; v = v >> 1 | c << 7; break;
			case 2: c = v >> 7; v = v << 1 | CARRY; break;
			case 3: c = v & 1; v = v >> 1 | CARRY << 7; break;
			case 4: c = v >> 7; v <<= 1; break;
			case 5: c = v & 1; v = v >> 1 | (v & 0x80); break;
			case 6: v = v << 4 | v >> 4; break;
			default: c = v & 1; v >>= 1; break;
			}
			F = c << 4 | ZERO(v);
		} }
		pc += 2;
		switch (which) {
		case 0: cpu->b = v; break;
		case 1: cpu->c = v; break;
		case 2: cpu->d = v; break;
		case 3: cpu->e = v; break;
		case 4: cpu->h = v; break;
		case 5: cpu->l = v; break;
		case 6: { const unsigned at = cpu->hl; KEEP(at, v) DONE(4) }
		default: A = v; break;
		}
		DONE(2)
	}

	OP(10) OP(76) OP(F3) OP(FB) OP(D9) OP(D3) OP(DB) OP(DD) OP(E3) OP(E4) OP(EB) OP(EC) OP(ED) OP(F4) OP(FC) OP(FD)
steps:
	cpu->pc = pc;
	cpu->cycles += before - left;
	if (UNLIKELY(cpu->cycles >= cpu->nextEvent)) {
		return;
	}
once:
	*running = SM83Step(cpu) && *running;
}

FAST_CODE void GBRun(struct SM83Core* cpu) {
	struct GB* gb = (struct GB*) cpu->master;
	bool running = true;
	while (running || cpu->executionState != SM83_CORE_FETCH) {
		if (cpu->cycles >= cpu->nextEvent) {
			cpu->irqh.processEvents(cpu);
			running = false;
		} else if (running && cpu->executionState == SM83_CORE_FETCH && !cpu->irqPending && !cpu->halted) {
			_run(cpu, gb, &running);
		} else {
			running = SM83Step(cpu) && running;
		}
	}
}
#endif
