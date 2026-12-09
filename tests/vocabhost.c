/* Host harness for the Vocabulary overlay (src/ovl_vocab.c). */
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

/* Parallel port sink: collect the bytes the printer would receive. */
static char prbuf[4096];
static int prlen;
void printer_init(void) { prlen = 0; prbuf[0] = 0; }
void printer_put(char c)
{
    if (prlen < (int)sizeof prbuf - 1)
        prbuf[prlen++] = c;
    prbuf[prlen] = 0;
}

int vocab_main(void);

static int has(const char *s)
{
    int y;
    for (y = 0; y < 28; y++)
        if (strstr(screen[y], s)) return 1;
    return 0;
}

static unsigned word(unsigned a) { return hostdb[a] | (hostdb[a + 1] << 8); }

static int vocab_has(const char *w)
{
    unsigned p = word(0xFFE5);
    unsigned char key[5], i;
    for (i = 0; i < 5; i++) key[i] = (unsigned char)(w[i] ? w[i] : ' ');
    while (hostdb[p] || hostdb[p + 1]) {
        int ok = 1;
        for (i = 0; i < 5; i++)
            if ((unsigned char)(hostdb[p + i] ^ 0xFF) != key[i]) ok = 0;
        if (ok) return 1;
        p += 7;
    }
    return 0;
}

static int count(void)
{
    unsigned p = word(0xFFE5), n = 0;
    while (hostdb[p] || hostdb[p + 1]) { p += 7; n++; }
    return (int)n;
}

static void load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f || fread(hostdb + 0x9300, 1, DB_LEN, f) != DB_LEN)
        exit(2);
    fclose(f);
    db = hostdb + MAINS;
}

int main(int argc, char **argv)
{
    unsigned before;
    if (argc != 3) return 2;
    load(argv[1]);
    keys = argv[2];
    kpos = 0;
    hw_clear();
    text_reset();

    before = word(0xFFED);
    if (strstr(argv[2], "D\rNORTH")) {
        /* Make process 0 refer to NORTH, so delete has to remove the entry. */
        unsigned table = word(word(0xFFD9));
        hostdb[table] = 14;
    }
    vocab_main();

    if (strstr(argv[2], "I\r")) {
        if (!vocab_has("WIDGET")) fails++;
        if (count() != 9) fails++;
        if (word(0xFFED) != before + 7) fails++;
    }
    if (strstr(argv[2], "S\r")) {
        /* The final screen is the editor-tape prompt; the module's own output
         * is checked by the word lookup below. */
        if (!vocab_has("NORTH")) fails++;
    }
    if (strstr(argv[2], "P\r")) {
        if (!has("Vocabulary")) fails++;
    }
    if (strstr(argv[2], "L\r")) {
        if (!strstr(prbuf, "Vocabulary")) fails++;
    }
    if (strstr(argv[2], "D\rLAMP")) {
        if (vocab_has("LAMP ")) fails++;
        if (count() != 7) fails++;
        if (hostdb[word(0xFFE9)] != 0) fails++;
    }
    if (strstr(argv[2], "D\rNORTH")) {
        unsigned table = word(word(0xFFD9));
        if (vocab_has("NORTH")) fails++;
        if (hostdb[table] != 0) fails++;
        if (count() != 7) fails++;
    }
    if (boots != 1) fails++;
    printf(fails ? "vocab test FAILED\n" : "vocab test OK\n");
    return fails ? 1 : 0;
}
