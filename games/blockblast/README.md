# Block Blast

Fit the pieces on the 8×8 board, fill whole rows and columns to clear them, and keep going as long as there is room.

<img src="docs/shot.png" width="320" alt="A game of Block Blast in progress">

- Three pieces at a time, from 37 shapes (the small ones more often); a new set comes once all three are placed, and the game looks for one that can all go on the board.
- A cell for each block placed, 80 points a line, and a combo: clear lines on placements in a row (two without a clear are allowed) for 50 points times the combo on top.
- Where the piece will go is shown on the board (in red where it does not fit), and the lines it would clear shimmer.
- When none of the pieces fits: **PLUS DE PLACE**, your score, and OK to play again. The best score is kept.

## Controls

| Key | Action |
| --- | --- |
| 1 2 3 | Pick a piece (one that fits is picked for you) |
| Arrows | Move it |
| Shift Alpha x,n,t / e^x log / sin cos tan | Move it in the 8 directions (the 3×3 keys around ln) |
| OK or EXE | Place it |
| ⌫ | Put it back |
| Back or Home | Leave |

## Credits

Inspired by [Block Blast!](https://www.hungrystudio.com/) by Hungry Studio, not affiliated with it.

This is the owner's own Python game for the NumWorks (`python/`: `bblogic.py`, `bbgfx.py`, `blockblast.py`), written again in C for NumPlay: the same screen rectangle for rectangle (its colours, bevelled blocks, fonts, crown and combo banner), the same rules and the same keys. Its screen is 222 rows tall, as Python's: here it is shown in the middle of the calculator's 240.

- `tools/gen.py` decodes the Python's tables (the shapes, the palettes, the fonts and pictures as run lengths) into `src/data.h`; `tools/icon.py` draws `src/icon.png` with the game's own blocks.
- Only what changes is drawn. While nothing moves, the game sleeps in the calculator's event loop until a key is pressed; the animations run only while they last, 30 times a second at most.
- The best score is kept in `blockblast.sav`.

`make test` checks the rules, the scoring, the sets dealt and the save, plays it with random keys, checks that it sleeps, then draws scenes with the Python game and with this one and compares them pixel by pixel (`tests/screen.py`).

Build: `make` (needs `arm-none-eabi-gcc` and Node.js for nwlink).
