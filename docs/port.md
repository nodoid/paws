# PAWS for the Oric-1 / Atmos

A port of Gilsoft's **Professional Adventure Writer** (1986) — the ZX Spectrum
adventure system — to the Oric-1 and Oric Atmos.

The interpreter is a re-implementation in C (cc65), but it is not a
re-invention: every table layout, pointer, opcode and text encoding is taken
from the Spectrum system, so a PAWS database compiled by the Spectrum version
(or by InPAWS) is read by this port with no conversion at all.

    PAWS database  $9300..$FFFF, 27904 bytes
    = identical bytes, wherever it is loaded

---

## 1. Why C and cc65

The Oric and the Spectrum are both 6502 machines with 48K of RAM, so the
database fits unchanged.  C with cc65 keeps the interpreter readable and makes
the pointer translation (`address - $9300`) explicit, which is the one thing
the port has to do differently: on the Oric the database cannot live at
`$9300` because the video RAM is at `$BB80`.

## 2. Memory map

| Address        | Contents                                   |
| -------------- | ------------------------------------------ |
| `$0501-$46FF`  | loaded program/data (editor and game)      |
| `$4700-$B3FF`  | PAWS database image, 27904 bytes           |
| `$B400-$B7FF`  | character set (ROM, must not be touched)   |
| `$B800-$BA7C`  | editor BSS                                 |
| `$BAC0-$BB7F`  | editor C stack, growing down from `$BB80`  |
| `$BB80-$BFDF`  | Oric TEXT screen, 40 x 28                  |

The game build keeps its BSS below the image and its `$0200` stack in the
free space below the TEXT screen.  The editor's extra process code does not
fit below the image, so its linker config puts BSS at `$B800` and uses a
192-byte stack at `$BAC0-$BB7F`; BSS is cleared by startup and is never loaded
from tape.

`$4700 + 27904 = $B400`: the image ends exactly where the character set
begins, and that is what fixes its address.  In TEXT mode the ULA fetches the
character shapes from `$B400-$B7FF`, so anything stored there is read as glyph
data — a database placed over it makes every character blank and the screen
stays black.  The image cannot go higher, and it cannot go lower without taking
the program's room, so the split above is forced; the build uses `-Os` (not
`-Osir`, which is 650 bytes bigger) to stay under `$4700`.

The image is the complete Spectrum layout
`$9300..$FFFF`: tables grow upwards from `$9300`, the graphics area ends at
`$FFD3`, and PAWS keeps its table pointers in `$FFD9..$FFFD`.

Every pointer stored inside the database is in Spectrum address space, so the
engine reads them through `bget()`:

    #define DB_BASE 0x4700u
    #define MAINS   0x9300u
    static unsigned bget(unsigned a) { return db[a - MAINS]; }

The image is never rewritten structurally, which is what keeps files
interchangeable with the Spectrum.

## 3. Database format

Verified against InPAWS 1.0 (`reference/upstream_inpaws`) and against a real
PAWS game tape:

* Header at `MAINTOP`: UDG 152 bytes at +0, shades 128 at +152, defaults at
  +281, attribute block at +311, counts at +324 (objects, locations, messages,
  system messages, processes, fonts), fonts pointer at +330, abbreviations at
  +332, data from +334.
* Attribute block: `16, ink, 17, paper, 18, flash, 19, bright, 20, inverse,
  21, over, border` — the `16..21` codes are PAWS' own attribute opcodes and
  are the signature the Spectrum editor looks for.
* Text is stored **complemented** (byte = character XOR `$FF`) and terminated
  by `$E0` (31 XOR `$FF`).  Inside a text, byte 7 is a hard line break (it is
  what PAWS writes for `^` in a source text); a literal `^` is `$5E`.
* The A17C tape carries the demonstration adventure as two saved blocks,
  `START A` from `$9300` and `START B` at `$FFCC`.  `tools/pawsample.py`
  joins them where their headers say they belong, which produces a genuine
  27904-byte image (`examples/paws-sample.dat`) that the engine runs without
  any conversion:

      I am on a small raft floating in open sea. The bright yellow sun is
      starting to burn my skin and ominous dark fins circle slowly in the
      clear blue water.
* Text tables are the texts followed by a table of pointers to them; the master
  pointer (e.g. `PTR_LOCALIDADES` = `$FFDD`) points at the pointer table.
* Connections: `(verb, destination)` pairs, `255` terminator, then the per
  location pointer table.
* Processes: condact byte streams (each entry ends `255`), a `255` end of
  entry list, a `(verb, noun, address)` index ending with `0,0,<end>`, then a
  table of process indices.
* Objects: initially-at bytes, noun/adjective pairs, then the weight byte with
  bit 6 = container, bit 7 = wearable.
* Graphics: data, index, `word(index), 255, 255`, then one attribute byte per
  location, ending at `$FFD3`.

`tools/mkdb.py` writes such an image and `tools/pawdb.py` reads one back; both
are used to check the engine without a Spectrum.

### Pointer table

The last 22 bytes of the image (`$FFD9-$FFEE`) are 11 words, then the graphics
pointers, then `MAINTOP`.  Addresses are Spectrum-stage addresses, which is why
the port translates every one of them:

| Address | Points at                      |
| ------- | ------------------------------- |
| `$FFD9` | processes                       |
| `$FFDB` | objects                         |
| `$FFDD` | locations                       |
| `$FFDF` | messages                        |
| `$FFE1` | system messages                 |
| `$FFE3` | connections                     |
| `$FFE5` | vocabulary                      |
| `$FFE7` | initially-at bytes              |
| `$FFE9` | object noun/adjective pairs     |
| `$FFEB` | object weights                  |
| `$FFED` | `FINDATOS` (condact data)       |
| `$FFEF` | graphics data (grows down)      |
| `$FFF1` | picture table (3 bytes + drawstring per location) |
| `$FFF3` | picture flags (one byte per location) |
| `$FFFD` | `MAINTOP`, always `$9300`       |

### Graphics commands

The editor's command set, with the size of each encoded command (from the
technical guide) and the opcode the editor's own encoder emits for it (from
`PAWOVR 3`, see the table below):

| Command      | Bytes | Note                                    |
| ------------ | ----- | --------------------------------------- |
| ABS MOVE     | 3     | coded as a PLOT with inverse and over set |
| PLOT         | 3     | sets the pixel at the end of the line   |
| REL MOVE     | 3     | offset from the current point           |
| LINE         | 3     | straight line from the current point    |
| FILL         | 3     | flood fill the area under the point     |
| SHADE        | 4     | one of the 16 shade patterns            |
| TEXT         | 4     | character code, placed in the grid cell |
| BLOCK        | 5     | rectangle of attribute squares          |
| INK / PAPER / FLASH / BRIGHT | 1 | state change             |
| INVERSE / OVER | 1   | state change                            |
| GOSUB        | 2     | draw another location's drawstring      |

The command *structure* is documented in InPAWS (`src/Graficos.cpp`, in its
commented-out reader), and `tools/drawstring.py` implements it.  A command
byte's low three bits give the class, and the class gives the argument count:

| `byte & 7` | arguments | encoded size | fits                       |
| ---------- | --------- | ------------ | -------------------------- |
| 0          | 2         | 3            | moves, plots, lines, fills |
| 1          | 2         | 3            | moves, plots, lines, fills |
| 2          | 2, 3 or 4 | 3, 4 or 5    | bit 4 set = 4 args (BLOCK); bit 5 set = 3 args (SHADE / TEXT); both = 3 |
| 3          | 1         | 2            | GOSUB                      |
| 4          | 3         | 4            | SHADE / TEXT               |
| 5, 6       | 0         | 1            | INK, PAPER, FLASH, BRIGHT, INVERSE, OVER |
| 7          | -         | -            | end of the drawstring      |

The sample database confirms the terminator rule: its (empty) picture is a
single `$07` at `$FFCC`, and `$07 & 7 == 7`.

Two more bits carry the editor's drawing flags: bit 3 and bit 4.  The editor's
routine at `$7C49` in `PAWOVR 3` composes them from its flag byte at `$5C91`
(`AND 01 -> 0x08`, bit 2 -> `0x10`, then `AND $18`), and the technical guide
says ABS MOVE is "a PLOT with Inverse and Over set on" — which matches the
`$18` the editor emits when it appends that command at `$796A`.  So both bits
set means inverse-and-over, but which of the two is which is not pinned down
here, and `tools/drawstring.py` prints them as `flag3` / `flag4` rather than
guessing.

Opcodes seen being emitted by the editor's own encoders in `PAWOVR 3`:

Opcode, and the command it must be, taken from the encoder that writes it:

| Opcode | Class | Encoder | Command                                        |
| ------ | ----- | ------- | ---------------------------------------------- |
| `$18`  | 0     | `$796A` | ABS MOVE — the guide's "PLOT with inverse and over set" |
| `$00/$08/$10/$18` | 0 | `$796E` | PLOT (`$796E` builds the opcode from the flag byte at `$7C49`) |
| `$19`  | 1     | `$7960` | REL MOVE — the same trick in relative form     |
| `$01/$09/$11/$19` | 1 | `$7992` | LINE (relative, honours the flags)           |
| `$02`  | 2     | `$79A2` | FILL (two arguments, no flag bits)             |
| `$12`  | 2     | `$7A2F` | BLOCK (bit 4 → four arguments, five bytes)     |
| `$22/$32` | 2  | `$79B0` | SHADE (bit 5 → three arguments), inverse bit kept |
| `$04`  | 4     | `$79FB` | TEXT (a character-set number is packed into bits 3-6) |
| `$03`  | 3     | `$7B60` | GOSUB (one argument: the location)             |
| `$05`, `$06` | 5, 6 | `$7A66`, `$7A57` | INK, PAPER — the prompts take a value 0-8 |
| `$85`, `$86` | 5, 6 | `$7A97`, `$7A8C` | FLASH, BRIGHT — the prompt is "Value (0,1" |
| —      | —     | `$7A9C`, `$7AA0` | INVERSE and OVER: toggles of the editor's flag byte, which write no bytes at all |

The two "move" opcodes are the elegant part: because over-and-inverse together
cancel out, encoding a move as a PLOT or LINE with both flags set makes it draw
nothing, which is exactly what a move should do.  That is also why the port's
renderer treats both flags as "do not draw" rather than as a colour effect.

Which of `$05`/`$06` is INK and which is PAPER is the one thing the encoders do
not say: both take a value in 0-8 (as INK and PAPER do, with 8 meaning "keep
the existing screen colour"), while `$85`/`$86` ask for 0 or 1, which is FLASH
and BRIGHT.  The renderer keeps the assumption in one place — class 5 = INK,
class 6 = PAPER — so it can be swapped in a line if a real picture says
otherwise.

Coordinates are character cells, not pixels: the editor turns the screen
position into a cell with `RRA` three times and `AND $1F` (`$7C14`), so x is
0-31 and y 0-23, and a Spectrum picture is 32x24 cells.

Assigning each class a name needs the editor's key tables walked handler by
handler, and both are now located:

* `$77DB` — 33 words, the key dispatcher (`SLA A` at `$7785` scales the key
  code, so the index is `code * 2`);
* `$7D61` — 21 bytes, the key scanner's map from a keyboard-matrix bit to a
  command code, `$FF` meaning "no command":

      02 06 FF 04 03 05 FF 00 01 07 FF 06 02 FF 04 05 03 FF 00 07 01

  The scanner is at `$7D1D` (reads `IN A,($F7)`), with a shifted variant at
  `$7D29` that ORs `$80` into the result.  Reading these two tables together
  against the handlers named above is what turns each class into a command
  name; the table in this section is the result.

## 4. What is 1:1

* The parser: vocabulary entries are 5-byte complemented words with a code and
  a type, matched exactly as PAWS matches them (`*` and `_` specials included).
* The condact set (opcodes 0..107) with the parameter counts from
  `PawCondacts.cpp`.
* Process semantics: process 0 (player input), process 1 (on describe,
  "AUTOD"), process 2 (on turn); entries matched on verb/noun with `1` (ANY)
  and `255` (NOWORD); `DONE`, `OK` and `NOTDONE` handling.
* Connections for movement, with the standard "you can't go that way" split for
  verbs below 14.
* Message, system message, object position and object weight tables.
* `RAMSAVE`/`RAMLOAD` and the save buffer layout (signature + flags + object
  positions), 520 bytes.
* Text output: word wrap, the `^`, `{n}` and abbreviation codes, and the
  `INK` (66) and `PAPER` (65) condacts.

## 5. What differs (deliberately)

| Spectrum PAWS              | Oric port                                   |
| -------------------------- | ------------------------------------------- |
| 32 x 24 screen, ZX colours | 40 x 28 Oric TEXT mode                      |
| 8 colours in ZX order      | same 8 colours mapped to Oric order         |
| `FLASH`/`BRIGHT`/`OVER`    | ignored (the Oric has no such attributes)   |
| pictures (vector drawstrings) | drawn full screen in HIRES by `src/pic.s`, then the text screen comes back; no Spectrum-style split screen |
| Editor + compiler          | a separate editor build; no table rebuild: edits are appended into the image's own free gap and the affected table pointer repointed |
| Tape blocks `A`/`B` split at `FINDATOS`/`INICIOGRAFICOS` | one block with the same 27904 bytes |
| `.dsk` with a Spectrum DOS | raw Microdisc sectors, see below            |

The screen is wider, so descriptions wrap at 40 columns instead of 32; the
text itself is unchanged.

### Pictures

The graphics area grows down from the top of memory, and its structure is
documented and implemented in the reader (`tools/pawdb.py`):

| Area                       | Contents                                        |
| -------------------------- | ----------------------------------------------- |
| location flags (`$FFF3`)   | one byte per picture; bit 7 = draw on arrival, bits 0-5 = start paper/ink |
| picture table (`$FFF1`)    | 3 bytes plus the drawstring, one entry per location |
| `$FFD9..$FFFD`             | the table pointers                              |

Drawing them is implemented in `src/pic.s` (see "Pictures: where the renderer
lives" below).  The bit layout is the one recovered from the editor's own
encoders and the table above; the sizes agree with the technical guide (ABS
MOVE / PLOT / REL MOVE / LINE / FILL are 3 bytes, SHADE and TEXT 4, BLOCK 5,
INK/PAPER/FLASH/BRIGHT 1, GOSUB 2) and a drawstring written by the editor is
drawn as it encodes it.

Three details are assumptions rather than recovered facts, each kept in one
place so it is easy to change:

* class 5 = INK and class 6 = PAPER (both take 0-8, while `$85`/`$86` ask for
  0 or 1 and are FLASH/BRIGHT).  Nothing depends on which is which: HIRES on
  the Oric has one ink and one paper and both are ignored;
* BLOCK's four arguments are taken as `x0, y0, x1, y1`; the renderer
  normalises the corners, so either order works;
* SHADE's third byte is the pattern.  It is read and ignored - the fill paints
  solid.

There is also a hardware difference to design around: a PAWS picture is a
256x192 bitmap drawn *behind* the text, and the Oric cannot mix its TEXT and
HIRES modes.  The port therefore draws the picture in HIRES, waits for a key,
and switches back to TEXT — a different presentation from the Spectrum's split
screen, not a copy of it.

On this port that needs one piece of bookkeeping, because the HIRES screen
lives where the database does:

| Region            | Use                                  |
| ----------------- | ------------------------------------ |
| `$A000-$BF3F`     | HIRES bitmap, 240x200 (8,000 bytes)  |
| `$4700-$B3FF`     | the database (27,904 bytes)          |

The overlap is `$A000-$B3FF` — the **top 5,120 bytes of the database**, not
all of it.  So a picture can be shown without reloading 27.9 KB: copy those
5,120 bytes, and the pages the stack lives in, into the database's own free
gap, switch to HIRES and draw, wait for a key, then copy them back and return
to TEXT.  That is what the port does; it costs a pause of a fraction of a
second, and `DB_LEN` does not have to change.

The display half of that is implemented (`src/hires.c`).  The ULA takes the
mode from a serial attribute byte rather than a register, so the switch is one
byte written into whichever screen the ULA is reading:

| Byte | Writing it to      | Effect                                  |
| ---- | ------------------ | ---------------------------------------- |
| `$1C`| a HIRES byte       | mode 4 (HIRES) from the next line        |
| `$18`| a HIRES byte       | mode 0 (TEXT) from the next frame        |

Where that byte can live matters.  The text cell `$BB80` is HIRES row 176, so
writing the switch there works only until the picture is cleared.  The port
therefore keeps row 199 unused and puts the mode attribute in its first byte
(`$BF18`), re-writing it after every clear; drawing refuses to touch row 199.

A HIRES byte carries **six pixels, not eight**: bits 0-5 are the pixels, bit 5
is leftmost, and bit 6 must be set or the ULA decodes the byte as a serial
attribute instead (it tests bits 6 and 5: both clear means attribute).  Blank
pixels are therefore `$40`, and a set pixel is `$40 | (1 << (5 - x % 6))`.
This is worth spelling out because getting it wrong fails silently: an earlier
version of this module wrote 8-bit bytes starting with `$80`, every one of
which became an attribute, and the "strip" in `build/hires3.png` was solid
blocks rather than the lines it claimed to be.

There is a second consequence: HIRES rows 128-159 are the character set at
`$B400-$B7FF`, and rows 174-199 are the text screen at `$BB80`.  A picture
destroys both.  The glyphs are recovered from the ROM (see below) and the text
screen is repainted afterwards, so the port does return to a working text
screen - it just cannot show text and picture at the same time.

`src/hires.c` keeps `hires_enter`, `hires_leave`, `hires_clear`, `hires_plot`,
`hires_pnt` (set, clear or invert one pixel) and a strip test as the host-side
reference for the mode switch and the 6-pixel byte; it refuses to plot above
row 128 because in its own tests there is nothing to restore those rows from.

### Pictures: where the renderer lives

The renderer is `src/pic.s`: hand-written 6502, 1,844 bytes of code and 93 of
BSS.  `src/draw.c` (2,772 bytes) plus `src/hires.c` (829) is the same renderer
in C, and it cannot be used here for two reasons: the game build has only
1,746 bytes left below the image, and, more fundamentally, the drawing has to
run with no C frame at all, because the C stack at `$B800-$BB7F` is part of the
bitmap while the picture is up.  `draw.c` stays as the host reference -
`tests/drawhost.c` links it against a 240x200 bitmap and `make test` checks it.
That test is what caught two silent failures a screenshot would not have shown
so quickly: a Bresenham loop that never advanced on vertical lines, and a flood
fill that never terminated because its parity trick meant pixels were never
marked.

Showing a picture therefore means moving the live parts of the bitmap area out
of the way first:

| Copied                      | Where it goes                            |
| --------------------------- | ---------------------------------------- |
| `$A000-$B3FF` (5,120 bytes) | `cbase`, 520 bytes past `PTR_FINDATOS`   |
| `$B800-$BBFF` (4 pages)     | `cbase + 5,120` - the C stack            |

Both blocks live in the database's own free gap, above the 520-byte position
buffer, so nothing has to be reloaded and the image is untouched.  The
drawstring is then read through the copy: a drawstring address at or above
`$A000` is translated to `cbase + addr - $A000`, which is why the picture data
can stay in place in the image while the bitmap covers it.

The character set is the one thing not copied.  Both ROMs hold the same 768
glyphs for codes 32-127, at `$FC78` on the Atmos and `$FC70` on the Oric-1, so
TEXT reads glyphs from the ROM while the picture is drawn and the RAM copy at
`$B500` is rewritten from the ROM before the screen goes back to TEXT.  Which
table is in use is decided by testing `$FC78`: it holds the blank space glyph
on the Atmos and the `'!'` glyph on the Oric-1.  Row 199 is never drawn on: it
holds the serial mode byte.  Neither are rows under 192 - a PAWS picture is 24
cells tall, 192 pixels, so nothing is lost.

**When it is drawn.**  `describe()` calls `pic_show()` before printing the
description, and flag 29 decides:

| flag 29 bit | Effect                                  |
| ----------- | --------------------------------------- |
| 5           | pictures off (`GRAPHIC 1`)              |
| 6           | draw on every visit (`GRAPHIC 2`)       |
| 7           | draw once more, then clear the bit      |

Without those bits the picture is drawn the first time a location is described.
"Drawn" is a 32-byte bitmap keyed on `location & 31`, because PAWS keeps no
per-location byte for it and 256 bits is what fits.

Condact 84 (`PICTURE`) draws its argument as a location - 255 means the current
one - and then clears the screen; condact 87 (`GRAPHIC`) sets flag 29 as the
guide describes (0 normal, 1 off, 2 on).  After drawing, the 6502 polls the
ROM's key variable (`$02DF`, bit 7 = a key is ready), copies the stack and the
slice back, leaves HIRES, and the description is printed from a clear screen.

**Requirements and limits.**

* the gap above `PTR_FINDATOS` must hold 520 bytes of position buffer plus
  9,216 bytes of copy.  The demo database has 26,970, and a compressed one has
  more, but a full image can have less; when it does not fit `pic_show()`
  returns 1 and nothing is drawn - the description simply appears.  Swapping
  the slice to disc instead is not implemented;
* the fill walks a run as bytes: the address and mask are worked out once at
  the run's start and then carried, the mask shifted right per pixel and the
  pointer advanced every six, so the expensive `/6` in `paddr` no longer runs
  per pixel.  The seed tests above and below still resolve their own
  addresses.  Measured on the emulated 50 Hz Atmos with a frame drawn by four
  `LINE`s around cells (4,4)-(20,16) and a `FILL` at (12,10): the same
  11,737-pixel picture finished by frame 1,200 before this and by frame 775
  after it - about 1.6 times faster, and the finished picture is pixel for
  pixel identical.  Fill is still the slowest thing the renderer does on a
  1 MHz machine; a picture that shades a large area takes seconds to appear;
* `GOSUB` recurses two levels, which covers the editor's single level;
* colours, `FLASH`/`BRIGHT` and the shade pattern are ignored, as above.

The resident editor has no room for the renderer, so `G` loads the `PAWS GRA`
overlay, which links `src/pic.s` and draws the picture through exactly the game
renderer.  `A` opens A17C's rubber-band drawing screen: the location's picture
is drawn in HIRES with a cross cursor, and `Q W E`, `A D` and `Z X C` move it,
`L` draws a line from the last anchor to the cursor and makes the cursor the
new anchor, `P` plots a point at the cursor, `R` moves without drawing and
`ENTER` ends the edit.  Everything drawn is recorded as ordinary commands
(`PLOT`, `LINE`, `REL MOVE`), buffered while the screen is up and then
appended to the free gap when the edit finishes; the picture's index entry is
pointed at the new copy and `FINDATOS` moves past it, so the result is a
normal drawstring that the game renderer draws and the Spectrum reads
unchanged.  A drawstring that would not fit, or a location with no picture
range, gives `No room in the gap` or `No picture`.  `S` reports the encoded
size, `C` sends the picture to the printer and `D` saves it as a `SCREEN$`-style
code block.  Because the picture occupies the screen that
holds the text screen and character set, the overlay links at a load address
whose BSS is below `$4700`, and the mode change settles for several frames
before the caller clears the screen - without both, the cursor was drawn into
the wrong memory and the display stayed in HIRES on return.

### The menu

PAWS opens on a title screen ("Professional Adventure Writer", the version
line, the Gilsoft notice, "Press any key for Main Menu") and then a two-level
menu.  Captured from Fuse with the A09C version: `build/fuse-title.png`,
`build/fuse-main-menu.png` and `build/fuse-extra-options.png`.

The main menu is one option a line, with the letter first:

    V - Vocabulary
    L - Locations
    C - Connections
    G - Graphics
    D - Default Colours
    M - Messages
    N - System
    O - Objects
    I - Initially At
    W - Words
    X - Weight
    P - Process Tables
    R - Response Table

    E - Extra Options

`E` opens the Extra Options page, which is where the non-editor work lives:

    T - Test Adventure
    F - Free Memory
    B - Background Colours

    Q - Characters
    K - Compress

    S - Save Database
    H - Verify Database
    J - Load Database

    A - Save Adventure
    U - Verify Adventure

    E - Extra Options

Both pages end with a bare `Option` prompt.  Spectrum PAWS reads the letter
and then waits for ENTER before doing anything; the Oric port accepts the
letter alone and swallows a following ENTER, so either habit works.  At
startup it empties the ROM's key buffer once, because the loader's `CLOAD` and
`RUN` keys would otherwise pick a page by themselves.

The Oric port mirrors this (`menu_main`, `menu_extra` and the two page
functions in `src/paw.c`): same letters and words, the same prompt and status
block on the bottom two rows: `Loc` and `Msg`
on row 26, and the same `Used`/`Free` byte counts as the `F` page on row 27
(row 0 is the top).  Walking down to fixed rows rather than printing straight
under the prompt keeps both menu pages aligned even though the main page has
two more options:

![The editor menu with the free-memory status line](images/editor-menu-status.png)

Each option opens a sub-menu with the operations from the technical guide:

| Option | Works on | Operations |
| ------ | -------- | ---------- |
| `V Vocabulary` | 7-byte word records | loaded as the `PAWS VOC` overlay: `I` insert, `D` delete (including process, object-word and connection cascade), `S` synonyms, `P (Type)` filtered print, `L (Type)` the same filtered list through the printer |
| `L Location Text` | location text table | `I Insert a Text`, `B Begin new Page`, `A Amend a Text` (multi-line), `P Print`, `L LPrint` |
| `M Messages` | message text table | `I Insert a Text`, `B Begin new Page`, `A Amend a Text`, `P Print`, `L LPrint` |
| `N System Messages` | system message table | `I Insert a Text`, `A Amend a Text`, `P Print`, `L LPrint` |
| `O Object Text` | object text table | `I Insert a Text`, `A Amend a Text`, `P Print`, `L LPrint` (adds the initially-at, word and weight entries too) |
| `C Connections` | `(verb, destination)` pairs | `A` (word/destination per line), `P Print`, `L LPrint` |
| `G Graphics` | drawstrings and pictures | loaded as the `PAWS GRA` overlay: `A` the A17C rubber-band drawing screen, `S` size, `P` draw through the real HIRES renderer, `C` printer copy, `D` save the screen |
| `D Default Colours` | per-picture paper/ink byte | `A` edit Paper/Ink, `P` list, `L LPrint` |
| `I Object Initially At` | one byte per object | `A`, `P Print`, `L LPrint` |
| `W Object Words` | noun/adjective pair per object | `A`, `P Print`, `L LPrint` |
| `X Object Weights` | weight/container/wearable byte | `A`, `P Print`, `L LPrint` |
| `P Process Tables` | process tables | `B` begins a null table, `S` selects a table, `A` retypes one entry, `P` lists it, `L LPrint`, `I` loads the `PAWS INS` overlay |
| `R Response Table` | process 0 only | `A`, `P Print`, `L LPrint`, `I`; no Begin/Select, because Response is fixed to table 0 |

Every sub-menu uses the main pages' layout: one option a line, a blank line,
then the same prompt.  Supported A17C options use their own labels, and every
sub-menu ends with `Z Main Menu`.  Every page, main and Extra included, acts on
the letter immediately; a following ENTER is swallowed so it cannot answer the
next field.  Every sub-menu also carries the bottom status
block, so the writer sees the location/message counts and the used/free bytes
everywhere:

`B Begin new Page` and `L LPrint` are A17C options kept on the pages that
have them.  The Oric has a single 48K bank, so a page cannot be a fresh 16K
sideways-RAM bank as it is on a 128K Spectrum.  Instead `B` closes the current
page at the current data end and gives the next page the rest of the free gap:
it allocates a null entry on the new page and drops straight into Amend,
exactly as A17C does, and later inserts append to the newest page.  Earlier
pages therefore stop growing at that point.  The header records this in the
image's unused `$FFD5-$FFD8`: `$FFD5` is a `$50` marker, `$FFD6/$FFD7` point
at the table of `(first location, first message)` pairs, and `$FFD8` is the
number of extra pages.  The table itself is copied into the free gap and
moves with `FINDATOS`, so it survives tape and disc saves, and 48K PAWS still
loads the image (it ignores those bytes).  A17C's 128K version has pages 0-7,
so the port allows up to eight pages in all; a further `B` on Locations
reports `Limit Reached`.  `B` on Messages needs a location page first,
otherwise it reports `Page not initialised`, and a message list can only open
the page its location page began and only the first time - the next message
page needs a new location page first.  Free Memory lists every page as
`Page N  Loc x  Msg y`.  `L LPrint` on the text pages and `L (Type)` in the
Vocabulary overlay send the same listing to the Oric parallel port instead of
the screen (see “The printer” below).

![The earlier resident Graphics page; Graphics is now the PAWS GRA overlay](images/graphics-menu.png)

![The Locations sub-menu](images/locations-menu.png)

![The Process sub-menu](images/process-menu.png)

Inserting a location: `L`, `I`, the text, then a blank line.  The status count
rises from 3 to 4 and the new entry appears in the listing:

![Inserting a location in the editor](images/insert-location.gif)

The Extra page also implements `B` (default ink/paper), `F` (used and free
bytes plus the counts), `H`/`U` (verify the image), `Q` (character sets),
`S`/`A`/`J` (save, save under the adventure name, and load the database - each
asking `T`ape or `D`isc) and `K` (reports whether the text is compressed).

How editing works is the one design decision worth spelling out.  PAWS rebuilds
its tables when a text grows; that compiler is a large piece of code and there
is no room for it here (and no free RAM to hold a second copy of the image).
The port instead writes the amended text into the image's own free gap -
between `PTR_FINDATOS` (`$FFED`) and the graphics area (`$FFEF`) - and repoints
the one word in the text table at it.  Nothing else moves, the saved file is
still the plain 27904-byte Spectrum image, and the replaced bytes stay behind
as unreferenced garbage (a PAWS database has them too, after editing).
`Free Memory` reads `FINDATOS` and the graphics start every time it is shown,
so it prints the bytes used (data end minus the image's `$9300` base) and the
gap as they are *now*: an insert moves the data end and shrinks the gap, and a
compacted image (`tools/compress.py`, which moves the data down and puts the
dictionary after it) shows the new, larger gap without a reload.
Vocabulary insert/delete are different:
the vocabulary is a fixed-stride table followed by the object tables, so they
shift those tables by 7 bytes and fix the four header pointers that follow
(`$FFE7`, `$FFE9`, `$FFEB`, `$FFED`).

Inserting an entry uses the same idea one step further.  A new location needs
four tables to grow (its text pointer table, the connection index, the picture
index and the picture colour byte), a new object needs four more (text
pointers, initially-at, noun/adjective pairs, weights), and a new message or
system message just its text table.  Rather than shifting the tables - which
would mean fixing every pointer stored inside the moved region - the sub-menu
writes the new text into the gap, copies the *whole small table* after it with
the extra entry, and points the header word (`$FFDB..$FFE1`, `$FFE3`,
`$FFF1`, `$FFF3`, `$FFE7..$FFEB`) at the copy.  A location's new picture is a
lone `$07` (an empty drawstring) and its colour byte is zero, so nothing is
lost and the tables still read as PAWS reads them.  The old table stays behind
as garbage; the free gap therefore shrinks by the text plus one table copy on
every insert, and `Free Memory` shows it.  The counts are updated in both
places PAWS keeps them (`MAINTOP+324..328` and `$FFF8..$FFFC`).

A process entry's condacts are variable-length, so retyping one writes the new
byte stream into the gap (one line per condact: the code, then its parameters,
with the parameter count from the packed `pn` table) and repoints that entry's
address word.  The entry index itself is untouched.  The Process page keeps
A17C's selected-table model: `B` appends a null table (the 255 end marker and
the 0,0,end entry) and copies the table-address array into the gap with the
new address appended, then selects it; `S n` selects an existing table; `A`
and `P` operate on that selected table.  `R` opens the same format with the
selection fixed to process 0 and without `B`/`S`.

The A17C `I Insert Verb Noun` operation is in the `PAWS INS` overlay.  The
Process/Response menu passes the selected table number in `$BAB0`, then loads
the module.  The module asks for Verb, Noun and the condacts, writes the new
condact stream into the free gap, rebuilds the selected four-byte entry table
with the new entry in `(verb, noun)` order, and repoints the process-address
array.  On exit it asks for `build/paws-editor-prog.tap` (the program-only
editor tape) and reloads the editor without touching the database.

Vocabulary is also an overlay: `V` loads `PAWS VOC`, which implements Insert,
Delete with the A17C object-word and connection cascade, `S Synonyms`,
`P (Type)` and `L (Type)` (the same list through the printer).  The editor tape and both overlay tapes are separate:

    build/paws-editor.tap       editor + database
    build/paws-editor-prog.tap  editor only, used to return from an overlay
    build/paws-insert.tap       PAWS INS: process entry insertion
    build/paws-vocab.tap        PAWS VOC: vocabulary
    build/paws-graph.tap        PAWS GRA: graphics

Vocabulary delete now performs all three A17C cascades on the last synonym:
process-table entries are removed in place, object-word references are nulled,
and movement entries for verbs below 14 are removed from connections.

Graphics is an overlay because it links the real `src/pic.s` renderer.  `P`
draws the selected picture through the same renderer as the game, waits for a
key and restores TEXT.  `A` is A17C's rubber-band drawing screen, also built
from `src/pic.s`: the picture is shown in HIRES with a cross cursor, the
`Q W E`/`A D`/`Z X C` block moves it, `L` draws a line from the last anchor
(which becomes the cursor), `P` plots a point and `R` moves without drawing.
The commands are buffered during the edit and appended to the free gap on
ENTER, then the picture index is repointed and `FINDATOS` moved past them, so
the stored format is unchanged.  `S` reports the byte size, `C` copies the
picture to the printer and `D` saves it to tape as one code block.

Limits that follow from this, rather than from missing code:

* `G` now draws through the `PAWS GRA` overlay and `A` is A17C's rubber-band
  screen; `D` saves the Oric HIRES bitmap (8000 bytes at `$A000`), which is the
  counterpart of a Spectrum `SCREEN$` but not the same 6912-byte file;
* `K` reports the compression state but the *rebuild* is done by
  `tools/compress.py`, not on the Oric: packing the data region and
  relocating every pointer is a compiler-sized job and the editor has 873
  bytes below `$4700` left (see “Text compression” under saving);
* every insert copies a table into the gap, so the gap is consumed faster than
  the text alone would suggest.

### The printer

`L LPrint` on the text pages, `P Print`/`L LPrint` on the byte tables and
`L (Type)` in the Vocabulary overlay all go through one sink in `src/text.c`:
while it is on, `print_str`/`out_char` build 40-column lines instead of using
the screen word wrap, and each line is sent with CR LF.  The editor's screen
clears, page pauses and key waits are skipped while printing, so the listing
is continuous.  Nothing about the database or the saved image changes.

The port driver is the Oric parallel port as the hardware wires it: the data
byte goes to VIA port A (`$0301`) and the strobe to port B bit 4 (`$0300`),
with DDRB bit 4 set as an output.  A printer takes the byte on the falling
edge.  There is no BUSY line on this port, so the driver waits about 600 loop
iterations after each byte instead of a handshake, and runs the pulse with
interrupts off because the ROM's keyboard scan also writes port B.  Entering
print mode first resets the strobe while PB4 is still an input, so a stale
high cannot produce a junk byte.

Graphics adds two options from A17C's page:

* `C` prints a screen copy.  The picture is still on screen, so it reads the
  HIRES bitmap (`$A000-$BF3F`, 40 bytes a row, six pixels a byte) and emits
  Epson ESC/P 8-pin graphics: `ESC * 0 30 0`, 30 bytes per band for 240 dots,
  25 bands of eight rows, then a form feed.  Each byte is one column of eight
  pixels, so this is a plain one-bit copy of the Oric display.
* `D` asks for a filename and saves the picture as one code block, start
  `$A000`, end `$BF3F`, 8000 bytes.  It is the Oric counterpart of a Spectrum
  `SCREEN$`: loadable back at `$A000`, but not the 6912-byte Spectrum file
  format.  The database and the tape layout are not touched.

Both were checked in Oricutron rather than on a printer.  `C` wrote all 25
well-formed `ESC *` bands and the form feed to `printer_out.txt`; raw bytes
need `printfilter = no` in `oricutron.cfg` (the default filter drops them).  `D`
captured with `PAWS_TAPEEMIT` gave four sync bytes, the `$24` header, start
`$A000`, end `$BF3F`, the typed name and exactly 8000 data bytes.  The ESC/P
sequence and the 600-iteration settle are the assumptions still unverified on
real hardware.

### Compaction stays on the host

The port's inserts deliberately leave the replaced tables and texts in the
gap, so after a long editing session the gap holds more dead bytes than live
ones.  A compactor would move the live structures down and reset `FINDATOS`;
the editor build cannot carry one:

* the live data is not one region.  Compaction must walk the vocabulary, the
  object byte tables, the process table and every condact stream, the four
  text tables and their texts, the connection index and its per-location
  lists, the picture index, the drawstrings and the colour bytes, and then
  rewrite every pointer that aims into the moved area.  `tools/compress.py`
  relocates the text tables, connection table, process table and entries for
  a text-only move; a general move also has to relocate drawstring addresses,
  the colour table, the object tables and the dictionary;
* there is no second buffer.  The image fills `$4700-$B3FF`, loaded code is
  below `$4700`, editor BSS occupies `$B800-$BA7C`, and `$B400` upwards is the
  character set, the stack and the screen.  In-place is safe only if every byte moves
  strictly downwards with sources visited in ascending order; an insert puts
  a table copy *above* the texts it points at, so tables and texts do not
  sort into one safe order without a visited map, and one bit per image byte
  would itself be 3,488 bytes;
* the editor's code budget is 873 bytes (see the budget paragraph below).
  Even a minimal correct compactor is hundreds of bytes, so fitting one means
  dropping an editor feature or loading an overlay.

`tools/compress.py` does not reclaim this garbage: it shrinks the live texts
and relocates what it moves, but copies the bytes *between* live texts
verbatim, and the dead table copies sit there.  Compaction is a separate host
tool, `tools/compact.py`.  It marks every reachable structure and packs the
marked runs down instead of reconstructing a layout: the vocabulary and its
seven-byte terminator, the object byte tables and their pads, the four text
tables and each text, the connection index and every list, the process array,
entry tables and condact streams, the picture index/end word/colour bytes and
each drawstring, and the dictionary.  It then rewrites the header words, all
table entries, process entry addresses, picture index entries and the
end-of-data word, and the font/dictionary pointers.  The graphics area above
`PTR_INICIOGRAFICOS` stays put, so drawstrings already there do not move; one
that an editor insert wrote into the data region is reachable through the
picture index and moves with it.

    make compact                 # build/test.dat -> build/test-compact.dat
    tools/compact.py mygame.dat mygame-compact.dat

Measured: pristine images (the demo and `examples/paws-sample.dat`) compact
byte-for-byte with 0 reclaimed; a simulated amend that leaves the old
82-byte location text behind reclaims exactly 82; 20 bytes of junk appended
at `FINDATOS` are reclaimed exactly, restoring the old data end; a compressed
image keeps its dictionary and expands identically.  `tests/test_compact.py`
checks every structure through `PAWDB` before and after.  Images with custom
character sets are refused rather than silently corrupted - those tables are
not relocated yet.

`Free Memory` still shows only `Used` and `Gap`.  An exact `Dead` figure needs
the same structure walk on the Oric, and even the cheaper bookkeeping of
counting abandoned texts and table copies as they are replaced measured about
575 bytes - more than the editor's whole remaining budget.  The host tool
prints the exact number:

    used 812 -> 811 bytes (reclaimed 1)
    gap  27003 -> 27004 bytes

`T - Test Adventure` boots the interpreter from a separate program-only test
tape (`build/paws-game-test.tap`), leaving the edited database at `$4700` in
place.  It accepts the normal game tape as well: the loader matches the
`PAWS` name prefix and cuts the block at `$46FF`, so the database carried by
`build/paws-game.tap` is never loaded.  The interpreter therefore always plays
the adventure currently in memory.  Insert a PAWS tape when prompted; the
editor is overwritten, so save first if you want to come back.

Five faults had to be fixed before the menu was right, and each is worth
knowing when the same patterns come up again:

* `main` was accidentally left inside an `#ifdef DISKTEST` block by a tangled
  pair of guards, so the game build linked without a `main` and `RUN` returned
  straight to BASIC.  (The tape still loaded and the ROM's own screen showed,
  which makes it look like the program is running.)
* `oric_clrscr()` cleared the hardware screen but not the text module's cursor
  (`cx`/`cy`), so a second menu page started mid-row and printed over the
  first.  `hw_clear()` already calls `text_reset()`; the clear path now resets
  the cursor before anything is printed.
* do **not** use cc65's `kbhit()` in this build.  Linking it changes the Oric
  character-set mode and every character is then written as its raw ASCII code,
  which the ROM's character generator draws as the wrong glyphs - the whole
  menu comes out as nonsense.  The ROM's buffered keys from the loader
  ("CLOAD", "RUN") can still be in `KEYBUF` at startup.  Because one key now
  chooses a page, `drain_keys()` empties that buffer once before the first
  menu; otherwise the `C` from "CLOAD" would open Connections by itself.
* `paw_setup()` read the object, location, message and system-message counts
  but never the process count, so `Process` and `Response` always had
  `numpro = 0` and listed nothing.  It is read now, and the main loop re-reads
  the counts whenever it sees a database, because an image can arrive after
  boot (via `J`, or a machine-code load) and the status line would otherwise
  keep whatever the RAM held before it.
* the linker config ended the `MAIN` memory area at `$4700`, which is where
  cc65 starts the C stack.  The stack therefore grew down through the top of
  BSS and overwrote whatever lived there; on this build that included conio's
  `cursor` and `rvs` flags, and `rvs` happened to hold 1, so `putchar` ORed 1
  into every character: the whole menu printed as nonsense while the strings
  in memory were correct.  The editor now caps loaded code at `$4700`, links
  BSS at `$B800`, and puts the 192-byte stack at `$BAC0-$BB7F`; the same build
  loads from cassette and draws the menu correctly.  (`PAWS_WATCH=1` logs writes to any chosen address with
the program counter that made them; that is how this one was found.)

Fitting the menu and the editor took work, and the numbers are why the build is
split.  The `$4700` code budget is 16.9 KB.  The C interpreter is 11 KB, and
the editor adds about 4.9 KB, so one binary cannot hold both.  Two builds are
made instead, exactly as PAWS ships its authoring system and its compiled
adventures as separate loads.  Within the editor build, the menu and editors
had to be squeezed as well: the save buffer (`posbuf`, 520 bytes) now lives in
the database's free gap instead of BSS, the abbreviation index (273 bytes) is
walked from the dictionary on demand instead of cached, the editor's stack is
`$00C0` bytes (the game keeps `$0200`), and the interpreter-only position save/load (`save_game`, `load_game`,
`ramsave`, `ramload`, ~500 bytes) is left out with `#ifndef EDITOR`.  An
earlier attempt put hot *code* in a segment at `$B800`; that area has
`file = ""` in the linker config, so its bytes are never written to the tape
load - calls there run whatever the RAM happens to contain.  Code that has
to run must live below `$4700`.  (The current editor does place *variables*
there: the editor's whole BSS, including its working numbers, text buffers and
the 256-byte disc sector buffer, lives at `$B800-$BA7C` below the reduced
`$BAC0-$BB7F` C stack.  BSS is not loaded from tape, so this is safe and costs
no image bytes.)  The disc self-test's probe code is still compiled only into
the disc test build (`#ifdef DISKTEST`).

Both budgets are now nearly full: the game's BSS ends at `$45C2` (318 bytes
free) and the editor's BSS ends at `$BA81` (63 bytes before the stack), with
programs of 15,882 and 16,022 bytes.  The editor's code itself ends at
`$4396`, 873 bytes below the image.  `tools/check_mem.py` runs after each link
and uses `$4700` for the game and `$BAC0` for the editor BSS, failing if fewer
than 32 bytes remain (change the reserves with `make MEM_GUARD=...` or
`make GAME_GUARD=...`).  The editor's 256-byte `flags` array is interpreter-only and is left
out of the editor build; that is what paid for the status line's `Used`/`Free`
figures.  The process additions also moved the editor's BSS above the image:
the exact A17C labels plus Begin/Select/Response no longer fit below it.  The `Free Memory` page had already paid for its used figure by
dropping the old `data end` and `graphics` debug lines (28 bytes smaller than
the page it replaced), and `freebytes()` uses a compare instead of a ternary.
The disc driver's head-track cache and the fill's byte walk took that room, and
they earn it: a full disc save went from about a minute to ten seconds, and
the fill got 1.6 times faster (both measured, see the disc and picture
sections).  The fill's room came partly from `src/pic.s`: the eight-byte bit
table `bitof` used was replaced with a shift loop.
Anything else either build should do has to give something up first - which is
why the resident editor has no picture renderer (the `PAWS GRA` overlay carries
it) and neither build has the compression dictionary.

### Colours

`INK n` and `PAPER n` are honoured (condacts 66 and 65).  Spectrum colour order
is mapped to the Oric palette:

    Spectrum  0 black 1 blue  2 red    3 magenta 4 green 5 cyan 6 yellow 7 white
    Oric-1    0 black 1 red   2 green  3 yellow  4 blue  5 magenta 6 cyan 7 white

Oric attributes live *in the screen stream*, so a change writes an attribute
cell (`$00+ink`, `$10+paper`) at the current position; those cells are counted
as part of the line, so the wrap adjusts and nothing is lost at the right edge.
`tests/colour.c` checks the attribute bytes and the column accounting.

## 6. Saving and loading

### Tape

A tape block is an Oric "fast" block:

    0x16 x3 | 0x24 | 00 00 00 00 | end (hi,lo) | start (hi,lo) | 00 | name NUL | data

This is exactly what `cc65` writes for the atmos target and what the Oric ROM
expects (see `tools/orictap.py`, and Oricutron's `tape_setup_header`).

Each build goes on the tape as **one block**, from `$0501` to the last byte of
the image at `$B3FF`: the program, the zeroed gap that is its BSS, and the
27904-byte database.  PAWS on the Spectrum uses one block per chunk because
BASIC can only write one at a time; here that would not work, because after
`CLOAD""` loads the first block the Oric ROM keeps searching the tape for
more.  It finds a second block, prints `Found ..`, and skips it - the tape ends
up at its end and the database never arrives.  A single block puts the image at
`$4700` simply because that is where it lies after the program, and `RUN` then
has both halves in memory with no second load.  `tests/` and the emulator runs
use the same tape (`make` prints `program`, `database`, `total`).

`tape_save_db()` and `tape_load_db()` do **not** use BASIC's `CSAVE`/`CLOAD`.
Those end by jumping into the interpreter loop, so a machine-code caller never
gets control back — which is exactly what happens if you call cc65's
`atmos_save`/`atmos_load`.  Instead the ROM routines they are built from are
called directly; all of them return:

| Entry   | Purpose                                       |
| ------- | --------------------------------------------- |
| `$E76A` | set up the VIA and the cassette timers         |
| `$E585` | print the `Saving ..` status                   |
| `$E607` | write the leader, `$24`, the header and name   |
| `$E62E` | write the data block                           |
| `$E4AC` | find a block, read the header and its name     |
| `$E4E0` | read the data block                            |

These use BASIC's page 2 workspace (`$024D`, `$025A`, `$025B`, `$027F`,
`$0293`, `$02A8..$02B0`), which the C program does not, and the cassette motor
(VIA port B bit 6, `$0300`) is switched off again when the transfer ends.
The header is checked against `DB_BASE`/`DB_LEN` before anything is read, so a
wrong block cannot overwrite memory.

After the medium prompt and the transfer, the editor clears the screen and
leaves a worded confirmation up until a key: `Saved DB: tape`, `Loaded DB:
disc`, or `Failed`.  The clear is needed because the tape ROM prints its own
`Saving ..` status directly to the screen; the old `Done` message was written
into the middle of that output and was hard to read.

There are two tapes: the authoring system and a finished adventure:

    make DB=mygame.dat              # -> editor, game and test tapes
    CLOAD""                         # loads the whole block: program AND image
    RUN                             # editor shows the menu; game starts playing

Loading only the program (for example with a machine-code loader) still works:
the editor's autoload and the game's `TAPELOAD` path call `tape_load_db()` when
the image is not already in memory.

### Text compression

PAWS can compress the text of a database: the technical guide's *Compress
Text* entry describes it as inserting a 222-byte expansion dictionary, then
replacing 90 common letter groupings with single-byte tokens 154-255; a text
only game shrinks by about 40%.  The interpreter half is in `paw_print`
(`src/paw.c`): a text byte above 164 is a token, and `paw_print_abbr` walks the
dictionary to the entry it names.  This works for any database whose text is
compressed, so compressed PAWS games already display correctly.

The dictionary lives where the header word at `MAINTOP+332` points.  Each
entry is the grouping's characters, the last with bit 7 set; entries follow
one another.  Token code `165+i` selects entry `i+1`, so entry 0 is a dummy
and 90 tokens cover 165-254 (255 has no entry and is not emitted).  In an
uncompressed image the pointer aims at a single `$FF` byte, which is what `K`
reads to report the state.  The text itself stays XOR `$FF` as PAWS stores it,
so a token is stored as `255 - code`.

`tools/compress.py` is the compressor (there is no room for it in the editor
build: the rebuild below is a compiler-sized job and the editor has 873
bytes below `$4700` left).  It is a real PAWS-format compressor, not a
private encoding: the dictionary it writes is the same table a Spectrum PAWS
reads, so the resulting image is still interchangeable.

What it does:

* collects every location, message, system-message and object text through
their pointer tables and tokenises the longest grouping at each position;
* treats the data region as chunks - the texts, and every byte between them
verbatim - and rewrites it packed down from the first text, so the bytes saved
become free gap;
* relocates every pointer into that region: the four text tables, the
per-location connection-stream table, the process-table array and each
process entry's address word, and the header words `$FFD9..$FFF3`;
* leaves the graphics area alone.  It grows down from the fixed `$FFD3` and
the free gap is between it and the data, so compaction grows the gap and the
drawstrings do not move;
* writes the dictionary at the new end of the data and points `MAINTOP+332`
at it, then sets `FINDATOS` past it.

Any set of 90 groupings is valid, because the dictionary needed to expand them
travels with the file.  The tool's list is English letter groups and pairs;
its dictionary is 191 bytes.

Measured: a generated database with 120 locations, 60 messages and 20 objects
(22,077 bytes of text) compresses to 13,658 bytes of text, and its free gap
grows from 3,566 to 11,794 bytes.  The one-location demo only saves 32 bytes
of text, so its gap shrinks by the 190-byte dictionary - compression is not
worth it for a database that small.

    make compress                    # build/test.dat -> build/test-c.dat
    make DB=build/test-c.dat         # game/editor tapes with compressed text
    tools/compress.py mygame.dat     # -> mygame-compressed.dat

The result was checked on the emulated Atmos: a game tape built with a
compressed database loads and prints its room description normally
(`build/dump-comp2.txt`), which exercises the token path end to end.

Editing a compressed database with this port writes the amended text as plain
text into the free gap, the same way it handles any amendment.  That is valid
(the interpreter expands what is there) but leaves the new text uncompressed;
run the compressor again after editing if the space matters.

### Disc

`disk_save_db()`/`disk_load_db()` write the 27904-byte image (exactly 109
sectors of 256 bytes) to a Microdisc disk:

| Area              | Contents                                      |
| ----------------- | --------------------------------------------- |
| track 1, sector 1 | signature `"PAWSDB"`, sector count, length     |
| track 2 onwards   | the 109 sectors of the image (tracks 2..8)     |

Track 0 is left free.  The registers are the Microdisc ones:

    $0310 command/status   $0311 track   $0312 sector   $0313 data
    $0314 control          $0318 DRQ

Notes from making it work against real controller behaviour:

* `$0314` bit 7 is **/INTRQ**: low means the command has finished.  Type I
  commands (restore/step) never raise it, so they are followed by a short
  settle delay instead of a wait.
* `$0318` bit 7 is **/DRQ**: low means a byte is ready.  Reading or writing
  the data register clears it until the next byte is clocked in.
* Writing `$00` to `$0314` maps the controller EPROM over `$E000-$FFFF` (and
  with it the interrupt vector), so the driver writes `$82` — Oric ROM in, no
  controller EPROM, interrupts off.
* The head is positioned with restore + step-in, which only depends on the
  track counter.  The driver remembers the track it is on and only moves the
  head when the next transfer is somewhere else.  A whole image is 109
  sequential sectors, so without that most of a save is spent stepping back
  to track 0 and out again: with the track cache a full save or load takes
  about ten seconds on the emulated Atmos.

This is **not** a Sedoric filesystem: it stores raw sectors in a reserved area,
so the port can save and load without a DOS resident.

## 7. Tools

| Tool                | Purpose                                                     |
| ------------------- | ----------------------------------------------------------- |
| `tools/mkdb.py`     | build a PAWS database image (used for the demo and tests)    |
| `tools/pawdb.py`    | dump/inspect a database image (vocabulary, texts, processes) |
| `tools/orictap.py`  | build an Oric `.tap`: runtime + database (or program only)   |
| `tools/oricsnap.py` | build an Oricutron `.ort` snapshot that boots into a program |
| `tools/mkmfm.py`    | build a blank Microdisc MFM image Oricutron can use          |
| `tools/tzx.py`      | read TZX tape files (PAWS originals)                         |
| `tools/dsk.py`      | read CPCEMU `.dsk` images                                    |
| `tools/pawsample.py`| rebuild the demonstration database from the A17C tape        |
| `tools/z80dis.py`   | small Z80 disassembler (used to read PAWS tape code)         |
| `tools/z80run.py`   | small Z80 interpreter (for loaders that decrypt tape data)   |
| `tools/drawstring.py`| parse the pictures in a database (classes, operands, ends)   |
| `tests/test_drawstring.py`| checks every command class and the terminator rule     |
| `tests/drawhost.c`  | runs the renderer against a fake bitmap (part of `make test`) |
| `tests/edit.c`      | drives the real menu/editor with scripted keys and checks the database bytes (part of `make test`) |

## 8. Building

    make                 # editor tape + standalone game tape + test tape
    make demo            # demo adventure: build/demo-game.tap and
                         # build/demo-editor.tap, both carrying build/demo.dat
    make test            # interpreter and editor host tests, colour, drawstring
    make editor-test     # editor without DB auto-load (for emulator runs)
    make tape-test       # tape database-load test build
    make disk-test       # disc self-test build + blank MFM image
    make hires-test      # HIRES picture build: decodes and draws a demo
                         # drawstring at boot (kept out of the game build: the
                         # renderer does not fit in $4700 alongside the image)

The two main tapes are `build/paws-editor.tap` (menu, editors, database) and
`build/paws-game.tap` (interpreter and database).  Each is one block; `CLOAD""`
loads the program and the image together, and `RUN` starts it.  The third,
`build/paws-game-test.tap`, is program-only for the editor's `T`: its block
runs from `$0501` to `$46FF`, so it replaces the editor but leaves the current
database at `$4700` untouched.  `T` also accepts the normal game tape; it
stops that block at `$46FF`, so only the interpreter is loaded.

`examples/demo.py` builds *The Lantern Cellar*, a three-location adventure used
as a worked example (and by `make test`).  `make demo` puts the same database
on both kinds of tape: play `build/demo-game.tap`, or open
`build/demo-editor.tap` to inspect its rooms, objects, processes and response
table.  The demo game tape uses the text-only interpreter, because the picture
build's HIRES round trip leaves the text screen dirty in this build.

Pass the same `DB=` to `make` as to the editor's `S` (save); nothing else has to
match.

Requires cc65 (`cc65`, `ca65`, `ld65`) and Python 3.

## 9. Testing

* `make test` runs five host programs: the adventure harness (description,
  parser, movement), `edittest` (which drives the real menu through vocabulary
  list/insert/delete, a location amend and insert, message and object inserts,
  a condact edit, the Default Colours page and the object/free-memory pages, then
  checks the database bytes), the Vocabulary and Graphics overlay harnesses,
  the colour test (attribute bytes, wrap accounting) and `drawhost`, which decodes the demo picture with the real
  renderer and checks the rows and pixel count it produces, plus
  `tools/drawstring.py`'s own test, and `tests/test_compress.py`, which
  compresses a 120-location database and checks that every text expands back
to the same string, the connections, vocabulary and condacts are unchanged and
  the free gap grows.
* `make disk-test` builds the disc self test: it fills the whole
  `$4700-$B3FF` window with a known pattern, saves it as 109 sectors, overwrites
  RAM, loads it back and compares the image, printing `DISK TEST OK` or the
  track, sector and controller status of the transfer that failed.  It links
  with the same `$4700`-capped config as the editor, because its pattern
  covers the area a roomier build would keep its own variables in.  On the
  emulated Atmos it prints `save=01`, `load=01` and `DISK TEST OK`
  (`/tmp/disktest.txt` from the run below):

      python3 tools/oricsnap.py reference/upstream_oricutron/roms/basic11b.rom \
          build/paws-disktest.bin - build/dt0.ort 2 build/font.bin
      cp build/blank.mfm /tmp/w.mfm
      cd reference/upstream_oricutron
      PAWS_DUMP=100 PAWS_DUMPFILE=/tmp/disktest.txt \
        PAWS_INSERT_DISK=5:/tmp/w.mfm ./oricutron -d /tmp/w.mfm \
        --machine atmos -R soft --statusbar none \
        $(cd ../.. && pwd)/build/dt0.ort

  The `2` is the drive type in the snapshot (Microdisc): loading a snapshot
  takes the controller from the snapshot itself, so `-k microdisc` on the
  command line is ignored.  The disk is both attached with `-d` and inserted
  again with `PAWS_INSERT_DISK` because the snapshot load ejects a disk that
  was attached at startup.  Without a controller the probe still "succeeds"
  (reading an unconnected `$0310` returns `$00`, which has no error bits), so
  the register dump at the top of the test is what shows the drive is really
  there.
* `tools/mkdb.py` + `tools/pawdb.py`: the generated image round-trips —
  vocabulary, location texts, connections and processes all read back.
* **Oricutron** (`reference/upstream_oricutron`, see below): BASIC boots, loads
  the program from tape, and the interpreter draws its menu; with the database
  in RAM the room description renders on the emulated screen (checked from the
  emulator's own framebuffer, white on black, 40 columns); the database block
  on tape is found and its header read; the whole 27904-byte image is saved
  to Microdisc, loaded back and compared byte for byte.

  The **editor** is now driven the same way: `make editor-test` builds an
  editor without the database auto-load (`-DNOAUTOLOAD`), `PAWS_RAMLOAD` puts
  `build/test.dat` at `$4700`, and `PAWS_KEYPRESS` types into it.  A scripted
  run captured (in `build/dump-editor-vocab.txt`) the menu with `Loc 2 Msg 1`, the
  vocabulary list drawn on the Oric screen (`0 NORTH 14 V`, ...), and then a
  location insert (`build/dump-editor-insert.txt`): `L`, `I`, `NEW`, blank
  line, `E`, after which the main menu reported `Loc 3`.  So the editing path -
  gap write, table copy, count update - works on the target, not only in
  `tests/edit.c`.

  The `Free Memory` page was captured the same way, before and after an
  insert:

  ![Free Memory on the demo database](images/free-memory.png)

  ![Free Memory after inserting a location](images/free-memory-after-insert.png)

  The first run opens `E`, `F` and reports `Used 622 / Gap 27193 / Loc 2`,
  which is `FINDATOS=$956E` minus `$9300` and `$FFA7` minus `FINDATOS`.  The
  second types `L`, `I`, `NEW`, blank line, `E`, then `E`, `F`: the same page
  reports `Used 653 / Gap 27162 / Loc 3`, so the insert's 31 bytes show at
  once.  The recipe:

      make editor-test
      cd reference/upstream_oricutron
      SDL_VIDEODRIVER=dummy PAWS_TURBO=1 \
      PAWS_RAMLOAD=200:4700:../../build/test.dat \
      PAWS_KEYPRESS=400:'E|F|' \
      PAWS_SHOT=900 PAWS_SHOTFILE=/tmp/freemem.ppm \
      ./oricutron --machine atmos -R soft --statusbar none \
        ../../build/paws-editor-noauto.tap

  (`PAWS_KEYPRESS=500:'X|L|I|NEW||E|E|F|'` and `PAWS_SHOT=1400` produced the
  second image; the leading `X` absorbs a startup keypress race.)
  The same run with `PAWS_KEYPRESS=400:'X|'` and `PAWS_SHOT=800` captured the
  menu and its status line (`images/editor-menu-status.png`), `Loc 2 Msg 1`
  over `Used 622 Free 27193`.

  `make shots` runs all three captures and writes `build/shots/*.png` (set
  `OUT=docs/images` to refresh the pictures above, `SECS=60` if the emulator
  is slow to start).

  Key injection needed a new hook.  `PAWS_KEYS` feeds the ROM's key buffer and
  only works while BASIC's input loop is running; for a program that installs
  its own loop the useful path is the keyboard matrix.  `PAWS_KEYPRESS` holds
  each key down long enough for the ROM's row scan (a row per frame), releases
  it, waits 20 frames for the redraw, then types the next - which is why a
  script's letters arrive a pair at a time, as the menu wants.

The vendored emulator carries a set of test-only patches (all marked
`LOCAL TEST PATCH`):

* a one-line `CLOAD""`/`RUN` when a tape is given on the command line;
* `PAWS_DUMP=<frames>` + `PAWS_DUMPFILE=<path>`: append the TEXT screen (and the
  raw first two rows, so attribute cells are visible) every N frames, which
  makes an automated run readable without a window;
* `PAWS_INSERT_DISK=<frame>:<file>`: insert a disk after boot, so the
  controller ROM does not take over the reset vector;
* `PAWS_FDCLOG=1`: log every controller register access;
* `PAWS_SHOT=<frame>[,<frame>...]` / `PAWS_SHOTFILE=<path>`: write the
  rendered 240x224 framebuffer as a PPM, which is how the screen was actually
  checked — macOS cannot grab the emulator's SDL surface.  A list of frames
  writes `<stem>_<frame><ext>` for each, so one run shows a slow drawing
  progressing (that is how the fill's speed was measured);
* `PAWS_RAMLOAD=<frame>:<hexaddr>:<file>`: copy a file into memory at a frame;
* `PAWS_RAMSAVE=<frame>:<hexaddr>:<len>:<file>`: write a RAM window once, so a
  load can be compared with the file it came from;
* `PAWS_TAPEEMIT=<path>`: capture the bytes a machine-code save writes to tape
  (Oricutron's own capture only starts at BASIC's `CSAVE`); comparing the file
  with the database proves the save byte for byte;
* `PAWS_TAPELOG=<frames>`: report the tape position and the header/name
  buffers every N frames, for diagnosing a machine-code load;
* `PAWS_WATCH=<hexaddr>`: log every write to an address (with the program
  counter that wrote it), which is how the stack-over-BSS fault was found;
* `PAWS_FONTDUMP=<frame>:<file>`: save the TEXT character set from a normal
  boot, so a snapshot boot can restore it (`tools/oricsnap.py` takes
  `build/font.bin` as an optional last argument);
* `PAWS_TURBO=1`: load tapes at full speed, so an automated run does not spend
  two minutes on a 15 KB block;
* `PAWS_KEYS=<frame>:<text>`: type into the machine once at a frame (`|` is
  Return), through the ROM's key buffer (works while BASIC reads keys);
* `PAWS_KEYPRESS=<frame>:<text>`: type by pressing keys on the emulated
  keyboard matrix, one at a time with a gap between them (`|` is Return), so a
  program with its own input loop can be driven.

A snapshot boot does not run the ROM, so it has neither the character set nor
the ROM's keyboard interrupt: it can display, but not read keys.  For an
interactive run boot normally and let the tape auto-load the program, putting
the database in place with `PAWS_RAMLOAD=200:4700:build/test.dat`.

A run looks like:

    ROOT=$PWD                   # project root
    cd reference/upstream_oricutron
    PAWS_DUMP=120 PAWS_DUMPFILE=$ROOT/build/dump.txt \
    PAWS_INSERT_DISK=5:$ROOT/build/blank.mfm \
    ./oricutron -d $ROOT/build/blank.mfm --machine atmos -R soft \
      --statusbar none $ROOT/build/dt0.ort

The snapshot has to be built with drive type 2 (Microdisc) for the controller
to be there at all; see the disc self-test recipe in section 9.

The snapshot is a plain argument, not `-t` (that is the tape option), and it
has to be an absolute path: Oricutron looks for its ROMs relative to the
directory it was started from, so a relative image name is not found and the
emulator prints its usage instead of running.

## 10. Status and limitations

Working and verified: database format, interpreter, text output and colours,
pictures (drawstring rendered in HIRES, key wait, text screen restored after),
menu drawn on the emulated Atmos, room description rendered on screen (checked
from the emulator framebuffer: white on black, 40 columns), tape block layout,
tape search/header read, and the full 109-sector disc round trip through the
Microdisc controller (the whole 27904-byte image saved, loaded back and
compared byte for byte).  The editor is verified in two places: on the host (`tests/edit.c`,
which checks the bytes every operation leaves in the image) and on the emulated
Atmos (`PAWS_KEYPRESS`).  The newer editor work was checked the same way: the
host tests open seven further pages and then get `Limit Reached` on the eighth,
and Free Memory lists every page; Vocabulary's `L (Type)` asks for the type and
sends the filtered list through the printer sink; and the Graphics overlay's
`A` screen was run in headless Oricutron - the cross moved with `C`, the rubber
band followed it, ENTER returned to a cleared text screen with `Amended`, and
the database gained `01 04 04` (LINE +4, +4) where `FINDATOS` pointed, with the
picture index repointed at it.  The printer was checked the same way: `L LPrint`
on Location Text produced `Location Text`, both locations and CR LF lines in
`printer_out.txt`; Graphics `C` produced 25 well-formed ESC/P bands and a form
feed; and `D` gave a tape block from `$A000` to `$BF3F` named `SCR` with 8000
data bytes.

One emulator-side bug had to be fixed in this tree.  Oricutron's
keyboard-joystick filter looped over `JOYSTATE_LAST` (8) on 7-entry key tables,
so `kbjoy1[7]` read `kbjoy2[0]`, which is `W`: with the default
`joystick_a = kbjoy1`, every typed `W` was swallowed as a joystick event before
the keyboard handler saw it.  `reference/upstream_oricutron/joystick.c` now
loops to `JOYSTATE_TYPE`; rebuild the emulator after updating the tree.

The two shipped tapes are now verified end to end, loaded from cassette with
`CLOAD""` + `RUN` and no RAM preload:

* `build/paws-editor.tap` brings up the menu with `Loc 2 Msg 1`; typing `V`
  then `V` lists the eight vocabulary words (`0 * 1 V`, `1 BRASS 5 D`, ...) on
  the Oric screen, and `L`, `I`, `NEW`, ENTER, `E` inserts a location, after
  which the menu reports `Loc 3`.
* `build/paws-game.tap` draws location 0's picture first - the demo image
  gives it a frame, a diagonal, a BLOCK and a TEXT 'A' (`build/pic4.png`) - and
  after a keypress prints the description from the restored text screen:
  "You are in a small dusty room. A brass lamp is standing on a table in the
  corner." (`build/pic5.png`).  The command classes were checked the same way
  with one-command test databases: a diagonal line, a glyph, a FILL inside a
  box, and a GOSUB into another location's drawstring.
* The complete 28 KB transfer is the ROM's own `GetTapeData`; the emulator's
turbo-tape patch does cover it, so a full block takes about a second in
Oricutron (and about three minutes at real tape speed).
* Saving to tape: `S`, `T` on the Extra page writes one block at
  `$4700..$B3FF`; captured with `PAWS_TAPEEMIT` its header and all 27904 data
  bytes compare equal to `build/test.dat`.

The interpreter enables interrupts (`cli`) before anything else: the Oric
keyboard is read by the ROM's interrupt handler, and cc65's startup leaves
interrupts off, which would otherwise mean no key ever arrives.

Not verified end to end:

* the disc layout on real hardware.  The controller registers, the head
  movements and the sector transfers are the Microdisc ones and the whole
  round trip passes in Oricutron, but it has not been run on a real Oric with
  a Microdisc (no hardware here); the settle delays after restore and step are
  there for a real drive's stepping time;
* the editor's `J` (load data) from cassette in the emulator.  The shipped
  tape carries the image in the same block as the program, so there is no
  separate block to fetch, and Oricutron cannot rewind or insert another tape
  in the middle of a run.  The load calls the same ROM routines that the
  verified 28 KB `CLOAD""` transfer uses, and its header check is exercised by
  every load attempt.
* the `T` handoff through Oricutron's Insert tape menu.  The host test checks
  that `T` shows the prompt and calls `tape_boot_program`, and the test tape is
  built and padded by `tools/orictap.py --test`; the emulator was not driven
  to a clean completion through a mid-run tape swap, which is why this is not
  claimed as verified.  The tape-name padding this exposed is fixed: Oric
  names are ten characters space padded, and a shorter name followed by NUL
  was found but never accepted by the ROM.

The editor is a separate build (`build/paws-editor.tap`) and its operations are
tested on the host (`tests/edit.c`, plus the Vocabulary and Graphics overlay
harnesses) and in the emulator.

Text compression is implemented (`tools/compress.py`; `make compress`), with
the dictionary in PAWS' format and the free gap growing as it should: see the
compression section.  The interpreter already expands compressed text, which
was verified by playing a compressed database from cassette on the emulated
Atmos.  `K` in the editor only reports the state, because the rebuild does not
fit in the editor build.

Still not implemented: A17C's rubber-band graphics drawing screen (the `PAWS
GRA` overlay draws pictures and edits their encoded drawstrings), swapping the
bitmap slice to disc for images with a small gap, and the
`FLASH`/`BRIGHT`/`OVER` attributes, which the Oric does not have.
