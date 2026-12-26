# Tools for the games, on a computer

The games know no hardware. The files in `src/` are the same on the card and here, where the checks of the compiler are switched on
(address and undefined behaviour). Needed: g++ 13 or newer, make; for `same.sh` also Node 22 and the source of the landing page.

| Tool | Use |
| --- | --- |
| `same.sh <small\|run\|quiet\|palace> [seeds]` | Plays a game of the landing page and its port side by side, by the player that plays by itself and with pressed keys, and compares every picture, sound, lamp and score. `PAGE` names the folder `launch/site/src/js/os` of the repository ANetCardPCB. A port is right when every line says `same`. |
| `build.sh <folder> look sounds arcade` | Builds the tools below into a folder. `DEFS="-DGAMES_WITH_EXTRA=1 -DGAMES_WITH_WEB=1"` takes all ten games. |
| `look <id> <seed> <out.ppm> <columns> <step>...` | A sheet of pictures of a game that plays itself. |
| `look <id> rounds <n>` | How far that player gets in n rounds, and which sounds were heard. |
| `arcade <out.ppm> <columns> <word>...` | The shelf, the title, pause and end, driven by a list of keys. |
| `sounds <folder>` | Every sound as a file. |

After a new text, run `tools/gen_font.py`: the typeface holds only the characters that the games use. After a change of the sounds of
the page, run `tools/gen_sounds.mjs`.
