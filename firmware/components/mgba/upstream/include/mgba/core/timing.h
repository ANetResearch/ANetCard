/* Copyright (c) 2013-2016 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#ifndef M_CORE_TIMING
#define M_CORE_TIMING

#include <mgba-util/common.h>

CXX_GUARD_START

struct mTiming;
struct mTimingEvent {
	void* context;
	void (*callback)(struct mTiming*, void* context, uint32_t);
	const char* name;
	uint32_t when;
	unsigned priority;

	/* NULL: the program may notice this event, it happens in time. Otherwise it may wait until the program looks (mTimingCatchUp): it is then
	 * carried out as if it were its own time. The function says when at the latest, in cycles from masterCycles; INT_MAX: never. */
	int32_t (*patience)(const struct mTiming*, const struct mTimingEvent*);

	struct mTimingEvent* next;
};

struct mTiming {
	struct mTimingEvent* root;
	struct mTimingEvent* reroot;

	uint64_t globalCycles;
	uint32_t masterCycles;
	int32_t* relativeCycles;
	int32_t* nextEvent;
	bool busy;
};

void mTimingInit(struct mTiming* timing, int32_t* relativeCycles, int32_t* nextEvent);
void mTimingDeinit(struct mTiming* timing);

void mTimingClear(struct mTiming* timing);
void mTimingInterrupt(struct mTiming* timing);

void mTimingSchedule(struct mTiming* timing, struct mTimingEvent*, int32_t when);
void mTimingScheduleAbsolute(struct mTiming* timing, struct mTimingEvent*, int32_t when);
void mTimingDeschedule(struct mTiming* timing, struct mTimingEvent*);
bool mTimingIsScheduled(const struct mTiming* timing, const struct mTimingEvent*);

int32_t mTimingTick(struct mTiming* timing, int32_t cycles);

int32_t mTimingCurrentTime(const struct mTiming* timing);
uint64_t mTimingGlobalTime(const struct mTiming* timing);

int32_t mTimingNextEvent(struct mTiming* timing);
/* Events that waited happen now. For everything that reads or changes what they change. */
void mTimingCatchUp(struct mTiming* timing);
static inline bool mTimingBehind(const struct mTiming* timing) {
	const struct mTimingEvent* e = timing->root;
	return e && !timing->busy && (int32_t) (e->when - timing->masterCycles - *timing->relativeCycles) <= 0;
}
/* Something has changed that patience depends on */
void mTimingHurry(struct mTiming* timing);
int32_t mTimingUntil(const struct mTiming* timing, const struct mTimingEvent*);

CXX_GUARD_END

#endif
