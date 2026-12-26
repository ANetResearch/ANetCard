/* See cart.h.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "cart.h"

#include <mgba/core/config.h>
#include <mgba/core/core.h>
#include <mgba/core/interface.h>
#include <mgba/core/log.h>
#include <mgba/core/serialize.h>
#include <mgba/internal/gb/gb.h>
#include <mgba/internal/gba/gba.h>
#include <mgba-util/audio-buffer.h>
#include <mgba-util/memory.h>
#include <mgba-util/vfs.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "arm/translate.h"
#include "gba/pages.h"
#include "gba/renderers/draw.h"
#include "unpack.h"

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
static void* Take(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM); }
static size_t Largest(void) { return heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM); }
#else
static void* Take(size_t n) { return malloc(n); }
static size_t Largest(void) { return 4 << 20; }
#endif

struct Cart {
    struct mRumble rumble;           /* first of the two, so that the callbacks find the cart */
    struct mRotationSource rotation;
    struct mCore* core;
    CartOptions options;
    struct mCoreCallbacks callbacks;
    char title[20];
    uint16_t* picture[2];
    unsigned mark[2];
    int now, given, width, height;   /* now: the picture painted last; given: the one handed out */
    uint32_t painted, handed;
    bool advance, due, shaking;
    void* rom;                       /* a small game lies here */
    float tilt[3];
    /* from the rate of the game to that of the card: an average over the time of each sample */
    uint32_t phase, step;
    int32_t sum, count;
};

static void Quiet(struct mLogger* logger, int category, enum mLogLevel level, const char* format, va_list args) {}
static struct mLogger quiet = {.log = Quiet};

static void Saved(void* context) { ((Cart*) context)->due = true; }
static void Rumble(struct mRumble* r, bool on, uint32_t since) {
    Cart* c = (Cart*) r;
    if (on != c->shaking && c->options.rumble) c->options.rumble(c->options.context, on);
    c->shaking = on;
}
static Cart* Of(struct mRotationSource* r) { return (Cart*) ((char*) r - offsetof(Cart, rotation)); }
static void Sample(struct mRotationSource* r) { Cart* c = Of(r); if (c->options.tilt) c->options.tilt(c->options.context, &c->tilt[0], &c->tilt[1], &c->tilt[2]); }
static int32_t TiltX(struct mRotationSource* r) { return (int32_t) (Of(r)->tilt[0] * 1.6e9f); }
static int32_t TiltY(struct mRotationSource* r) { return (int32_t) (Of(r)->tilt[1] * 1.6e9f); }
static int32_t Turn(struct mRotationSource* r) { return (int32_t) (Of(r)->tilt[2] * 1.6e9f); }

/* A file as mGBA wants it, for reading a cartridge in pages: without a buffer of its own, a page comes in one go. */
struct Pages_ { struct VFile d; FILE* f; long size, at; const CartOptions* o; };
static bool FileClose(struct VFile* v) { FILE* f = ((struct Pages_*) v)->f; if (f) fclose(f); free(v); return true; }
static off_t FileSeek(struct VFile* v, off_t to, int whence) {
    struct Pages_* p = (struct Pages_*) v;
    p->at = whence == SEEK_SET ? to : whence == SEEK_CUR ? p->at + to : p->size + to;
    return p->f && fseek(p->f, p->at, SEEK_SET) ? -1 : p->at;
}
static ssize_t FileRead(struct VFile* v, void* to, size_t n) {
    struct Pages_* p = (struct Pages_*) v;
    if (p->at + (long) n > p->size) n = p->at < p->size ? p->size - p->at : 0;
    if (p->f) n = fread(to, 1, n, p->f); else if (!p->o->read(p->o->context, p->at, to, n)) n = 0;
    p->at += n;
    return n;
}
static ssize_t FileSize(struct VFile* v) { return ((struct Pages_*) v)->size; }
static void FileUnmap(struct VFile* v, void* m, size_t n) {}
static struct VFile* FileOf(FILE* f, long size, const CartOptions* o) {
    struct Pages_* p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    if (f) setvbuf(f, NULL, _IONBF, 0);
    p->f = f; p->size = size; p->o = o;
    p->d.close = FileClose; p->d.seek = FileSeek; p->d.read = FileRead; p->d.size = FileSize; p->d.unmap = FileUnmap;
    return &p->d;
}

static void* ReadAll(const char* path, size_t* size, size_t most) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); const long n = ftell(f); fseek(f, 0, SEEK_SET);
    void* p = n > 0 && (size_t) n <= most ? Take(n) : NULL;
    if (p && fread(p, 1, n, f) != (size_t) n) { free(p); p = NULL; }
    fclose(f);
    *size = p ? n : 0;
    return p;
}

static bool SavePath(const char* path, char* out, size_t room) {
    const char* dot = strrchr(path, '.');
    const int n = dot ? (int) (dot - path) : (int) strlen(path);
    return snprintf(out, room, "%.*s.sav", n, path) < (int) room;
}

static CartResult Load(Cart* c, const char* path) {
    size_t size = 0;
    const char* dot = strrchr(path, '.');
    const bool away = c->options.read != NULL;
    FILE* f = away ? NULL : fopen(path, "rb");
    if (!f && !away) return kCartNoFile;
    struct ZipEntry zip;
    const bool packed = !away && dot && !strcasecmp(dot, ".zip");
    if (packed) {
        if (!ZipFind(f, &zip)) { fclose(f); return kCartUnknown; }
        size = zip.size;
        const char* inner = strrchr(zip.name, '.');
        c->advance = inner && !strcasecmp(inner, ".gba");
        if (size > Largest() / 4 * 3 || (c->advance && size > (3u << 20))) { fclose(f); return kCartUnpack; }
        c->rom = Take(size);
        const bool ok = c->rom && ZipToMemory(f, &zip, c->rom);
        fclose(f); f = NULL;
        if (!ok) return c->rom ? kCartUnknown : kCartNoMemory;
    } else {
        if (away) size = c->options.size; else { fseek(f, 0, SEEK_END); size = ftell(f); fseek(f, 0, SEEK_SET); }
        uint8_t head[0xB3] = {0};
        if (size < 0x150 || !(away ? c->options.read(c->options.context, 0, head, sizeof(head)) : fread(head, 1, sizeof(head), f) == sizeof(head))) { if (f) fclose(f); return kCartUnknown; }
        c->advance = head[0xB2] == 0x96 && !(dot && !strncasecmp(dot, ".gb", 3) && strcasecmp(dot, ".gba"));
        if (!c->advance) {
            if (size > (8u << 20)) { if (f) fclose(f); return kCartUnknown; }
            c->rom = Take(size);
            if (f) fseek(f, 0, SEEK_SET);
            const bool ok = c->rom && (away ? c->options.read(c->options.context, 0, c->rom, size) : fread(c->rom, 1, size, f) == size);
            if (f) fclose(f);
            f = NULL;
            if (!ok) return c->rom ? kCartUnknown : kCartNoMemory;
        }
    }
    struct VFile* whole = c->rom ? VFileFromConstMemory(c->rom, size) : NULL;
    if (whole) { c->core = mCoreFindVF(whole); if (!c->core) { whole->close(whole); return kCartUnknown; } }
    else if (!(c->core = mCoreCreate(mPLATFORM_GBA))) { if (f) fclose(f); return kCartNoMemory; }
    struct mCore* core = c->core;
    if (!core->init(core)) { c->core = NULL; if (f) fclose(f); if (whole) whole->close(whole); return kCartNoMemory; }
    c->advance = core->platform(core) == mPLATFORM_GBA;
    mCoreInitConfig(core, NULL);
    mCoreConfigSetValue(&core->config, "idleOptimization", "detect");
    mCoreConfigSetValue(&core->config, "sgb.borders", "0");
    /* the grey games in the colours of the card: warm paper to ink */
    static const int ink[4] = {0xEDE3D0, 0xB59F86, 0x6A5257, 0x211A22};
    for (int i = 0; i < 12; ++i) { char name[16], value[12]; snprintf(name, sizeof(name), "gb.pal[%d]", i); snprintf(value, sizeof(value), "%d", ink[i & 3]); mCoreConfigSetValue(&core->config, name, value); }
    const struct mCoreOptions o = {.useBios = false, .skipBios = true, .volume = 0x100, .audioBuffers = 1024};
    mCoreConfigLoadDefaults(&core->config, &o);
    mCoreLoadConfig(core);
    const unsigned w = c->advance ? 240 : 160, h = c->advance ? 160 : 144;      /* the frame of a Super Game Boy is left out */
    c->width = w; c->height = h;
    for (int i = 0; i < 2; ++i) {
        c->picture[i] = Take(w * h * 2);
        if (!c->picture[i]) { if (f) fclose(f); if (whole) whole->close(whole); return kCartNoMemory; }
        memset(c->picture[i], 0, w * h * 2);
    }
    core->setVideoBuffer(core, (mColor*) c->picture[0], w);
    if (whole) { if (!core->loadROM(core, whole)) return kCartUnknown; }
    else {
        struct VFile* v = FileOf(f, size, &c->options);
        if (!v) { if (f) fclose(f); return kCartNoMemory; }
        if (!PagesOpen(core->board, v, c->options.pages, Take, free)) return kCartNoMemory;
    }
    char save[272];
    size_t kept = 0;
    if (c->options.save) snprintf(save, sizeof(save), "%s", c->options.save);
    void* data = c->options.save || SavePath(path, save, sizeof(save)) ? ReadAll(save, &kept, 1 << 18) : NULL;
    struct VFile* v = VFileMemChunk(data, kept);
    free(data);
    if (!v || !core->loadSave(core, v)) return kCartNoMemory;
    c->rumble.setRumble = Rumble;
    core->setPeripheral(core, mPERIPH_RUMBLE, &c->rumble);
    if (c->options.tilt) {
        c->rotation = (struct mRotationSource) {.sample = Sample, .readTiltX = TiltX, .readTiltY = TiltY, .readGyroZ = Turn};
        core->setPeripheral(core, mPERIPH_ROTATION, &c->rotation);
    }
    c->callbacks.context = c;
    c->callbacks.savedataUpdated = Saved;
    core->addCoreCallbacks(core, &c->callbacks);
    core->setAudioBufferSize(core, 2048);
    core->reset(core);
    struct mGameInfo info;
    memset(&info, 0, sizeof(info));
    core->getGameInfo(core, &info);
    snprintf(c->title, sizeof(c->title), "%.17s", info.title);
    return kCartOk;
}

CartResult CartOpen(const char* path, const CartOptions* options, Cart** out) {
    mLogSetDefaultLogger(&quiet);
    *out = NULL;
    Cart* c = calloc(1, sizeof(Cart));
    if (!c) return kCartNoMemory;
    c->options = *options;
    const CartResult r = Load(c, path);
    if (r != kCartOk) { CartClose(c); return r; }
    if (c->advance) DrawStart(options->painter_core, options->painter_priority);
#ifdef TRANSLATE
    if (c->advance) TranslateStart((struct GBA*) c->core->board);      /* without the memory for it everything runs all the same, only slower */
#endif
    *out = c;
    return kCartOk;
}

void CartClose(Cart* c) {
    if (!c) return;
    DrawSettle();
    if (c->shaking && c->options.rumble) c->options.rumble(c->options.context, false);
#ifdef TRANSLATE
    TranslateStop();
#endif
    if (c->core) { mCoreConfigDeinit(&c->core->config); c->core->deinit(c->core); }
    drawBefore = NULL;
    free(c->picture[0]); free(c->picture[1]); free(c->rom); free(c);
}

bool CartAdvance(const Cart* c) { return c->advance; }
const char* CartTitle(const Cart* c) { return c->title; }
void CartSize(const Cart* c, int* w, int* h) { *w = c->width; *h = c->height; }
double CartPeriodUs(const Cart* c) { return 1e6 * c->core->frameCycles(c->core) / c->core->frequency(c->core); }
void CartReset(Cart* c) { DrawSettle(); c->core->reset(c->core); }
int CartPagesRead(const Cart* c) { return c->advance ? PagesFetched(&((struct GBA*) c->core->board)->memory) : 0; }

void CartTranslated(char* out, size_t room) {
    *out = 0;
#ifdef TRANSLATE
    const struct TranslateCount* t = &translateCount;
    snprintf(out, room, "%u/%u/%uK f%u,%u,%u d%u,%u,%u,%u,%u", (unsigned) t->ways, (unsigned) t->guest, (unsigned) t->bytes >> 10, (unsigned) t->flushes, (unsigned) t->forgotten, (unsigned) t->failed,
             (unsigned) t->doors[0], (unsigned) t->doors[1], (unsigned) t->doors[2], (unsigned) t->doors[3], (unsigned) t->doors[4]);
#endif
}

void CartFrame(Cart* c, unsigned keys, bool draw) {
    struct mCore* core = c->core;
    core->setKeys(core, keys);
#ifdef TRANSLATE
    if (c->advance) TranslateSearch((struct GBA*) core->board);
#endif
    if (c->advance) ((struct GBA*) core->board)->video.frameskipCounter = draw ? 0 : 1;
    else ((struct GB*) core->board)->video.frameskipCounter = draw ? 0 : 1;
    if (!draw) { core->runFrame(core); return; }
    const int to = c->painted ? 1 - c->now : c->now;
    core->setVideoBuffer(core, (mColor*) c->picture[to], c->width);
    if (c->advance) drawBefore = c->painted ? (const mColor*) c->picture[1 - to] : NULL;
    core->runFrame(core);
    if (c->advance) c->mark[to] = DrawMark();
    c->now = to;
    ++c->painted;
}

const uint16_t* CartPicture(Cart* c, bool wait) {
    if (!c->painted || c->handed == c->painted) return NULL;
    if (!c->advance || DrawReached(c->mark[c->now], wait)) { c->handed = c->painted; return c->picture[c->now]; }
    if (c->painted < 2 || c->handed == c->painted - 1) return NULL;
    DrawReached(c->mark[1 - c->now], true);      /* the one before: long since asked for */
    c->handed = c->painted - 1;
    return c->picture[1 - c->now];
}

void CartSoundRate(Cart* c, int rate) { c->options.sound_rate = rate; }
const uint16_t* CartNext(const Cart* c) { return c->picture[c->painted ? 1 - c->now : c->now]; }
bool CartTilts(const Cart* c) {
    if (c->advance) return ((struct GBA*) c->core->board)->memory.hw.devices & (HW_TILT | HW_GYRO);
    return ((struct GB*) c->core->board)->memory.mbcType == GB_MBC7;
}

int CartSound(Cart* c, int16_t* out, int most) {
    struct mAudioBuffer* b = c->core->getAudioBuffer(c->core);
    int16_t in[2 * 64];
    int made = 0;
    c->step = (uint32_t) ((uint64_t) c->options.sound_rate * 65536 / c->core->audioSampleRate(c->core));      /* a game may change it */
    while (made < most) {
        const int n = mAudioBufferRead(b, in, 64);
        if (n <= 0) break;
        for (int i = 0; i < n; ++i) {
            c->sum += in[2 * i] + in[2 * i + 1]; ++c->count;
            c->phase += c->step;
            if (c->phase >= 65536) {
                c->phase -= 65536;
                if (made < most) out[made++] = c->sum / (2 * c->count);
                c->sum = c->count = 0;
            }
        }
    }
    return made;
}

bool CartSaveDue(Cart* c) { const bool due = c->due; c->due = false; return due; }
size_t CartSaveCopy(Cart* c, void** out) { *out = NULL; return c->core->savedataClone(c->core, out); }

bool CartKeep(Cart* c, const char* path) {
    DrawSettle();
    struct VFile* v = VFileMemChunk(NULL, 0);
    if (!v) return false;
    bool ok = mCoreSaveStateNamed(c->core, v, SAVESTATE_RTC);
    if (ok) {
        const size_t n = v->size(v);
        void* p = v->map(v, n, MAP_READ);
        FILE* f = fopen(path, "wb");
        ok = f && fwrite(p, 1, n, f) == n;
        if (f) ok = !fclose(f) && ok;
        v->unmap(v, p, n);
    }
    v->close(v);
    return ok;
}
bool CartGoBackTo(Cart* c, const void* moment, size_t n) {
    DrawSettle();
    struct VFile* v = VFileFromConstMemory(moment, n);
    const bool ok = v && mCoreLoadStateNamed(c->core, v, SAVESTATE_RTC);
    if (v) v->close(v);
    return ok;
}
bool CartGoBack(Cart* c, const char* path) {
    size_t n = 0;
    void* p = ReadAll(path, &n, 2 << 20);
    const bool ok = p && CartGoBackTo(c, p, n);
    free(p);
    return ok;
}
