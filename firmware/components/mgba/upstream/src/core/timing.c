/* Copyright (c) 2013-2016 Jeffrey Pfau
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include <mgba/core/timing.h>

void mTimingInit(struct mTiming* timing, int32_t* relativeCycles, int32_t* nextEvent) {
	timing->root = NULL;
	timing->reroot = NULL;
	timing->globalCycles = 0;
	timing->masterCycles = 0;
	timing->relativeCycles = relativeCycles;
	timing->nextEvent = nextEvent;
	timing->busy = false;
}

void mTimingDeinit(struct mTiming* timing) {
	UNUSED(timing);
}

void mTimingClear(struct mTiming* timing) {
	timing->root = NULL;
	timing->reroot = NULL;
	timing->globalCycles = 0;
	timing->masterCycles = 0;
}

void mTimingInterrupt(struct mTiming* timing) {
	if (!timing->root) {
		return;
	}
	timing->reroot = timing->root;
	timing->root = NULL;
}

void mTimingSchedule(struct mTiming* timing, struct mTimingEvent* event, int32_t when) {
	int32_t nextEvent = when + *timing->relativeCycles;
	event->when = nextEvent + timing->masterCycles;
	if (nextEvent < *timing->nextEvent && !event->patience) {
		*timing->nextEvent = nextEvent;
	}
	struct mTimingEvent** previous;
	struct mTimingEvent* next;
	if (timing->reroot) {
		previous = &timing->reroot;
		next = timing->reroot;
	} else {
		previous = &timing->root;
		next = timing->root;
	}

	unsigned priority = event->priority;
	while (next) {
		int32_t nextWhen = next->when - timing->masterCycles;
		if (nextWhen > nextEvent || (nextWhen == nextEvent && next->priority > priority)) {
			break;
		}
		previous = &next->next;
		next = next->next;
	}
	event->next = next;
	*previous = event;
}

void mTimingScheduleAbsolute(struct mTiming* timing, struct mTimingEvent* event, int32_t when) {
	mTimingSchedule(timing, event, when - mTimingCurrentTime(timing));
}

void mTimingDeschedule(struct mTiming* timing, struct mTimingEvent* event) {
	struct mTimingEvent** previous;
	struct mTimingEvent* next;
	if (timing->reroot) {
		previous = &timing->reroot;
		next = timing->reroot;
	} else {
		previous = &timing->root;
		next = timing->root;
	}

	while (next) {
		if (next == event) {
			*previous = next->next;
			return;
		}
		previous = &next->next;
		next = next->next;
	}
}

bool mTimingIsScheduled(const struct mTiming* timing, const struct mTimingEvent* event) {
	const struct mTimingEvent* next = timing->root;
	if (!next) {
		next = timing->reroot;
	}
	while (next) {
		if (next == event) {
			return true;
		}
		next = next->next;
	}
	return false;
}

/* The first event that does not wait any longer, from masterCycles */
static int32_t Latest(const struct mTiming* timing) {
	int32_t least = INT_MAX;
	for (const struct mTimingEvent* e = timing->root; e; e = e->next) {
		const int32_t when = e->when - timing->masterCycles;
		if (when >= least) {
			break;
		}
		const int32_t latest = e->patience ? e->patience(timing, e) : when;
		if (latest < least) {
			least = latest;
		}
	}
	return least;
}

static void Happen(struct mTiming* timing, struct mTimingEvent* e, int32_t late) {
	if (e->patience) {
		const uint32_t now = timing->masterCycles;
		timing->masterCycles = e->when - *timing->relativeCycles;
		e->callback(timing, e->context, 0);
		timing->masterCycles = now;
	} else {
		e->callback(timing, e->context, late);
	}
}

void mTimingCatchUp(struct mTiming* timing) {
	timing->busy = true;
	timing->masterCycles += *timing->relativeCycles;
	*timing->nextEvent -= *timing->relativeCycles;
	*timing->relativeCycles = 0;
	const int32_t before = *timing->nextEvent;
	while (timing->root) {
		struct mTimingEvent* next = timing->root;
		const int32_t late = timing->masterCycles - next->when;
		if (late < 0) {
			break;
		}
		timing->root = next->next;
		Happen(timing, next, late);
	}
	timing->busy = false;
	*timing->nextEvent = before;
	mTimingHurry(timing);
}

void mTimingHurry(struct mTiming* timing) {
	if (timing->busy) {
		return;
	}
	const int32_t latest = Latest(timing);
	if (latest < *timing->nextEvent) {
		*timing->nextEvent = latest;
	}
}

int32_t mTimingTick(struct mTiming* timing, int32_t cycles) {
	timing->masterCycles += cycles;
#ifdef ENABLE_DEBUGGERS
	timing->globalCycles += cycles;
#endif
	timing->busy = true;
	while (timing->root) {
		struct mTimingEvent* next = timing->root;
		int32_t nextWhen = next->when - timing->masterCycles;      /* a transfer moves it on (dma.c) */
		if (nextWhen > 0) {
			timing->busy = false;
			return Latest(timing);
		}
		timing->root = next->next;
		Happen(timing, next, -nextWhen);
	}
	timing->busy = false;
	if (UNLIKELY(timing->reroot)) {
		timing->root = timing->reroot;
		timing->reroot = NULL;
		*timing->nextEvent = Latest(timing) - *timing->relativeCycles;
	}
	return *timing->nextEvent;
}

int32_t mTimingCurrentTime(const struct mTiming* timing) {
	return timing->masterCycles + *timing->relativeCycles;
}

uint64_t mTimingGlobalTime(const struct mTiming* timing) {
	return timing->globalCycles + *timing->relativeCycles;
}

int32_t mTimingNextEvent(struct mTiming* timing) {
	struct mTimingEvent* next = timing->root;
	if (!next) {
		return INT_MAX;
	}
	return next->when - timing->masterCycles - *timing->relativeCycles;
}

int32_t mTimingUntil(const struct mTiming* timing, const struct mTimingEvent* event) {
	return event->when - timing->masterCycles - *timing->relativeCycles;
}
