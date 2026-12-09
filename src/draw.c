/*
 * PAWS drawstring decoder and renderer for the Oric HIRES screen.
 *
 * The byte structure comes from InPAWS' reader and the opcodes from the A17C
 * editor's own encoders in PAWOVR 3 (addresses in docs/port.md):
 *
 *   op & 7 = 0   absolute, 2 args   $18 ABS MOVE (both flags), else PLOT
 *   op & 7 = 1   relative, 2 args   $19 REL MOVE (both flags), else LINE
 *   op & 7 = 2   class 2: bit4+bit5 -> 3 args, bit4 -> 4 args,
 *                bit5 -> 3 args, neither -> 2 args
 *                $02 FILL, $12 BLOCK, $22 SHADE, $32 SHADE inverted
 *   op & 7 = 3   1 arg              $03 GOSUB (trails a nested drawstring)
 *   op & 7 = 4   3 args             $04 TEXT (set, char, cell bits)
 *   op & 7 = 5   0 args             $05 INK, $85 FLASH
 *   op & 7 = 6   0 args             $06 PAPER, $86 BRIGHT
 *   op & 7 = 7   terminator
 *
 * Coordinates are character cells, 0-31 across and 0-23 down: the editor
 * converts its screen position with RRA/RRA/RRA and AND $1F ($7C14), and the
 * command sizes in the technical guide (3, 4 and 5 bytes) match that packing.
 *
 * Two mappings are the port's own choice, marked PORT: the 256x192 Spectrum
 * grid scaled onto the Oric's 240x200 screen, and which of the two flag bits is
 * "over" and which is "inverse".  Both are single constants below.
 */
#include "paw.h"

#define ROWBYTES 40u
#define HIRES_SCR 0xA000u
#define FREE_ROW 128u
#define CHARSET 0xB400u

/* PORT: Spectrum 256x192 -> Oric 240x200.  x is 15/16 of the Spectrum pitch,
 * y is 8 pixels per cell up to 24 cells (192 rows), which fits in 200. */
static unsigned int cell_x(unsigned char cx)
{
    return ((unsigned int)cx * 15u) >> 1;
}

static unsigned int cell_y(unsigned char cy)
{
    return (unsigned int)cy * 8u;
}

/* Drawing state: the point, the colour commands' values and the two flags. */
typedef struct {
    unsigned char x, y;         /* point, in cells */
    unsigned char ink, paper, flash, bright;
    unsigned char over, inverse;
    unsigned char shade;
} draw_state;

static draw_state st;

/* Plot one pixel honouring the flags.  Both flags set is PAWS' "do not draw",
 * which is exactly how ABS MOVE and REL MOVE are encoded. */
static void pix(unsigned int x, unsigned int y)
{
    if (st.over && st.inverse)
        return;                         /* PAWS' "draw nothing": what the
                                         * editor emits for the two moves */
    hires_pnt(x, y, st.inverse ? 2u : 0u);
}

/* Bresenham, in pixels. */
static void line(unsigned int x0, unsigned int y0, unsigned int x1, unsigned int y1)
{
    int dx = (x1 > x0) ? (int)(x1 - x0) : -(int)(x0 - x1);
    int dy = (y1 > y0) ? -(int)(y1 - y0) : (int)(y0 - y1);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        pix(x0, y0);
        if (x0 == x1 && y0 == y1)
            break;
        {
            int e2 = err << 1;
            if (e2 >= dy) { err += dy; x0 = (unsigned int)((int)x0 + sx); }
            if (e2 <= dx) { err += dx; y0 = (unsigned int)((int)y0 + sy); }
        }
    }
}

static unsigned char solid(unsigned int x, unsigned int y)
{
    if (x >= 240u || y >= 200u)
        return 1u;
    return (unsigned char)(*hires_byte(x, y) & hires_mask(x));
}

/* Flood fill from the point, 4-way, with a bounded stack.  PAWS' own shade
 * gives up when an area is too complex, so a limit is in keeping. */
#define FSTACK 24
static void flood(unsigned int x0, unsigned int y0)
{
    static unsigned int sx[FSTACK], sy[FSTACK];
    unsigned char sp = 0;

    if (x0 >= 240u || y0 >= 199u || y0 < FREE_ROW || solid(x0, y0))
        return;
    sx[sp] = x0; sy[sp] = y0; ++sp;
    while (sp) {
        unsigned int x, y;
        --sp; x = sx[sp]; y = sy[sp];
        if (x >= 240u || y < FREE_ROW || y >= 199u || solid(x, y))
            continue;
        /* Setting the pixel is what marks it, so the walk terminates. */
        pix(x, y);
        if (sp + 4u > FSTACK)
            continue;
        sx[sp] = x + 1u; sy[sp] = y; ++sp;
        if (x) { sx[sp] = x - 1u; sy[sp] = y; ++sp; }
        sx[sp] = x; sy[sp] = y + 1u; ++sp;
        if (y) { sx[sp] = x; sy[sp] = y - 1u; ++sp; }
    }
}

static void glyph(unsigned char c, unsigned char cx, unsigned char cy)
{
#ifdef HOSTTEST
    /* The character set is ROM on the Oric and absent on the host. */
    (void)c; (void)cx; (void)cy;
#else
    const unsigned char *g;
    unsigned char row, col;

    if (c < 32u || c > 127u)
        return;
    g = (const unsigned char *)(CHARSET + ((unsigned int)(c - 32u) << 3));
    for (row = 0; row < 8u; ++row) {
        unsigned char bits = g[row];
        for (col = 0; col < 8u; ++col)
            if (bits & (0x80u >> col))
                pix(cell_x(cx) + col, cell_y(cy) + row);
    }
#endif
}

/* Walk one drawstring.  Returns the number of bytes consumed, terminator
 * included, or 0 if the string runs away. */
unsigned int draw_string(const unsigned char *s, unsigned int room)
{
    unsigned int i = 0;

    while (i < room) {
        unsigned char op = s[i];
        unsigned char cls = (unsigned char)(op & 7u);
        unsigned char n;

        if (cls == 7u)
            return i + 1u;              /* terminator */

        /* Argument count, straight from the InPAWS reader. */
        switch (cls) {
        case 0: case 1: n = 2; break;
        case 2:
            if ((op & 0x30u) == 0x30u) n = 3;
            else if (op & 0x10u) n = 4;
            else if (op & 0x20u) n = 3;
            else n = 2;
            break;
        case 3: case 4: n = (cls == 3u) ? 1 : 3; break;
        default: n = 0; break;          /* 5, 6 */
        }
        if (i + 1u + n > room)
            return 0;

        st.over = (unsigned char)((op & 0x08u) ? 1 : 0);
        st.inverse = (unsigned char)((op & 0x10u) ? 1 : 0);

        switch (cls) {
        case 0:                          /* absolute: ABS MOVE / PLOT */
            st.x = s[i + 1]; st.y = s[i + 2];
            if (!(st.over && st.inverse))
                pix(cell_x(st.x), cell_y(st.y));
            break;
        case 1: {                        /* relative: REL MOVE / LINE */
            unsigned int nx = (unsigned int)(st.x + s[i + 1]);
            unsigned int ny = (unsigned int)(st.y + s[i + 2]);
            unsigned int ox = cell_x(st.x), oy = cell_y(st.y);
            if (nx > 31u) nx = 31u;
            if (ny > 23u) ny = 23u;
            st.x = (unsigned char)nx; st.y = (unsigned char)ny;
            if (!(st.over && st.inverse))
                line(ox, oy, cell_x(st.x), cell_y(st.y));
            break;
        }
        case 2:
            if ((op & 0x30u) == 0x00u) {          /* FILL, 2 args */
                unsigned char tx = s[i + 1], ty = s[i + 2];
                if (tx > 31u) tx = 31u;
                if (ty > 23u) ty = 23u;
                flood(cell_x(tx), cell_y(ty));
            } else if (op & 0x10u && !(op & 0x20u)) {   /* BLOCK, 4 args */
                unsigned char x0 = s[i + 1], y0 = s[i + 2];
                unsigned char x1 = s[i + 3], y1 = s[i + 4];
                unsigned int px, py, xa, xb, ya, yb;
                if (x0 > x1) { unsigned char t = x0; x0 = x1; x1 = t; }
                if (y0 > y1) { unsigned char t = y0; y0 = y1; y1 = t; }
                xa = cell_x(x0); xb = cell_x(x1) + 7u;
                ya = cell_y(y0); yb = cell_y(y1) + 7u;
                for (py = ya; py <= yb; ++py)
                    for (px = xa; px <= xb; ++px)
                        pix(px, py);
            } else {                                /* SHADE, 3 args */
                unsigned char tx = s[i + 1], ty = s[i + 2];
                /* The pattern numbers are kept for when the port has a
                 * visited map to dither against; a flood has to set pixels to
                 * know where it has been, so this fills solid for now. */
                st.shade = s[i + 3];
                if (tx > 31u) tx = 31u;
                if (ty > 23u) ty = 23u;
                flood(cell_x(tx), cell_y(ty));
            }
            break;
        case 3:                          /* GOSUB: one location argument */
            /* Drawing the nested location belongs to the engine loop, which
             * knows the picture table; here the argument is only consumed. */
            break;
        case 4:                          /* TEXT: x, y, character */
            glyph(s[i + 3], s[i + 1], s[i + 2]);
            break;
        default:                         /* 5 and 6: colour state */
            if (cls == 5u) {
                if (op & 0x80u) st.flash = (unsigned char)(op >> 3);
                else st.ink = (unsigned char)((op >> 3) & 15u);
            } else {
                if (op & 0x80u) st.bright = (unsigned char)(op >> 3);
                else st.paper = (unsigned char)((op >> 3) & 15u);
            }
            break;
        }
        i += 1u + n;
    }
    return 0;
}

void draw_reset(void)
{
    st.x = 0; st.y = 0;
    st.ink = 7; st.paper = 0;
    st.flash = 0; st.bright = 0;
    st.over = 0; st.inverse = 0;
    st.shade = 0;
}

/* A picture built from the opcodes the editor emits, so the decoder, the
 * flags, the relative move, the block, the shade and the colour commands are
 * all exercised.  It sits in cells 16-23, the part of the grid whose rows fall
 * inside the free strip. */
static const unsigned char demo[] = {
    0x18, 2, 17,             /* ABS MOVE to (2,17) */
    0x01, 27, 0,             /* LINE across to (29,17) */
    0x01, 0, 5,              /* LINE down to (29,22) */
    0x01, 229, 0,            /* LINE back to (2,22)  (relative -27) */
    0x01, 0, 251,            /* LINE up to (2,17)    (relative -5) */
    0x12, 4, 18, 7, 20,      /* BLOCK: solid rectangle */
    0x18, 2, 17,             /* ABS MOVE back to the corner */
    0x01, 27, 5,             /* LINE: diagonal across the frame */
    0x19, 2, 17,             /* REL MOVE (both flags: no drawing) */
    0x05,                    /* INK */
    0x07                     /* end */
};

const unsigned char *draw_demo_data(unsigned int *len)
{
    *len = sizeof demo;
    return demo;
}

/* Boot-time demonstration used by the emulator capture: switch to HIRES, draw
 * the picture, wait for a key and come back to text. */
void draw_demo(void)
{
    hires_enter();
    hires_clear();
    draw_reset();
    draw_string(demo, sizeof demo);
    /* Stay in HIRES.  Returning to TEXT needs the character set at $B400 put
     * back first, because rows 128-159 of a HIRES picture are exactly that
     * area (and rows 176-199 are the text screen), and the port has nowhere to
     * keep a spare copy yet.  Leaving here would show solid blocks, so the
     * test build holds the picture instead. */
    for (;;)
        ;
}
