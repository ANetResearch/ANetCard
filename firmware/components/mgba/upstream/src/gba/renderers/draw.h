/* The picture of the Game Boy Advance for the ESP32-S3, one line at a time. See draw.c.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef ANETCARD_DRAW_H
#define ANETCARD_DRAW_H
#include <mgba/internal/gba/renderers/video-software.h>

struct DrawGround {
	int32_t sx, sy;
	int16_t dx, dy;
	uint16_t x, y;
	uint32_t chars, map;
	uint8_t priority, size;
	bool colors256, overflow, target1, target2, on;
};
struct DrawFresh {       /* what the program has changed since the line before: pages of 1 KB, rows of 16 colours, OAM */
	uint32_t vram[3], colors;
	bool oam;
};
struct DrawLine {        /* all a line depends on, besides VRAM, OAM and the palettes */
	struct DrawFresh fresh;
	unsigned number;
	mColor* out;
	const mColor* same;    /* only to be copied from there */
	struct DrawGround bg[4];
	uint16_t control;      /* DISPCNT */
	uint8_t y, effect, a, b;
	uint8_t windows, inside;      /* inside: the layers within the window of sprites */
	bool target1Obj, target2Obj, target1Back, target2Back, anyTarget2, copies;
	struct { uint8_t end, layers; } window[MAX_WINDOW];
};

/* Lines are numbered through. drawCopy: the last one that brings changes of VRAM, OAM or palettes to the painter's own copy of them. */
extern volatile unsigned drawAsked, drawDone, drawCopied, drawCopy;
extern struct DrawFresh drawFresh;

bool DrawTake(struct GBAVideoSoftwareRenderer* renderer, int y, mColor* row);
extern const mColor* drawBefore;             /* the picture before, 240 wide, if two are used in turn */
void DrawSame(int y, mColor* row);
unsigned DrawMark(void);                     /* everything asked for until now … */
bool DrawReached(unsigned mark, bool wait);  /* … is drawn */
void DrawStart(int core, int priority);      /* lines are drawn by a task of their own from now on */
void DrawSettle(void);                       /* waits until every line asked for is drawn */
void DrawCopied(void);
void DrawAll(void);                          /* everything has changed */
/* before VRAM, OAM or a palette changes: the changes before must have been fetched */
#define DRAW_SETTLE do { \
		if (drawCopy != drawCopied) { \
			DrawCopied(); \
		} \
	} while (0)
#define DRAW_ALL DrawAll()
#endif
