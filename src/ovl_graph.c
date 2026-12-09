/*
 * Graphics overlay: A Amend, S Size, P Print, C printer copy, D Screen$.
 *
 * The editor itself does not have room for the picture renderer.  This module
 * links src/pic.s, so P draws through the same renderer as the game, and A
 * opens that renderer's rubber-band drawing screen: move the end of the line
 * with Q W E / A D / Z X C, fix a line with L, plot with P, make a relative
 * move with R, and ENTER finishes.  The new drawstring is written into the
 * database's free gap in PAWS' own encoding, so the stored format is exactly
 * the Spectrum one.
 */
#include <string.h>

#include "paw.h"

#define PTR_GRAPH 0xFFF1
#define PTR_GRAPHATTR 0xFFF3
#define PTR_FINDATOS 0xFFED
#define PTR_INICIOGRAFICOS 0xFFEF
#define OFF_NUMLOC 325

unsigned char *db = (unsigned char *)DB_BASE;
unsigned char *posbuf;      /* oric-editor's tape helpers only reference it */
unsigned char pic_loc;
static unsigned char pic_action;        /* 0 show, 1 copy, 2 save */
static unsigned char pic_result;
unsigned char pic_show(void);
unsigned char gfx_edit(unsigned char loc);

static unsigned pget(unsigned a);
static unsigned char ed_num(void);

unsigned char paw_ok(void)
{
    return (unsigned char)(pget(0xFFFD) == MAINS);
}

static unsigned bget(unsigned a) { return db[a - MAINS]; }

static unsigned pget(unsigned a)
{
    unsigned o = a - MAINS;
    return (unsigned)db[o] | ((unsigned)db[o + 1] << 8);
}

static unsigned char ed_num(void)
{
    unsigned char c, any = 0;
    unsigned n = 0;
    for (;;) {
        c = get_key();
        if (c == 13)
            break;
        if ((c == 8 || c == 127) && any) {
            n /= 10;
            any = (unsigned char)(n != 0);
            echo_backspace();
        } else if (c >= '0' && c <= '9') {
            unsigned t = n * 10u + (unsigned)(c - '0');
            if (t <= 255u) {
                n = t;
                out_char((char)c);
                out_flush();
                any = 1;
            }
        }
    }
    out_char('\n');
    out_flush();
    return (unsigned char)n;
}

static void pause_key(void)
{
    print_str("\n\nKey?");
    out_flush();
    get_key();
}

static unsigned char read_pic(void)
{
    unsigned char i;
    print_str("\n\nPic? ");
    out_flush();
    i = ed_num();
    if (i >= bget(MAINS + OFF_NUMLOC)) {
        print_str("Bad picture");
        pause_key();
        return 255;
    }
    return i;
}

static void draw_pic(void)
{
    unsigned char i = read_pic(), r;
    if (i == 255)
        return;
    pic_loc = i;
    pic_action = 0;
    r = pic_show();
    if (r == 2)
        print_str("No picture");
    else if (r == 1)
        print_str("No room");
    if (r)
        pause_key();
}

static void pic_size(void)
{
    unsigned char i = read_pic();
    unsigned a, b;
    if (i == 255)
        return;
    a = pget(pget(PTR_GRAPH) + 2u * i);
    b = pget(pget(PTR_GRAPH) + 2u * (i + 1u));
    print_str("\n\nSize ");
    print_num((unsigned char)(b - a));
    pause_key();
}

/* D: the Oric counterpart of a Spectrum SCREEN$ - the 240x200 HIRES bitmap
 * in one code block, named by the writer and loadable again at $A000. */

static char sname[17];

static unsigned char read_name(void)
{
    unsigned char n = 0, c;

    print_str("\n\nFilename? ");
    out_flush();
    for (;;) {
        c = get_key();
        if (c == 13)
            break;
        if ((c == 8 || c == 127) && n) {
            n--;
            echo_backspace();
        } else if (n < 16 && c >= 32 && c < 127) {
            sname[n++] = (char)c;
            out_char((char)c);
            out_flush();
        }
    }
    sname[n] = 0;
    out_char('\n');
    out_flush();
    return n;
}

#ifndef HOSTTEST
/* C: ESC/P (Epson 8-pin) screen copy.  The picture is 240 dots wide, so one
 * band is 30 bytes of eight rows and 200 lines are 25 bands.  The copy is one
 * bit per pixel, taken from the HIRES bytes that are on the screen now. */
static void printer_copy(void)
{
    unsigned y, x;
    unsigned char col, k;

    printer_init();
    for (y = 0; y < 200u; y += 8u) {
        printer_put(27);
        printer_put('*');
        printer_put(0);             /* single density, 8 pins */
        printer_put(30);            /* 30 * 8 = 240 dots */
        printer_put(0);
        for (col = 0; col < 30; col++) {
            unsigned char bits = 0;
            for (k = 0; k < 8; k++) {
                x = (unsigned)col * 8u + k;
                if (*(unsigned char *)(0xA000u + y * 40u + x / 6u) &
                    (unsigned char)(1u << (5u - (x % 6u))))
                    bits |= (unsigned char)(0x80u >> k);
            }
            printer_put((char)bits);
        }
        printer_put('\r');
        printer_put('\n');
    }
    printer_put(12);                /* form feed */
}
#endif

/* Called by pic_show while the picture is still on the screen, before the
 * database and the text screen are put back.  1 = wait for a key as usual. */
unsigned char pic_after_draw(void)
{
    if (pic_action == 1) {
#ifdef HOSTTEST
        printer_put(0);
#else
        printer_copy();
#endif
        return 0;
    }
    if (pic_action == 2) {
        pic_result = tape_save_screen(sname);
        return 0;
    }
    return 1;
}

static void report(unsigned char r, const char *ok)
{
    oric_clrscr();
    if (r == 1)
        print_str("No room");
    else if (r == 2)
        print_str("No picture");
    else
        print_str(ok);
    pause_key();
}

static void copy_pic(void)
{
    unsigned char i = read_pic(), r;

    if (i == 255)
        return;
    pic_loc = i;
    pic_action = 1;
    r = pic_show();
    pic_action = 0;
    report(r, "Copied to the printer");
}

static void screen_pic(void)
{
    unsigned char i = read_pic(), r;

    if (i == 255)
        return;
    if (!read_name()) {
        print_str("\n\nCancelled");
        pause_key();
        return;
    }
    pic_loc = i;
    pic_action = 2;
    pic_result = 0;
    r = pic_show();
    pic_action = 0;
    if (r)
        report(r, "");
    else
        report(0, pic_result ? "Screen saved" : "Tape error");
}

static void amend(void)
{
    unsigned char i, r;

    i = read_pic();
    if (i == 255)
        return;
    /* A17C's screen has its key menu on the Spectrum's lower text area; the
     * Oric picture is the whole screen, so the keys are shown first. */
    print_str("\n\nQ W E / A D / Z X C move\n"
              "L line  P plot  R move\n"
              "ENTER ends the edit");
    pause_key();
    r = gfx_edit(i);
    /* The picture covered the TEXT screen; the shared renderer restores the
     * database and the character set, not the rest of the screen. */
    oric_clrscr();
    if (r == 1)
        print_str("No room in the gap");
    else if (r == 2)
        print_str("No picture");
    else
        print_str("Amended");
    pause_key();
}

#ifdef HOSTTEST
int graph_main(void)
#else
int main(void)
#endif
{
    drain_keys();
    for (;;) {
        unsigned char choice;
        oric_clrscr();
        print_str("Graphics\n\n"
                  "A Amend\n"
                  "S Size\n"
                  "P Print\n"
                  "C Copy\n"
                  "D Screen$\n"
                  "Z Main Menu");
        print_str("\n\nOption");
        out_flush();
        choice = get_key();
        if (choice == 13)
            continue;
        skip_next_enter();
        switch (choice) {
        case 'A': amend(); break;
        case 'S': pic_size(); break;
        case 'P': draw_pic(); break;
        case 'C': copy_pic(); break;
        case 'D': screen_pic(); break;
        case 'Z':
            print_str("\n\nInsert PAWS editor tape,\npress key.");
            out_flush();
            get_key();
            tape_boot_program("PAWS");
            return 0;
        }
    }
}
