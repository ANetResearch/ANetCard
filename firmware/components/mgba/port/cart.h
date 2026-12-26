/* A cartridge that is played: what the card needs of mGBA, and nothing of the card. The same file is tested on a computer (host/).
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct Cart Cart;
enum { kCartA = 1, kCartB = 2, kCartSelect = 4, kCartStart = 8, kCartRight = 16, kCartLeft = 32, kCartUp = 64, kCartDown = 128, kCartR = 256, kCartL = 512 };
typedef enum { kCartOk, kCartNoFile, kCartNoMemory, kCartUnknown, kCartUnpack } CartResult;      /* kCartUnpack: a packed game too large for the memory: CartUnpack() first */

typedef struct {
    int pages;                       /* most pages of 32 KB for a game that does not fit; fewer if the memory ends before */
    int sound_rate;                  /* of CartSound() */
    int painter_core, painter_priority;
    void (*rumble)(void* context, bool on);
    void (*tilt)(void* context, float* x, float* y, float* turn);      /* how the card is held, -1 … 1, and how fast it is turned */
    void* context;
    const char* save;                /* NULL: beside the game, with the ending .sav */
    /* for tests: the game comes from somewhere else than a file; `path` is only its name then */
    bool (*read)(void* context, uint32_t at, void* to, size_t n);
    uint32_t size;
} CartOptions;

CartResult CartOpen(const char* path, const CartOptions* options, Cart** out);
void CartClose(Cart* cart);          /* the save must have been written before */
bool CartAdvance(const Cart* cart);  /* made for the Game Boy Advance */
const char* CartTitle(const Cart* cart);
void CartSize(const Cart* cart, int* width, int* height);

/* One picture further. With draw = false nothing is painted: the game catches up. */
void CartFrame(Cart* cart, unsigned keys, bool draw);
/* The newest picture that is finished, or NULL if it has been given out before. Its rows are `*width` apart. */
const uint16_t* CartPicture(Cart* cart, bool wait);
void CartSoundRate(Cart* cart, int rate);                /* a little more or less keeps step with the speaker */
int CartSound(Cart* cart, int16_t* mono, int most);      /* what has sounded since */
const uint16_t* CartNext(const Cart* cart);              /* where the next picture is painted: nobody may be reading there */
double CartPeriodUs(const Cart* cart);

/* The save. CartSaveDue() is true once after the game has saved; CartSaveCopy() gives a copy to be freed. */
bool CartSaveDue(Cart* cart);
size_t CartSaveCopy(Cart* cart, void** out);
bool CartKeep(Cart* cart, const char* path);             /* the moment, to go on there later */
bool CartGoBack(Cart* cart, const char* path);
bool CartGoBackTo(Cart* cart, const void* moment, size_t size);
void CartReset(Cart* cart);
bool CartTilts(const Cart* cart);                        /* a cartridge with a motion sensor */
int CartPagesRead(const Cart* cart);
void CartTranslated(char* out, size_t room);             /* what has been translated into programs of this chip, for a report */

/* Packed games: writes the first game inside to a file. */
bool CartUnpack(const char* zip, const char* to, void (*progress)(void*, size_t done, size_t all), void* context);
#ifdef __cplusplus
}
#endif
