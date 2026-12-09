/* Host harness for the Graphics overlay (src/ovl_graph.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paw.h"

unsigned char hostdb[65536];
unsigned char *db;

static char screen[28][40];
static unsigned char curx, cury;
static const char *keys;
static unsigned kpos;
static int fails;
static int shown;
static int saw_size;
static int prbytes, saved;
static char sname[17];

void hw_clear(void) { memset(screen, ' ', sizeof(screen)); curx = cury = 0; }
void hw_gotoxy(unsigned char x, unsigned char y) { curx = x; cury = y; }
void hw_put(char c, unsigned char x, unsigned char y)
{
    if (x < 40 && y < 28) screen[y][x] = c;
}
void hw_attr(unsigned char a, unsigned char x, unsigned char y)
{
    (void)a;
    if (x < 40 && y < 28) screen[y][x] = '.';
}
void hw_scroll(void)
{
    memmove(screen[0], screen[1], 27 * 40);
    memset(screen[27], ' ', 40);
}
void oric_clrscr(void) { hw_clear(); text_reset(); }

static unsigned char skip;
void skip_next_enter(void) { skip = 1; }
void drain_keys(void) { skip = 0; }

unsigned char get_key(void)
{
    unsigned char c;
    int y;
    for (y = 0; y < 28; y++) {
        if (strstr(screen[y], "Size")) saw_size = 1;
    }
    if (!keys[kpos]) {
        fprintf(stderr, "ran out of keys\n");
        exit(3);
    }
    c = (unsigned char)keys[kpos++];
    if (skip) {
        skip = 0;
        if (c == 13) c = (unsigned char)keys[kpos++];
    }
    if (c >= 'a' && c <= 'z') c -= 32;
    return c;
}

static int boots;
void tape_boot_program(const char *n) { (void)n; boots++; }

/* The real renderer is assembly and needs the Oric hardware.  The host only
 * checks the menu's call into it. */
unsigned char pic_after_draw(void);

unsigned char pic_show(void)
{
    shown++;
    (void)pic_after_draw();
    return 0;
}

/* printer and tape stubs: the host has no VIA and no cassette */
void printer_init(void) {}
void printer_put(char c) { (void)c; prbytes++; }
unsigned char tape_save_screen(const char *n)
{
    strncpy(sname, n, 16);
    sname[16] = 0;
    saved = 1;
    return 1;
}

static int edited;
unsigned char gfx_edit(unsigned char loc)
{
    (void)loc;
    edited = 1;
    return 0;
}

int graph_main(void);

static unsigned word(unsigned a) { return hostdb[a] | (hostdb[a + 1] << 8); }

int main(int argc, char **argv)
{
    unsigned before, pic0;
    FILE *f;

    if (argc != 3) return 2;
    f = fopen(argv[1], "rb");
    if (!f || fread(hostdb + 0x9300, 1, DB_LEN, f) != DB_LEN)
        exit(2);
    fclose(f);
    db = hostdb + MAINS;
    keys = argv[2];
    kpos = 0;
    hw_clear();
    text_reset();

    before = word(0xFFED);
    pic0 = word(word(0xFFF1));
    graph_main();

    if (strstr(argv[2], "A\r0")) {
        if (!edited) fails++;
        if (word(word(0xFFF1)) != pic0) fails++;
        if (word(0xFFED) != before) fails++;
    }
    if (strstr(argv[2], "P\r0")) {
        if (!shown) fails++;
    }
    if (strstr(argv[2], "S\r0")) {
        if (!saw_size) fails++;
    }
    if (strstr(argv[2], "D\r0")) {
        if (!saved) fails++;
        if (strcmp(sname, "NAME") != 0) fails++;
    }
    if (strstr(argv[2], "C\r0")) {
        if (!prbytes) fails++;
    }
    if (word(word(0xFFF1)) != pic0 && !strstr(argv[2], "A\r0"))
        fails++;
    if (boots != 1) fails++;
    printf(fails ? "graphics test FAILED\n" : "graphics test OK\n");
    return fails ? 1 : 0;
}
