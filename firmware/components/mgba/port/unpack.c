/* See unpack.h. The table of contents at the end of the file is read, since the sizes in front of a file may be missing.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "unpack.h"
#include "cart.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#ifdef ESP_PLATFORM
#include <miniz.h>
#include <esp_heap_caps.h>
#include <esp_rom_crc.h>
#else
#include <zlib.h>
#endif

static uint32_t At(const uint8_t* p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }

bool ZipFind(FILE* f, struct ZipEntry* e) {
    enum { kTail = 1024 };
    uint8_t* b = malloc(kTail);
    if (!b) return false;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f), from = size > kTail ? size - kTail : 0;
    fseek(f, from, SEEK_SET);
    const int n = fread(b, 1, kTail, f);
    uint32_t dir = 0, files = 0;
    for (int i = n - 22; i >= 0; --i) if (At(b + i, 4) == 0x06054B50) { files = At(b + i + 10, 2); dir = At(b + i + 16, 4); break; }
    bool found = false;
    for (uint32_t k = 0; k < files && !found; ++k) {
        fseek(f, dir, SEEK_SET);
        if (fread(b, 1, 46, f) != 46 || At(b, 4) != 0x02014B50) break;
        const uint32_t name = At(b + 28, 2), room = name < sizeof(e->name) ? name : sizeof(e->name) - 1;
        e->method = At(b + 10, 2); e->crc = At(b + 16, 4); e->packed = At(b + 20, 4); e->size = At(b + 24, 4);
        const uint32_t head = At(b + 42, 4);
        dir += 46 + name + At(b + 30, 2) + At(b + 32, 2);
        if (fread(e->name, 1, room, f) != room) break;
        e->name[room] = 0;
        const char* dot = strrchr(e->name, '.');
        if (!dot || (strcasecmp(dot, ".gba") && strcasecmp(dot, ".gb") && strcasecmp(dot, ".gbc")) || (e->method != 0 && e->method != 8) || !e->size || e->size > (32u << 20)) continue;
        fseek(f, head, SEEK_SET);
        if (fread(b, 1, 30, f) != 30 || At(b, 4) != 0x04034B50) break;
        e->at = head + 30 + At(b + 26, 2) + At(b + 28, 2);
        found = true;
    }
    free(b);
    return found;
}

/* Unpacks in pieces of 32 KB, which is also how far back a packed file refers to itself. */
typedef bool (*Piece)(void* context, const uint8_t* data, size_t n);
static bool Unpack(FILE* f, const struct ZipEntry* e, Piece piece, void* context) {
    enum { kWindow = 32768, kIn = 4096 };
    uint8_t *window = malloc(kWindow), *in = malloc(kIn);
    bool ok = window && in;
    uint32_t left = e->packed, made = 0, crc = 0;
    fseek(f, e->at, SEEK_SET);
    if (ok && e->method == 0) {
        while (ok && left) { const size_t n = left < kWindow ? left : kWindow; ok = fread(window, 1, n, f) == n && piece(context, window, n); left -= n; made += n; }
        free(window); free(in);
        return ok && made == e->size;
    }
#ifdef ESP_PLATFORM
    tinfl_decompressor* d = ok ? malloc(sizeof(tinfl_decompressor)) : NULL;
    ok = ok && d;
    if (ok) tinfl_init(d);
    size_t have = 0, used = 0, at = 0;
    while (ok) {
        if (used == have && left) { have = fread(in, 1, left < kIn ? left : kIn, f); used = 0; left -= have; if (!have) { ok = false; break; } }
        size_t i = have - used, o = kWindow - at;
        const tinfl_status s = tinfl_decompress(d, in + used, &i, window, window + at, &o, left ? TINFL_FLAG_HAS_MORE_INPUT : 0);
        used += i; made += o; at += o;
        crc = esp_rom_crc32_le(crc, window + at - o, o);
        if (at == kWindow || s == TINFL_STATUS_DONE) { ok = !at || piece(context, window, at); at = 0; }
        if (s == TINFL_STATUS_DONE) break;
        if (s < 0 || (s == TINFL_STATUS_NEEDS_MORE_INPUT && !left && used == have) || made > e->size) ok = false;
    }
    free(d);
#else
    z_stream z = {0};
    ok = ok && inflateInit2(&z, -15) == Z_OK;
    while (ok) {
        if (!z.avail_in && left) { z.avail_in = fread(in, 1, left < kIn ? left : kIn, f); z.next_in = in; left -= z.avail_in; }
        z.next_out = window; z.avail_out = kWindow;
        int s;
        do { s = inflate(&z, Z_NO_FLUSH); if (s == Z_OK && !z.avail_in && left) { z.avail_in = fread(in, 1, left < kIn ? left : kIn, f); z.next_in = in; left -= z.avail_in; } } while (s == Z_OK && z.avail_out);
        const size_t n = kWindow - z.avail_out;
        crc = crc32(crc, window, n); made += n;
        ok = (s == Z_OK || s == Z_STREAM_END) && piece(context, window, n);
        if (s == Z_STREAM_END) break;
    }
    inflateEnd(&z);
#endif
    free(window); free(in);
    return ok && made == e->size && crc == e->crc;
}

struct Memory { uint8_t* to; size_t left; };
static bool ToMemory(void* x, const uint8_t* d, size_t n) { struct Memory* m = x; if (n > m->left) return false; memcpy(m->to, d, n); m->to += n; m->left -= n; return true; }
bool ZipToMemory(FILE* f, const struct ZipEntry* e, void* to) { struct Memory m = {to, e->size}; return Unpack(f, e, ToMemory, &m); }

struct File { FILE* f; size_t done, all; void (*progress)(void*, size_t, size_t); void* context; };
static bool ToFile(void* x, const uint8_t* d, size_t n) {
    struct File* m = x;
    if (fwrite(d, 1, n, m->f) != n) return false;
    m->done += n;
    if (m->progress) m->progress(m->context, m->done, m->all);
    return true;
}
bool CartUnpack(const char* zip, const char* to, void (*progress)(void*, size_t, size_t), void* context) {
    FILE* f = fopen(zip, "rb");
    struct ZipEntry e;
    bool ok = f && ZipFind(f, &e);
    if (ok) {
        char part[272];
        snprintf(part, sizeof(part), "%s.part", to);
        struct File m = {fopen(part, "wb"), 0, e.size, progress, context};
        ok = m.f && Unpack(f, &e, ToFile, &m);
        if (m.f) ok = !fclose(m.f) && ok;
        if (ok) { remove(to); ok = !rename(part, to); } else remove(part);
    }
    if (f) fclose(f);
    return ok;
}
