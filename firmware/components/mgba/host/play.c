/* Plays a cartridge on a computer with the code of the card: play GAME FRAMES [frame:keys …]
 * Checks that a moment that is kept and gone back to leads to the same pictures, writes the last picture, and says how the sound was.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#include "cart.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint64_t Hash(const uint16_t* p, int n) { uint64_t h = 14695981039346656037ULL; while (n--) h = (h ^ *p++) * 1099511628211ULL; return h; }
static void Progress(void* x, size_t done, size_t all) { if (done == all) printf("unpacked %zu bytes\n", all); }
int main(int n, char** v) {
    const CartOptions o = {.pages = getenv("PAGES") ? atoi(getenv("PAGES")) : 72, .sound_rate = 16000};
    char path[512]; snprintf(path, sizeof path, "%s", v[1]);
    Cart* c; CartResult r = CartOpen(path, &o, &c);
    if (r == kCartUnpack) { snprintf(path, sizeof path, "%s.gba", v[1]); if (!CartUnpack(v[1], path, Progress, NULL)) { printf("cannot unpack\n"); return 1; } r = CartOpen(path, &o, &c); }
    if (r != kCartOk) { printf("result %d\n", r); return 1; }
    int w, h; CartSize(c, &w, &h);
    printf("%s, %s, %dx%d, %.1f us a picture\n", CartTitle(c), CartAdvance(c) ? "Advance" : "Game Boy", w, h, CartPeriodUs(c));
    const int frames = atoi(v[2]); int k = 3, made = 0, loud = 0, missed = 0, saves = 0; unsigned keys = 0; uint64_t after[2][60] = {0};
    static uint16_t last[240 * 160];
    for (int pass = 0; pass < 2; ++pass) {
        for (int f = pass ? frames - 59 : 1; f <= frames; ++f) {
            while (k < n) { int at; unsigned x; if (sscanf(v[k], "%d:%x", &at, &x) == 2 && at <= f) { keys = x; ++k; } else break; }
            if (f == frames - 59 && !pass) { if (!CartKeep(c, "moment.state")) printf("cannot keep\n"); }
            const bool draw = f > frames - 60 || (getenv("SKIP") ? f % atoi(getenv("SKIP")) == 0 : f % 3);
            CartFrame(c, keys, draw);
            const uint16_t* p = CartPicture(c, f > frames - 60);
            if (draw && !p) ++missed;
            if (p) memcpy(last, p, w * h * 2);
            if (f > frames - 60) after[pass][f - frames + 59] = p ? Hash(p, w * h) : 1;
            int16_t s[800]; const int m = CartSound(c, s, 800); made += m; for (int i = 0; i < m; ++i) if (abs(s[i]) > loud) loud = abs(s[i]);
            if (CartSaveDue(c)) { void* q; const size_t z = CartSaveCopy(c, &q); printf("saved at %d: %zu bytes\n", f, z); free(q); ++saves; }
        }
        if (!pass) { printf("%.1f samples a picture, loudest %d, pictures not given %d, saves %d, pages read %d\n", (double) made / frames, loud, missed, saves, CartPagesRead(c)); if (!CartGoBack(c, "moment.state")) printf("cannot go back\n"); }
    }
    int same = 0; for (int i = 0; i < 60; ++i) same += after[0][i] == after[1][i];
    printf("after going back %d of 60 pictures are the same\n", same);
    FILE* f = fopen(getenv("OUT") ? getenv("OUT") : "last.ppm", "wb"); fprintf(f, "P6 %d %d 255\n", w, h); for (int i = 0; i < w * h; ++i) { const unsigned q = last[i]; const unsigned char b[3] = {(q >> 11) << 3, (q >> 5 & 63) << 2, (q & 31) << 3}; fwrite(b, 1, 3, f); } fclose(f);
    CartClose(c);
    return same < 55;
}
