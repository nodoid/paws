# Oric PAWS - build
#
# cc65 target: Oric Atmos.  Memory map:
#   $0501-$46FF  program, data, BSS         (cc65)
#   $4700-$B3FF  PAWS database image        ($FFFF-$9300+1 = 27904 bytes)
#   $B400-$B7FF  character set             (ROM; TEXT mode reads it, so the
#                                           image must stop below it)
#   $B800-$BB7F  stack
#   $BB80-$BFDF  Oric TEXT screen 40x28
#
# The database sits at a different absolute address than on the Spectrum, so
# every PAWS pointer is translated through SP() (see paw.c).  The image itself
# stays byte-identical to the Spectrum layout, which is what makes the files
# interchangeable.

CC65   = cc65
CA65   = ca65
LD65   = ld65

CFLAGS = -t atmos -Os -I src
# The editor uses static locals so its code fits below $4700; its BSS is
# linked above the database, in the spare RAM below the reduced C stack.
EDITOR_CFLAGS = -t atmos -Os -Cl -I src
LDFLAGS = -C src/atmos-paws.cfg -m build/paws.map -Ln build/paws.lbl
EDITORLDFLAGS = -C src/atmos-paws-editor.cfg -m build/paws.map -Ln build/paws.lbl
GAMELDFLAGS = -C src/atmos-paws.cfg -m build/paws-game.map -Ln build/paws-game.lbl

OBJS = build/text.o build/oric.o build/disk.o

# Database used to build the demo tapes (make DB=mygame.dat)
DB ?= build/test.dat

# Each build's BSS must keep at least this many bytes clear of $4700.
MEM_GUARD ?= 32
GAME_GUARD ?= 8

# Two programs, as PAWS itself is two: the authoring system (menu + editors)
# and the interpreter for a finished adventure.  Both keep the database at
# $4700; only one of them is in memory at a time, which is what makes each fit
# under the $4700 ceiling.  See the comment in src/paw.c above the interpreter.
all: build/paws.tap build/paws-editor.tap build/paws-game.tap build/paws-game-test.tap \
     build/paws-editor-prog.tap build/paws-insert.tap build/paws-vocab.tap \
     build/paws-graph.tap

build:
	@mkdir -p build

# Every object includes paw.h, which holds DB_BASE/DB_LEN - the size of the
# database window.  Without the dependency a change to those was silently not
# compiled in (the disc self test kept its old window and failed).
build/%.o: src/%.c src/paw.h | build
	$(CC65) $(CFLAGS) -o $(@:.o=.s) $<
	$(CA65) -t atmos -o $@ $(@:.o=.s)

# --- the authoring system -------------------------------------------
build/paw-editor.o: src/paw.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -DEDITOR -o build/paw-editor.s $<
	$(CA65) -t atmos -o $@ build/paw-editor.s

# The editor's get_key() swallows the optional ENTER after a sub-menu letter;
# the game build has no room for that branch, so it keeps the plain object.
build/oric-editor.o: src/oric.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -DEDITOR -o build/oric-editor.s $<
	$(CA65) -t atmos -o $@ build/oric-editor.s

build/disk-editor.o: src/disk.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -DEDITOR -o build/disk-editor.s $<
	$(CA65) -t atmos -o $@ build/disk-editor.s

build/text-editor.o: src/text.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -DEDITOR -o build/text-editor.s $<
	$(CA65) -t atmos -o $@ build/text-editor.s

build/paws.bin: build/paw-editor.o build/text-editor.o build/oric-editor.o build/disk-editor.o src/atmos-paws-editor.cfg
	$(LD65) $(EDITORLDFLAGS) -o $@ build/paw-editor.o build/text-editor.o build/oric-editor.o build/disk-editor.o atmos.lib
	python3 tools/check_mem.py build/paws.map $(MEM_GUARD) editor

# cc65 already emits a TAP image (24-byte header + BASIC stub).
build/paws.tap: build/paws.bin
	cp build/paws.bin build/paws.tap

# Program-only editor tape for returning from an overlay; it leaves the
# database at $4700 untouched.
build/paws-editor-prog.tap: build/paws.bin tools/orictap.py
	python3 tools/orictap.py build/paws.bin - $@

# Editor + database in one block: CLOAD"" loads both, then RUN starts the menu.
build/paws-editor.tap: build/paws.bin $(DB) tools/orictap.py
	python3 tools/orictap.py build/paws.bin $(DB) $@

# --- the interpreter (a finished adventure) -------------------------
build/paw-game.o: src/paw.c src/paw.h | build
	$(CC65) $(CFLAGS) -DTAPELOAD -DPICTURES -o build/paw-game.s $<
	$(CA65) -t atmos -o $@ build/paw-game.s

# The picture renderer.  Hand-written 6502: the C version needs 3.6 KB and the
# build has 1.7 KB below the database image, and the drawing has to run while
# the C stack area is part of the HIRES bitmap (see src/pic.s).
build/pic.o: src/pic.s | build
	$(CA65) -t atmos -g -o $@ $<

# The rubber-band drawing screen is editor-only: the game build has no room
# for it, and the Graphics overlay is where it is used.
build/pic-edit.o: src/pic.s | build
	$(CA65) -t atmos -g -D GFXEDIT -o $@ $<

# The game's disc driver is the writer only: the adventure never loads a
# database from disc (its saved position goes through the tape routines), so
# read_sector/disk_load_db are left out to make room for the picture code.
build/disk-game.o: src/disk.c | build
	$(CC65) $(CFLAGS) -DTAPELOAD -o build/disk-game.s $<
	$(CA65) -t atmos -o $@ build/disk-game.s

build/paws-game.bin: build/paw-game.o build/pic.o build/text.o build/oric.o build/disk-game.o src/atmos-paws.cfg
	$(LD65) $(GAMELDFLAGS) -o $@ build/paw-game.o build/pic.o build/text.o \
	  build/oric.o \
	  build/disk-game.o atmos.lib
	python3 tools/check_mem.py build/paws-game.map $(GAME_GUARD) game

# Interpreter + database in one block: CLOAD"" loads both, then RUN plays.
build/paws-game.tap: build/paws-game.bin $(DB) tools/orictap.py
	python3 tools/orictap.py build/paws-game.bin $(DB) $@

# Program-only test tape for the editor's T.  The block fills the whole
# $0501-$46FF program area; the current database at $4700 is left alone.
build/paws-game-test.tap: build/paws-game.bin tools/orictap.py
	python3 tools/orictap.py --test build/paws-game.bin $@

build/test.dat: tools/mkdb.py | build
	python3 tools/mkdb.py $@

# The demo adventure, and the same database on both tapes: load the game tape
# to play it, or the editor tape to open and change it.
build/demo.dat: examples/demo.py tools/mkdb.py | build
	python3 examples/demo.py $@

# The demo's game tape uses the text-only interpreter.  The picture build
# switches the Oric to HIRES for a location and, on the way back, leaves the
# text screen dirty (the demo has no pictures anyway), so the smaller build
# with no renderer is the one that gives clean text here.
build/paw-game-text.o: src/paw.c src/paw.h | build
	$(CC65) $(CFLAGS) -DTAPELOAD -o build/paw-game-text.s $<
	$(CA65) -t atmos -o $@ build/paw-game-text.s

build/paws-game-text.bin: build/paw-game-text.o build/text.o build/oric.o build/disk-game.o src/atmos-paws.cfg
	$(LD65) -C src/atmos-paws.cfg -m build/paws-game-text.map \
	  -Ln build/paws-game-text.lbl -o $@ build/paw-game-text.o build/text.o \
	  build/oric.o build/disk-game.o atmos.lib

build/demo-game.tap: build/paws-game-text.bin build/demo.dat tools/orictap.py
	python3 tools/orictap.py build/paws-game-text.bin build/demo.dat $@

build/demo-editor.tap: build/paws.bin build/demo.dat tools/orictap.py
	python3 tools/orictap.py build/paws.bin build/demo.dat $@

demo: build/demo.dat build/demo-game.tap build/demo-editor.tap build/paws-game-test.tap

# The same database with its text compressed, in PAWS' own format (90 letter
# groupings, a 222-byte dictionary, token bytes 165-254).  Build an adventure
# with it with: make DB=build/test-c.dat
build/test-c.dat: build/test.dat tools/compress.py tools/pawdb.py | build
	python3 tools/compress.py build/test.dat $@

# The same database with the editor's dead bytes reclaimed (tools/compact.py
# walks the live structures and relocates every pointer).
build/test-compact.dat: build/test.dat tools/compact.py tools/pawdb.py tools/drawstring.py | build
	python3 tools/compact.py build/test.dat $@

# Host harness: the same interpreter, 40x28 buffer, scripted keyboard.
build/pawtest: src/paw.c src/text.c tests/host.c src/paw.h | build
	gcc -DHOSTTEST -Wall -Isrc -o $@ src/paw.c src/text.c tests/host.c

# Host harness for the editor: drives main_menu() with scripted keys and
# checks the database bytes it changes.
build/edittest: src/paw.c src/text.c tests/edit.c src/paw.h | build
	gcc -DHOSTTEST -DEDITOR -Wall -Wno-unused-function -Isrc -o $@ \
	  src/paw.c src/text.c tests/edit.c

# Host test for the INK/PAPER handling: checks the attribute cells are put in
# the screen stream and counted in the wrap.
build/colourtst: src/text.c tests/colour.c src/paw.h | build
	gcc -Wall -Isrc -o $@ src/text.c tests/colour.c

# Host tests for the editor overlays.
build/vocabtest: src/ovl_vocab.c src/text.c tests/vocabhost.c src/paw.h | build
	gcc -DHOSTTEST -DEDITOR -Wall -Isrc -o $@ src/ovl_vocab.c src/text.c tests/vocabhost.c

build/graphtest: src/ovl_graph.c src/text.c tests/graphhost.c src/paw.h | build
	gcc -DHOSTTEST -DEDITOR -Wall -Isrc -o $@ src/ovl_graph.c src/text.c tests/graphhost.c

# Host test for the renderer: the decoder runs against a fake bitmap and must
# light pixels in the rows the port can draw.
build/drawhost: src/draw.c tests/drawhost.c src/paw.h | build
	gcc -Wall -DHOSTTEST -Isrc -o $@ src/draw.c tests/drawhost.c

test: build/pawtest build/edittest build/colourtst build/drawhost build/vocabtest build/graphtest build/test.dat build/test-c.dat build/test-compact.dat build/demo.dat
	python3 tests/test_compress.py
	python3 tests/test_compact.py
	./build/pawtest build/demo.dat "look" "take brass lamp" "inventory" \
	  "north" "take tinderbox" "light lamp" "north" "take gold coin"
	./build/pawtest build/test.dat "look" "north"
	./build/edittest
	./build/colourtst
	./build/vocabtest build/test.dat "$$(printf 'S\rNORTH\r\rZ\r \r')"
	./build/vocabtest build/test.dat "$$(printf 'I\rWIDGET\r60\r2\rZ\r \r')"
	./build/vocabtest build/test.dat "$$(printf 'P\r2\rZ\r \r')"
	./build/vocabtest build/test.dat "$$(printf 'L\r2\r \rZ\r \r')"
	./build/vocabtest build/test.dat "$$(printf 'D\rLAMP\r\rZ\r \r')"
	./build/vocabtest build/test.dat "$$(printf 'D\rNORTH\r\rZ\r \r')"
	./build/graphtest build/test.dat "$$(printf 'A\r0\r  Z\r ')"
	./build/graphtest build/test.dat "$$(printf 'P\r0\rZ\r \r')"
	./build/graphtest build/test.dat "$$(printf 'S\r0\r \rZ\r \r')"
	./build/graphtest build/test.dat "$$(printf 'C\r0\r \rZ\r \r')"
	./build/graphtest build/test.dat "$$(printf 'D\r0\rNAME\r \rZ\r \r')"
	./build/drawhost >/dev/null
	python3 tests/test_drawstring.py

# --- emulator test builds -------------------------------------------
# Tape database load (TAPELOAD) and disc round-trip (DISKTEST) builds; the
# test tapes carry a database block where the port expects one.
build/paw-tape.o: src/paw.c src/paw.h | build
	$(CC65) $(CFLAGS) -DTAPELOAD -o build/paw-tape.s $<
	$(CA65) -t atmos -o $@ build/paw-tape.s

build/paw-disk.o: src/paw.c src/paw.h | build
	$(CC65) $(CFLAGS) -DDISKTEST -o build/paw-disk.s $<
	$(CA65) -t atmos -o $@ build/paw-disk.s

build/paws-tapetest.bin: build/paw-tape.o build/text.o build/oric.o build/disk.o src/atmos-paws.cfg
	$(LD65) -C src/atmos-paws.cfg -m build/paws-tapetest.map -o $@ build/paw-tape.o build/text.o build/oric.o build/disk.o atmos.lib

# The disc self test fills the whole database area ($4700-$B3FF) with a
# pattern, so - unlike a normal build - every byte of code and BSS has to stay
# below $4700: it links with the same config as the editor, not a roomier one.
# (Linking it above $4700 let the test overwrite its own variables inside the
# very area it was testing.)
# The probe hooks in disk.c exist only for this build, so it gets its own
# object rather than pulling them into the game.
build/disk-test.o: src/disk.c | build
	$(CC65) $(CFLAGS) -DDISKTEST -o build/disk-test.s $<
	$(CA65) -t atmos -o $@ build/disk-test.s

build/paws-disktest.bin: build/paw-disk.o build/text.o build/oric.o build/disk-test.o src/atmos-paws.cfg
	$(LD65) -C src/atmos-paws.cfg -m build/paws-disktest.map -o $@ build/paw-disk.o build/text.o build/oric.o build/disk-test.o atmos.lib

# HIRES smoke test: a separate build because the picture code does not fit in
# the $4700 code budget the game needs for its database.  It needs no database
# at all - it boots to the menu and '6' switches the display.
build/paw-hires.o: src/paw.c src/paw.h | build
	$(CC65) $(CFLAGS) -DHIRESTEST -DHIRESBOOT -o build/paw-hires.s $<
	$(CA65) -t atmos -o $@ build/paw-hires.s

build/draw.o: src/draw.c | build
	$(CC65) $(CFLAGS) -o build/draw.s $<
	$(CA65) -t atmos -o $@ build/draw.s


build/paws-hirestest.bin: build/paw-hires.o build/text.o build/oric.o build/disk.o build/hires.o build/draw.o src/atmos-hires.cfg
	$(LD65) -C src/atmos-hires.cfg -m build/paws-hirestest.map -o $@ build/paw-hires.o build/text.o build/oric.o build/disk.o build/hires.o build/draw.o atmos.lib

build/paws-hirestest.tap: build/paws-hirestest.bin tools/orictap.py
	python3 tools/orictap.py build/paws-hirestest.bin - $@

build/paws-tapetest.tap: build/paws-tapetest.bin $(DB) tools/orictap.py
	python3 tools/orictap.py build/paws-tapetest.bin $(DB) $@

# --- process insert overlay -----------------------------------------
# The process entry-table rebuild is kept in this module; the resident editor
# only passes the selected table and returns via the program-only editor tape.
build/ovl-process.o: src/ovl_process.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -o build/ovl-process.s $<
	$(CA65) -t atmos -o $@ build/ovl-process.s

build/ovl-process.bin: build/ovl-process.o build/text-editor.o build/oric-editor.o src/atmos-paws-editor.cfg
	$(LD65) -C src/atmos-paws-editor.cfg -m build/ovl-process.map \
	  -Ln build/ovl-process.lbl -o $@ build/ovl-process.o build/text-editor.o build/oric-editor.o atmos.lib
	python3 tools/check_mem.py build/ovl-process.map 32 insert

build/paws-insert.tap: build/ovl-process.bin tools/orictap.py
	python3 tools/orictap.py --module "PAWS INS" build/ovl-process.bin $@

build/ovl-vocab.o: src/ovl_vocab.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -DEDITOR -o build/ovl-vocab.s $<
	$(CA65) -t atmos -o $@ build/ovl-vocab.s

build/ovl-vocab.bin: build/ovl-vocab.o build/text-editor.o build/oric-editor.o src/atmos-paws-editor.cfg
	$(LD65) -C src/atmos-paws-editor.cfg -m build/ovl-vocab.map \
	  -Ln build/ovl-vocab.lbl -o $@ build/ovl-vocab.o build/text-editor.o build/oric-editor.o atmos.lib
	python3 tools/check_mem.py build/ovl-vocab.map 32 vocab

build/paws-vocab.tap: build/ovl-vocab.bin tools/orictap.py
	python3 tools/orictap.py --module "PAWS VOC" build/ovl-vocab.bin $@

# Graphics overlay: links the real picture renderer so P draws the picture.
build/ovl-graph.o: src/ovl_graph.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -DEDITOR -o build/ovl-graph.s $<
	$(CA65) -t atmos -o $@ build/ovl-graph.s

# The Graphics overlay keeps its BSS below $4700, like the game: the drawing
# screen runs in HIRES, where $B800-$B3FF is picture memory, so a BSS there
# would have its variables painted over by the picture (and the renderer's
# saved-screen pointer with them).  The C stack stays at $BB80 and is only
# used outside the picture, where pic.s saves and restores it.
build/ovl-graph.bin: build/ovl-graph.o build/pic-edit.o build/text-editor.o build/oric-editor.o src/atmos-paws.cfg
	$(LD65) -C src/atmos-paws.cfg -m build/ovl-graph.map \
	  -Ln build/ovl-graph.lbl -o $@ build/ovl-graph.o build/pic-edit.o build/text-editor.o build/oric-editor.o atmos.lib
	python3 tools/check_mem.py build/ovl-graph.map 32 graph

build/paws-graph.tap: build/ovl-graph.bin tools/orictap.py
	python3 tools/orictap.py --module "PAWS GRA" build/ovl-graph.bin $@

# Editor build without the database auto-load, for Oricutron runs that put the
# image in RAM with PAWS_RAMLOAD instead of waiting for a 28 KB tape block.
build/paw-editor-noauto.o: src/paw.c src/paw.h | build
	$(CC65) $(EDITOR_CFLAGS) -DEDITOR -DNOAUTOLOAD -o build/paw-editor-noauto.s $<
	$(CA65) -t atmos -o $@ build/paw-editor-noauto.s

build/paws-editor-noauto.bin: build/paw-editor-noauto.o build/text-editor.o build/oric-editor.o build/disk-editor.o src/atmos-paws-editor.cfg
	$(LD65) -C src/atmos-paws-editor.cfg -m build/paws-editor-noauto.map \
	  -o $@ build/paw-editor-noauto.o build/text-editor.o build/oric-editor.o build/disk-editor.o atmos.lib

build/paws-editor-noauto.tap: build/paws-editor-noauto.bin tools/orictap.py
	python3 tools/orictap.py build/paws-editor-noauto.bin - $@

editor-test: build/paws-editor-noauto.tap

build/paws-disktest.tap: build/paws-disktest.bin tools/orictap.py
	python3 tools/orictap.py build/paws-disktest.bin - $@

compress: build/test-c.dat
compact: build/test-compact.dat
shots:
	bash tools/editorshots.sh
tape-test: build/paws-tapetest.tap
disk-test: build/paws-disktest.tap build/blank.mfm
hires-test: build/paws-hirestest.tap

build/blank.mfm: tools/mkmfm.py | build
	python3 tools/mkmfm.py $@

clean:
	rm -f build/*.o build/*.s build/paws.bin build/paws.tap build/paws.map
	rm -f build/edittest build/paws-editor.tap build/paws-game.tap build/paws-game-test.tap
	rm -f build/demo.dat build/demo-game.tap build/demo-editor.tap build/paws-game-text.* build/paw-game-text.*
	rm -f build/paws-editor-noauto.* build/paw-editor-noauto.*
	rm -f build/paws-game.bin build/paws-game.map build/paws-game.lbl
	rm -f build/paws.lbl build/pawtest build/colourtst
	rm -f build/paws-tapetest.* build/paws-disktest.*

.PHONY: all clean test demo compact shots tape-test disk-test hires-test editor-test
