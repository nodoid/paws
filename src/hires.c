/*
 * Oric HIRES display: 240x200, 40 bytes per row at $A000-$BF3F.
 *
 * The ULA picks the mode from a serial attribute byte, not from a register:
 * $1C enters HIRES (mode 4) and $18 returns to TEXT (mode 0).  Attributes are
 * recognised in either mode, so a switch is one byte written into whichever
 * screen the ULA is reading at that moment.
 *
 * Where the database lives matters here.  The image is $4700-$B3FF, so the
 * first 128 rows of the picture ($A000-$B3FF, 5120 bytes) are database bytes.
 * Nothing below writes above $B3FF: the area used is the bottom 72 rows,
 * $B400-$BF3F, which is past the end of the image.  A full 200-row picture
 * needs the top 5120 bytes of the database swapped out first (see
 * docs/port.md); a strip like the test does not.
 *
 * Inside the picture a byte with bits 6 and 5 both zero is an attribute rather
 * than pixels ($00-$07 ink, $10-$17 paper), exactly as in TEXT mode, so every
 * line starts with an ink byte.
 */
#include "paw.h"

#define TEXT_SCR    0xBB80u     /* first cell of the TEXT screen */
#define HIRES_SCR   0xA000u     /* first byte of the HIRES picture */
#define HIRES_FREE  0xB400u     /* first byte past the database image */
#define HIRES_END   0xBF40u
#define FREE_ROW    128u

#define ATTR_HIRES  0x1Cu       /* mode 4 */
#define ATTR_TEXT   0x18u       /* mode 0 */
#define ROWBYTES    40u

/* Give the ULA a few frames to notice a mode change; at 1 MHz this is a little
 * over three frames. */
static void settle(void)
{
    volatile unsigned int i;

    for (i = 0; i < 4000u; ++i)
        ;
}

/* The mode attribute has to sit in a byte the picture never uses: writing it
 * into the text screen ($BB80) works only until the clear runs, because that
 * address is HIRES row 176 and gets overwritten.  Row 199 is the last line and
 * the port keeps it clear, so its first byte is the switch. */
#define ATTR_CELL (HIRES_SCR + 199u * ROWBYTES)

void hires_enter(void)
{
    *(unsigned char *)ATTR_CELL = ATTR_HIRES;
    settle();
}

void hires_leave(void)
{
    *(unsigned char *)HIRES_FREE = ATTR_TEXT;
    settle();
}

/* Clear the free strip.  A HIRES byte carries six pixels in bits 0-5, with
 * bit 6 set to mark it as pixels rather than a serial attribute (the ULA tests
 * bits 6 and 5: both clear means attribute), so a blank line is 40 copies of
 * $40.  The ULA starts every scanline white on black, so no attribute byte is
 * needed for that; one here would eat six pixels.
 */
void hires_clear(void)
{
    unsigned char *p = (unsigned char *)HIRES_FREE;

    while (p < (unsigned char *)HIRES_END) {
        unsigned char i;
        for (i = 0; i < ROWBYTES; ++i)
            p[i] = 0x40u;
        p += ROWBYTES;
    }
    *(unsigned char *)ATTR_CELL = ATTR_HIRES;   /* the clear just ate it */
}

/* Pixel addressing for HIRES: six pixels a byte, bit 5 leftmost (the ULA walks
 * its table from $20 down), bit 6 always set so the byte decodes as pixels. */
unsigned char *hires_byte(unsigned int x, unsigned int y)
{
    return (unsigned char *)(HIRES_SCR + y * ROWBYTES + (x / 6u));
}

unsigned char hires_mask(unsigned int x)
{
    return (unsigned char)(1u << (5u - (x % 6u)));
}

void hires_pnt(unsigned int x, unsigned int y, unsigned char mode)
{
    unsigned char *p;

    if (x >= 240u || y < FREE_ROW || y >= 199u)   /* row 199 holds the mode */
        return;
    p = hires_byte(x, y);
    if (mode == 0u)
        *p |= (unsigned char)(0x40u | hires_mask(x));
    else if (mode == 1u)
        *p = (unsigned char)(0x40u | (*p & (unsigned char)~hires_mask(x)));
    else
        *p ^= hires_mask(x);
}

void hires_plot(unsigned int x, unsigned int y)
{
    hires_pnt(x, y, 0);
}

static void hline(unsigned int x0, unsigned int x1, unsigned int y)
{
    unsigned int x;

    for (x = x0; x <= x1; ++x)
        hires_plot(x, y);
}

static void vline(unsigned int x, unsigned int y0, unsigned int y1)
{
    unsigned int y;

    for (y = y0; y <= y1; ++y)
        hires_plot(x, y);
}

/* Smoke test for the display path: a bordered strip with a diagonal and a
 * solid band, all inside the free 72 rows, so the database is left intact and
 * the interpreter still works afterwards. */
void hires_test(void)
{
    unsigned int i, y;
    unsigned char *p;

    hires_enter();
    hires_clear();

    hline(0, 239, FREE_ROW);
    hline(0, 239, 198);
    vline(0, FREE_ROW, 198);
    vline(239, FREE_ROW, 198);
    for (i = 0; i < 70u; ++i)
        hires_plot(i * 3u, FREE_ROW + i);

    for (y = 160; y < 168; ++y) {
        p = (unsigned char *)(HIRES_SCR + y * ROWBYTES + 4);
        for (i = 0; i < 24u; ++i)
            p[i] = 0x7Fu;               /* six pixels set, not inverted */
    }

    get_key();                          /* any key returns to the text */

    hires_leave();
    oric_clrscr();
}
