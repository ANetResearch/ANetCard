# mgba: cartridges of the Game Boy, Game Boy Color and Game Boy Advance

`upstream/` is the part of [mGBA](https://github.com/mgba-emu/mgba) (commit `40d1a94`, 2026-12-25) that computes a game, without its own
user interface. mGBA is written by Jeffrey Pfau and contributors and stands under the Mozilla Public License 2.0
(`upstream/LICENSE`); the files of this component stand under the same licence. `upstream/src/third-party/inih` is under the BSD licence.

No game is part of this repository. Play only games you own.

## What is different from mGBA

The ESP32-S3 has two cores of 240 MHz, 512 KB of fast memory and 8 MB of slow memory behind a cache. Everything below gives exactly the
pictures, sound and timing of mGBA (compared picture by picture over long runs with random keys).

| File | Purpose |
| --- | --- |
| `src/arm/run.c` | A processor core in one function: the registers in use stay in registers, the program is read through a page, and the choice between instructions takes two short steps. |
| `src/gba/renderers/draw.c` | A painter for the other core. Each line is noted with the registers that apply to it; the other core draws it from a copy of the picture memory of its own. |
| `src/gba/pages.c` | Games larger than the memory are read from the TF card in pages of 32 KB, the least recently used one makes room. |
| `src/gba/audio.c` | The sound is mixed at 32 kHz at most; the speaker of the card has 16 kHz. |
| `src/gba/{bios,gba,memory,video}.c`, `src/gba/renderers/video-software.c`, `src/arm/arm.c` | The places where the parts above are called. |

The changes are switched on by `ANETCARD_RUN`, `ANETCARD_DRAW` and `ANETCARD_SOUND`; without them the files behave as in mGBA.

`port/` connects it to the card: `cart.h` is all the firmware uses (open, one picture further, picture, sound, save, moments, packed files).

## On a computer

`host/play.c` plays a game with the code of the card, checks that going back to a kept moment leads to the same pictures, and writes the
last picture. `host/build.sh` builds it with gcc and zlib.
