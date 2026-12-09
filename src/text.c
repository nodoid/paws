/*
 * PAWS text output: word wrap, print position, word buffering.
 * Hardware independent - the platform supplies hw_put()/hw_clear().
 */
#include "paw.h"

#define SCRW 40
#define SCRH 28

static char wbuf[48];
static unsigned char wlen;
static unsigned char pending_space;
unsigned char cx, cy;

#ifdef EDITOR
/* Printer sink: while it is on, print_str/out_char build 40-column lines and
 * send them to the parallel port instead of the screen.  The editors use it
 * for LPrint, so the listing code does not need a second copy. */
static unsigned char to_printer;
static unsigned char plen;

/* The printer line reuses wbuf: screen word wrapping is not running while
 * the sink is on, so the two can never hold data at the same time. */
#define PRW 40

static void pr_line(void)
{
    unsigned char i;

    for (i = 0; i < plen; i++)
        printer_put(wbuf[i]);
    printer_put('\r');
    printer_put('\n');
    plen = 0;
}

void out_printer(unsigned char on)
{
    if (on) {
        printer_init();
        plen = 0;
        to_printer = 1;
    } else if (to_printer) {
        pr_line();
        to_printer = 0;
    }
}

unsigned char out_printing(void)
{
    return to_printer;
}
#endif

/* PAWS colours.  The current attributes live in the screen stream on the
 * Oric, so they are written as attribute cells when they change; the cells
 * are counted as part of the line so the wrap stays correct. */
static unsigned char want_ink = 0;      /* black on white, the Oric default */
static unsigned char want_paper = 7;
static unsigned char scr_ink = 0;       /* what the screen already has */
static unsigned char scr_paper = 7;

/* Spectrum colour order -> Oric colour order:
 *   Spectrum 0 black 1 blue 2 red 3 magenta 4 green 5 cyan 6 yellow 7 white
 *   Oric-1   0 black 1 red  2 green 3 yellow  4 blue 5 magenta 6 cyan 7 white */
static const unsigned char spec2oric[8] = { 0, 4, 1, 5, 2, 6, 3, 7 };

void text_setink(unsigned char n)
{
    want_ink = spec2oric[n & 7];
}

void text_setpaper(unsigned char n)
{
    want_paper = spec2oric[n & 7];
}

/* Attribute cells needed before the next character, and their emission. */
static unsigned char attr_cells(void)
{
    return (unsigned char)((want_ink != scr_ink) + (want_paper != scr_paper));
}

static void put_attrs(void)
{
    if (want_ink != scr_ink) {
        hw_attr((unsigned char)(0x00 + want_ink), cx, cy);
        cx++;
        scr_ink = want_ink;
    }
    if (want_paper != scr_paper) {
        hw_attr((unsigned char)(0x10 + want_paper), cx, cy);
        cx++;
        scr_paper = want_paper;
    }
}

void text_reset(void)
{
    cx = 0;
    cy = 0;
    wlen = 0;
    pending_space = 0;
    /* The Oric resets the attributes to white on black at the start of every
     * text line, and that is also the PAWS default (ink 7, paper 0), so plain
     * text needs no attribute cells and keeps all 40 columns. */
    want_ink = scr_ink = 7;
    want_paper = scr_paper = 0;
}

static void newline(void)
{
    cx = 0;
    cy++;
    if (cy >= SCRH) {
        hw_scroll();
        cy = SCRH - 1;
    }
    /* Hardware: every line starts white on black. */
    scr_ink = 7;
    scr_paper = 0;
    hw_gotoxy(cx, cy);
}

static void put_raw(char c)
{
    hw_put(c, cx, cy);
    cx++;
}

static void flush_word(void)
{
    unsigned char i;
    if (!wlen)
        return;
    if ((unsigned)cx + (pending_space && cx ? 1u : 0u) +
        attr_cells() + wlen > SCRW)
        newline();
    if (pending_space && cx)
        put_raw(' ');
    put_attrs();
    for (i = 0; i < wlen; i++)
        put_raw(wbuf[i]);
    wlen = 0;
    pending_space = 0;
}

void out_char(char c)
{
#ifdef EDITOR
    if (to_printer) {
        if (c == '\n') {
            pr_line();
            return;
        }
        if (plen == PRW)
            pr_line();
        wbuf[plen++] = c;
        return;
    }
#endif
    if (c == '\n') {
        flush_word();
        newline();
        return;
    }
    if (c == ' ') {
        flush_word();
        if (cx)
            pending_space = 1;
        return;
    }
    if (wlen >= sizeof(wbuf) - 1)
        flush_word();
    wbuf[wlen++] = c;
}

void out_flush(void)
{
#ifdef EDITOR
    if (to_printer) {
        pr_line();
        return;
    }
#endif
    flush_word();
    hw_gotoxy(cx, cy);
}

void echo_backspace(void)
{
    out_flush();
    if (cx) {
        cx--;
        hw_put(' ', cx, cy);
        hw_gotoxy(cx, cy);
    }
}

void print_str(const char *s)
{
    while (*s)
        out_char(*s++);
}

void print_num(unsigned char v)
{
    char b[4];
    unsigned char n = 0;
    if (v >= 100) b[n++] = (char)('0' + v / 100);
    if (v >= 10)  b[n++] = (char)('0' + (v / 10) % 10);
    b[n++] = (char)('0' + v % 10);
    b[n] = 0;
    print_str(b);
}
