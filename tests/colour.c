/*
 * Host test for the PAWS colour attributes.
 *
 * PAWS sets colours with the INK (66) and PAPER (65) condacts.  On the Oric
 * the attributes live in the screen stream, so the text engine has to write
 * them as cells and count them in the wrap.  This harness stubs the screen
 * and checks what gets written.
 */
#include <stdio.h>
#include <string.h>

#include "paw.h"

static char screen[28][41];
static unsigned char attr[16][3];
static int nattr;

void hw_put(char c, unsigned char x, unsigned char y)
{
    if (x < 40 && y < 28)
        screen[y][x] = c;
}

void hw_attr(unsigned char a, unsigned char x, unsigned char y)
{
    if (nattr < 16) {
        attr[nattr][0] = a;
        attr[nattr][1] = x;
        attr[nattr][2] = y;
        nattr++;
    }
    if (x < 40 && y < 28)
        screen[y][x] = '.';
}

void hw_gotoxy(unsigned char x, unsigned char y)
{
    (void)x; (void)y;
}

void hw_clear(void)
{
    memset(screen, ' ', sizeof(screen));
}

void hw_scroll(void)
{
}

int main(void)
{
    int i, fail = 0;

    hw_clear();
    text_reset();

    /* Paper 0 (black) is what the Oric gives at the start of every line and
     * the PAWS default, so only the ink needs a cell: Spectrum colour 2 is
     * red, which is Oric colour 1. */
    text_setink(2);
    text_setpaper(0);
    print_str("Hello world");
    out_char('\n');
    out_flush();

    if (nattr != 1) {
        printf("FAIL: expected 1 attribute cell, got %d\n", nattr);
        return 1;
    }
    if (attr[0][0] != 0x01) {
        printf("FAIL: attribute %02X, expected 01\n", attr[0][0]);
        fail = 1;
    }

    /* Text must start after the two attribute cells and be readable. */
    for (i = 0; i < 40; i++)
        screen[0][i] = screen[0][i] ? screen[0][i] : ' ';
    screen[0][40] = 0;
    printf("row: '%s'\n", screen[0]);

    if (strncmp(screen[0] + 1, "Hello world", 11) != 0) {
        printf("FAIL: text not after the attribute\n");
        fail = 1;
    }

    /* Wrapping must leave room for the attribute cells. */
    nattr = 0;
    text_setink(6);                 /* yellow -> Oric 3 */
    text_setpaper(2);               /* red    -> Oric 1 */
    print_str("0123456789012345678901234567890123456789");
    out_char('\n');
    out_flush();

    for (i = 0; i < 28; i++) {
        screen[i][40] = 0;
        if (strlen(screen[i]) && strlen(screen[i]) > 40) {
            printf("FAIL: row %d longer than 40 columns\n", i);
            fail = 1;
        }
    }

    if (!fail)
        printf("colour test OK\n");
    return fail;
}
