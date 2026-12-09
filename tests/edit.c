/*
 * Host test for the editor.
 *
 * Compiles the same paw.c/text.c as the Oric but with a 40x28 character
 * buffer and a scripted keyboard, so the menu and the editor can be driven
 * without a tape and the resulting database bytes checked directly.  The
 * game harness (tests/host.c) covers the interpreter.
 *
 * The demo database (build/test.dat) has 2 locations, 1 message, 1 object
 * and 8 vocabulary words.  Every page takes the option letter alone; a
 * following ENTER is accepted and ignored, so either typing habit works.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "paw.h"

unsigned char hostdb[65536];

static char screen[28][40];
static unsigned char curx, cury;
static const char *keys;
static unsigned kpos;
static int fails;

/* Every screen the editor shows, captured whenever it waits for a key: the
 * list pages are replaced by the next sub-menu, so a test has to look at the
 * screen as it was, not only at the end. */
#define MAXSHOT 512
static char shots[MAXSHOT][28][41];
static int nshots;

static void snap(void)
{
    int y;
    if (nshots >= MAXSHOT)
        return;
    for (y = 0; y < 28; y++) {
        memcpy(shots[nshots][y], screen[y], 40);
        shots[nshots][y][40] = 0;
    }
    nshots++;
}

static void dump(void)
{
    int y;
    for (y = 0; y < 28; y++) {
        int end = 39;
        while (end > 0 && screen[y][end] == ' ')
            end--;
        fwrite(screen[y], 1, end + 1, stdout);
        fputc('\n', stdout);
    }
}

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

static unsigned char raw_key(void)
{
    unsigned char c;

    snap();
    if (keys[kpos] == 0) {
        printf("!! ran out of scripted keys in \"%s\"\n", keys);
        dump();
        exit(3);
    }
    c = (unsigned char)keys[kpos++];
    return c;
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
    if (c >= 'a' && c <= 'z')
        c -= 32;
    return c;
}

/* The persistence stubs log the calls, so the Extra Options page's
 * "Tape or disc (T/D)?" choice can be checked without media. */
static int tape_saves, tape_loads, disk_saves, disk_loads;
static char last_tape_name[32];

static void note_tape(const char *n)
{
    strncpy(last_tape_name, n ? n : "", sizeof(last_tape_name) - 1);
    last_tape_name[sizeof(last_tape_name) - 1] = 0;
}

unsigned char tape_save_db(const char *n) { note_tape(n); tape_saves++; return 1; }
unsigned char tape_load_db(const char *n) { note_tape(n); tape_loads++; return 1; }
unsigned char tape_save_pos(const char *n) { (void)n; return 1; }
unsigned char tape_load_pos(const char *n) { (void)n; return 1; }
static int game_boots;
static char last_boot_name[20];
void tape_boot_program(const char *n)
{
    strncpy(last_boot_name, n ? n : "", sizeof(last_boot_name) - 1);
    last_boot_name[sizeof(last_boot_name) - 1] = 0;
    game_boots++;
}
unsigned char disk_save_db(void) { disk_saves++; return 1; }
unsigned char disk_load_db(void) { disk_loads++; return 1; }

/* Parallel port sink: collect the bytes the printer would receive. */
static char prbuf[4096];
static int prlen;
void printer_init(void) { prlen = 0; }
void printer_put(char c)
{
    if (prlen < (int)sizeof prbuf - 1)
        prbuf[prlen++] = c;
    prbuf[prlen] = 0;
}

static unsigned char peek(unsigned a) { return hostdb[a]; }

static unsigned word(unsigned a)
{
    return (unsigned)hostdb[a] | ((unsigned)hostdb[a + 1] << 8);
}

/* Copy a screen row (40 bytes, no terminator) into a C string. */
static const char *row(int y)
{
    static char b[41];
    memcpy(b, screen[y], 40);
    b[40] = 0;
    return b;
}

static int ever_has(const char *s)
{
    int i, y;
    for (i = 0; i < nshots; i++)
        for (y = 0; y < 28; y++)
            if (strstr(shots[i][y], s))
                return 1;
    return 0;
}

/* Whether one screen carries both strings (on any two rows). */
static int screen_with(const char *a, const char *b)
{
    int i, y, z, has_a;
    for (i = 0; i < nshots; i++) {
        has_a = 0;
        for (y = 0; y < 28; y++)
            if (strstr(shots[i][y], a))
                has_a = 1;
        if (!has_a)
            continue;
        for (z = 0; z < 28; z++)
            if (strstr(shots[i][z], b))
                return 1;
    }
    return 0;
}

/* A screen where `title` is at the top, `prompt` sits below it, and the
 * status block is below both - i.e. an action prompt did not scroll the menu. */
static int prompt_above_status(const char *title, const char *prompt)
{
    int i, y, t, p, u;

    for (i = 0; i < nshots; i++) {
        t = p = u = -1;
        for (y = 0; y < 28; y++) {
            if (strstr(shots[i][y], title))
                t = y;
            if (strstr(shots[i][y], prompt))
                p = y;
            if (strstr(shots[i][y], "Used "))
                u = y;
        }
        if (t >= 0 && p >= 0 && u >= 0 && t < p && p < u)
            return 1;
    }
    return 0;
}

/* The decimal number printed after `label` on the most recent screen the
 * editor paused on, e.g. "Used  1234 bytes".  -1 if the label is absent. */
static long shot_num(const char *label)
{
    int i, y;
    size_t l = strlen(label);
    for (i = nshots - 1; i >= 0; i--)
        for (y = 0; y < 28; y++) {
            char *p = strstr(shots[i][y], label);
            if (p) {
                p += l;
                while (*p == ' ')
                    p++;
                return strtol(p, NULL, 10);
            }
        }
    return -1;
}

static int vocab_has(const char *w)
{
    unsigned p = word(0xFFE5);
    unsigned char key[5], i;
    for (i = 0; i < 5; i++)
        key[i] = (unsigned char)(w[i] ? w[i] : ' ');
    while (peek(p) || peek(p + 1)) {
        unsigned char ok = 1;
        for (i = 0; i < 5; i++)
            if ((unsigned char)(peek(p + i) ^ 0xFF) != key[i])
                ok = 0;
        if (ok)
            return 1;
        p += 7;
    }
    return 0;
}

static unsigned vocab_count(void)
{
    unsigned p = word(0xFFE5), n = 0;
    while (peek(p) || peek(p + 1)) {
        p += 7;
        n++;
    }
    return n;
}

static void text_at(unsigned tbl, unsigned n, char *out)
{
    unsigned p = word(word(tbl) + 2u * n);
    unsigned i = 0;
    while (peek(p) != 0xE0) {
        out[i++] = (char)(peek(p) ^ 0xFF);
        p++;
    }
    out[i] = 0;
}

static void check(int ok, const char *what)
{
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
        fails++;
}

static void run(const char *script)
{
    keys = script;
    kpos = 0;
    hw_clear();
    text_reset();
    main_menu(1);
}

static void run_extra(const char *script)
{
    unsigned char ok = 1;
    keys = script;
    kpos = 0;
    hw_clear();
    text_reset();
    extra_menu(&ok);
}

int main(void)
{
    FILE *f;
    unsigned find_before;
    char buf[200];
    unsigned char dbok = 1;

    f = fopen("build/test.dat", "rb");
    if (!f) { perror("build/test.dat"); return 2; }
    if (fread(hostdb + 0x9300, 1, DB_LEN, f) != DB_LEN) {
        fprintf(stderr, "bad database\n");
        return 2;
    }
    fclose(f);
    paw_setup();

    /* 1. Vocabulary is an overlay now: V hands off to PAWS VOC.  The module's
     * own host test drives its inserts, deletes, synonyms and type print. */
    find_before = word(0xFFED);
    run("V\rE\r");
    check(strcmp(last_boot_name, "PAWS VOC") == 0,
          "Vocabulary loads the PAWS VOC overlay");

    /* 4. amend location 0: L, A, 0, text, blank line, E */
    text_at(0xFFDD, 0, buf);
    printf("     old loc 0: %.44s...\n", buf);
    run("L\rA\r0\rA quiet test room.\r\rE\r");
    text_at(0xFFDD, 0, buf);
    printf("     new loc 0: [%s]\n", buf);
    /* get_key() upper-cases, which is what the Oric keyboard gives PAWS and
     * what the Spectrum editor shows unless CAPS SHIFT is held. */
    check(strcmp(buf, "A QUIET TEST ROOM.") == 0, "location 0 amended");
    check(word(0xFFED) > find_before, "amended text used the free gap");
    check(prompt_above_status("Location Text", "Number?"),
          "action prompt stays above the status block");

    /* 5. object weight viewer (X, P) */
    run("X\rP\r\rE\r");
    check(ever_has("Object Weights"), "weight viewer");

    /* 6. insert a location: L, I, text, blank line, E.  The port copies the
     * pointer table, the connection index and the picture index/colour table
     * into the gap, so every one of them has to agree with the new count. */
    run("L\rI\rA wide hall.\r\rE\r");
    check(peek(0x9300 + 325) == 3, "location count is 3");
    text_at(0xFFDD, 2, buf);
    printf("     loc 2: [%s]\n", buf);
    check(strcmp(buf, "A WIDE HALL.") == 0, "inserted location text");
    {
        unsigned gi = word(0xFFF1), ga = word(0xFFF3);
        unsigned pic2 = word(gi + 4);
        check((peek(pic2) & 7) == 7, "new picture is an empty drawstring");
        check(word(gi + 6) == pic2 + 1, "picture index ends after it");
        check(peek(ga + 2) == 0, "new picture colour byte");
        check(peek(word(word(0xFFE3) + 4)) == 255,
              "new location has an empty connection list");
    }

    /* 7. insert a message: M, I, text, blank line, E */
    run("M\rI\rNothing here.\r\rE\r");
    check(peek(0x9300 + 326) == 2, "message count is 2");
    text_at(0xFFDF, 1, buf);
    check(strcmp(buf, "NOTHING HERE.") == 0, "inserted message text");

    /* 8. insert an object: O, I, text, blank line, E.  Its three byte tables
     * gain an entry each: initially-at (255 = nowhere), word pair, weight. */
    run("O\rI\rA small key.\r\rE\r");
    check(peek(0x9300 + 324) == 2, "object count is 2");
    text_at(0xFFDB, 1, buf);
    check(strcmp(buf, "A SMALL KEY.") == 0, "inserted object text");
    check(peek(word(0xFFE7) + 1) == 255, "new object starts nowhere");
    check(peek(word(0xFFE9) + 2) == 0 && peek(word(0xFFE9) + 3) == 0,
          "new object has no words");
    check(peek(word(0xFFEB) + 1) == 0, "new object weight is zero");

    /* 9. retype a process entry's condacts: P, A, entry 0 (table 0 is the
     * default selection), one condact a line, blank line, E. */
    run("P\rA\r0\r30\r54 1\r\rE\r");
    {
        unsigned e = word(word(0xFFD9)), a = word(e + 2);
        check(peek(a) == 30 && peek(a + 1) == 54 &&
              peek(a + 2) == 1 && peek(a + 3) == 255,
              "condacts retyped into the gap");
        check(a > 0x9300 && a < 0xFFD3, "condact stream inside the image");
    }

    /* 9b. Process Begin creates a null table at the data end and copies the
     * table-address array after it, leaving the existing tables in place. */
    {
        unsigned oldfind = word(0xFFED);
        unsigned oldbase = word(0xFFD9);
        run("P\rB\rE\r");
        check(peek(0x9300 + 328) == 4 && peek(0xFFFC) == 4,
              "Begin new Table increments both process counts");
        check(word(0xFFD9) == oldfind + 5,
              "new process address array follows the null table");
        check(word(word(0xFFD9) + 6) == oldfind,
              "new table pointer addresses the null table");
        check(peek(oldfind) == 255 && peek(oldfind + 1) == 0,
              "new table is null");
        check(word(oldfind + 3) == oldfind,
              "null table entry points at its end marker");
        check(word(0xFFED) > oldfind, "Begin consumes the free gap");
        check(oldbase != word(0xFFD9), "old address array is replaced");
    }

    /* 9c. Select table makes the chosen table current; the Response menu is
     * fixed to process 0 and has no Begin/Select operations. */
    {
        unsigned addr0 = word(word(0xFFD9) + 2);
        run("P\rS\r1\rA\r0\r\rE\r");
        check(word(word(0xFFD9) + 2) == addr0,
              "Amend after Select 1 leaves table 0 untouched");
    }
    run("P\rS\r1\rE\r");
    check(screen_with("Process Tables", "S Select table"),
          "Process menu offers Select table");
    run("P\rE\r");
    check(screen_with("Process Tables", "B Begin new Table"),
          "Process menu offers Begin new Table");
    run("R\rE\r");
    check(screen_with("Response Table", "A Amend"),
          "Response has its own Amend menu");
    run("P\rI\rE\r");
    check(strcmp(last_boot_name, "PAWS INS") == 0,
          "Process Insert loads the PAWS INS overlay");
    check(!screen_with("Response Table", "B Begin new Table"),
          "Response has no Begin table option");

    /* 10. Graphics is an overlay (it links the real renderer); Default
     * Colours stays resident and uses the A17C Paper/Ink pair. */
    run("G\rE\r");
    check(strcmp(last_boot_name, "PAWS GRA") == 0,
          "Graphics loads the PAWS GRA overlay");

    run("D\rP\r\rE\r");
    check(ever_has("Pic Paper Ink"), "default colours P lists the pictures");
    run("D\rA\r0\r2\r1\rE\r");
    check(peek(word(0xFFF3)) == ((2 << 3) | 1),
          "default colours stores Paper/Ink");

    /* 10b. every page takes the letter alone; sub-menus keep the main pages'
     * layout and carry the bottom status block. */
    run("LE");
    check(ever_has("V - Vocabulary"), "A17C main menu label");
    check(ever_has("Location Text"), "main and sub-menu take one key");
    run("L\rZ\r");
    check(ever_has("V - Vocabulary"), "Z returns from a sub-menu");
    run("V\rE\r");
    check(screen_with("Vocabulary", "Option") &&
          screen_with("Vocabulary", "Used "), "vocabulary menu");
    run("L\rE\r");
    check(screen_with("Location Text", "Option") &&
          !screen_with("Location Text", "(letter alone works)") &&
          screen_with("Location Text", "I Insert a Text") &&
          screen_with("Location Text", "B Begin new Page") &&
          screen_with("Location Text", "A Amend a Text") &&
          screen_with("Location Text", "L LPrint") &&
          screen_with("Location Text", "Z Main Menu") &&
          screen_with("Location Text", "Used "), "locations menu matches A17C");
    run("M\rB\rX\rE\r");
    check(ever_has("Page not initialised"),
          "messages need a location page before Begin new Page");

    /* 10c. Begin new Page starts a real page 1: a null entry is added and
     * Amend is called for it, and page 0 stops growing where page 1 starts.
     * The page starts are a table in the image, so more pages can follow. */
    {
        unsigned locs = peek(0x9300 + 325);
        unsigned find0 = word(0xFFED);
        unsigned tab;

        run("L\rB\rPage one.\r\rZ\r");
        check(peek(0xFFD5) == 0x50 && peek(0xFFD8) == 1,
              "Begin new Page opens page 1");
        tab = word(0xFFD6);
        check(tab > find0 && tab < word(0xFFEF),
              "the page table lives in the free gap");
        check(peek(tab) == locs, "page 1 starts at the next location");
        check(peek(tab + 1) == 255, "no message page yet");
        check(peek(0x9300 + 325) == locs + 1 && peek(0xFFFB) == locs + 1,
              "Begin new Page adds a null location");
        text_at(0xFFDD, locs, buf);
        check(strcmp(buf, "PAGE ONE.") == 0,
              "Begin new Page goes straight to Amend");
        check(word(0xFFED) > find0 && word(0xFFED) < word(0xFFEF),
              "page 1 uses the remaining gap");
    }
    {
        unsigned msgs = peek(0x9300 + 326);
        unsigned tab = word(0xFFD6);

        run("M\rB\rFirst page 1 message.\r\rZ\r");
        check(peek(tab + 1) == msgs,
              "message page starts at the next message");
        check(peek(0x9300 + 326) == msgs + 1,
              "Begin new Page adds a null message");
        text_at(0xFFDF, msgs, buf);
        check(strcmp(buf, "FIRST PAGE 1 MESSAGE.") == 0,
              "message Begin goes straight to Amend");
    }
    run("L\rI\rA second page 1 location.\r\rZ\r");
    check(peek(0x9300 + 325) == peek(word(0xFFD6)) + 2,
          "Insert after Begin adds to page 1");
    /* 10d. A second Begin opens page 2, keeping page 1's starts in the
     * copied table. */
    {
        unsigned tab1 = word(0xFFD6);
        unsigned char locs = peek(0x9300 + 325);

        run("L\rB\rPage two.\r\rZ\r");
        check(peek(0xFFD8) == 2, "Begin new Page opens page 2");
        check(word(0xFFD6) != tab1, "page 2 copies the page table");
        check(peek(word(0xFFD6)) == peek(tab1) &&
              peek(word(0xFFD6) + 1) == peek(tab1 + 1),
              "page 1's starts survive the copy");
        check(peek(word(0xFFD6) + 2) == locs,
              "page 2 starts at the next location");
        check(peek(word(0xFFD6) + 3) == 255, "page 2 has no message page");
        text_at(0xFFDD, locs, buf);
        check(strcmp(buf, "PAGE TWO.") == 0,
              "page 2 goes straight to Amend");
    }
    {
        unsigned msgs = peek(0x9300 + 326);
        unsigned tab = word(0xFFD6);

        run("M\rB\rFirst page 2 message.\r\rZ\r");
        check(peek(tab + 3) == msgs, "page 2 message list starts here");
        check(peek(0x9300 + 326) == msgs + 1,
              "page 2 Begin adds a null message");
    }
    /* Pages 3..7 still open; the eighth extra page is the limit. */
    {
        unsigned char p;

        for (p = 3; p < 8; p++)
            run("L\rB\rX\r\rZ\r");
        check(peek(0xFFD8) == 7, "seven extra pages opened");
        run("L\rB\rX\rE\r");
        check(ever_has("Limit Reached"),
              "the eighth extra page is the A17C limit");
    }
    run("L\rL\rX\rE\r");
    check(strstr(prbuf, "Location Text") != NULL && prlen > 12,
          "LPrint sends the Location Text listing to the printer");
    run("M\rE\r");
    check(screen_with("Messages", "B Begin new Page") &&
          screen_with("Messages", "L LPrint"), "messages menu matches A17C");
    run("N\rE\r");
    check(screen_with("System Messages", "I Insert a Text") &&
          !screen_with("System Messages", "B Begin new Page"),
          "system messages have no Begin new Page");
    run("O\rE\r");
    check(screen_with("Object Text", "I Insert a Text") &&
          !screen_with("Object Text", "B Begin new Page"),
          "object text has no Begin new Page");
    run("C\rE\r");
    check(screen_with("Connections", "Used "), "connections menu");
    run("I\rE\r");
    check(screen_with("Object Initially At", "Used "), "initially-at menu");
    run("W\rE\r");
    check(screen_with("Object Words", "Used "), "object-words menu");
    run("X\rE\r");
    check(screen_with("Object Weights", "Used "), "weight menu");
    run("P\rE\r");
    check(screen_with("Process Tables", "Used "), "process menu");
    run("G\rE\r");
    check(strcmp(last_boot_name, "PAWS GRA") == 0,
          "Graphics overlay dispatch from the main menu");
    run_extra("B\rE\r");
    check(ever_has("T - Test Adventure") &&
          ever_has("B - Background Colours"), "A17C Extra Options labels");
    check(screen_with("Default Colours", "Used "), "colours menu");

    /* 11. free memory page is on the Extra Options page (E, F).  It has to
     * agree with the image header, not a copy taken at boot. */
    {
        unsigned f = word(0xFFED), g = word(0xFFEF);
        keys = "F\r\r";
        kpos = 0;
        hw_clear();
        text_reset();
        extra_menu(&dbok);
        check(ever_has("Free Memory"), "free memory page");
        check(shot_num("Used") == (long)(f - 0x9300),
              "free memory shows used bytes");
        check(shot_num("Gap") == (long)(g - f),
              "free memory shows the gap");
        check(ever_has("Page 0 Loc") && ever_has("Page 1 Loc"),
              "free memory lists both pages");
    }

    /* 11b. and it follows an insertion: the used figure grows, the gap
     * shrinks by the same amount, and the graphics start does not move. */
    {
        unsigned gstart = word(0xFFEF);
        long used0 = shot_num("Used"), gap0 = shot_num("Gap");
        run("M\rI\rSecond message.\r\rE\r");
        run_extra("F\r\r");
        check(shot_num("Used") > used0, "free memory follows an insert");
        check(shot_num("Used") == (long)(word(0xFFED) - 0x9300),
              "inserted image: used follows FINDATOS");
        check(shot_num("Gap") == (long)(word(0xFFEF) - word(0xFFED)),
              "inserted image: gap follows the data end");
        check(shot_num("Gap") < gap0, "insert shrank the gap");
        check(word(0xFFEF) == gstart, "insert left the graphics alone");
    }

    /* 12. the save/load options ask which medium: S, J and A on the Extra
     * Options page, with T for tape and D for disc.  The prompt is a single
     * key, then a key to acknowledge the result. */
    run_extra("S\rD ");
    check(ever_has("Tape or disc"), "save asks tape or disc");
    check(ever_has("Saved DB: disc"), "disc save confirmation");
    check(disk_saves == 1 && disk_loads == 0, "S then D saves to disc");

    run_extra("S\rT ");
    check(ever_has("Saved DB: tape"), "tape save confirmation");
    check(tape_saves == 1, "S then T saves to tape");
    check(strcmp(last_tape_name, "PAWS DB") == 0, "database save name");

    dbok = 1;
    run_extra("J\rT ");
    check(ever_has("Loaded DB: tape"), "tape load confirmation");
    check(tape_loads == 1, "J then T loads from tape");
    check(strcmp(last_tape_name, "PAWS DB") == 0, "database load name");

    dbok = 1;
    run_extra("J\rD ");
    check(ever_has("Loaded DB: disc"), "disc load confirmation");
    check(disk_loads == 1, "J then D loads from disc");

    dbok = 1;
    run_extra("A\rT ");
    check(tape_saves == 2, "A saves the adventure");
    check(strcmp(last_tape_name, "PAWS ADV") == 0, "adventure save name");

    /* T loads only the interpreter part of the tape so the image already at
     * $4700 is played, not the database carried by the shipped game tape. */
    dbok = 1;
    run_extra("T\r \r");
    check(ever_has("Insert PAWS tape"), "test adventure asks for a tape");
    check(game_boots >= 3 && strcmp(last_boot_name, "PAWS") == 0,
          "test adventure boots the interpreter only");

    /* 13. compaction rewrites FINDATOS past the dictionary and moves the
     * data down.  The page must report the compacted image: its header, not
     * the pre-compaction numbers.  tools/compress.py makes test-c.dat. */
    f = fopen("build/test-c.dat", "rb");
    if (f) {
        unsigned fend, gstart;
        long used_before = shot_num("Used");
        if (fread(hostdb + 0x9300, 1, DB_LEN, f) != DB_LEN) {
            fprintf(stderr, "bad compressed database\n");
            return 2;
        }
        fclose(f);
        paw_setup();
        fend = word(0xFFED);
        gstart = word(0xFFEF);
        run_extra("F\r\r");
        check(shot_num("Used") == (long)(fend - 0x9300),
              "compacted image: used bytes follow FINDATOS");
        check(shot_num("Gap") == (long)(gstart - fend),
              "compacted image: gap follows the graphics start");
        check(shot_num("Used") != used_before,
              "compacted image: not the pre-compaction figures");
    }

    /* 14. the status line under both menus repeats the figures, so the writer
     * sees them without opening F.  The screen here was captured from the
     * current (compacted) image at the last menu draw. */
    {
        unsigned f = word(0xFFED), g = word(0xFFEF);
        run("E\r");
        check(shot_num("Used") == (long)(f - 0x9300),
              "status line shows used bytes");
        check(shot_num("Free") == (long)(g - f),
              "status line shows free bytes");
    }

    if (fails)
        printf("%d editor test(s) failed\n", fails);
    else
        printf("editor test OK\n");
    return fails ? 1 : 0;
}
