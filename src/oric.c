/*
 * Oric hardware layer: TEXT screen (40x28 at $BB80), keyboard via the ROM
 * interrupt handler (cc65 conio) and tape through the Oric ROM routines.
 */
#include <conio.h>
#include <string.h>
#include <atmos.h>

#include "paw.h"

#define SCRW 40
#define SCRH 28

void hw_clear(void)
{
    clrscr();
    text_reset();
}

void hw_gotoxy(unsigned char x, unsigned char y)
{
    gotoxy(x, y);
}

void hw_put(char c, unsigned char x, unsigned char y)
{
    gotoxy(x, y);
    cputc(c);
}

/* Write a raw attribute byte (Oric serial attribute: $00-$07 ink,
 * $10-$17 paper) straight into screen memory.  conio refuses control
 * characters, so this cannot go through cputc(). */
void hw_attr(unsigned char a, unsigned char x, unsigned char y)
{
    if (x < SCRW && y < SCRH)
        *(unsigned char *)(0xBB80u + (unsigned)y * SCRW + x) = a;
}

void hw_scroll(void)
{
    unsigned char x;
    unsigned char *scr = (unsigned char *)0xBB80;
    memmove(scr, scr + SCRW, (unsigned)(SCRH - 1) * SCRW);
    for (x = 0; x < SCRW; x++)
        hw_put(' ', x, SCRH - 1);
}

void oric_clrscr(void)
{
    hw_clear();
    text_reset();        /* clear the text cursor as well as the screen: the
                          * menu pages are reprinted, and without this every
                          * page after the first would start mid-row */
    hw_gotoxy(0, 0);
}

#ifdef EDITOR
/* Sub-menus act on the letter; if the writer still pressed ENTER afterwards,
 * swallow it once rather than letting it answer the next prompt. */
static unsigned char skip_enter;

void skip_next_enter(void)
{
    skip_enter = 1;
}

/* The tape loader can leave "CLOAD"/"RUN" in the ROM's key buffer.  With a
 * single-key menu those would choose pages by themselves, so empty it before
 * the first menu is drawn.  Reading KEYBUF does not clear it; cgetc() does. */
void drain_keys(void)
{
    skip_enter = 0;
    while (*(volatile unsigned char *)0x02DF & 0x80)
        (void)get_key();
}
#endif

unsigned char get_key(void)
{
    unsigned char c = cgetc();

#ifdef EDITOR
    if (skip_enter) {
        skip_enter = 0;
        if (c == 13 || c == 10)
            c = cgetc();
    }
#endif
    if (c >= 'a' && c <= 'z')
        c -= 32;
    return c;
}

/* ------------------------------------------------------------------ */
/* tape                                                               */
/*                                                                    */
/* BASIC's CLOAD and CSAVE finish by jumping into the interpreter      */
/* loop, so they cannot be called from machine code: the caller never  */
/* gets control back.  The routines they are built from do return, and */
/* are used directly here.                                             */
/*                                                                    */
/*   $E76A  set up the VIA and the cassette timers                    */
/*   $E585  write the leader                                          */
/*   $E607  write $24, the 9-byte header and the name                 */
/*   $E62E  write the data block                                      */
/*   $E4AC  find a block, read its header and its name                */
/*   $E4E0  read the data block                                       */
/*                                                                    */
/* A header is nine bytes followed by the NUL-terminated name:        */
/*    00 00 00 00  end hi/lo  start hi/lo  autostart                  */
/*                                                                    */
/* They work in the page 2 BASIC workspace ($024D, $025A, $025B,      */
/* $027F, $0293, $02A8..$02B0), which the C program does not use.      */
/* The cassette motor is VIA port B bit 6, at $0300.                  */
/* ------------------------------------------------------------------ */

#define ZP(a)     (*(unsigned char *)(a))
#define VIA_ORB   0x0300

static void tape_prepare(const char *name)
{
    unsigned char i;

    ZP(0x024D) = 0;                 /* no fast-sync mode */
    ZP(0x025A) = 0;                 /* not a VERIFY */
    ZP(0x025B) = 0;

    if (!name)                      /* NULL = accept any name */
        name = "";
    /* Oric tape names are a fixed ten characters, space padded (that is what
     * cc65, the ROM's CSAVE and tools/orictap.py write).  A shorter name
     * followed by NUL is found but never accepted: the ROM compares all ten
     * bytes, so "PAWS TEST" would not match "PAWS TEST ". */
    for (i = 0; i < 10 && name[i]; ++i)
        ZP(0x027F + i) = (unsigned char)name[i];
    while (i < 10)
        ZP(0x027F + i++) = ' ';
    ZP(0x027F + i) = 0;
}

static unsigned char tape_write(unsigned addr, unsigned len, const char *name)
{
    unsigned last = addr + len - 1u;

    tape_prepare(name);

    ZP(0x02B0) = 0x00;              /* header, exactly as CSAVE writes it */
    ZP(0x02AF) = 0x00;
    ZP(0x02AE) = 0x00;
    ZP(0x02AD) = 0x00;
    ZP(0x02AC) = (unsigned char)(last >> 8);
    ZP(0x02AB) = (unsigned char)last;
    ZP(0x02AA) = (unsigned char)(addr >> 8);
    ZP(0x02A9) = (unsigned char)addr;
    ZP(0x02A8) = 0x00;              /* no autostart */

    __asm__("jsr $e76a");
    __asm__("jsr $e585");           /* leader */
    __asm__("jsr $e607");           /* $24, header, name */
    ZP(0x02A9) = (unsigned char)addr;
    ZP(0x02AA) = (unsigned char)(addr >> 8);
    __asm__("jsr $e62e");           /* data */

    ZP(VIA_ORB) = 0x00;             /* motor off */
    __asm__("cli");                 /* $E76A runs with interrupts off */
    return 1;
}

static unsigned char tape_read(unsigned addr, unsigned len, const char *name)
{
    unsigned start, end;

    tape_prepare(name);

    __asm__("jsr $e76a");
    __asm__("jsr $e4ac");           /* sync, header, name */

    start = (unsigned)ZP(0x02A9) | ((unsigned)ZP(0x02AA) << 8);
    end = (unsigned)ZP(0x02AB) | ((unsigned)ZP(0x02AC) << 8);

    if (start != addr || end != addr + len - 1u) {
        ZP(VIA_ORB) = 0x00;
        __asm__("cli");
        return 0;
    }

    __asm__("jsr $e4e0");           /* data */

    ZP(VIA_ORB) = 0x00;
    __asm__("cli");
    return 1;
}

unsigned char tape_save_db(const char *name)
{
    return tape_write(DB_BASE, DB_LEN, name ? name : (const char *)"PAWS DB");
}

unsigned char tape_load_db(const char *name)
{
    if (!tape_read(DB_BASE, DB_LEN, name ? name : (const char *)""))
        return 0;
    return paw_ok();
}

unsigned char tape_save_pos(const char *name)
{
    return tape_write((unsigned)posbuf, 520, "PAWS POS");
}

unsigned char tape_load_pos(const char *name)
{
    return tape_read((unsigned)posbuf, 520, "PAWS POS");
}

#ifdef EDITOR
/*
 * Boot the program-only test tape.  The editor and the interpreter cannot be
 * in RAM together, but the interpreter does not need the editor once it runs:
 * the current database stays at $4700, and this block fills the program area
 * with the game build, an all-zero BSS included, then jumps to its start.
 *
 * The game tape is one fixed-size block ending at $46FF.  The final loader
 * runs from the unused $B800-$B97F area: the tape data overwrites everything
 * below $4700, including this C function, so it cannot return.
 */
void tape_boot_program(const char *name)
{
    static const unsigned char boot[] = {
        0x20, 0xE0, 0xE4,           /* jsr $E4E0: read the data block   */
        0xA9, 0x00,                 /* lda #$00                         */
        0x8D, 0x00, 0x03,           /* sta $0300: cassette motor off    */
        0x58,                       /* cli                              */
        0x4C, 0x0D, 0x05            /* jmp $050D: past cc65's BASIC hdr */
    };
    unsigned end;

    tape_prepare(name);
    /* Accept both "PAWS" (the full game tape) and "PAWS TEST" (the
     * program-only test tape) by comparing only the first four characters. */
    ZP(0x027F + 4) = 0;

    __asm__("jsr $e76a");           /* cassette timers                  */
    __asm__("jsr $e4ac");           /* find the block and read its header */

    /* A shipped game tape carries its own database after the program.  Stop
     * the load at the top of the program area, so the database already in
     * memory is the one the interpreter runs, never the tape's copy. */
    end = (unsigned)ZP(0x02AB) | ((unsigned)ZP(0x02AC) << 8);
    if (end > 0x46FF) {
        ZP(0x02AB) = 0xFF;
        ZP(0x02AC) = 0x46;
    }

    memcpy((void *)0xB800, boot, sizeof boot);
    __asm__("jsr $b800");
}

/* ------------------------------------------------------------------ */
/* printer                                                            */
/*                                                                    */
/* The Oric parallel port: eight data bits on VIA port A ($0301), the  */
/* strobe on port B bit 4 ($0300).  The printer takes the byte on the  */
/* falling edge of the strobe, which is the handshake Oricutron        */
/* emulates (it writes what arrives to printer_out.txt).  There is no  */
/* BUSY line to read in this port, so a short settle follows each byte */
/* instead of a handshake.                                             */
/* ------------------------------------------------------------------ */

#define VIA_ORA  0x0301
#define VIA_DDRB 0x0302

void printer_init(void)
{
    /* Reset the strobe low while PB4 is still an input: making it an output
     * first can turn a stale high into a falling edge and print a junk byte. */
    *(volatile unsigned char *)VIA_DDRB &= (unsigned char)~0x10;
    *(volatile unsigned char *)0x0300 = 0x00;
    *(volatile unsigned char *)VIA_DDRB |= 0x10;    /* PB4 is an output */
}

void printer_put(char c)
{
    unsigned n = 600;               /* a few ms, for a slow printer */

    __asm__("php");
    __asm__("sei");                 /* the ROM's keyboard scan writes port B */
    *(volatile unsigned char *)VIA_ORA = (unsigned char)c;
    *(volatile unsigned char *)0x0300 = 0x10;    /* strobe high */
    *(volatile unsigned char *)0x0300 = 0x00;    /* falling edge: take it */
    __asm__("plp");
    while (n--)
        ;
}

/* A picture saved for reloading, the Oric counterpart of a Spectrum
 * SCREEN$: one code block holding the 240x200 HIRES bitmap ($A000-$BF3F). */
unsigned char tape_save_screen(const char *name)
{
    return tape_write(0xA000u, 8000u, name);
}
#endif
