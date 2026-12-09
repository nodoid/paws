/*
 * Host test harness for the PAWS engine.
 *
 * Compiles the same paw.c/text.c that runs on the Oric, but with a 40x28
 * character buffer instead of the Oric screen and a scripted keyboard.
 * Usage: ./pawtest db.dat "look" "take lamp" ...
 * Prints the screen after each command, exactly as the Oric would show it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paw.h"

unsigned char hostdb[65536];

static char screen[28][40];
static unsigned char curx, cury;

static char keys[4096];
static unsigned klen, kpos;

void hw_clear(void)
{
    memset(screen, ' ', sizeof(screen));
    curx = cury = 0;
}

void hw_gotoxy(unsigned char x, unsigned char y)
{
    curx = x;
    cury = y;
}

void hw_put(char c, unsigned char x, unsigned char y)
{
    if (x < 40 && y < 28)
        screen[y][x] = c;
}

/* Attributes have no visible effect on a character buffer; keep the cell so
 * the column accounting is the same as on the Oric. */
void hw_attr(unsigned char a, unsigned char x, unsigned char y)
{
    (void)a;
    if (x < 40 && y < 28)
        screen[y][x] = '.';
}

void hw_scroll(void)
{
    memmove(screen[0], screen[1], 27 * 40);
    memset(screen[27], ' ', 40);
}

void oric_clrscr(void)
{
    hw_clear();
    text_reset();
}

static unsigned drained;
void oric_dump(FILE *f);

static unsigned char raw_key(void)
{
    if (kpos >= klen) {
        if (++drained > 2) {
            oric_dump(stdout);
            exit(0);
        }
        return 13;
    }
    return (unsigned char)keys[kpos++];
}

static unsigned char skip_enter;

void skip_next_enter(void)
{
    skip_enter = 1;
}

void drain_keys(void)
{
}

unsigned char get_key(void)
{
    unsigned char c = raw_key();

    if (skip_enter) {
        skip_enter = 0;
        if (c == 13 || c == 10)
            c = raw_key();
    }
    return c;
}

void oric_dump(FILE *f)
{
    int y;
    for (y = 0; y < 28; y++) {
        int end = 39;
        while (end > 0 && screen[y][end] == ' ')
            end--;
        fwrite(screen[y], 1, end + 1, f);
        fputc('\n', f);
    }
}

/* tape/disk stubs */
unsigned char tape_save_db(const char *n) { (void)n; return 1; }
unsigned char tape_load_db(const char *n) { (void)n; return 1; }
unsigned char tape_save_pos(const char *n) { (void)n; return 1; }
unsigned char tape_load_pos(const char *n) { (void)n; return 1; }
void tape_boot_program(const char *n) { (void)n; }
unsigned char disk_save_db(void) { return 1; }
unsigned char disk_load_db(void) { return 1; }
void out_printer(unsigned char on) { (void)on; }
unsigned char out_printing(void) { return 0; }

int main(int argc, char **argv)
{
    FILE *f;
    size_t n;
    int i;
    char buf[128];

    if (argc < 2) {
        fprintf(stderr, "usage: %s db.dat [commands...]\n", argv[0]);
        return 2;
    }
    f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    n = fread(hostdb + 0x9300, 1, DB_LEN, f);
    fclose(f);
    if (n != DB_LEN) {
        fprintf(stderr, "bad database size %lu\n", (unsigned long)n);
        return 2;
    }

    /* script: one line per command, CR-terminated */
    klen = 0;
    for (i = 2; i < argc; i++) {
        strncpy(buf, argv[i], sizeof(buf) - 2);
        buf[sizeof(buf) - 2] = 0;
        strcat(buf, "\r");
        memcpy(keys + klen, buf, strlen(buf));
        klen += (unsigned)strlen(buf);
    }
    kpos = 0;

    hw_clear();
    text_reset();
    paw_setup();
    if (!(hostdb[0xFFFD] == 0x00 && hostdb[0xFFFE] == 0x93)) {
        fprintf(stderr, "no PAWS signature (maintop %02X%02X)\n",
                hostdb[0xFFFE], hostdb[0xFFFD]);
        return 2;
    }
    paw_play();
    for (i = 0; i < 3; i++)
        get_key();
    oric_dump(stdout);
    return 0;
}
