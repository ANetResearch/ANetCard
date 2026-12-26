/* The picture of the Game Boy Advance for the ESP32-S3, one line at a time.
 *
 * video-software.c of mGBA keeps the registers, the windows and the palettes and says when a line is due; this file draws it, and gives the
 * same pixels. Two ways: a line in which nothing shines through anything is painted from back to front straight in colours of the display;
 * the others keep the two uppermost pixels of every place and mix at the end. What is rare (mosaic, the window in the shape of a sprite) is
 * left to mGBA: DrawTake() says no.
 *
 * On the card the lines are drawn by the other core, up to a picture behind the program. Games change VRAM and OAM as soon as a picture
 * has ended, when the painter is still at it; so it has a copy of its own, and a line says which pages of it are to be fetched before.
 *
 * Copyright (c) 2013-2015 Jeffrey Pfau (mGBA), changes by the authors of ANet Card
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "gba/renderers/software-private.h"
#include <mgba/internal/gba/gba.h>
#include "draw.h"

#ifdef ESP_PLATFORM
#include <esp_attr.h>
#ifdef OUTSIDE_CODE
#define CODE
#else
#define CODE IRAM_ATTR
#endif
#define FAST DRAM_ATTR
#define SLOW EXT_RAM_BSS_ATTR __attribute__((aligned(64)))
#else
#define CODE
#define FAST
#define SLOW
#endif
#define INLINE static inline __attribute__((always_inline))
#define WIDE GBA_VIDEO_HORIZONTAL_PIXELS

/* Where something shines through, a pixel is its colour with room between the parts (red and blue below, green above), so that one
 * multiplication weighs all three; the free bits say what it may do. */
#define PARTS 0x07C0F81F
#define FIRST 0x20000000         /* it lets shine through what is below: target 1 */
#define SECOND 0x10000000        /* it may shine through: target 2 */
#define CHANGE 0x40000000        /* to be brightened or darkened, unless something shines through it */
/* A sprite on its way: the number of its colour and the flags of mGBA */
#define VARIANT 0x00010000       /* brightened or darkened */

static FAST uint16_t normal[512], variant[512];
static FAST uint32_t parts[512];
static FAST uint32_t sprites[WIDE], top[WIDE], under[WIDE];
volatile unsigned drawAsked, drawDone, drawCopied, drawCopy;
struct DrawFresh drawFresh;
/* the painter's own */
static FAST union GBAOAM oam;
static FAST struct GBAVideoRendererSprite spriteList[128];
static FAST int spriteCount;
static SLOW uint8_t vram[0x18000];
static const struct GBAVideoSoftwareRenderer* source;
/* the line from left to right: what may be seen up to where */
static FAST struct { uint8_t end, layers; } window[WIDE + 1];
static FAST int windows;
#define OUTSIDE 0x80             /* outside of windows 0 and 1: here the window of sprites counts */

INLINE uint32_t Parts(uint32_t c) {
	return (c & 0xF81F) | (c & 0x07C0) << 16;
}

static CODE void Fetch(const struct DrawFresh* f) {
	for (int i = 0; i < 3; ++i) {
		for (uint32_t w = f->vram[i]; w; w &= w - 1) {
			unsigned at = (i * 32 + __builtin_ctz(w)) << 10;
			memcpy(vram + at, (const uint8_t*) source->d.vram + at, 0x400);
		}
	}
	for (uint32_t w = f->colors; w; w &= w - 1) {
		int row = __builtin_ctz(w) << 4;
		for (int i = row; i < row + 16; ++i) {
			uint32_t c = source->normalPalette[i];
			normal[i] = c;
			parts[i] = Parts(c);
			variant[i] = source->variantPalette[i];
		}
	}
	if (f->oam) {
		memcpy(&oam, source->d.oam, sizeof(oam));
		spriteCount = GBAVideoRendererCleanOAM(oam.obj, spriteList, 0);
	}
}

void DrawAll(void) {
	memset(&drawFresh, 0xFF, sizeof(drawFresh));
	drawFresh.oam = true;
}

/* colors: uint16_t of the display, or parts when deep */
INLINE void Plot(uint16_t* out, int x, uint32_t pixel, const void* colors, uint32_t flags, bool deep) {
	if (deep) {
		under[x] = top[x];
		top[x] = ((const uint32_t*) colors)[pixel] | flags;
	} else {
		out[x] = ((const uint16_t*) colors)[pixel];
	}
}

/* ---- backgrounds of tiles ---- */
INLINE void Text(const struct DrawLine* l, const struct DrawGround* g, int start, int end, uint16_t* out, const void* colors, uint32_t flags, bool deep) {
	int inX = (start + g->x) & 0x1FF, inY = l->y + g->y;
	unsigned row = inY & 0xF8;
	if (g->size == 2) {
		row += inY & 0x100;
	} else if (g->size == 3) {
		row += (inY & 0x100) << 1;
	}
	const uint16_t* map = (const uint16_t*) (vram + g->map) + (row << 2);
	unsigned wide = g->size & 1 ? 0x400 : 0, fine = inY & 7;
	int x = start - (inX & 7);
	unsigned tile = inX >> 3;
	for (; x < end; x += 8, ++tile) {
		uint32_t m = map[(tile & 31) + (tile & 32 ? wide : 0)], line = m & 0x800 ? 7 - fine : fine;
		if (!g->colors256) {
			uint32_t at = g->chars + ((m & 0x3FF) << 5) + (line << 2);
			if (UNLIKELY(at >= 0x10000)) {
				continue;
			}
			uint32_t t = *(const uint32_t*) (vram + at);
			if (!t) {
				continue;
			}
			uint32_t bank = m >> 8 & 0xF0, p;
			const void* c = deep ? (const void*) ((const uint32_t*) colors + bank) : (const void*) ((const uint16_t*) colors + bank);
#define DOT(I, N) if ((p = t >> (4 * (N)) & 15)) Plot(out, x + (I), p, c, flags, deep);
			if (x >= start && x + 8 <= end) {
				if (!(m & 0x400)) {
					DOT(0, 0) DOT(1, 1) DOT(2, 2) DOT(3, 3) DOT(4, 4) DOT(5, 5) DOT(6, 6) DOT(7, 7)
				} else {
					DOT(0, 7) DOT(1, 6) DOT(2, 5) DOT(3, 4) DOT(4, 3) DOT(5, 2) DOT(6, 1) DOT(7, 0)
				}
			} else {
				int turn = m & 0x400 ? 7 : 0;
				for (int i = x < start ? start - x : 0; i < 8 && x + i < end; ++i) {
					DOT(i, i ^ turn)
				}
			}
#undef DOT
		} else {
			uint32_t at = g->chars + ((m & 0x3FF) << 6) + (line << 3);
			if (UNLIKELY(at >= 0x10000)) {
				continue;
			}
			const uint8_t* t = vram + at;
			int turn = m & 0x400 ? 7 : 0;
			if (!(((const uint32_t*) t)[0] | ((const uint32_t*) t)[1])) {
				continue;
			}
			for (int i = x < start ? start - x : 0, n = x + 8 > end ? end - x : 8; i < n; ++i) {
				uint32_t p = t[i ^ turn];
				if (p) {
					Plot(out, x + i, p, colors, flags, deep);
				}
			}
		}
	}
}

/* ---- turned backgrounds, and pictures ---- */
INLINE void Turned(const struct DrawLine* l, const struct DrawGround* g, int start, int end, uint16_t* out, const void* colors, uint32_t flags, bool deep) {
	const uint8_t *map = vram + g->map, *chars = vram + g->chars;
	int32_t dx = g->dx, dy = g->dy, px = g->sx + (start - 1) * dx, py = g->sy + (start - 1) * dy;
	uint32_t mask = (0x8000 << g->size) - 1;
	int size = g->size;
	bool wrap = g->overflow;
	if (dx == 256 && !dy) {        /* neither turned nor larger: whole tiles, like the backgrounds above */
		int32_t u = (px >> 8) + 1, v = py >> 8;
		int wide = 128 << size, x = start;
		if (wrap) {
			v &= wide - 1;
		} else if (v < 0 || v >= wide) {
			return;
		}
		const uint8_t* row = map + ((v >> 3) << (4 + size));
		unsigned fine = (v & 7) << 3;
		while (x < end) {
			if (wrap) {
				u &= wide - 1;
			} else if (u < 0) {
				x -= u;
				u = 0;
				continue;
			} else if (u >= wide) {
				break;
			}
			const uint8_t* t = chars + (row[u >> 3] << 6) + fine;
			int i = u & 7, n = 8 - i;
			if (n > end - x) {
				n = end - x;
			}
			if (((const uint32_t*) t)[0] | ((const uint32_t*) t)[1]) {
				for (int k = 0; k < n; ++k) {
					uint32_t p = t[i + k];
					if (p) {
						Plot(out, x + k, p, colors, flags, deep);
					}
				}
			}
			x += n;
			u += n;
		}
		return;
	}
	for (int x = start; x < end; ++x) {
		px += dx;
		py += dy;
		uint32_t u = px, v = py;
		if (wrap) {
			u &= mask;
			v &= mask;
		} else if ((u | v) & ~mask) {
			continue;
		}
		uint32_t m = map[(u >> 11) + ((v >> 7 & 0x7F0) << size)], p = chars[(m << 6) + ((v & 0x700) >> 5) + ((u & 0x700) >> 8)];
		if (p) {
			Plot(out, x, p, colors, flags, deep);
		}
	}
}

INLINE void Bitmap(const struct DrawLine* l, const struct DrawGround* g, int start, int end, uint16_t* out, const void* colors, uint32_t flags, bool deep) {
	int mode = l->control & 7, w = mode == 5 ? 160 : 240, h = mode == 5 ? 128 : 160;
	const uint8_t* from = vram + (mode != 3 && l->control & 0x10 ? 0xA000 : 0);
	int32_t dx = g->dx, dy = g->dy, px = g->sx + (start - 1) * dx, py = g->sy + (start - 1) * dy;
	for (int x = start; x < end; ++x) {
		px += dx;
		py += dy;
		uint32_t u = (uint32_t) (px >> 8), v = (uint32_t) (py >> 8);
		if (u >= (unsigned) w || v >= (unsigned) h) {
			continue;
		}
		if (mode == 4) {
			uint32_t p = from[u + v * w];
			if (p) {
				Plot(out, x, p, colors, flags, deep);
			}
		} else {
			uint32_t c = mColorFrom555(((const uint16_t*) from)[u + v * w]);
			if (!deep && colors == variant) {
				c = l->effect == BLEND_BRIGHTEN ? _brighten(c, l->b) : _darken(c, l->b);
			}
			if (deep) {
				under[x] = top[x];
				top[x] = Parts(c) | flags;
			} else {
				out[x] = c;
			}
		}
	}
}

INLINE void Ground(const struct DrawLine* l, int n, int start, int end, uint16_t* out, uint8_t layers, bool deep) {
	const struct DrawGround* g = &l->bg[n];
	int mode = l->control & 7;
	uint32_t flags = 0;
	const void* colors = normal;
	if (deep) {
		colors = parts;
		flags = (g->target2 ? SECOND : 0) | (g->target1 && layers & 0x20 && l->effect ? l->effect == BLEND_ALPHA ? FIRST : CHANGE : 0);
	} else if (g->target1 && layers & 0x20 && l->effect >= BLEND_BRIGHTEN) {
		colors = variant;
	}
	if (mode == 0 || (mode == 1 && n < 2)) {
		Text(l, g, start, end, out, colors, flags, deep);
	} else if (mode < 3) {
		Turned(l, g, start, end, out, colors, flags, deep);
	} else {
		Bitmap(l, g, start, end, out, colors, flags, deep);
	}
}

/* ---- sprites: they go to a line of their own first ---- */
/* The window of sprites: the first time its sprites mark where it is; the second time they only lend their priority through their holes. */
#define SHAPE 0x00020000
#define MARK 0x00040000
static FAST uint32_t shape[8];
INLINE void Dot(int x, uint32_t p, uint32_t flags) {
	if (UNLIKELY(flags & SHAPE)) {
		if (flags & MARK) {
			if (p) {
				shape[x >> 5] |= 1u << (x & 31);
			}
			return;
		}
		if (p) {
			return;
		}
	}
	uint32_t now = sprites[x];
	if ((now & FLAG_ORDER_MASK) > flags) {
		if (p) {
			sprites[x] = p | flags;
		} else if (now != FLAG_UNWRITTEN) {       /* the chip gives the pixel below the better priority of the hole above */
			sprites[x] = (now & ~(FLAG_ORDER_MASK | FLAG_REBLEND | FLAG_TARGET_1)) | (flags & (FLAG_ORDER_MASK | FLAG_REBLEND | FLAG_TARGET_1));
		}
	}
}

static CODE bool Sprite(const struct DrawLine* l, const struct GBAObj* s, int y, int start, int end, uint8_t layers, bool mark) {
	int kind = s->a >> 14 << 2 | s->b >> 14, width = GBAVideoObjSizes[kind][0], height = GBAVideoObjSizes[kind][1];
	bool semi = (s->a >> 10 & 3) == 1, colors256 = s->a & 0x2000, line1D = l->control & 0x40, blend = layers & 0x20;
	uint32_t flags = (uint32_t) (s->c >> 10 & 3) << OFFSET_PRIORITY;
	if ((s->a >> 10 & 3) >= 2) {
		if (!(l->control & 0x8000) || !(layers & OUTSIDE) || s->a >> 10 & 1) {
			return false;
		}
		flags |= SHAPE | (mark ? MARK : 0);
	}
	if (semi || (l->target1Obj && l->effect == BLEND_ALPHA)) {
		if (l->anyTarget2) {
			flags |= FLAG_REBLEND;
			if (semi || blend) {
				flags |= FLAG_TARGET_1;
			}
		}
	}
	if (!(flags & FLAG_REBLEND) && l->target1Obj && blend && (l->effect == BLEND_BRIGHTEN || l->effect == BLEND_DARKEN)) {
		flags |= VARIANT;
	}
	int32_t x = (int32_t) ((uint32_t) s->b << 23) >> 23;
	const uint8_t* tiles = vram + BASE_TILE;
	unsigned tile = s->c & 0x3FF, chars = (colors256 && !line1D ? tile & ~1u : tile) * 0x20, maskLo = line1D ? 0x7FFE : 0x3FE, maskHi = line1D ? 0 : chars & 0x7C00;
	if ((l->control & 7) >= 3 && tile < 512) {
		return false;
	}
	int inY = y - (s->a & 0xFF), stride = line1D ? width >> !colors256 : 0x80;
	flags |= 0x100 | (colors256 ? 0 : s->c >> 8 & 0xF0);
	if (s->a & 0x100) {          /* turned */
		int more = s->a >> 9 & 1, totalWidth = width << more, totalHeight = height << more;
		const struct GBAOAMMatrix* m = &oam.mat[s->b >> 9 & 31];
		int32_t a = m->a, b = m->b, c = m->c, d = m->d;
		if (inY < 0) {
			inY += 256;
		}
		int outX = x >= start ? x : start, stop = x + totalWidth, inX = outX - x;
		if (end < stop) {
			stop = end;
		}
		int32_t u = a * (inX - 1 - (totalWidth >> 1)) + b * (inY - (totalHeight >> 1)) + (width << 7);
		int32_t v = c * (inX - 1 - (totalWidth >> 1)) + d * (inY - (totalHeight >> 1)) + (height << 7);
		if (a) {
			int32_t n = 0;
			if ((u >> 8) < 0) {
				n = (-u - 1) / a;
			} else if ((u >> 8) >= width) {
				n = ((width << 8) - u) / a;
			}
			u += a * n;
			v += c * n;
			outX += n;
		}
		if (c) {
			int32_t n = 0;
			if ((v >> 8) < 0) {
				n = (-v - 1) / c;
			} else if ((v >> 8) >= height) {
				n = ((height << 8) - v) / c;
			}
			u += a * n;
			v += c * n;
			outX += n;
		}
		if (outX < start || outX >= stop) {
			return false;
		}
		for (; outX < stop; ++outX) {
			u += a;
			v += c;
			uint32_t px = u >> 8, py = v >> 8;
			if (px >= (unsigned) width || py >= (unsigned) height) {
				break;
			}
			uint32_t p;
			if (colors256) {
				p = tiles[((py & ~7) * stride + (py & 7) * 8 + maskHi + (((px & ~7) * 8 + (px & 6) + chars) & maskLo) & 0x7FFE) + (px & 1)];
			} else {
				p = tiles[((py & ~7) * stride + (py & 7) * 4 + maskHi + (((px & ~7) * 4 + (px >> 1 & 2) + chars) & maskLo) & 0x7FFE) + (px >> 1 & 1)] >> ((px & 1) << 2) & 15;
			}
			Dot(outX, p, flags);
		}
		return true;
	}
	int outX = x >= start ? x : start, stop = x + width;
	if ((s->a & 0xFF) + height - 256 >= 0) {
		inY += 256;
	}
	if (s->b & 0x2000) {
		inY = height - inY - 1;
	}
	if (end < stop) {
		stop = end;
	}
	int turn = s->b & 0x1000 ? width - 1 : 0;
	if (!colors256) {
		unsigned base = (inY & ~7) * stride + (inY & 7) * 4 + maskHi;
		while (outX < stop) {
			unsigned px = (outX - x) ^ turn;
			uint32_t t = *(const uint32_t*) (tiles + ((base + (((px & ~7) * 4 + chars) & maskLo)) & 0x7FFC));
			int n = 8 - ((outX - x) & 7);
			if (n > stop - outX) {
				n = stop - outX;
			}
			if (!turn) {
				t >>= (px & 7) * 4;
				for (; n; --n, t >>= 4) {
					Dot(outX++, t & 15, flags);
				}
			} else {
				t <<= (7 - (px & 7)) * 4;
				for (; n; --n, t <<= 4) {
					Dot(outX++, t >> 28, flags);
				}
			}
		}
	} else {
		unsigned base = (inY & ~7) * stride + (inY & 7) * 8 + maskHi;
		for (; outX < stop; ++outX) {
			unsigned px = (outX - x) ^ turn;
			Dot(outX, tiles[((base + (((px & ~7) * 8 + (px & 6) + chars) & maskLo)) & 0x7FFE) + (px & 1)], flags);
		}
	}
	return true;
}

static CODE unsigned SpriteLoop(const struct DrawLine* l, bool mark) {
	unsigned found = 0;
	int cycles = l->control & 0x20 ? OBJ_HBLANK_FREE_LENGTH : OBJ_LENGTH, last = 0, y = l->y;
	for (int i = 0; i < spriteCount; ++i) {
		const struct GBAVideoRendererSprite* s = &spriteList[i];
		cycles -= 2 * (s->index - last);
		last = s->index;
		if (cycles <= 0) {
			break;
		}
		if (y < s->y || y >= s->endY) {
			continue;
		}
		if (!mark || (s->obj.a & 0x0C00) == 0x0800) {
			int start = 0, x = (int32_t) ((uint32_t) s->obj.b << 23) >> 23;
			for (int w = 0; w < windows; ++w) {
				int end = window[w].end;
				if (x < end && x + 128 > start && (mark || window[w].layers & 0x10) && Sprite(l, &s->obj, y, start, end, window[w].layers, mark)) {
					found |= 1 << (s->obj.c >> 10 & 3);
				}
				start = end;
			}
		}
		cycles -= s->cycles;
	}
	return found;
}

/* Cuts the line where the window of sprites begins and ends */
static CODE void Shape(const struct DrawLine* l) {
	int n = 0;
	windows = 0;
	for (int w = 0, x = 0; w < l->windows; ++w) {
		int end = l->window[w].end;
		uint8_t layers = l->window[w].layers;
		if (!(layers & OUTSIDE)) {
			window[n].end = x = end;
			window[n++].layers = layers;
			continue;
		}
		while (x < end) {
			uint32_t in = shape[x >> 5] >> (x & 31) & 1, rest = (in ? ~shape[x >> 5] : shape[x >> 5]) >> (x & 31);
			int to = x;
			while (!rest && (to = (to | 31) + 1) < end) {
				rest = in ? ~shape[to >> 5] : shape[to >> 5];
			}
			if (rest) {
				to += __builtin_ctz(rest);
			}
			if (to > end) {
				to = end;
			}
			window[n].end = x = to;
			window[n++].layers = in ? l->inside : layers;
		}
	}
	windows = n;
}

/* What of the sprites lies on this line: a bit for each priority */
static CODE unsigned Sprites(const struct DrawLine* l) {
	if (!(l->control & 0x1000)) {
		return 0;
	}
	for (int x = 0; x < WIDE; x += 4) {
		sprites[x] = sprites[x + 1] = sprites[x + 2] = sprites[x + 3] = FLAG_UNWRITTEN;
	}
	if (l->control & 0x8000) {
		memset(shape, 0, sizeof(shape));
		SpriteLoop(l, true);
		Shape(l);
	}
	return SpriteLoop(l, false);
}

/* ---- a line ---- */
static CODE void Paint(const struct DrawLine* l, uint16_t* out, unsigned found) {
	for (int w = 0, start = 0; w < windows; ++w) {
		int end = window[w].end;
		uint8_t layers = window[w].layers;
		uint16_t back = l->target1Back && layers & 0x20 && l->effect >= BLEND_BRIGHTEN ? variant[0] : normal[0];
		for (int x = start; x < end; ++x) {
			out[x] = back;
		}
		for (int priority = 3; priority >= 0; --priority) {
			for (int n = 3; n >= 0; --n) {
				if (l->bg[n].on && l->bg[n].priority == priority && layers >> n & 1) {
					Ground(l, n, start, end, out, layers, false);
				}
			}
			if (found >> priority & 1 && layers & 0x10) {
				for (int x = start; x < end; ++x) {
					uint32_t p = sprites[x];
					if (p != FLAG_UNWRITTEN && p >> OFFSET_PRIORITY == (unsigned) priority) {
						out[x] = (p & VARIANT ? variant : normal)[p & 0x1FF];
					}
				}
			}
		}
		start = end;
	}
}

static CODE void PaintDeep(const struct DrawLine* l, uint16_t* out, unsigned found) {
	uint32_t a = l->a, b = l->b;
	for (int w = 0, start = 0; w < windows; ++w) {
		int end = window[w].end;
		uint8_t layers = window[w].layers;
		bool change = layers & 0x20 && l->effect >= BLEND_BRIGHTEN;
		uint32_t back = parts[0] | (l->target2Back ? SECOND : 0) | (l->target1Back && change ? CHANGE : 0);
		for (int x = start; x < end; ++x) {
			top[x] = back;
		}
		for (int priority = 3; priority >= 0; --priority) {
			for (int n = 3; n >= 0; --n) {
				if (l->bg[n].on && l->bg[n].priority == priority && layers >> n & 1) {
					Ground(l, n, start, end, out, layers, true);
				}
			}
			if (found >> priority & 1 && layers & 0x10) {
				uint32_t flags = l->target2Obj ? SECOND : 0;
				for (int x = start; x < end; ++x) {
					uint32_t p = sprites[x];
					if (p != FLAG_UNWRITTEN && p >> OFFSET_PRIORITY == (unsigned) priority) {
						under[x] = top[x];
						top[x] = parts[p & 0x1FF] | flags | (p & FLAG_TARGET_1 ? FIRST : 0) | (p & VARIANT || (change && p & FLAG_REBLEND) ? CHANGE : 0);
					}
				}
			}
		}
		start = end;
	}
	bool full = a + b > 16;
	for (int x = 0; x < WIDE; ++x) {
		uint32_t t = top[x];
		if (t & FIRST) {
			uint32_t u = under[x];
			if (u & SECOND) {
				t &= ~CHANGE;
				t = (t & PARTS) * a + (u & PARTS) * b;
				t >>= 4;
				if (UNLIKELY(full)) {
					if (t & 0x08000000) {
						t = (t & ~0x0FC00000) | 0x07C00000;
					}
					if (t & 0x0020) {
						t = (t & ~0x003F) | 0x001F;
					}
					if (t & 0x10000) {
						t = (t & ~0x1F800) | 0xF800;
					}
				}
			}
		}
		if (UNLIKELY(t & CHANGE)) {
			t &= PARTS;
			t |= t >> 16;
			out[x] = l->effect == BLEND_BRIGHTEN ? _brighten(t & 0xFFFF, l->b) : _darken(t & 0xFFFF, l->b);
			continue;
		}
		t &= PARTS;
		out[x] = t | t >> 16;
	}
}

static CODE void Line(const struct DrawLine* l) {
	if (l->same) {
		memcpy(l->out, l->same, WIDE * sizeof(mColor));
		return;
	}
	static FAST uint16_t row[WIDE];
	if (l->copies) {
		Fetch(&l->fresh);
		__atomic_store_n(&drawCopied, l->number, __ATOMIC_RELEASE);
	}
	windows = l->windows;
	for (int w = 0; w < windows; ++w) {
		window[w].end = l->window[w].end;
		window[w].layers = l->window[w].layers;
	}
	unsigned found = Sprites(l);
	bool deep = false;
	if (l->effect == BLEND_ALPHA) {
		for (int n = 0; n < 4; ++n) {
			deep |= l->bg[n].on && l->bg[n].target1;
		}
	}
	if (found && !deep && l->anyTarget2) {
		for (int x = 0; x < WIDE; ++x) {
			if (sprites[x] & FLAG_REBLEND && sprites[x] != FLAG_UNWRITTEN) {
				deep = true;
				break;
			}
		}
	}
	if (deep) {
		PaintDeep(l, row, found);
	} else {
		Paint(l, row, found);
	}
	memcpy(l->out, row, sizeof(row));
}

/* ---- the other core ----
 * A ring of lines. The program puts them in, the painter takes them out; it is woken for some at a time, since waking costs. */
#define RING 160                 /* a whole picture: the program does most of its work between two */
#define SOME 5
static SLOW struct DrawLine ring[RING];
static volatile bool painter, asleep;

#ifdef ESP_PLATFORM
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
static TaskHandle_t task;
#define PAUSE __asm__ volatile("nop; nop; nop; nop; nop; nop; nop; nop")
#define WAKE xTaskNotifyGive(task)
#define SLEEP ulTaskNotifyTake(pdTRUE, portMAX_DELAY)
#else
#include <pthread.h>
#include <semaphore.h>
#include <sched.h>
static sem_t bell;
#define PAUSE sched_yield()
#define WAKE sem_post(&bell)
#define SLEEP sem_wait(&bell)
#endif

static CODE void Painter(void* unused) {
	(void) unused;
	while (true) {
		unsigned next = drawDone;
		if (next == __atomic_load_n(&drawAsked, __ATOMIC_ACQUIRE)) {
			asleep = true;
			__atomic_thread_fence(__ATOMIC_SEQ_CST);
			if (next == __atomic_load_n(&drawAsked, __ATOMIC_ACQUIRE)) {
				SLEEP;
			}
			asleep = false;
			continue;
		}
		Line(&ring[next % RING]);
		__atomic_store_n(&drawDone, next + 1, __ATOMIC_RELEASE);
	}
}

#ifdef ESP_PLATFORM
void DrawStart(int core, int priority) {
	if (!painter) {
		painter = xTaskCreatePinnedToCore(Painter, "painter", 3072, NULL, priority, &task, core) == pdPASS;
	}
}
#else
static void* Thread(void* unused) {
	Painter(unused);
	return NULL;
}
void DrawStart(int core, int priority) {
	(void) core;
	(void) priority;
	pthread_t t;
	sem_init(&bell, 0, 0);
	painter = !pthread_create(&t, NULL, Thread, NULL);
}
#endif

static CODE void Ring(void) {
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	if (asleep) {
		asleep = false;
		WAKE;
	}
}

CODE void DrawCopied(void) {
	Ring();
	while (drawCopy != __atomic_load_n(&drawCopied, __ATOMIC_ACQUIRE)) {
		PAUSE;
	}
}

CODE void DrawSettle(void) {
	if (drawAsked != __atomic_load_n(&drawDone, __ATOMIC_ACQUIRE)) {
		Ring();
		while (drawAsked != __atomic_load_n(&drawDone, __ATOMIC_ACQUIRE)) {
			PAUSE;
		}
	}
}

static CODE struct DrawLine* Next(void) {
	unsigned next = drawAsked;
	if (next - __atomic_load_n(&drawDone, __ATOMIC_ACQUIRE) >= RING - 1) {
		Ring();
		while (next - __atomic_load_n(&drawDone, __ATOMIC_ACQUIRE) >= RING - 1) {
			PAUSE;
		}
	}
	return &ring[next % RING];
}

static CODE void Ask(struct DrawLine* l, int y) {
	if (!painter) {
		Line(l);
		return;
	}
	unsigned next = drawAsked + 1;
	__atomic_store_n(&drawAsked, next, __ATOMIC_RELEASE);
	if (next - drawDone >= SOME || y == GBA_VIDEO_VERTICAL_PIXELS - 1) {
		Ring();
	}
}

/* Two pictures in turn: a line that has not changed is taken over from the one before. */
const mColor* drawBefore;
void DrawSame(int y, mColor* row) {
	if (drawBefore) {
		struct DrawLine* l = Next();
		l->copies = false;
		l->out = row;
		l->same = drawBefore + (size_t) y * GBA_VIDEO_HORIZONTAL_PIXELS;
		Ask(l, y);
	}
}

unsigned DrawMark(void) {
	return drawAsked;
}
bool DrawReached(unsigned mark, bool wait) {
	if ((int) (__atomic_load_n(&drawDone, __ATOMIC_ACQUIRE) - mark) >= 0) {
		return true;
	}
	if (wait) {
		Ring();
		while ((int) (__atomic_load_n(&drawDone, __ATOMIC_ACQUIRE) - mark) < 0) {
			PAUSE;
		}
	}
	return wait;
}

bool DrawTake(struct GBAVideoSoftwareRenderer* r, int y, mColor* row) {
	if (r->stereo) {
		return false;
	}
	bool grain = r->mosaic, anyTarget2 = r->target2Bd;
	int mode = GBARegisterDISPCNTGetMode(r->dispcnt);
	struct DrawLine* l = Next();
	unsigned next = drawAsked;
	l->same = NULL;
	for (int n = 0; n < 4; ++n) {
		const struct GBAVideoSoftwareBackground* b = &r->bg[n];
		struct DrawGround* g = &l->bg[n];
		anyTarget2 |= b->target2 && b->enabled;
		g->on = b->enabled == ENABLED_MAX && (mode == 0 || (mode == 1 && n < 3) || (mode == 2 && n > 1) || (mode > 2 && mode < 6 && n == 2));
		if (!g->on) {
			continue;
		}
		if (b->mosaic && grain) {
			return false;
		}
		g->sx = b->sx;
		g->sy = b->sy;
		g->dx = b->dx;
		g->dy = b->dy;
		g->x = b->x - b->offsetX;
		g->y = b->y - b->offsetY;
		g->chars = b->charBase;
		g->map = b->screenBase;
		g->priority = b->priority;
		g->size = b->size;
		g->colors256 = b->multipalette;
		g->overflow = b->overflow;
		g->target1 = b->target1;
		g->target2 = b->target2;
	}
	static FAST bool anyGrain;
	if (drawFresh.oam) {
		anyGrain = false;
		for (int i = 0; i < 128; ++i) {
			anyGrain |= r->d.oam->obj[i].a & 0x1000;
		}
	}
	if (GBARegisterDISPCNTIsObjEnable(r->dispcnt)) {
		if (anyGrain && grain & 0xFF00) {
			return false;
		}
	}
	l->copies = drawFresh.oam || drawFresh.colors || drawFresh.vram[0] || drawFresh.vram[1] || drawFresh.vram[2];
	if (l->copies) {
		source = r;
		l->fresh = drawFresh;
		l->number = next + 1;
		drawCopy = next + 1;
		memset(&drawFresh, 0, sizeof(drawFresh));
	}
	l->out = row;
	l->control = r->dispcnt;
	l->inside = r->objwin.packed & 0x3F;
	l->y = y;
	l->effect = r->blendEffect;
	l->a = r->blda;
	l->b = r->blendEffect >= BLEND_BRIGHTEN ? r->bldy : r->bldb;
	l->target1Obj = r->target1Obj;
	l->target2Obj = r->target2Obj;
	l->target1Back = r->target1Bd;
	l->target2Back = r->target2Bd;
	l->anyTarget2 = anyTarget2;
	l->windows = r->nWindows;
	for (int w = 0; w < r->nWindows; ++w) {
		l->window[w].end = r->windows[w].endX;
		l->window[w].layers = (r->windows[w].control.packed & 0x3F) | (r->windows[w].control.priority > r->objwin.priority ? OUTSIDE : 0);
	}
	Ask(l, y);
	return true;
}
