# PAWS for the Oric-1 / Atmos

By Paul F. Johnson.

A port of Gilsoft's Professional Adventure Writer (ZX Spectrum, 1986) to the
Oric-1 and Oric Atmos.  Databases are unchanged: the 27904-byte image keeps the
exact Spectrum layout (`$9300..$FFFF`), so files made with the Spectrum PAWS or
InPAWS load and save as they are.

    make                # editor tape + overlays + standalone game tape + test tape
    make demo           # demo adventure: build/demo-game.tap + build/demo-editor.tap
    make test           # interpreter and editor host tests
    make editor-test    # editor without DB auto-load (for emulator runs)
    make disk-test      # disc self test: saves all 109 sectors and reads them back
    make compact        # reclaim the editor's dead bytes: build/test-compact.dat
    make shots          # boot the emulator and capture build/shots/*.png

Two main builds, plus editor overlays:

* `build/paws-editor.tap` - the authoring system.  `CLOAD""` then `RUN`; the
  block it loads holds the program and the database together, and it shows the
  PAWS menu.  `L`, `C`, `D`, `M`, `N`, `O`, `I`, `W` and `X` open working
  editors - text can be amended and inserted, connections rewritten, picture
  colours edited - `P` begins/selects process tables and retypes condacts, and
  `R` opens the fixed Response table.  `V` loads `build/paws-vocab.tap`
  (Insert/Delete/Synonyms/Print/`L (Type)`); `P` then `I` loads
  `build/paws-insert.tap` for Process Insert; `G` loads
  `build/paws-graph.tap`, where `P` draws the real picture and `A` opens the
  rubber-band drawing screen (Q/W/E/A/D/Z/X/C move, L line, P plot, R move,
  ENTER ends the edit).  `E` is the Extra Options page (test, free memory,
  colours, characters, save/load to tape or disc, verify).
* `build/paws-game.tap` - a finished adventure: the interpreter plus the
  database, which it loads and runs by itself.
* `build/paws-editor-prog.tap` - the program-only editor used to return from
  the `PAWS VOC`, `PAWS INS` and `PAWS GRA` overlays.  It leaves the database
  at `$4700` untouched.
* `build/paws-vocab.tap` - the Vocabulary overlay (`PAWS VOC`).
* `build/paws-insert.tap` - the Process Insert overlay (`PAWS INS`).
* `build/paws-graph.tap` - the Graphics overlay (`PAWS GRA`).  Its `P` uses
  the real HIRES renderer; `A` is A17C's rubber-band drawing screen, and the
  commands it records are appended to the database as a normal drawstring.
  `S` reports the encoded size, `C` prints a screen copy and `D` saves the
  picture (`$A000-$BF3F`, 8000 bytes) as a named tape block.
* `build/paws-game-test.tap` - the program-only interpreter used by the
  editor's `T Test Adventure`.  `T` loads only the interpreter part of
  whichever PAWS tape is inserted (the normal game tape works too) and leaves
  the current database at `$4700`, so it tests what is being edited.  Save
  first if you want to return.

## The demo adventure

`make demo` builds *The Lantern Cellar* from
[examples/demo.py](examples/demo.py).  It is a complete little database - three
locations, three objects, a conditional move and a two-object puzzle - so it
can be played or opened and changed in the editor:

![The cellar, the demo's first room](docs/images/demo-cellar.png)

    build/demo-game.tap     CLOAD"" then RUN to play
    build/demo-editor.tap   CLOAD"" then RUN to open it in the PAWS menu
    build/demo.dat          the raw 27904-byte image

In Oricutron, for example:

    oricutron --machine atmos build/demo-game.tap

The walkthrough:

    TAKE LAMP               (in the cellar)
    NORTH                   (to the passage; going further is too dark)
    TAKE TINDERBOX
    LIGHT LAMP
    NORTH                   (to the vault)
    TAKE COIN               (you have won)

`LOOK`, `EXAMINE <object>`, `INVENTORY`, `DROP` and `QUIT` all work.  The
demo's game tape is built with the text-only interpreter (the picture build is
a separate, larger one), which keeps the screen clean in Oricutron.  The editor tape loads the same database, so `I`, `O`, `P` and `R`
show the rooms, objects, processes and the response table exactly as the game
uses them.

Text can be compressed in PAWS' own format:

    make compress              # build/test.dat -> build/test-c.dat
    make DB=build/test-c.dat   # tapes with the compressed text

Editing never rebuilds the database, so amended texts and replaced tables
stay in the free gap as dead bytes.  `tools/compact.py` reclaims them on the
host - it marks every live structure, packs it down and relocates every
pointer - while the editor keeps the image compatible:

    make compact               # build/test.dat -> build/test-compact.dat

The dictionary and token bytes are the Spectrum ones, so the image stays
interchangeable and the editor and interpreter read it unchanged;
`tools/compress.py` does the rebuild, because the editor build has no room for
it.

Pictures work in the game and in the editor's `PAWS GRA` overlay.  A location's drawstring (ABS/REL move, PLOT,
LINE, FILL, SHADE, BLOCK, TEXT, GOSUB) is drawn full screen in HIRES by a
hand-written 6502 renderer (`src/pic.s`); the game then waits for a key and the
text screen comes back with the description.  The HIRES bitmap covers the top
5,120 bytes of the image, so those bytes and the stack pages are copied into
the database's own free gap first, and the character set is read from the ROM
and restored afterwards.  A database with less than about 9.7 KB of gap cannot
show a picture and simply prints its description.  The flood fill walks each
run as bytes rather than recomputing the pixel address per pixel - a framed
11,737-pixel fill finished by frame 775 instead of 1,200 on the emulated
Atmos, about 1.6 times faster, with the same picture.  See
[docs/port.md](docs/port.md) for the encoding, the memory map and the limits.

The split is the same one PAWS uses on a 48K Spectrum: the C interpreter is
11 KB and the editor 5 KB, and only 16.9 KB exists below the database at
`$4700`, so they cannot both be resident.  See [docs/port.md](docs/port.md)
for the memory map, the database format, the editor's in-place editing scheme,
tape/disc layouts, the tools, and what is and is not verified.

## Author

Paul F. Johnson.

## Licence

DILLIGAF.  See [LICENSE](LICENSE).
