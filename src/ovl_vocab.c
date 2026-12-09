/*
 * Vocabulary overlay: I Insert, D Delete, S Synonyms, P (Type).
 *
 * Loaded over the editor.  The database stays at $4700.  Delete follows the
 * A17C rule when the last synonym is removed: object-word references are
 * nulled and movement entries with a verb below 14 are removed from the
 * connection lists.  Process-table cascade deletion is not included yet.
 */
#include <string.h>

#include "paw.h"

#define OFF_NUMOBJ 324
#define OFF_NUMPRO 328
#define PTR_PROCESOS 0xFFD9
#define PTR_CONEXIONES 0xFFE3
#define PTR_VOCABULARIO 0xFFE5
#define PTR_INITIALLYAT 0xFFE7
#define PTR_OBJWORDS 0xFFE9
#define PTR_OBJWEIGHT 0xFFEB
#define PTR_FINDATOS 0xFFED
#define PTR_INICIOGRAFICOS 0xFFEF

unsigned char *db = (unsigned char *)DB_BASE;
unsigned char *posbuf;

static unsigned pget(unsigned a);

unsigned char paw_ok(void)
{
    return (unsigned char)(pget(0xFFFD) == MAINS);
}

static unsigned bget(unsigned a) { return db[a - MAINS]; }
static void bput(unsigned a, unsigned char v) { db[a - MAINS] = v; }

static unsigned pget(unsigned a)
{
    unsigned o = a - MAINS;
    return (unsigned)db[o] | ((unsigned)db[o + 1] << 8);
}

static void pput(unsigned a, unsigned v)
{
    unsigned o = a - MAINS;
    db[o] = (unsigned char)v;
    db[o + 1] = (unsigned char)(v >> 8);
}

static const char vtype[] = "VANDPCR";
static char ibuf[64];
static unsigned char icol;

static void read_line(void)
{
    unsigned char c;
    icol = 0;
    for (;;) {
        c = get_key();
        if (c == 13) {
            out_char('\n');
            out_flush();
            ibuf[icol] = 0;
            return;
        }
        if ((c == 8 || c == 127) && icol) {
            icol--;
            echo_backspace();
        } else if (c >= 32 && c < 127 && icol < sizeof(ibuf) - 1) {
            ibuf[icol++] = (char)c;
            out_char((char)c);
            out_flush();
        }
    }
}

static unsigned char ed_num(void)
{
    unsigned char c, n = 0, any = 0;
    for (;;) {
        c = get_key();
        if (c == 13)
            break;
        if ((c == 8 || c == 127) && any) {
            n /= 10;
            any = (unsigned char)(n != 0);
            echo_backspace();
        } else if (c >= '0' && c <= '9' && n < 25) {
            n = (unsigned char)(n * 10 + (c - '0'));
            out_char((char)c);
            out_flush();
            any = 1;
        }
    }
    out_char('\n');
    out_flush();
    return n;
}

static unsigned char ed_type(void)
{
    unsigned char c = get_key();
    if (c < '0' || c > '6')
        return 7;
    out_char((char)c);
    out_flush();
    return (unsigned char)(c - '0');
}

static void make_key(const char *w)
{
    unsigned char i;
    for (i = 0; i < 5; i++) {
        unsigned char c = ' ';
        if (*w) {
            c = (unsigned char)*w++;
            if (c >= 'a' && c <= 'z')
                c -= 32;
        }
        ibuf[i] = (char)c;
    }
}

static unsigned char wcmp(unsigned p, const char *key)
{
    unsigned char i, c;
    for (i = 0; i < 5; i++) {
        c = (unsigned char)(bget(p + i) ^ 0xFF);
        if (c != (unsigned char)key[i])
            return (unsigned char)(c < (unsigned char)key[i] ? 1 : 2);
    }
    return 0;
}

static unsigned vocab_end(void)
{
    unsigned p = pget(PTR_VOCABULARIO);
    while (bget(p) || bget(p + 1))
        p += 7;
    return p;
}

static void list(unsigned char type)
{
    unsigned p = pget(PTR_VOCABULARIO), e = vocab_end();
    unsigned char k = 0, j, i = 0;
    while (p < e) {
        if (type == 7 || bget(p + 6) == type) {
            if (!k && !out_printing()) {
                oric_clrscr();
                print_str("Vocabulary\n\n");
            }
            print_num(i);
            out_char(' ');
            for (j = 0; j < 5; j++)
                out_char((char)(bget(p + j) ^ 0xFF));
            out_char(' ');
            print_num(bget(p + 5));
            out_char(' ');
            out_char(vtype[bget(p + 6) & 7]);
            out_char('\n');
            if (++k == 13) {
                k = 0;
                out_flush();
                if (!out_printing())
                    get_key();
            }
        }
        p += 7;
        i++;
    }
    if (!k)
        print_str("No words\n");
    if (!out_printing()) {
        print_str("\nKey?");
        out_flush();
        get_key();
    }
}

static unsigned find_word(const char *key)
{
    unsigned p = pget(PTR_VOCABULARIO), e = vocab_end();
    while (p < e) {
        if (wcmp(p, key) == 0)
            return p;
        p += 7;
    }
    return 0;
}

static void synonyms(void)
{
    unsigned p, e;
    unsigned char code, type, j;

    print_str("\n\nWord? ");
    out_flush();
    read_line();
    make_key(ibuf);
    p = find_word(ibuf);
    if (!p) {
        print_str("No such word");
        goto done;
    }
    code = bget(p + 5);
    type = bget(p + 6);
    e = vocab_end();
    oric_clrscr();
    print_str("Synonyms\n\n");
    while (p < e) {
        if (bget(p + 5) == code &&
            (bget(p + 6) == type ||
             ((code < 20) && ((bget(p + 6) == 0 && type == 2) ||
                              (bget(p + 6) == 2 && type == 0))))) {
            for (j = 0; j < 5; j++)
                out_char((char)(bget(p + j) ^ 0xFF));
            out_char('\n');
        }
        p += 7;
    }
done:
    print_str("\nKey?");
    out_flush();
    get_key();
}

static unsigned freebytes(void);

static void add(void)
{
    unsigned p, e, f;
    unsigned char code, type, i;

    print_str("\n\nWord? ");
    out_flush();
    read_line();
    make_key(ibuf);
    print_str("Code? ");
    out_flush();
    code = ed_num();
    print_str("Type (0-6)? ");
    out_flush();
    type = ed_num();
    if (type > 6 || code < 2 || freebytes() < 9u) {
        print_str("Bad entry");
        print_str("\nKey?");
        out_flush();
        get_key();
        return;
    }
    e = vocab_end();
    p = pget(PTR_VOCABULARIO);
    while (p < e) {
        if (bget(p + 5) > code)
            break;
        if (bget(p + 5) == code && wcmp(p, ibuf) == 2)
            break;
        p += 7;
    }
    f = pget(PTR_FINDATOS);
    memmove(db + (p - MAINS) + 7, db + (p - MAINS), (unsigned)(f - p));
    for (i = 0; i < 5; i++)
        bput(p + i, (unsigned char)(ibuf[i] ^ 0xFF));
    bput(p + 5, code);
    bput(p + 6, type);
    pput(PTR_INITIALLYAT, pget(PTR_INITIALLYAT) + 7);
    pput(PTR_OBJWORDS, pget(PTR_OBJWORDS) + 7);
    pput(PTR_OBJWEIGHT, pget(PTR_OBJWEIGHT) + 7);
    pput(PTR_FINDATOS, f + 7);
}

static unsigned freebytes(void)
{
    unsigned g = pget(PTR_INICIOGRAFICOS);
    unsigned f = pget(PTR_FINDATOS);
    return (unsigned)((g < f ? f : g) - f);
}

/* Remove process entries that use the deleted word as their verb or noun.
 * Each process table is a sequence of four-byte (verb, noun, address) entries
 * ending in a zero byte.  Closing the gap in place keeps every table address
 * valid; orphaned condact streams are harmless. */
static void cascade_processes(unsigned char code, unsigned char type)
{
    unsigned base = pget(PTR_PROCESOS);
    unsigned char n = bget(MAINS + OFF_NUMPRO), proc;

    for (proc = 0; proc < n; proc++) {
        unsigned p = pget(base + 2u * proc);
        unsigned q = p;
        while (bget(p) != 0) {
            unsigned char verb = bget(p);
            unsigned char noun = bget(p + 1);
            unsigned char drop = (unsigned char)((type == 0 && verb == code) ||
                                                  (type == 2 && noun == code));
            if (!drop) {
                bput(q, verb);
                bput(q + 1, noun);
                pput(q + 2, pget(p + 2));
                q += 4;
            }
            p += 4;
        }
        bput(q, 0);
    }
}

/* Remove movement entries for a deleted verb, copying each changed list into
 * the free gap and repointing the location's index word. */
static void cascade_connections(unsigned char code)
{
    unsigned base = pget(PTR_CONEXIONES);
    unsigned f = pget(PTR_FINDATOS);
    unsigned char loc;

    for (loc = 0; loc < bget(MAINS + 325); loc++) {
        unsigned p = pget(base + 2u * loc);
        unsigned q = f;
        unsigned char changed = 0;
        while (bget(p) != 255) {
            if (bget(p) == code) {
                changed = 1;
            } else {
                bput(q, bget(p));
                bput(q + 1, bget(p + 1));
                q += 2;
            }
            p += 2;
        }
        if (changed) {
            bput(q++, 255);
            pput(base + 2u * loc, f);
            f = q;
            pput(PTR_FINDATOS, f);
        }
    }
}

static void delete(void)
{
    unsigned p, e, f;
    unsigned char code, type, synonyms_left, i;

    print_str("\n\nWord? ");
    out_flush();
    read_line();
    make_key(ibuf);
    e = vocab_end();
    p = pget(PTR_VOCABULARIO);
    while (p < e && wcmp(p, ibuf) != 0)
        p += 7;
    if (p == e) {
        print_str("No such word");
        goto done;
    }
    code = bget(p + 5);
    type = bget(p + 6);
    synonyms_left = 0;
    {
        unsigned q = pget(PTR_VOCABULARIO);
        while (q < e) {
            if (q != p && bget(q + 5) == code && bget(q + 6) == type)
                synonyms_left = 1;
            q += 7;
        }
    }
    if (!synonyms_left && (type == 0 || type == 2))
        cascade_processes(code, type);

    f = pget(PTR_FINDATOS);
    memmove(db + (p - MAINS), db + (p - MAINS) + 7,
            (unsigned)(f - p - 7u));
    pput(PTR_INITIALLYAT, pget(PTR_INITIALLYAT) - 7);
    pput(PTR_OBJWORDS, pget(PTR_OBJWORDS) - 7);
    pput(PTR_OBJWEIGHT, pget(PTR_OBJWEIGHT) - 7);
    pput(PTR_FINDATOS, f - 7);

    if (!synonyms_left) {
        unsigned words = pget(PTR_OBJWORDS);
        unsigned char n = bget(MAINS + OFF_NUMOBJ);
        for (i = 0; i < n; i++) {
            if (type == 2 && bget(words + 2u * i) == code)
                bput(words + 2u * i, 0);
            if (type == 3 && bget(words + 2u * i + 1) == code)
                bput(words + 2u * i + 1, 0);
        }
        if (type == 0 && code < 14)
            cascade_connections(code);
    }
done:
    print_str("\nKey?");
    out_flush();
    get_key();
}

#ifdef HOSTTEST
int vocab_main(void)
#else
int main(void)
#endif
{
    drain_keys();
    for (;;) {
        oric_clrscr();
        print_str("Vocabulary\n\n");
        print_str("I Word No Type\n");
        print_str("D Word\n");
        print_str("S Word\n");
        print_str("P (Type)\nL (Type)\n");
        print_str("Z Main Menu");
        print_str("\n\nOption");
        {
            unsigned char choice = get_key();
            if (choice == 13)
                continue;
            skip_next_enter();
            switch (choice) {
        case 'I': add(); break;
        case 'D': delete(); break;
        case 'S': synonyms(); break;
        case 'P':
        case 'L': {
            unsigned char t;
            print_str("\n\nType? ");
            out_flush();
            t = ed_type();
            if (choice == 'L') {
                /* A17C sends L to the printer channel: same listing, but the
                 * characters go to the parallel port. */
                out_printer(1);
                print_str("Vocabulary\n\n");
                list(t);
                out_printer(0);
            } else
                list(t);
            break;
        }
        case 'Z':
            print_str("\n\nInsert PAWS editor tape,\npress key.");
            out_flush();
            get_key();
            tape_boot_program("PAWS");
            return 0;
            }
        }
    }
}
