/*
 * Host harness for the drawstring renderer: links the real src/draw.c against
 * a 240x200 bitmap instead of the Oric screen, then prints the rows the port
 * can actually draw (128-199) as ASCII.  This checks the decoder without an
 * emulator.
 */
#include <stdio.h>
#include <string.h>
#include "paw.h"

static unsigned char bm[200][240];

unsigned char *hires_byte(unsigned int x, unsigned int y)
{
    static unsigned char scratch[40];
    (void)scratch;
    return &bm[y][x];               /* one byte per pixel on the host */
}

unsigned char hires_mask(unsigned int x)
{
    (void)x;
    return 1;
}

void hires_pnt(unsigned int x, unsigned int y, unsigned char mode)
{
    unsigned char *p;

    if (x >= 240u || y >= 200u)
        return;
    p = &bm[y][x];
    if (mode == 0u)
        *p = 1;
    else if (mode == 1u)
        *p = 0;
    else
        *p ^= 1;
}

void hires_enter(void) {}
void hires_leave(void) {}
void hires_clear(void) { memset(bm, 0, sizeof bm); }
unsigned char get_key(void) { return 0; }
void oric_clrscr(void) {}

/* The demo picture lives in draw.c; draw_string is what we exercise. */
extern void draw_reset(void);
extern unsigned int draw_string(const unsigned char *s, unsigned int room);

/* The demo bytes come from draw.c itself, so the test always renders what the
 * emulator build renders. */
extern const unsigned char *draw_demo_data(unsigned int *len);

int main(void)
{
    const unsigned char *demo;
    unsigned int used, len, x, y;
    unsigned int lit = 0;

    demo = draw_demo_data(&len);
    draw_reset();
    used = draw_string(demo, len);
    if (!used) {
        printf("drawstring did not terminate\n");
        return 1;
    }
    printf("drawstring: %u bytes\n", used);

    for (y = 128; y < 200; ++y) {
        unsigned int row = 0;
        for (x = 0; x < 240; ++x) {
            row += bm[y][x];
            lit += bm[y][x];
        }
        if (row)
            printf("%3u %s\n", y, row > 4 ? "  <-- drawn" : "  <-- sparse");
    }
    printf("lit pixels: %u\n", lit);
    return lit ? 0 : 1;
}
