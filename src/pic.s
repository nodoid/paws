;
; Oric PAWS pictures: the drawstring renderer and the HIRES display.
;
; A PAWS picture is a vector drawstring (docs/port.md documents the encoding).
; The Oric's HIRES bitmap is $A000-$BF3F, which covers the top 5,120 bytes of
; the database image, the character set at $B400-$B7FF and the C stack at
; $B800-$BB7F.  So before a picture is drawn those areas are copied into the
; database's own free gap (between PTR_FINDATOS and the graphics area), the
; drawstring is drawn, the screen waits for a key, and everything is put back.
;
; The character set is the one exception: it is not copied.  The Oric ROM holds
; the same 768 glyphs (codes 32-127) at $FC78 on the Atmos and $FC70 on the
; Oric-1, so the font is read from the ROM while the picture is drawn and
; copied back into $B500 afterwards.  Which of the two is right is decided by
; comparing the ROM table with the glyphs in RAM before anything is drawn.
;
; This is assembly rather than C for two reasons.  The build has 1,746 bytes
; below the image, less than the 3,601 the C renderer needs; and the C stack
; lives inside the picture, so the drawing has to run without any C stack
; frame.  Only the 6502 hardware stack page is used here.
;
; PAWS drawstring encoding (opcode class = op & 7):
;
;   0  absolute, 2 args   $18 ABS MOVE (both flags), else PLOT
;   1  relative, 2 args   $19 REL MOVE (both flags), else LINE
;   2  FILL (2 args), BLOCK (4 args, bit 4), SHADE (3 args, bit 5)
;   3  GOSUB, 1 arg       a location whose drawstring is drawn too
;   4  TEXT, 3 args       cell x, cell y, character code
;   5  INK/FLASH, 6 PAPER/BRIGHT, no args
;   7  end of the drawstring
;
; Bit 3 and bit 4 of the opcode are the editor's OVER and INVERSE flags; both
; set means "draw nothing", which is how the editor encodes a move.
;

        .importzp ptr1, ptr2, ptr4
        .import _pic_loc
        .export _pic_show, _pic_drawn, _pic_mark

HIRES   = $A000
ATTRCEL = $BF18         ; row 199, column 0: the serial mode byte
FONTATM = $FC78         ; Atmos ROM character set (codes 32-127)
FONTOR1 = $FC70         ; Oric-1 ROM character set
FONTRAM = $B500         ; where those glyphs live in RAM ($B400-$B4FF is the
                        ; space for codes 0-31, which the ULA uses as
                        ; attributes, so printable glyphs start at $B500)
NUMLOC  = $4845         ; MAINTOP+325, the location count
FINDAT  = $B3ED         ; PTR_FINDATOS, in Oric memory

; The saved copy: the slice of the image the bitmap covers, then the stack
; area (four pages, $B800-$BBFF -- the last 128 bytes are the top two rows of
; the text screen, which the caller clears anyway).
SLICE   = 20            ; pages, $A000-$B3FF
STACKPG = 4

        .segment "BSS"

cbase:    .res 2          ; start of the saved copy, inside the free gap
sptr:   .res 2          ; drawstring pointer, an Oric address
font:   .res 2          ; ROM character set in use
gptr:   .res 2          ; glyph table being drawn
px:     .res 1          ; current point, in cells
py:     .res 1
overf:  .res 1
invf:   .res 1
op:     .res 1

tmpa:   .res 1
tmpb:   .res 1
tmpc:   .res 1
tmpd:   .res 1
tmpx:   .res 1          ; pixel arguments for pixel/solid
tmpy:   .res 1
bits:   .res 1

lx0:    .res 1
ly0:    .res 1
lx1:    .res 1
ly1:    .res 1
dxs:    .res 1
dys:    .res 1
lsx:    .res 1
lsy:    .res 1
lerr:   .res 2

bx0:    .res 1
by0:    .res 1
bx1:    .res 1
by1:    .res 1

gx:     .res 1
gy:     .res 1
grow:   .res 1
gcol:   .res 1

fsp:    .res 1
fsx:    .res 1
fst:    .res 16         ; 8 flood-fill runs, (x, y)
fmask:  .res 1          ; bit being tested by the fill's run walk
PICMAP: .res 32         ; one bit per location: picture already drawn

gdepth: .res 1
gstack: .res 4          ; two nested drawstrings, two bytes each

; --- rubber-band editor (GFXEDIT builds only) ---
.ifdef GFXEDIT
gfxloc: .res 1          ; picture being edited
gbuf:   .res 2          ; drawstring being built, in the free gap
glen:   .res 2          ; bytes before the terminator
gkx:    .res 1          ; end of the line, in cells
gky:    .res 1
gkey:   .res 1          ; key just read
gbyte:  .res 1          ; byte being appended
gdx:    .res 1          ; pending move, kept out of the helpers' temporaries
gdy:    .res 1
.endif

        .segment "RODATA"

mask6:  .byte $20, $10, $08, $04, $02, $01

.ifdef GFXEDIT
; Editor keys: column in AY register 14, row in VIA PB0-2, ASCII.  From the
; Oric keyboard matrix; RETURN is row 7, column 5.
keytab:
        .byte 6, 1, 'Q'
        .byte 7, 6, 'W'
        .byte 3, 6, 'E'
        .byte 5, 6, 'A'
        .byte 7, 1, 'D'
        .byte 5, 2, 'Z'
        .byte 6, 0, 'X'
        .byte 7, 2, 'C'
        .byte 3, 5, 'P'
        .byte 2, 1, 'R'
        .byte 1, 7, 'L'
        .byte 5, 7, 13
KEYN = 36
.endif

        .segment "CODE"

; ============================================================ editor
.ifdef GFXEDIT
; A17C's Amend is a rubber-banded drawing screen.  The picture is rebuilt in
; the free gap where the position buffer lives (512 bytes), so the database
; is only touched when ENTER commits the new drawstring.  The keys are the
; guide's: Q W E / A D / Z X C move the end of the line one cell, L fixes a
; line, P plots a point, R makes a relative move and ENTER finishes.
;
; This runs in HIRES, where the C stack and BSS are part of the bitmap, so it
; is assembly with no C frame.  Interrupts stay on: the ROM's keyboard scan is
; what fills $02DF.

.export _gfx_edit
.import _pic_after_draw

; A = picture number; 0 saved, 1 no room, 2 no such location.
_gfx_edit:
        sta gfxloc
        cmp NUMLOC
        bcc @fit
        jmp @nopic
@fit:   jsr room
        bcc @fit2
        jmp @noroom
@fit2:  ; gbuf = Oric address of the data end (the FINDATOS value - $4C00)
        lda FINDAT
        sta gbuf
        lda FINDAT+1
        sec
        sbc #$4C
        sta gbuf+1
        ; copy the existing drawstring (or start a new empty one)
        lda gfxloc
        jsr entry
        bcs @empty
        ; An entry outside the image (255,255 for "no picture") is a new one.
        lda sptr+1
        cmp #$47
        bcc @empty
        cmp #$B4
        bcs @empty
        jsr copybuf
        bcc @copied             ; longer than the buffer
        jmp @noroom
@copied:
@empty: lda #0
        sta glen
        sta glen+1
        jsr putterm
@ready:
        jsr save
        jsr hires_on
        sei                     ; keep the ROM cursor off the picture
        jsr clear
        lda #0
        sta px
        sta py
        lda gbuf
        sta sptr
        lda gbuf+1
        sta sptr+1
        lda #0
        sta gdepth
        jsr rundraw
        lda px
        sta gkx
        lda py
        sta gky
        jsr drawcross
@loop:  jsr getkey
        sta gkey
        cmp #13
        beq @finish
        cmp #'L'
        beq @line
        cmp #'P'
        beq @plot
        cmp #'R'
        beq @rel
        jsr move
        jmp @loop
@line:  lda #$01
        jsr appcmd
        lda gkx
        sec
        sbc px
        jsr appbyte
        lda gky
        sec
        sbc py
        jsr appbyte
        jmp @fixed
@plot:  lda #$00
        jsr appcmd
        lda gkx
        jsr appbyte
        lda gky
        jsr appbyte
        jmp @fixed
@rel:   lda #$19
        jsr appcmd
        lda gkx
        sec
        sbc px
        jsr appbyte
        lda gky
        sec
        sbc py
        jsr appbyte
@fixed: lda gkx
        sta px
        lda gky
        sta py
        jsr redraw
        jmp @loop
@finish:
        jsr hires_off
        jsr restore               ; this puts the old header back
        jsr commit                ; so the new pointers are written after it
        cli
        lda #0
        rts
@nopic: lda #2
        rts
@noroom:
        lda #1
        rts

; Copy the drawstring at sptr into gbuf, terminator included.  C = 1 if it
; does not fit, which leaves the picture untouched.
copybuf:
        lda #0
        sta glen
        sta glen+1
@cp:    lda glen+1
        cmp #2                  ; 512 bytes is the buffer
        bcs @over
        lda sptr
        sta ptr1
        lda sptr+1
        sta ptr1+1
        ldy #0
        lda (ptr1),y
        sta gbyte
        inc sptr
        bne @nb
        inc sptr+1
@nb:    lda glen
        clc
        adc gbuf
        sta ptr2
        lda glen+1
        adc gbuf+1
        sta ptr2+1
        ldy #0
        lda gbyte
        sta (ptr2),y
        inc glen
        bne @t
        inc glen+1
@t:     lda gbyte
        and #7
        cmp #7
        bne @cp
        ; the terminator is in the buffer but not part of the length
        lda glen
        bne @dec
        dec glen+1
@dec:   dec glen
        clc
        rts
@over:  sec
        rts

; Write the terminator at gbuf+glen.
putterm:
        lda glen
        clc
        adc gbuf
        sta ptr1
        lda glen+1
        adc gbuf+1
        sta ptr1+1
        ldy #0
        lda #7
        sta (ptr1),y
        rts

; Response curve: three bytes is the longest command the editor appends, and
; the buffer has room while its high byte is below two.
appcmd:
        sta gbyte
        lda glen+1
        beq @ok
        cmp #2
        bcs @no
        lda glen
        cmp #252                ; 256 + 252 = 508: three bytes still fit
        bcs @no
@ok:    lda gbyte
        jmp appbyte
@no:    rts

; A = byte to append; the terminator moves along behind it.
appbyte:
        sta gbyte
        lda glen
        clc
        adc gbuf
        sta ptr1
        lda glen+1
        adc gbuf+1
        sta ptr1+1
        ldy #0
        lda gbyte
        sta (ptr1),y
        inc glen
        bne @t
        inc glen+1
@t:     jmp putterm

; Read one key from the keyboard matrix.  The ROM stops filling $02DF while
; the Oric is in HIRES, so the scan is done here: AY register 14 selects the
; column, VIA port B bits 0-2 the row, and PB3 is 1 while the key is down.
; The editor waits for the release, so one press is one command.
getkey:
@scan:  ldy #0
@loop:  lda keytab,y
        jsr setcol
        lda keytab+1,y
        jsr setrow
        jsr rowread
        bne @hit
        tya
        clc
        adc #3
        tay
        cpy #KEYN
        bcc @loop
        jmp @scan
@hit:   sty gbyte
@rel:   ldy gbyte
        lda keytab,y
        jsr setcol
        ldy gbyte
        lda keytab+1,y
        jsr setrow
        jsr rowread
        bne @rel
        ldy gbyte
        lda keytab+2,y
        rts

; A = column 0-7; the AY's IO port selects it with one bit low.
setcol:
        sta tmpc
        lda #$0E
        sta $0301               ; AY register 14
        lda #$FF
        sta $030C               ; latch the register number
        lda #$DD
        sta $030C
        lda #1
        ldx tmpc
@sh:    cpx #0
        beq @have
        asl a
        dex
        bne @sh
@have:  eor #$FF
        sta $0301
        lda #$FD
        sta $030C               ; write the data byte
        lda #$DD
        sta $030C
        rts

; A = row 0-7
setrow:
        sta tmpc
        lda $0300
        and #$F8
        ora tmpc
        sta $0300
        ldx #6                  ; let the 4051 settle
@d:     dex
        bne @d
        rts

; A = 8 when the selected key is down, 0 when it is up.
rowread:
        lda $0300
        and #$08
        rts

; Q W E / A D / Z X C move the end of the line one cell.
move:
        lda gkey
        ldx #$FF
        ldy #$FF
        cmp #'Q'
        beq @go
        ldx #0
        cmp #'W'
        beq @go
        ldx #1
        cmp #'E'
        beq @go
        ldx #$FF
        ldy #0
        cmp #'A'
        beq @go
        ldx #1
        cmp #'D'
        beq @go
        ldx #$FF
        ldy #1
        cmp #'Z'
        beq @go
        ldx #0
        cmp #'X'
        beq @go
        ldx #1
        cmp #'C'
        beq @go
        rts
@go:    stx gdx                 ; pixel and paddr use tmpa/tmpb
        sty gdy
        jsr drawcross           ; rub them out
        jsr drawrubber
        lda gdx
        sta tmpc
        lda gkx
        ldy #31
        sty tmpd
        jsr addclamp
        sta gkx
        lda gdy
        sta tmpc
        lda gky
        ldy #23
        sty tmpd
        jsr addclamp
        sta gky
        jsr drawcross
        jsr drawrubber
        rts

; Full redraw from the buffer, then the cursor and rubber-band line.
redraw:
        jsr clear
        lda #0
        sta px
        sta py
        lda gbuf
        sta sptr
        lda gbuf+1
        sta sptr+1
        lda #0
        sta gdepth
        jsr rundraw
        jsr drawcross
        jsr drawrubber
        rts

; A 3-pixel cross at the end of the line, in inverse so it shows over both
; blank and drawn areas.
drawcross:
        lda #0
        sta overf
        lda #1
        sta invf
        lda gkx
        jsr cellx
        sta tmpx
        lda gky
        jsr celly
        sta tmpy
        jsr pixel
        lda tmpx
        beq @skin
        dec tmpx
        jsr pixel
        inc tmpx
@skin:  lda tmpx
        cmp #239
        bcs @skipr
        inc tmpx
        jsr pixel
        dec tmpx
@skipr: lda tmpy
        beq @skipu
        dec tmpy
        jsr pixel
        inc tmpy
@skipu: lda tmpy
        cmp #191
        bcs @done
        inc tmpy
        jsr pixel
        dec tmpy
@done:  rts

; The line from the last fixed point to the end of the line, in inverse.
drawrubber:
        lda gkx
        cmp px
        bne @do
        lda gky
        cmp py
        bne @do
        rts
@do:    lda px
        jsr cellx
        sta lx0
        lda py
        jsr celly
        sta ly0
        lda gkx
        jsr cellx
        sta lx1
        lda gky
        jsr celly
        sta ly1
        lda #0
        sta overf
        lda #1
        sta invf
        jsr line
        rts

; ENTER: PTR_FINDATOS moves past the new string and the picture index entry
; points at it.  The old drawstring stays behind as garbage, exactly as an
; amended text does.
commit:
        ; buffer end, in Oric memory
        lda gbuf
        clc
        adc glen
        sta tmpa
        lda gbuf+1
        adc glen+1
        sta tmpb
        ; ... as a Spectrum address
        lda tmpb
        clc
        adc #$4C
        sta tmpb
        lda tmpa
        sta FINDAT
        lda tmpb
        sta FINDAT+1
        ; index value: the buffer's Spectrum address
        lda gbuf
        sta tmpa
        lda gbuf+1
        clc
        adc #$4C
        sta tmpb
        ; index entry address = PTR_GRAPH + 2*loc
        lda gfxloc
        asl a
        sta tmpd
        lda #0
        rol a
        sta tmpc
        sec
        lda $B3F1
        sbc #$00
        sta ptr1
        lda $B3F2
        sbc #$4C
        sta ptr1+1
        clc
        lda ptr1
        adc tmpd
        sta ptr1
        lda ptr1+1
        adc tmpc
        sta ptr1+1
        ldy #0
        lda tmpa
        sta (ptr1),y
        iny
        lda tmpb
        sta (ptr1),y
        rts
.endif                  ; GFXEDIT

; ---------------------------------------------------------------- helpers
; Settle after a mode change: the ULA samples the attribute byte once a
; frame, so a few frames are needed.  (The first version of this loop was a
; fifth of a frame, and clearing the screen straight afterwards wiped the
; attribute before the ULA had seen it, leaving the display in HIRES.)
settle:
        ldx #120
@out:   ldy #0
@in:    dey
        bne @in
        dex
        bne @out
        rts

; Copy X pages from (ptr1) to (ptr2), advancing both.
copypg:
        ldy #0
@byte:  lda (ptr1),y
        sta (ptr2),y
        iny
        bne @byte
        inc ptr1+1
        inc ptr2+1
        dex
        bne copypg
        rts

; Read the byte at the Oric address in tmpc/tmpd, mapping anything the bitmap
; covers through the saved copy.  Leaves A = byte.
dbbyte:
        lda tmpd
        cmp #$A0
        bcs @copy
        lda tmpc
        sta ptr1
        lda tmpd
        sta ptr1+1
        ldy #0
        lda (ptr1),y
        rts
@copy:  lda tmpc
        clc
        adc cbase
        sta ptr1
        lda tmpd
        adc cbase+1
        clc
        adc #$60                ; +$6000 is -$A000 in 16 bits
        sta ptr1+1
        ldy #0
        lda (ptr1),y
        rts

; Next drawstring byte: fetch at sptr, then advance it.
fetch:
        lda sptr
        sta tmpc
        lda sptr+1
        sta tmpd
        jsr dbbyte
        inc sptr
        bne @done
        inc sptr+1
@done:  rts

; ================================================================ pixels
; Destination byte for (tmpx, tmpy); returns the mask in A and Y = 0.
paddr:
        lda tmpy
        sta tmpa
        lda #0
        sta tmpb
        asl tmpa
        rol tmpb
        asl tmpa
        rol tmpb
        asl tmpa
        rol tmpb                ; y*8
        lda tmpa
        sta ptr2
        lda tmpb
        sta ptr2+1
        asl tmpa
        rol tmpb
        asl tmpa
        rol tmpb                ; y*32
        clc
        lda tmpa
        adc ptr2
        sta tmpa
        lda tmpb
        adc ptr2+1
        sta tmpb                ; y*40
        lda tmpb
        clc
        adc #>HIRES
        sta ptr1+1
        lda tmpa
        sta ptr1
        lda tmpx
        ldx #0
@div:   cmp #6
        bcc @rem
        sbc #6
        inx
        bne @div
@rem:   sta tmpa                ; x mod 6
        clc
        txa
        adc ptr1
        sta ptr1
        bcc @mask
        inc ptr1+1
@mask:  ldy tmpa
        lda mask6,y
        ldy #0
        rts

; Plot (tmpx, tmpy) honouring the flags in overf/invf.
pixel:
        lda tmpy
        cmp #192
        bcs @out
        lda tmpx
        cmp #240
        bcs @out
        lda overf
        and invf
        bne @out
        jsr paddr
        ldx invf
        beq @set
        eor (ptr1),y
        sta (ptr1),y
        rts
@set:   ora (ptr1),y
        sta (ptr1),y
@out:   rts

; A = 1 if (tmpx, tmpy) is set (or off screen), else 0.
solid:
        lda tmpy
        cmp #192
        bcs @yes
        lda tmpx
        cmp #240
        bcs @yes
        jsr paddr
        and (ptr1),y
        beq @no
@yes:   lda #1
        rts
@no:    lda #0
        rts

; Cell coordinates to pixels.
xpix:   .byte 0, 7, 15, 22, 30, 37, 45, 52, 60, 67, 75, 82, 90, 97
        .byte 105, 112, 120, 127, 135, 142, 150, 157, 165, 172, 180, 187
        .byte 195, 202, 210, 217, 225, 232

cellx:                          ; A = cell x, returns pixel x
        tax
        lda xpix,x
        rts

celly:                          ; A = cell y, returns pixel y
        asl a
        asl a
        asl a
        rts

; Plot the current point.
setp:
        lda px
        jsr cellx
        sta tmpx
        lda py
        jsr celly
        sta tmpy
        jmp pixel

; Bresenham between (lx0,ly0) and (lx1,ly1), in pixels.
line:                           ; DDA: one major-axis step per iteration,
                                ; minor steps when the error reaches n.
        lda lx1
        sec
        sbc lx0
        bcs @xp
        eor #$FF
        adc #0
        sta dxs
        lda #$FF
        sta lsx
        jmp @y
@xp:    sta dxs
        lda #1
        sta lsx
@y:     lda ly1
        sec
        sbc ly0
        bcs @yp
        eor #$FF
        adc #0
        sta dys
        lda #$FF
        sta lsy
        jmp @pick
@yp:    sta dys
        lda #1
        sta lsy
@pick:  lda dxs
        cmp dys
        bcc @ymaj
        sta by1                 ; n, the major length
        sta by0                 ; steps left
        lda dys
        sta bx0                 ; m, the minor length
        lda #0
        sta bx1                 ; major axis: 0 = x, 1 = y
        jmp @run
@ymaj:  lda dys
        sta by1
        sta by0
        lda dxs
        sta bx0
        lda #1
        sta bx1
@run:   lda #0
        sta lerr
@loop:  lda lx0
        sta tmpx
        lda ly0
        sta tmpy
        jsr pixel
        lda by0
        beq @done
        dec by0
        lda lerr
        clc
        adc bx0
        sta lerr
        bcs @minor
        cmp by1
        bcc @major
@minor: sbc by1
        sta lerr
        lda bx1
        bne @miny
        lda ly0
        clc
        adc lsy
        sta ly0
        jmp @major
@miny:  lda lx0
        clc
        adc lsx
        sta lx0
@major: lda bx1
        bne @majy
        lda lx0
        clc
        adc lsx
        sta lx0
        jmp @loop
@majy:  lda ly0
        clc
        adc lsy
        sta ly0
        jmp @loop
@done:  rts

; A = a cell coordinate, tmpc = signed delta, tmpd = largest value.
addclamp:
        bit tmpc
        bmi @neg
        clc
        adc tmpc
        cmp tmpd
        bcc @done
        beq @done
        lda tmpd
        rts
@neg:   clc
        adc tmpc
        bcs @done
        lda #0
@done:  rts

; Flood fill from (tmpx, tmpy).  Setting a pixel is what marks it, so the walk
; terminates; the stack is bounded like PAWS' own shade.
;
; The run is walked as bytes rather than pixels: paddr is worked out once for
; the run's first pixel and then carried, with the mask shifted right one bit
; per pixel and the pointer advanced every six.  That is what makes the fill
; affordable - paddr's /6 loop is the expensive part, and it used to run for
; every pixel tested and every pixel painted.
fill:
        lda #0
        sta fsp
        jsr solid
        bne @done
@scan:  lda tmpx
        beq @run
        dec tmpx
        jsr solid
        beq @scan
        inc tmpx
@run:   lda tmpx
        sta fsx
        jsr paddr               ; byte and mask for the run's first pixel
        sta fmask
        lda ptr1                ; the walk needs its own pointer: the seed
        sta ptr4                ; tests call solid, which recomputes ptr1
        lda ptr1+1
        sta ptr4+1
@col:   ldy #0                  ; pushxy leaves Y as the stack index
        lda (ptr4),y
        and fmask
        bne @next
        lda fmask
        ora (ptr4),y
        sta (ptr4),y
        jsr seedud
        inc tmpx
        lda tmpx
        cmp #240
        bcs @next
        lsr fmask
        bne @col
        lda #$20                ; mask6's first entry: next byte
        sta fmask
        inc ptr4
        bne @col
        inc ptr4+1              ; the run can cross a page
        jmp @col
@next:  lda fsp
        beq @done
        dec fsp
        lda fsp
        asl a
        tay
        lda fst,y
        sta tmpx
        lda fst+1,y
        sta tmpy
        jsr solid
        bne @next
        jmp @scan
@done:  rts

; Seed the blank runs touching this column on the rows above and below.
seedud:
        lda tmpy
        beq @down
        dec tmpy
        jsr seedone
        inc tmpy
@down:  lda tmpy
        cmp #191
        bcs @out
        inc tmpy
        jsr seedone
        dec tmpy
@out:   rts

; Push (tmpx, tmpy) when it is blank and starts a run (its left neighbour is
; filled); that keeps one stack entry per run rather than per pixel.
seedone:
        jsr solid
        bne @no
        lda fsp
        cmp #8
        bcs @no
        lda tmpx
        cmp fsx
        beq @push
        dec tmpx
        jsr solid
        sta tmpa
        inc tmpx
        lda tmpa
        beq @no
@push:  jsr pushxy
@no:    rts

pushxy:                         ; push the current point
        lda fsp
        asl a
        tay
        lda tmpx
        sta fst,y
        lda tmpy
        sta fst+1,y
        inc fsp
        rts

; BLOCK: cells bx0..by1, drawn as a solid rectangle.
blk:
        lda bx0
        cmp bx1
        bcc @xok
        lda bx1
        sta tmpc
        lda bx0
        sta bx1
        lda tmpc
        sta bx0
@xok:   lda by0
        cmp by1
        bcc @yok
        lda by1
        sta tmpc
        lda by0
        sta by1
        lda tmpc
        sta by0
@yok:   lda bx0
        jsr cellx
        sta bx0
        lda bx1
        jsr cellx
        clc
        adc #7
        sta bx1
        lda by0
        jsr celly
        sta by0
        lda by1
        jsr celly
        clc
        adc #7
        sta by1
        lda by0
        sta tmpy
@row:   lda bx0
        sta tmpx
@col:   jsr pixel
        lda tmpx
        cmp bx1
        beq @rowend
        inc tmpx
        jmp @col
@rowend:
        lda tmpy
        cmp by1
        beq @done
        inc tmpy
        jmp @row
@done:  rts

; TEXT: draw one 8x8 glyph from the ROM character set at (gx, gy).
glyph:
        sec
        sbc #32
        bcc @end
        cmp #96
        bcc @ok
@end:   rts
@ok:    sta tmpa
        lda #0
        sta tmpb
        asl tmpa
        rol tmpb
        asl tmpa
        rol tmpb
        asl tmpa
        rol tmpb
        clc
        lda tmpa
        adc font
        sta gptr
        lda tmpb
        adc font+1
        sta gptr+1
        lda gx
        jsr cellx
        sta gx
        lda gy
        jsr celly
        sta gy
        lda #0
        sta grow
@row:   lda gptr
        sta ptr1
        lda gptr+1
        sta ptr1+1
        ldy grow
        lda (ptr1),y
        sta bits
        lda #0
        sta gcol
@col:   asl bits
        bcc @skip
        lda gx
        clc
        adc gcol
        sta tmpx
        lda gy
        clc
        adc grow
        sta tmpy
        jsr pixel
@skip:  inc gcol
        lda gcol
        cmp #8
        bcc @col
        inc grow
        lda grow
        cmp #8
        bcc @row
        rts

; ============================================================ interpreter
; One drawstring, from sptr.
rundraw:
        jsr fetch
        sta op
        and #7
        cmp #7
        beq @end
        lda op
        lsr a
        lsr a
        lsr a
        and #1
        sta overf
        lda op
        lsr a
        lsr a
        lsr a
        lsr a
        and #1
        sta invf
        lda op
        and #7
        asl a
        tay
        lda jtab,y
        sta ptr4
        lda jtab+1,y
        sta ptr4+1
        jmp (ptr4)
@end:   rts

c0:                             ; absolute: move / plot
        jsr fetch
        sta px
        jsr fetch
        sta py
        jsr setp
        jmp rundraw

c1:                             ; relative: move / line
        lda px
        jsr cellx
        sta lx0
        lda py
        jsr celly
        sta ly0
        jsr fetch
        sta tmpc
        lda #31
        sta tmpd
        lda px
        jsr addclamp
        sta px
        jsr fetch
        sta tmpc
        lda #23
        sta tmpd
        lda py
        jsr addclamp
        sta py
        lda px
        jsr cellx
        sta lx1
        lda py
        jsr celly
        sta ly1
        jsr line
        jmp rundraw

c2:                             ; FILL, BLOCK, SHADE
        lda op
        and #$30
        beq @fill               ; no flag bits at all: FILL
        cmp #$10
        beq @block
        jsr fetch               ; SHADE x, y, pattern (pattern unused)
        jsr cellx
        sta tmpx
        jsr fetch
        jsr celly
        sta tmpy
        jsr fetch
        jsr fill
        jmp rundraw
@block: jsr fetch               ; BLOCK x0, y0, x1, y1
        sta bx0
        jsr fetch
        sta by0
        jsr fetch
        sta bx1
        jsr fetch
        sta by1
        jsr blk
        jmp rundraw
@fill:  jsr fetch               ; FILL x, y
        jsr cellx
        sta tmpx
        jsr fetch
        jsr celly
        sta tmpy
        jsr fill
        jmp rundraw

c3:                             ; GOSUB: draw another location's drawstring
        jsr fetch
        jsr entry
        bcs @skip
        lda gdepth
        cmp #2
        bcs @skip
        ldx gdepth
        lda sptr
        sta gstack,x
        lda sptr+1
        sta gstack+1,x
        inc gdepth
        jsr rundraw
        dec gdepth
        ldx gdepth
        lda gstack,x
        sta sptr
        lda gstack+1,x
        sta sptr+1
@skip:  jmp rundraw

c4:                             ; TEXT x, y, char
        jsr fetch
        sta gx
        jsr fetch
        sta gy
        jsr fetch
        jsr glyph
        jmp rundraw

c5:                             ; INK / FLASH: no Oric equivalent here
c6:     jmp rundraw              ; PAPER / BRIGHT

jtab:   .word c0, c1, c2, c3, c4, c5, c6

; ============================================================== database
; A = location number; sets sptr to its drawstring, C = 0, or C = 1 if there
; is no such location.  Reads the picture index directly: this runs before
; the slice copy, with the database intact.
entry:
        cmp NUMLOC
        bcc @ok
        sec
        rts
@ok:    asl a                   ; 2*loc
        sta tmpd
        lda #0
        rol a
        sta tmpc
        sec
        lda $B3F1               ; PTR_GRAPH, Spectrum address
        sbc #$00
        sta ptr1
        lda $B3F2
        sbc #$4C                ; -> Oric address
        sta ptr1+1
        clc
        lda ptr1
        adc tmpd
        sta ptr1
        lda ptr1+1
        adc tmpc
        sta ptr1+1
        ldy #0
        lda (ptr1),y
        sta tmpa
        iny
        lda (ptr1),y
        sec
        sbc #$4C
        sta sptr+1
        lda tmpa
        sbc #$00
        sta sptr
        clc
        rts

; Has this location's picture been drawn?  A = location, returns 1 if so.
_pic_drawn:
        jsr bitof
        and PICMAP,x
        beq @no
        lda #1
        rts
@no:    lda #0
        rts

; Mark it drawn.  A = location.
_pic_mark:
        jsr bitof
        ora PICMAP,x
        sta PICMAP,x
        rts

; A = location; X = byte index, A = the bit.  Shifted rather than looked up:
; the eight-byte table this replaces was the last thing in RODATA to give up
; when the fill needed the room.
bitof:
        tay
        and #7
        tax
        lda #1
        cpx #0
        beq @have
@sh:    asl a
        dex
        bne @sh
@have:  tya
        lsr a
        lsr a
        lsr a
        tax
        rts

; Where the saved copy goes, and whether there is room for it.  It starts
; just past the position buffer, which lives at PTR_FINDATOS.
; C = 1 when the database has no room below the bitmap.
room:
        sec
        lda FINDAT              ; low
        sbc #$F8
        sta cbase
        lda FINDAT+1
        sbc #$49                ; cbase = FINDATOS - $49F8 (+520)
        sta cbase+1
        lda cbase+1
        cmp #$87
        bcc @ok
        bne @no
        lda cbase
        cmp #$C0                ; cbase + $1800 + $40 must stay below $A000
        bcc @ok
        beq @ok
@no:    sec
        rts
@ok:    clc
        rts

; ---------------------------------------------------------------- display
hires_on:
        lda #$1C
        bne hires_mode
hires_off:
        lda #$18
hires_mode:
        sta ATTRCEL
        jmp settle

clear:
        lda #0
        sta ptr1
        lda #$A0
        sta ptr1+1
        ldx #31
@page:  lda #$40
        ldy #0
@byte:  sta (ptr1),y
        iny
        bne @byte
        inc ptr1+1
        dex
        bne @page
        ldy #0
@tail:  sta (ptr1),y
        iny
        cpy #64
        bne @tail
        lda #$1C
        sta ATTRCEL
        rts

; Save the slice and the stack, then identify the ROM font.
save:
        lda #0
        sta ptr1
        lda #$A0
        sta ptr1+1
        lda cbase
        sta ptr2
        lda cbase+1
        sta ptr2+1
        ldx #SLICE
        jsr copypg
        lda #0
        sta ptr1
        lda #$B8
        sta ptr1+1
        clc
        lda cbase
        adc #0
        sta ptr2
        lda cbase+1
        adc #SLICE
        sta ptr2+1
        ldx #STACKPG
        jsr copypg
        ; font: both ROMs begin their table with the blank space glyph; on
        ; the Atmos that is $FC78, on the Oric-1 $FC78 holds the '!' glyph.
        lda FONTATM
        ora FONTATM+1
        bne @alt
        lda #<FONTATM
        sta font
        lda #>FONTATM
        sta font+1
        rts
@alt:   lda #<FONTOR1
        sta font
        lda #>FONTOR1
        sta font+1
        rts

restore:
        ; font: 768 glyphs back to $B500
        lda font
        sta ptr1
        lda font+1
        sta ptr1+1
        lda #0
        sta ptr2
        lda #>FONTRAM
        sta ptr2+1
        ldx #3
        jsr copypg
        ; stack
        lda cbase
        sta ptr1
        lda cbase+1
        sta ptr1+1
        lda #0
        sta ptr2
        lda #$B8
        sta ptr2+1
        ldx #STACKPG
        jsr copypg
        ; slice
        lda cbase
        sta ptr1
        lda cbase+1
        sta ptr1+1
        lda #0
        sta ptr2
        lda #$A0
        sta ptr2+1
        ldx #SLICE
        jmp copypg

; ---------------------------------------------------------------- entry
; unsigned char pic_show(void)
;   0 = drawn, 1 = no room below the bitmap, 2 = no picture here.
_pic_show:
        jsr room
        bcs @noroom
        lda _pic_loc
        jsr entry
        bcs @nopic
        lda sptr
        sta ptr1
        lda sptr+1
        sta ptr1+1
        ldy #0
        lda (ptr1),y
        cmp #7
        bne @have
@nopic: lda #2
        rts
@have:  jsr save
        jsr hires_on
        sei                     ; keep the ROM's cursor flash off the picture
        jsr clear
        lda #0
        sta gdepth
        jsr rundraw
        cli
.ifdef GFXEDIT
        jsr _pic_after_draw     ; C/D act on the picture while it is up
        tax                     ; 0 = copied or saved, no key wait
        beq @nokey
.endif
@wait:  lda $02DF               ; ROM keyboard: bit 7 set means a key
        bpl @wait
        and #$7F
@nokey:
        jsr hires_off
        jsr restore
        lda #0
        rts
@noroom:
        lda #1
        rts
