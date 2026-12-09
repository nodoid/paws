/*
 * Oric PAWS - a port of Gilsoft's Professional Adventure Writer (1986) to the
 * Oric-1 / Oric Atmos.
 *
 * The adventure database is kept in exactly the ZX Spectrum PAWS layout
 * ($9300..$FFD3).  On the Oric it is loaded at DB_BASE, so every pointer
 * stored inside the database is translated by bget()/pget(); the image
 * itself is never modified structurally, which keeps .tap/.dsk files
 * interchangeable with the Spectrum system.
 *
 * Interpreter behaviour follows the PAW Technical Guide.
 */
#include <stdlib.h>
#include <string.h>

#include "paw.h"

#ifdef HOSTTEST
/* The harness keeps a full 64K image indexed by Spectrum address. */
extern unsigned char hostdb[65536];
unsigned char *db = hostdb + MAINS;
#else
unsigned char *db = (unsigned char *)DB_BASE;
#endif

#ifndef EDITOR
/* Only the interpreter keeps game flags; the editor build has no player
 * state at all.  Excluding the array is worth 256 bytes of its budget. */
unsigned char flags[256];
#endif

#ifdef PICTURES
/* Picture display (src/pic.s).  The renderer is assembly and passes the
 * location through this variable, because it runs without the C stack. */
unsigned char pic_loc;
unsigned char pic_show(void);
unsigned char pic_drawn(void);          /* one bit per location: drawn yet? */
void pic_mark(void);
#endif

/* RAM-save / position buffer.  The game build keeps it in the free gap of the
 * database image (between PTR_FINDATOS and the graphics area), which is what
 * PAWS itself calls free memory; the test builds have no such gap. */
#ifdef HOSTTEST
static unsigned char posbuf_host[520];
unsigned char *posbuf = posbuf_host;
#elif defined(DISKTEST)
/* The disc self test fills $4700-$B3FF with its pattern, so none of the
 * program may live there and the usual 520-byte buffer does not fit below
 * $4700.  This build never saves a position; the buffer only has to exist for
 * the interpreter code that is linked in. */
static unsigned char posbuf_test[8];
unsigned char *posbuf = posbuf_test;
#elif defined(HIRESTEST)
static unsigned char posbuf_test[520];
unsigned char *posbuf = posbuf_test;
#else
unsigned char *posbuf;
#endif

#define PTR_PROCESOS    0xFFD9
#define PTR_OBJETOS     0xFFDB
#define PTR_LOCALIDADES 0xFFDD
#define PTR_MENSAJES    0xFFDF
#define PTR_SYSMENSAJES 0xFFE1
#define PTR_CONEXIONES  0xFFE3
#define PTR_VOCABULARIO 0xFFE5
#define PTR_INITIALLYAT 0xFFE7
#define PTR_OBJWORDS    0xFFE9
#define PTR_OBJWEIGHT   0xFFEB
#define PTR_FINDATOS    0xFFED
#define PTR_INICIOGRAFICOS 0xFFEF
#define PTR_GRAPH       0xFFF1
#define PTR_GRAPHATTR   0xFFF3
#define PTR_MAINTOP     0xFFFD

#define OFF_NUMOBJ      324
#define OFF_NUMLOC      325
#define OFF_MENSAJES    326
#define OFF_SYSMENS     327
#define OFF_NUMPRO      328
#define OFF_ABBREV      332
#define OFF_MAINATTR    311

#define T_END 0xE0

/* Page record.  PAWS' own 128K page tables live in the image's unused bytes
 * $FFD5-$FFD8.  The Oric has one 48K bank, so a new page cannot be a fresh
 * 16K sideways-RAM bank: B closes the current page at the current data end
 * and the next page takes the rest of the free gap.  The four header bytes
 * are a marker, a pointer to the page table and the number of extra pages.
 * The table itself is copied into the free gap, one (first location, first
 * message) pair per page (PAGE_NONE = that page has no message list yet), so
 * any number of pages can be opened.  Being in the image, the record
 * survives tape and disc saves, and a 48K PAWS loading the image ignores
 * these bytes. */
#define PTR_PAGEMARK 0xFFD5
#define PAGE_MARKER  0x50
#define PAGE_NONE    255
#define PAGE_MAX     8      /* A17C's 128K version has pages 0-7 */

#define T_VERB 0
#define T_ADV  1
#define T_NOUN 2
#define T_ADJ  3
#define T_PREP 4
#define T_CONJ 5
#define T_PRON 6

#define R_CONT 0
#define R_FAIL 1
#define R_DONE 2
#define R_DESC 3

static unsigned char numobj, numloc, nummsg, numsys, numpro;

/* current logical sentence */
#ifndef EDITOR
static unsigned char ls_verb, ls_noun1, ls_adj1, ls_adv, ls_prep,
                     ls_noun2, ls_adj2;
#endif

/* saved print position for SAVEAT / BACKAT */
unsigned char savecx, savey;

#ifdef EDITOR
static char ibuf[64];      /* editor fields; 80 bytes are only for input */
#else
static char ibuf[80];      /* command line: a word, a number or a filename */
#endif
static unsigned char icol;
static unsigned char sel_proc;  /* selected Process table */
#ifdef HOSTTEST
static unsigned char overlay_handoff;
#endif

/* abbreviation offsets */


static unsigned bget(unsigned a);
static unsigned pget(unsigned a);
static void paw_print(unsigned addr);
static void list_objects_at(unsigned char loc);
static unsigned char exec_entry(unsigned ptr, unsigned char *executed);
static unsigned char run_process(unsigned char proc, unsigned char *executed);

/* ------------------------------------------------------------------ */
static unsigned bget(unsigned a)
{
    return db[(unsigned)(a - MAINS)];
}

static void bput(unsigned a, unsigned char v)
{
    db[(unsigned)(a - MAINS)] = v;
}

static unsigned pget(unsigned a)
{
    unsigned o = (unsigned)(a - MAINS);
    return (unsigned)db[o] | ((unsigned)db[o + 1] << 8);
}

static void pput(unsigned a, unsigned v)
{
    unsigned o = (unsigned)(a - MAINS);
    db[o] = (unsigned char)v;
    db[o + 1] = (unsigned char)(v >> 8);
}

/* ------------------------------------------------------------------ */
static unsigned text_addr(unsigned tbl, unsigned char idx)
{
    unsigned base = pget(tbl);
    return pget(base + 2u * idx);
}



void sysmess(unsigned char n)
{
    if (n < numsys)
        paw_print(text_addr(PTR_SYSMENSAJES, n));
}

/* Abbreviations are walked from the dictionary each time rather than cached:
 * the 273-byte index was one of the largest BSS blocks, and the editor needs
 * that RAM more than text output needs the speed (there are at most 90). */
static void paw_print_abbr(unsigned char i)
{
    unsigned p = pget(MAINS + OFF_ABBREV);
    unsigned char k, c;
    if (bget(p) == 255)
        return;
    for (k = 0; k < i; k++) {
        if (!bget(p))               /* ran off the dictionary */
            return;
        do {
            c = bget(p++);
        } while (!(c & 0x80));
    }
    if (!bget(p))
        return;
    for (;;) {
        c = bget(p++);
        out_char((char)(c & 0x7F));
        if (c & 0x80)
            break;
    }
}

static void paw_print(unsigned addr)
{
    unsigned char c, n;
    while ((c = bget(addr)) != T_END) {
        c ^= 0xFF;
        addr++;
        if (c == 13 || c == 10)
            out_char('\n');
        else if (c >= 16 && c <= 21) {
            n = bget(addr) ^ 0xFF;
            addr += 1;
        } else if (c == 22 || c == 23) {
            addr += 2;
        } else if (c == 7) {
            /* Byte 7 is what PAWS writes for '^' in a text, i.e. a hard line
             * break (a literal '^' is stored as 0x5E). */
            out_char('\n');
        } else if (c >= 165) {
            paw_print_abbr((unsigned char)(c - 164));
        } else if (c >= 32 && c < 127) {
            out_char((char)c);
        }
    }
}

#ifndef EDITOR
static void message(unsigned char n)
{
    if (n < nummsg)
        paw_print(text_addr(PTR_MENSAJES, n));
}

/* ------------------------------------------------------------------ */
static unsigned char obj_pos(unsigned char o)
{
    if (o >= numobj)
        return 252;
    return bget(pget(PTR_INITIALLYAT) + o);
}

static void set_obj_pos(unsigned char o, unsigned char v)
{
    if (o < numobj)
        bput(pget(PTR_INITIALLYAT) + o, v);
}

static unsigned char obj_attr(unsigned char o)
{
    if (o >= numobj)
        return 0;
    return bget(pget(PTR_OBJWEIGHT) + o);
}

/* Only the interpreter looks at an object's words; leaving this out of the
 * editor build (which is the tightest one) saves its code and the warning
 * that it is never used there. */
static unsigned char obj_word(unsigned char o, unsigned char which)
{
    if (o >= numobj)
        return 0;
    return bget(pget(PTR_OBJWORDS) + 2u * o + which);
}
#endif

/* ------------------------------------------------------------------ */
static unsigned char word_buf[5];

static void make_key(const char *w)
{
    unsigned char i;
    for (i = 0; i < 5; i++) {
        if (*w) {
            char c = *w++;
            if (c >= 'a' && c <= 'z') c -= 32;
            word_buf[i] = (unsigned char)c;
        } else
            word_buf[i] = ' ';
    }
}

static unsigned char find_word(const char *w, unsigned char *type)
{
    unsigned p = pget(PTR_VOCABULARIO);
    unsigned char i, c, ok;
    make_key(w);
    while (bget(p) != 0) {
        ok = 1;
        for (i = 0; i < 5; i++) {
            c = bget(p + i) ^ 0xFF;
            if (c != word_buf[i]) { ok = 0; break; }
        }
        if (ok) {
            *type = bget(p + 6);
            return bget(p + 5);
        }
        p += 7;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
#ifndef EDITOR
/* The interpreter.  The editor build leaves it out: PAWS itself keeps its
 * authoring system and its interpreter as separate loads, and on a 48K Oric
 * there is no room for both (the C interpreter is 11 KB, the editor 5 KB, and
 * only 16.9 KB exists below the database).  The game tape is the other half. */

static unsigned char has_word(unsigned char o, unsigned char code,
                              unsigned char which)
{
    if (code == 0)
        return 1;
    return obj_word(o, which) == code;
}

static unsigned char find_object(const unsigned char *prio, unsigned char n)
{
    unsigned char o, k;
    unsigned char pos;
    for (k = 0; k < n; k++) {
        for (o = 0; o < numobj; o++) {
            pos = obj_pos(o);
            if (pos != prio[k])
                continue;
            if (!has_word(o, ls_noun1, 0))
                continue;
            if (ls_adj1 && !has_word(o, ls_adj1, 1))
                continue;
            return o;
        }
    }
    return 255;
}

static unsigned char object_anywhere(void)
{
    unsigned char o;
    for (o = 0; o < numobj; o++) {
        if (!has_word(o, ls_noun1, 0))
            continue;
        if (ls_adj1 && !has_word(o, ls_adj1, 1))
            continue;
        return o;
    }
    return 255;
}

static unsigned char carried_weight(void)
{
    unsigned char o, w = 0;
    unsigned char p;
    for (o = 0; o < numobj; o++) {
        p = obj_pos(o);
        if (p == 253 || p == 254)
            w = (unsigned char)(w + (obj_attr(o) & 0x3F));
    }
    return w;
}

static unsigned char true_weight(unsigned char o)
{
    unsigned char w, c;
    if (o >= numobj)
        return 0;
    w = (unsigned char)(obj_attr(o) & 0x3F);
    if (obj_attr(o) & 0x40) {
        for (c = 0; c < numobj; c++)
            if (obj_pos(c) == o)
                w = (unsigned char)(w + (obj_attr(c) & 0x3F));
    }
    return w;
}

static void list_objects_at(unsigned char loc)
{
    unsigned char o, first = 1;
    for (o = 0; o < numobj; o++) {
        if (obj_pos(o) != loc)
            continue;
        if (first) {
            /* 254 is the carried/worn pseudo-location used by INVEN. */
            sysmess(loc == 254 ? 9 : 1);
            first = 0;
        } else {
            out_char(',');
            out_char(' ');
        }
        paw_print(text_addr(PTR_OBJETOS, o));
    }
    if (!first) {
        out_char('.');
        out_char('\n');
    }
}

/* ------------------------------------------------------------------ */
static void do_get(unsigned char o, unsigned char *res)
{
    if (obj_pos(o) == 253 || obj_pos(o) == 254) {
        sysmess(25); *res = R_DONE; return;
    }
    if (obj_pos(o) != flags[38]) {
        sysmess(26); *res = R_DONE; return;
    }
    if ((unsigned)carried_weight() + (obj_attr(o) & 0x3F) > flags[52]) {
        sysmess(43); *res = R_DONE; return;
    }
    if (flags[1] >= flags[37]) {
        sysmess(27); *res = R_DONE; return;
    }
    set_obj_pos(o, 254);
    flags[1]++;
    flags[51] = o;
    sysmess(36);
    *res = R_CONT;
}

static void do_drop(unsigned char o, unsigned char *res)
{
    if (obj_pos(o) == 253) { sysmess(24); *res = R_DONE; return; }
    if (obj_pos(o) == flags[38]) { sysmess(49); *res = R_DONE; return; }
    if (obj_pos(o) != 254) { sysmess(28); *res = R_DONE; return; }
    set_obj_pos(o, flags[38]);
    if (flags[1]) flags[1]--;
    sysmess(39);
    *res = R_CONT;
}

static void do_wear(unsigned char o, unsigned char *res)
{
    if (obj_pos(o) == flags[38]) { sysmess(49); *res = R_DONE; return; }
    if (obj_pos(o) == 253) { sysmess(29); *res = R_DONE; return; }
    if (obj_pos(o) != 254) { sysmess(28); *res = R_DONE; return; }
    if (!(obj_attr(o) & 0x80)) { sysmess(40); *res = R_DONE; return; }
    set_obj_pos(o, 253);
    if (flags[1]) flags[1]--;
    sysmess(37);
    *res = R_CONT;
}

static void do_remove(unsigned char o, unsigned char *res)
{
    if (obj_pos(o) != 253) { sysmess(23); *res = R_DONE; return; }
    if (!(obj_attr(o) & 0x80)) { sysmess(41); *res = R_DONE; return; }
    if (flags[1] >= flags[37]) { sysmess(42); *res = R_DONE; return; }
    set_obj_pos(o, 254);
    flags[1]++;
    sysmess(38);
    *res = R_CONT;
}

static void do_putin(unsigned char o, unsigned char c, unsigned char *res)
{
    if (c >= numobj || !(obj_attr(c) & 0x40)) { sysmess(53); *res = R_DONE; return; }
    if (obj_pos(o) == 253) { sysmess(24); *res = R_DONE; return; }
    if (obj_pos(o) == flags[38]) { sysmess(49); *res = R_DONE; return; }
    if (obj_pos(o) != 254) { sysmess(28); *res = R_DONE; return; }
    set_obj_pos(o, c);
    if (flags[1]) flags[1]--;
    sysmess(44);
    *res = R_CONT;
}

static void do_takeout(unsigned char o, unsigned char c, unsigned char *res)
{
    if (c >= numobj || !(obj_attr(c) & 0x40)) { sysmess(53); *res = R_DONE; return; }
    if (obj_pos(o) == 253 || obj_pos(o) == 254) { sysmess(25); *res = R_DONE; return; }
    if (obj_pos(o) != c) { sysmess(52); *res = R_DONE; return; }
    if ((unsigned)carried_weight() + (obj_attr(o) & 0x3F) > flags[52]) {
        sysmess(43); *res = R_DONE; return;
    }
    if (flags[1] >= flags[37]) { sysmess(27); *res = R_DONE; return; }
    set_obj_pos(o, 254);
    flags[1]++;
    sysmess(36);
    *res = R_CONT;
}

/* ------------------------------------------------------------------ */
static unsigned char find_connection(unsigned char loc, unsigned char verb,
                                     unsigned char *dest)
{
    unsigned base, p;
    if (loc >= numloc)
        return 0;
    base = pget(PTR_CONEXIONES);
    p = pget(base + 2u * loc);
    while (bget(p) != 255) {
        if (bget(p) == verb) {
            *dest = bget(p + 1);
            return 1;
        }
        p += 2;
    }
    return 0;
}

static unsigned char exec_entry(unsigned ptr, unsigned char *executed);
static unsigned char run_process(unsigned char proc, unsigned char *executed);

/* ------------------------------------------------------------------ */
static unsigned char exec_entry(unsigned ptr, unsigned char *executed)
{
    unsigned p = ptr;
    unsigned char code, r, a, b, tmp;
    unsigned char pri[4];

    while (bget(p) != 255) {
        code = bget(p);
        r = R_CONT;
        switch (code) {
        case 0:  if (flags[38] != bget(p + 1)) return R_FAIL; p += 2; break;
        case 1:  if (flags[38] == bget(p + 1)) return R_FAIL; p += 2; break;
        case 2:  if (flags[38] <= bget(p + 1)) return R_FAIL; p += 2; break;
        case 3:  if (flags[38] >= bget(p + 1)) return R_FAIL; p += 2; break;
        case 4:
            tmp = obj_pos(bget(p + 1));
            if (!(tmp == flags[38] || tmp == 253 || tmp == 254)) return R_FAIL;
            p += 2; break;
        case 5:
            tmp = obj_pos(bget(p + 1));
            if (tmp == flags[38] || tmp == 253 || tmp == 254) return R_FAIL;
            p += 2; break;
        case 6:  if (obj_pos(bget(p + 1)) != 253) return R_FAIL; p += 2; break;
        case 7:  if (obj_pos(bget(p + 1)) == 253) return R_FAIL; p += 2; break;
        case 8:  if (obj_pos(bget(p + 1)) != 254) return R_FAIL; p += 2; break;
        case 9:  if (obj_pos(bget(p + 1)) == 254) return R_FAIL; p += 2; break;
        case 10:
            if ((unsigned char)(rand() % 100 + 1) > bget(p + 1)) return R_FAIL;
            p += 2; break;
        case 11: if (flags[bget(p + 1)]) return R_FAIL; p += 2; break;
        case 12: if (!flags[bget(p + 1)]) return R_FAIL; p += 2; break;
        case 13: if (flags[bget(p + 1)] != bget(p + 2)) return R_FAIL; p += 3; break;
        case 14: if (flags[bget(p + 1)] <= bget(p + 2)) return R_FAIL; p += 3; break;
        case 15: if (flags[bget(p + 1)] >= bget(p + 2)) return R_FAIL; p += 3; break;
        case 16: if (ls_adj1 != bget(p + 1)) return R_FAIL; p += 2; break;
        case 17: if (ls_adv != bget(p + 1)) return R_FAIL; p += 2; break;
        case 36: return R_FAIL;
        case 55:
            a = bget(p + 1); b = bget(p + 2);
            if (b == 255) b = flags[38];
            if (obj_pos(a) != b) return R_FAIL;
            p += 3; break;
        case 68: if (ls_prep != bget(p + 1)) return R_FAIL; p += 2; break;
        case 69: if (ls_noun2 != bget(p + 1)) return R_FAIL; p += 2; break;
        case 70: if (ls_adj2 != bget(p + 1)) return R_FAIL; p += 2; break;
        case 76: if (flags[bget(p + 1)] != flags[bget(p + 2)]) return R_FAIL; p += 3; break;
        case 79: if (flags[bget(p + 1)] == bget(p + 2)) return R_FAIL; p += 3; break;
        case 80: if (flags[bget(p + 1)] == flags[bget(p + 2)]) return R_FAIL; p += 3; break;
        case 88:
            a = bget(p + 1); b = bget(p + 2);
            if (b == 255) b = flags[38];
            if (obj_pos(a) == b) return R_FAIL;
            p += 3; break;

        case 18:
            list_objects_at(254);
            *executed = 1; return R_DONE;
        case 19:
            *executed = 1; return R_DESC;
        case 20:
            sysmess(12);
            out_flush();
            if (get_key() == 'Y' || get_key() == 'y')
                return R_DESC;
            *executed = 1; return R_DONE;
        case 21:
            *executed = 1; return R_DESC;
        case 22:
            *executed = 1; return R_DONE;
        case 23:
            sysmess(13); out_char('\n'); p += 1; break;
        case 24:
            get_key(); p += 1; break;
        case 25: save_game(0); p += 1; break;
        case 26: load_game(0); p += 1; break;
        case 27:
            sysmess((flags[32] == 0 && flags[31] == 1) ? 17 : 19);
            out_char(' ');
            if (flags[32])
                print_num(flags[32]);
            print_num(flags[31]);
            sysmess(18);
            out_char('\n');
            p += 1; break;
        case 28:
            sysmess(21); print_num(flags[30]); sysmess(22);
            out_char('\n');
            p += 1; break;
        case 29:
            oric_clrscr(); p += 1; break;
        case 30:
            for (a = 0; a < numobj; a++) {
                tmp = obj_pos(a);
                if (tmp == 253 || tmp == 254)
                    set_obj_pos(a, flags[38]);
            }
            flags[1] = 0;
            p += 1; break;
        case 31: case 32: case 33: case 34:
            pri[0] = flags[38]; pri[1] = 254; pri[2] = 253; pri[3] = 0;
            if (code == 32 || code == 33) { pri[0] = 254; pri[1] = 253; pri[2] = flags[38]; }
            if (code == 34) { pri[0] = 253; pri[1] = 254; pri[2] = flags[38]; }
            a = find_object(pri, 3);
            if (a == 255) {
                sysmess(object_anywhere() != 255 ? 28 : 26);
                *executed = 1; return R_DONE;
            }
            flags[51] = a;
            if (code == 31) do_get(a, &r);
            else if (code == 32) do_drop(a, &r);
            else if (code == 33) do_wear(a, &r);
            else do_remove(a, &r);
            if (r == R_DONE) { *executed = 1; return R_DONE; }
            p += 1; break;
        case 35:
            { unsigned n = (unsigned)bget(p + 1) * 200u; while (n--) ; }
            p += 2; break;
        case 37:
            flags[38] = bget(p + 1); *executed = 1; return R_DESC;
        case 39:
            a = bget(p + 1);
            if (obj_pos(a) == 254 && flags[1]) flags[1]--;
            set_obj_pos(a, 252); p += 2; break;
        case 40: do_get(bget(p + 1), &r);
            if (r == R_DONE) { *executed = 1; return R_DONE; } p += 2; break;
        case 41: do_drop(bget(p + 1), &r);
            if (r == R_DONE) { *executed = 1; return R_DONE; } p += 2; break;
        case 42: do_wear(bget(p + 1), &r);
            if (r == R_DONE) { *executed = 1; return R_DONE; } p += 2; break;
        case 43:
            a = bget(p + 1);
            if (obj_pos(a) == 254 && flags[1]) flags[1]--;
            set_obj_pos(a, 252); p += 2; break;
        case 44:
            a = bget(p + 1);
            if (obj_pos(a) == 254 && flags[1]) flags[1]--;
            set_obj_pos(a, flags[38]); p += 2; break;
        case 45:
            a = bget(p + 1); b = bget(p + 2);
            tmp = obj_pos(a); set_obj_pos(a, obj_pos(b)); set_obj_pos(b, tmp);
            p += 3; break;
        case 46:
            a = bget(p + 1); b = bget(p + 2);
            if (b == 255) b = flags[38];
            if (obj_pos(a) == 254 && flags[1]) flags[1]--;
            if (b == 254) flags[1]++;
            set_obj_pos(a, b); p += 3; break;
        case 47: flags[bget(p + 1)] = 255; p += 2; break;
        case 48: flags[bget(p + 1)] = 0; p += 2; break;
        case 49:
            a = bget(p + 1); b = bget(p + 2);
            if ((unsigned)flags[a] + b > 255) flags[a] = 255;
            else flags[a] = (unsigned char)(flags[a] + b);
            p += 3; break;
        case 50:
            a = bget(p + 1); b = bget(p + 2);
            if (flags[a] < b) flags[a] = 0;
            else flags[a] = (unsigned char)(flags[a] - b);
            p += 3; break;
        case 51: flags[bget(p + 1)] = bget(p + 2); p += 3; break;
        case 52: out_char('\n'); p += 1; break;
        case 53: print_num(flags[bget(p + 1)]); p += 2; break;
        case 54: sysmess(bget(p + 1)); p += 2; break;
        case 56: flags[bget(p + 2)] = obj_pos(bget(p + 1)); p += 3; break;
        case 57:
            a = bget(p + 1); b = bget(p + 2);
            set_obj_pos(b, obj_pos(a)); flags[51] = b; p += 3; break;
        case 58: set_obj_pos(bget(p + 2), flags[bget(p + 1)]); p += 3; break;
        case 59: flags[bget(p + 2)] = flags[bget(p + 1)]; p += 3; break;
        case 60: list_objects_at(flags[38]); p += 1; break;
        case 61: sysmess(53); *executed = 1; return R_DONE;
        case 62: ramsave(); p += 1; break;
        case 63: ramload(bget(p + 1)); p += 2; break;
        case 64: p += 3; break;
        case 65: text_setpaper(bget(p + 1)); p += 2; break;
        case 66: text_setink(bget(p + 1)); p += 2; break;
        case 67: p += 2; break;      /* BORDER: no border on the Oric TEXT screen */
        case 71:
            a = bget(p + 1); b = bget(p + 2);
            if ((unsigned)flags[b] + flags[a] > 255) flags[b] = 255;
            else flags[b] = (unsigned char)(flags[b] + flags[a]);
            p += 3; break;
        case 72:
            a = bget(p + 1); b = bget(p + 2);
            if (flags[b] < flags[a]) flags[b] = 0;
            else flags[b] = (unsigned char)(flags[b] - flags[a]);
            p += 3; break;
        case 73: p += 1; break;
        case 74:
            a = bget(p + 1);
            if (a == 255) a = flags[38];
            list_objects_at(a); p += 2; break;
        case 75:
            a = bget(p + 1);
            if (run_process(a, &tmp) == R_DESC) { *executed = 1; return R_DESC; }
            p += 2; break;
        case 38: case 77:       /* MESSAGE and MES both print a message */
            message(bget(p + 1)); p += 2; break;
        case 78: p += 2; break;
        case 81: flags[40] = bget(p + 1); p += 3; break;
        case 82: flags[41] = bget(p + 1); p += 2; break;
        case 83: p += 3; break;
#ifdef PICTURES
        case 84:
            a = bget(p + 1);
            if (a == 255) a = flags[38];
            pic_loc = a;
            if (pic_show() == 0)
                oric_clrscr();
            p += 2; break;
#else
        case 84: p += 2; break;
#endif
        case 85:
            a = bget(p + 1);
            if (a == 255) a = flags[38];
            { unsigned char o;
              for (o = 1; o < numobj; o++) {
                  if (obj_pos(o) == a) {
                      flags[51] = o;
                      if (exec_entry(ptr + 2, executed) == R_DONE)
                          break;
                  }
              }
            }
            *executed = 1; return R_DONE;
        case 86: flags[42] = bget(p + 1); p += 2; break;
        case 87:            /* GRAPHIC 0 normal, 1 off, 2 on (flag 29) */
            a = bget(p + 1);
            flags[29] = (unsigned char)(a == 1 ? 0x20 : a == 2 ? 0x40 : 0);
            p += 2; break;
        case 89: flags[bget(p + 2)] = true_weight(bget(p + 1)); p += 3; break;
        case 90:
            do_putin(bget(p + 1), bget(p + 2), &r);
            if (r == R_DONE) { *executed = 1; return R_DONE; }
            p += 3; break;
        case 91:
            do_takeout(bget(p + 1), bget(p + 2), &r);
            if (r == R_DONE) { *executed = 1; return R_DONE; }
            p += 3; break;
        case 92: *executed = 0; return R_DONE;
        case 93: flags[37] = bget(p + 1); flags[52] = bget(p + 2); p += 3; break;
        case 94: flags[bget(p + 1)] = carried_weight(); p += 2; break;
        case 95: flags[bget(p + 1)] = (unsigned char)(rand() % 100 + 1); p += 2; break;
        case 96: flags[39] = bget(p + 1); p += 2; break;
        case 97: savecx = 0; savey = 0; p += 1; break;
        case 98: p += 1; break;
        case 99: p += 3; break;
        case 100:
            pri[0] = 254; pri[1] = 253; pri[2] = flags[38]; pri[3] = 0;
            a = find_object(pri, 3);
            if (a != 255) { flags[51] = a; flags[54] = obj_pos(a); }
            p += 1; break;
        case 101:
            flags[38] = bget(p + 1); *executed = 1; return R_DESC;
        case 102:
            a = bget(p + 1);
            if (a == 255) a = flags[38];
            b = flags[51];
            if (obj_pos(b) == 254 && flags[1]) flags[1]--;
            if (a == 254) flags[1]++;
            set_obj_pos(b, a); p += 2; break;
        case 103: return R_FAIL;
        case 104: case 105:
            a = bget(p + 1);
            if (a == 255) a = flags[38];
            pri[0] = 254; pri[1] = 253; pri[2] = flags[38]; pri[3] = a;
            b = find_object(pri, 4);
            if (b == 255) { sysmess(28); *executed = 1; return R_DONE; }
            if (code == 104) do_putin(b, a, &r); else do_takeout(b, a, &r);
            if (r == R_DONE) { *executed = 1; return R_DONE; }
            p += 2; break;
        case 106:
            a = bget(p + 1);
            { unsigned char d;
              if (find_connection(flags[a], ls_verb, &d)) flags[a] = d;
            }
            p += 2; break;
        case 107: p += 1; break;
        default: p += 1; break;
        }
    }
    return R_CONT;
}

static unsigned char run_process(unsigned char proc, unsigned char *executed)
{
    unsigned base, e;
    unsigned char verb, noun, r;

    *executed = 0;
    if (proc >= numpro)
        return R_CONT;
    base = pget(PTR_PROCESOS);
    e = pget(base + 2u * proc);
    while (bget(e) != 0) {
        verb = bget(e);
        noun = bget(e + 1);
        if (proc != 0 ||
            ((verb == ls_verb || verb == 255 || verb == 1) &&
             (noun == ls_noun1 || noun == 255 || noun == 1))) {
            r = exec_entry(pget(e + 2), executed);
            if (r == R_DONE)
                return R_CONT;
            if (r == R_DESC)
                return R_DESC;
            if (*executed && proc == 0)
                return R_CONT;
        }
        e += 4;
    }
    return R_CONT;
}

/* ------------------------------------------------------------------ */
static void describe(void)
{
    unsigned char dummy;

#ifdef PICTURES
    /* PAWS draws a location's picture before its description and waits for a
     * key: normally on the first visit, always with flag 29 bit 6, never with
     * bit 5, and once more whenever bit 7 is set (the GRAPHIC action and the
     * "look" redraw use those bits).  The HIRES screen is a different mode on
     * the Oric, so the description is reprinted afterwards from a clear
     * screen. */
    pic_loc = flags[38];
    if (!(flags[29] & 0x20) &&
        ((flags[29] & 0x40) || (flags[29] & 0x80) || !pic_drawn())) {
        if (pic_show() == 0) {
            pic_mark();
            flags[29] &= 0x7F;
            oric_clrscr();
        }
    }
#endif

    if (flags[2]) flags[2]--;
    if (flags[0] && flags[3]) flags[3]--;
    if (flags[0] && flags[4] && obj_pos(0) != 254)
        flags[4]--;

    /* CLS is not active on describe: text is output continuously. */
    if (flags[0] && obj_pos(0) != 254) {
        sysmess(0);
        out_char('\n');
    } else {
        if (flags[38] < numloc)
            paw_print(text_addr(PTR_LOCALIDADES, flags[38]));
        out_char('\n');
    }
    out_flush();
    dummy = 0;
    run_process(1, &dummy);
    out_flush();
}

#endif /* !EDITOR */

/* ------------------------------------------------------------------ */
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
            continue;
        }
        if (c >= 32 && c < 127 && icol < sizeof(ibuf) - 1) {
            ibuf[icol++] = (char)c;
            out_char((char)c);
            out_flush();
        }
    }
}

static unsigned char in_word(char *w, unsigned char max)
{
    unsigned char n = 0;
    while (ibuf[icol] == ' ')
        icol++;
    while (ibuf[icol] && ibuf[icol] != ' ' && n < max)
        w[n++] = ibuf[icol++];
    w[n] = 0;
    return n;
}

#ifndef EDITOR
static void parse(void)
{
    char w[8];
    unsigned char code, type, adj = 0;

    ls_verb = ls_noun1 = ls_adj1 = ls_adv = ls_prep = ls_noun2 = ls_adj2 = 0;
    icol = 0;
    while (in_word(w, 5)) {
        code = find_word(w, &type);
        if (!code)
            continue;
        switch (type) {
        case T_VERB:
            if (!ls_verb) ls_verb = code;
            break;
        case T_NOUN:
            if (code < 14 && !ls_verb && !ls_noun1)
                ls_verb = code;
            else if (!ls_noun1) {
                ls_noun1 = code; ls_adj1 = adj; adj = 0;
            } else if (!ls_noun2) {
                ls_noun2 = code; ls_adj2 = adj; adj = 0;
            }
            break;
        case T_ADJ: adj = code; break;
        case T_ADV: if (!ls_adv) ls_adv = code; break;
        case T_PREP: if (!ls_prep) ls_prep = code; break;
        case T_PRON:
            if (!ls_noun1) { ls_noun1 = flags[46]; ls_adj1 = flags[47]; }
            break;
        default: break;
        }
    }
    flags[46] = ls_noun1;
    flags[47] = ls_adj1;
    flags[48] = ls_verb;
    flags[49] = ls_adj1;
    flags[50] = ls_adv;
}

static void get_phrase(void)
{
    unsigned char n;
    for (;;) {
        n = flags[42];
        if (n == 0) {
            unsigned char r = (unsigned char)(rand() % 100);
            n = (r < 30) ? 2 : (r < 60) ? 3 : (r < 90) ? 4 : 5;
        }
        sysmess(n);
        out_flush();
        read_line();
        parse();
        if (ls_verb || ls_noun1)
            return;
        sysmess(6);
        out_char('\n');
        out_flush();
    }
}
#endif /* !EDITOR */

/* ------------------------------------------------------------------ */
#ifndef EDITOR
/* Position save/load belongs to the interpreter: the editor's build has no
 * SAVE/LOAD condacts to run, and this block is 480 bytes it cannot spare. */
void ramsave(void)
{
    unsigned char i;
    if (sizeof(posbuf) < 512) return;
    for (i = 0; i < 256; i++)
        posbuf[i] = flags[i];
    for (i = 0; i < numobj; i++)
        posbuf[256 + i] = obj_pos(i);
}

void ramload(unsigned char flg)
{
    unsigned char i;
    for (i = 0; i < 256; i++) {
        if (i == flg)
            continue;
        flags[i] = posbuf[i];
    }
    for (i = 0; i < numobj; i++)
        set_obj_pos(i, posbuf[256 + i]);
}

void save_game(unsigned char disk)
{
    unsigned char i;
    for (i = 0; i < 256; i++)
        posbuf[i] = flags[i];
    for (i = 0; i < 256; i++)
        posbuf[256 + i] = (i < numobj) ? obj_pos(i) : 0;
    posbuf[512] = 'P';
    posbuf[513] = 'A';
    posbuf[514] = 'W';
    posbuf[515] = 'S';
    posbuf[516] = numobj;
    posbuf[517] = numloc;
    posbuf[518] = 0;
    posbuf[519] = 0;
    if (disk)
        disk_save_db();
    else
        tape_save_pos("PAWS POS");
}

void load_game(unsigned char disk)
{
    unsigned char i;
    (void)disk;
    tape_load_pos("PAWS POS");
    if (posbuf[512] != 'P' || posbuf[513] != 'A' ||
        posbuf[514] != 'W' || posbuf[515] != 'S')
        return;
    for (i = 0; i < 256; i++)
        flags[i] = posbuf[i];
    for (i = 0; i < numobj; i++)
        set_obj_pos(i, posbuf[256 + i]);
}
#endif /* !EDITOR */

/* ------------------------------------------------------------------ */
#ifndef EDITOR
static void play(void)
{
    unsigned char r, executed, dest;

    flags[37] = 4;
    flags[52] = 10;
    flags[46] = 255;
    flags[47] = 255;
    flags[38] = 0;
    flags[1] = 0;

    oric_clrscr();
    describe();

    for (;;) {
        r = run_process(2, &executed);
        if (r == R_DESC) { describe(); continue; }
        get_phrase();
        if (flags[31] == 255) { flags[31] = 0; flags[32]++; }
        else flags[31]++;

        r = run_process(0, &executed);
        if (r == R_DESC) { describe(); continue; }
        if (executed)
            continue;

        if (find_connection(flags[38], ls_verb, &dest)) {
            flags[38] = dest;
            describe();
            continue;
        }
        sysmess(ls_verb && ls_verb < 14 ? 7 : 8);
        out_char('\n');
        out_flush();
    }
}
#endif /* !EDITOR */

/* ------------------------------------------------------------------ */
#if !defined(DISKTEST) && !defined(TAPELOAD)
/* PAWS' two menus, exactly as the Spectrum shows them (A09C): one option a
 * line, the same letters, and the same "Option" prompt.  The title is shared
 * between the pages to keep the text inside the code budget. */
static const char menu_title[] = "  Professional Adventure Writer\n\n";

static const char menu_main[] =
    "V - Vocabulary\n"
    "L - Locations\n"
    "C - Connections\n"
    "G - Graphics\n"
    "D - Default Colours\n"
    "M - Messages\n"
    "N - System\n"
    "O - Objects\n"
    "I - Initially At\n"
    "W - Words\n"
    "X - Weight\n"
    "P - Process Tables\n"
    "R - Response Table\n\n";

/* The prompt is shared by every page; only the last option line differs. */
static const char menu_tail[] = "E - Extra Options";
static const char menu_prompt[] = "\n\nOption";

static const char menu_extra[] =
    "T - Test Adventure\n"
    "F - Free Memory\n"
    "B - Background Colours\n\n"
    "Q - Characters\n"
    "K - Compress\n\n"
    "S - Save Database\n"
    "H - Verify Database\n"
    "J - Load Database\n\n"
    "A - Save Adventure\n"
    "U - Verify Adventure\n\n";

/* ------------------------------------------------------------------ */
/* Editor                                                             */
/*                                                                    */
/* PAWS' authoring system edits the database in place; so does the     */
/* port.  Amended text is written into the image's own free gap        */
/* (between PTR_FINDATOS and the graphics area) - the memory PAWS      */
/* calls free - so no table has to be rebuilt and the saved file keeps */
/* the Spectrum layout.  The replaced bytes stay behind as garbage, a  */
/* PAWS database has them too, and Free Memory shows the gap shrinking.*/

static unsigned char menu_choice_any(void);
static void status_line(unsigned char dbok);

static unsigned freebytes(void)
{
    unsigned g = pget(PTR_INICIOGRAFICOS);
    unsigned f = pget(PTR_FINDATOS);

    if (g < f)
        g = f;
    return (unsigned)(g - f);
}

static void pause_key(void)
{
    print_str("\n\nKey?");
    out_flush();
    get_key();
}

/* Decimal input; ENTER ends it.  Only 0-255 is meaningful here. */
static unsigned char ed_num(void)
{
    unsigned char c, n = 0, any = 0;
    for (;;) {
        c = get_key();
        if (c == 13)
            break;
        if ((c == 8 || c == 127) && any) {
            n = (unsigned char)(n / 10);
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

/* Read a PAWS text straight into the free gap: ENTER ends a line, a blank
 * line ends the text.  Bytes are stored complemented; byte 7 (0xF8 stored)
 * is the hard line break PAWS uses. */
static unsigned read_gap(unsigned a)
{
    unsigned p = a, limit = a + freebytes() - 2u;
    unsigned char c, any;

    if (limit < a + 4u)
        return 0;
    for (;;) {
        any = 0;
        for (;;) {
            c = get_key();
            if (c == 13) {
                out_char('\n');
                out_flush();
                break;
            }
            if ((c == 8 || c == 127) && p > a) {
                p--;
                echo_backspace();
                any = 1;
            } else if (c >= 32 && c < 127 && p < limit) {
                bput(p++, (unsigned char)(c ^ 0xFF));
                out_char((char)c);
                out_flush();
                any = 1;
            }
        }
        if (!any)
            break;
        if (p < limit)
            bput(p++, 0xF8);
    }
    /* The ENTER that ended the last line is not a line break. */
    if (p > a && bget(p - 1) == 0xF8)
        p--;
    if (p >= limit)
        return 0;
    bput(p++, T_END);
    return p - a;
}

static void ed_amend(unsigned tbl, unsigned char n, unsigned char count)
{
    unsigned slot, a, len;
    if (n >= count)
        return;
    slot = pget(tbl) + 2u * n;
    oric_clrscr();
    print_str("Old:\n");
    paw_print(pget(slot));
    print_str("\n\nNew text (blank line ends):\n");
    out_flush();
    a = pget(PTR_FINDATOS);
    len = read_gap(a);
    if (len) {
        pput(slot, a);
        pput(PTR_FINDATOS, a + len);
    }
}

static void ed_list(unsigned tbl, unsigned char count, const char *title)
{
    unsigned char i, k = 0;
    for (i = 0; i < count; i++) {
        if (!k && !out_printing()) {
            oric_clrscr();
            print_str(title);
            out_char('\n');
        }
        print_num(i);
        out_char(' ');
        paw_print(pget(pget(tbl) + 2u * i));
        out_char('\n');
        if (++k == 8) {
            k = 0;
            out_flush();
            if (!out_printing())
                get_key();
        }
    }
    if (!out_printing())
        pause_key();
}

/* ---------------------------------------------------------------- */
/* Insertion.  A new entry needs two things the amended-text path does
 * not: the text itself, and a pointer table with one more word in it.
 * PAWS' own editor rebuilds every table at this point; the port instead
 * copies the small pointer table into the free gap (after the new text)
 * and points the header at the copy, exactly as it does for amended
 * text and connection lists.  Nothing else moves, the old table stays as
 * garbage, and the saved image is still the plain Spectrum layout. */

/* The counts live twice in a PAWS image: at MAINTOP+324.. and in the
 * editor's own copies at $FFF8..$FFFC.  Keep both in step. */
static void set_count(unsigned off, unsigned char v)
{
    bput(MAINS + off, v);
    switch (off) {
    case OFF_NUMOBJ:  bput(0xFFFA, v); break;
    case OFF_NUMLOC:  bput(0xFFFB, v); break;
    case OFF_MENSAJES:bput(0xFFF8, v); break;
    case OFF_SYSMENS: bput(0xFFF9, v); break;
    case OFF_NUMPRO:  bput(0xFFFC, v); break;
    }
}

static void dbcpy(unsigned dst, unsigned src, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; i++)
        bput(dst + i, bget(src + i));
}

static void no_room(void)
{
    print_str("\nNo room in the gap");
    pause_key();
}

/* Read the new text into the gap and return its length (0 = abandoned).
 * Nothing is committed until the caller has checked the room it needs. */
static unsigned ed_new_text(void)
{
    print_str("\n\nText (blank line ends):\n");
    out_flush();
    return read_gap(pget(PTR_FINDATOS));
}

/* Copy a text-pointer table into the gap with one extra entry pointing at
 * the new text (which sits at PTR_FINDATOS), then repoint the header. */
static unsigned char add_table(unsigned tbl, unsigned count_off,
                               unsigned len)
{
    unsigned n = bget(MAINS + count_off);
    unsigned f = pget(PTR_FINDATOS);
    unsigned p, i;

    if (freebytes() < len + 2u * (n + 1u) + 2u)
        return 0;
    p = f + len;
    for (i = 0; i < n; i++)
        pput(p + 2u * i, pget(pget(tbl) + 2u * i));
    pput(p + 2u * n, f);
    pput(tbl, p);
    pput(PTR_FINDATOS, p + 2u * (n + 1u));
    set_count(count_off, (unsigned char)(n + 1u));
    return 1;
}

/* Objects have three byte tables as well as their texts: initially-at,
 * the noun/adjective pair and the weight byte.  All three are copied into
 * the gap with a new entry, so no table has to move. */
static unsigned char add_object(unsigned len)
{
    unsigned n = numobj, f = pget(PTR_FINDATOS);
    unsigned oi = pget(PTR_INITIALLYAT), ow = pget(PTR_OBJWORDS);
    unsigned ot = pget(PTR_OBJWEIGHT), ox = pget(PTR_OBJETOS);
    unsigned p, ni, nw, nt, nx, i;
    unsigned need = len + (n + 2u) + (2u * n + 2u) + (n + 1u) + 2u * (n + 1u) + 2u;

    if (freebytes() < need)
        return 0;
    p = f + len;
    ni = p; dbcpy(ni, oi, n); bput(ni + n, 255); p = ni + n + 1u;
    nw = p; dbcpy(nw, ow, 2u * n);
    bput(nw + 2u * n, 0); bput(nw + 2u * n + 1u, 0);
    p = nw + 2u * n + 2u;
    nt = p; dbcpy(nt, ot, n); bput(nt + n, 0); p = nt + n + 1u;
    nx = p;
    for (i = 0; i < n; i++)
        pput(nx + 2u * i, pget(ox + 2u * i));
    pput(nx + 2u * n, f);
    p = nx + 2u * (n + 1u);
    pput(PTR_INITIALLYAT, ni); pput(PTR_OBJWORDS, nw);
    pput(PTR_OBJWEIGHT, nt);  pput(PTR_OBJETOS, nx);
    pput(PTR_FINDATOS, p);
    set_count(OFF_NUMOBJ, (unsigned char)(n + 1u));
    return 1;
}

/* A location needs more than a text: an empty connection list, a picture
 * index entry and a picture colour byte.  The connection and graphics
 * tables are per-location too, so they are copied into the gap the same
 * way.  The new picture is a lone $07 (an empty drawstring), and the
 * index's end word points just past it, which is how PAWS marks the end
 * of the picture data. */
static unsigned char add_location(unsigned len)
{
    unsigned n = numloc, f = pget(PTR_FINDATOS);
    unsigned ol = pget(PTR_LOCALIDADES), oc = pget(PTR_CONEXIONES);
    unsigned oi = pget(PTR_GRAPH), oa = pget(PTR_GRAPHATTR);
    unsigned p, nt, list, nc, pic, gi, ga, i;
    unsigned need = len + 2u * (n + 1u) + 2u     /* text table */
                  + 1u + 2u * (n + 1u)           /* connections */
                  + 1u                           /* empty picture */
                  + 2u * (n + 2u) + 2u           /* picture index */
                  + (n + 1u) + 2u;               /* colour bytes */

    if (freebytes() < need)
        return 0;
    p = f + len;
    nt = p;
    for (i = 0; i < n; i++)
        pput(nt + 2u * i, pget(ol + 2u * i));
    pput(nt + 2u * n, f);
    p = nt + 2u * (n + 1u);

    list = p; bput(p++, 255);
    nc = p;
    for (i = 0; i < n; i++)
        pput(nc + 2u * i, pget(oc + 2u * i));
    pput(nc + 2u * n, list);
    p = nc + 2u * (n + 1u);

    pic = p; bput(p++, 7);
    gi = p;
    for (i = 0; i < n; i++)
        pput(gi + 2u * i, pget(oi + 2u * i));
    pput(gi + 2u * n, pic);
    pput(gi + 2u * (n + 1u), pic + 1u);
    bput(gi + 2u * (n + 2u), 255);
    bput(gi + 2u * (n + 2u) + 1u, 255);
    p = gi + 2u * (n + 2u) + 2u;

    ga = p;
    dbcpy(ga, oa, n);
    bput(ga + n, 0);
    p = ga + n + 1u;

    pput(PTR_LOCALIDADES, nt);
    pput(PTR_CONEXIONES, nc);
    pput(PTR_GRAPH, gi);
    pput(PTR_GRAPHATTR, ga);
    pput(PTR_FINDATOS, p);
    set_count(OFF_NUMLOC, (unsigned char)(n + 1u));
    return 1;
}

static unsigned char pages_used(void)
{
    return (unsigned char)(bget(PTR_PAGEMARK) == PAGE_MARKER ?
                           bget(PTR_PAGEMARK + 3) : 0);
}

/* First location (which = 0) or first message (which = 1) on page pg, from
 * the table of two-byte pairs the header points at. */
static unsigned char page_first(unsigned char pg, unsigned char which)
{
    return bget(pget(PTR_PAGEMARK + 1) + 2u * (pg - 1u) + which);
}

static void limit_reached(void)
{
    print_str("\n\nLimit Reached");
    pause_key();
}

/* A17C's B: start the next page, put a null entry on it and call Amend.  On
 * the Oric there is no extra 16K bank, so the new page gets the free gap that
 * is left; the pages are boundaries in one shared data area, which is what
 * the 128K system's page starts also are. */
static void begin_page(unsigned tbl, unsigned count_off, unsigned char kind)
{
    unsigned char n = bget(MAINS + count_off);
    unsigned char pages = pages_used();
    unsigned char ok;

    if (n >= 255) {
        limit_reached();
        return;
    }
    if (kind == 2) {
        if (pages + 1 >= PAGE_MAX) {
            limit_reached();
            return;
        }
    } else if (!pages || page_first(pages, 1) != PAGE_NONE) {
        /* Messages can only open a page a location has already made, and
         * only once: the next page needs its own location page first. */
        print_str("\n\nPage not initialised");
        pause_key();
        return;
    }
    if (freebytes() < 2) {
        no_room();
        return;
    }
    bput(pget(PTR_FINDATOS), T_END);     /* the null entry's text */
    ok = (unsigned char)(kind == 2 ? add_location(1)
                                   : add_table(tbl, count_off, 1));
    if (!ok) {
        no_room();
        return;
    }
    if (kind == 2) {
        /* Page starts live in the gap: copy the table with the new page's
         * first location appended, then point the header at the copy. */
        unsigned f = pget(PTR_FINDATOS);
        unsigned old = pages ? pget(PTR_PAGEMARK + 1) : 0;
        unsigned i;

        if (freebytes() < 2u * (pages + 1u)) {
            no_room();
            return;
        }
        for (i = 0; i < 2u * pages; i++)
            bput(f + i, bget(old + i));
        bput(f + 2u * pages, n);
        bput(f + 2u * pages + 1u, PAGE_NONE);
        pput(PTR_PAGEMARK + 1, f);
        pput(PTR_FINDATOS, f + 2u * (pages + 1u));
        bput(PTR_PAGEMARK, PAGE_MARKER);
        bput(PTR_PAGEMARK + 3, (unsigned char)(pages + 1));
    } else {
        /* The message list starts on the page the writer began here; it
         * does not add a page, it only gives the existing page its first
         * message number. */
        bput(pget(PTR_PAGEMARK + 1) + 2u * (pages - 1u) + 1u, n);
    }
    paw_setup();
    ed_amend(tbl, n, bget(MAINS + count_off));
}

/* kind: 0 plain text table, 1 objects, 2 locations (has the connection
 * and graphics bookkeeping), 3 messages. */
static void ed_add(unsigned tbl, unsigned count_off, unsigned char kind)
{
    unsigned len;
    unsigned char ok;

    if (bget(MAINS + count_off) >= 255) {
        print_str("\nTable full");
        pause_key();
        return;
    }
    len = ed_new_text();
    if (!len)
        return;                         /* blank line: abandoned */
    if (kind == 1)
        ok = add_object(len);
    else if (kind == 2)
        ok = add_location(len);
    else
        ok = add_table(tbl, count_off, len);
    if (!ok)
        no_room();
    paw_setup();
}

static void ed_table(unsigned tbl, unsigned count_off, const char *title,
                     unsigned char kind)
{
    unsigned char count = bget(MAINS + count_off), c;

    for (;;) {
        oric_clrscr();
        print_str(title);
        /* A17C's Location and Message pages have a page-break option;
         * System Messages and Object Text do not. */
        print_str("\n\nI Insert a Text\n");
        if (kind == 2 || kind == 3)
            print_str("B Begin new Page\n");
        print_str("A Amend a Text\nP Print\nL LPrint\nZ Main Menu");
        print_str(menu_prompt);
        status_line(1);
        switch (c = menu_choice_any()) {
        case 'P':
        case 'L':
            if (c == 'L') {
                out_printer(1);
                print_str(title);
                out_char('\n');
            }
            ed_list(tbl, count, title);
            if (c == 'L')
                out_printer(0);
            break;
        case 'A':
            print_str("\n\nNumber? ");
            out_flush();
            ed_amend(tbl, ed_num(), count);
            break;
        case 'I':
            ed_add(tbl, count_off, kind);
            count = bget(MAINS + count_off);
            break;
        case 'B':
            begin_page(tbl, count_off, kind);
            count = bget(MAINS + count_off);
            break;
        case 'Z':
        case 'E':
            return;
        }
    }
}

/* ---------------------------------------------------------------- */
/* Object initially-at, object words and object weights. */
static void obj_field(unsigned char what)
{
    unsigned base;
    unsigned char stride = 1, i, c;
    const char *title;

    if (what == 1) {
        base = pget(PTR_OBJWORDS);
        stride = 2;
        title = "Object Words";
    } else if (what == 2) {
        base = pget(PTR_OBJWEIGHT);
        title = "Object Weights";
    } else {
        base = pget(PTR_INITIALLYAT);
        title = "Object Initially At";
    }
    for (;;) {
        oric_clrscr();
        print_str(title);
        print_str("\n\nA Amend\nP Print\nL LPrint\nZ Main Menu");
        print_str(menu_prompt);
        status_line(1);
        switch (c = menu_choice_any()) {
        case 'P':
        case 'L':
            if (c == 'L') {
                out_printer(1);
            } else
                oric_clrscr();
            print_str(title);
            out_char('\n');
            for (i = 0; i < numobj; i++) {
                print_num(i);
                out_char(' ');
                print_num(bget(base + (unsigned)i * stride));
                if (stride == 2) {
                    out_char(',');
                    print_num(bget(base + (unsigned)i * stride + 1));
                }
                out_char('\n');
                if ((i & 15) == 15) {
                    out_flush();
                    if (!out_printing()) {
                        get_key();
                        oric_clrscr();
                        print_str(title);
                        out_char('\n');
                    }
                }
            }
            if (c == 'L')
                out_printer(0);
            else
                pause_key();
            break;
        case 'A':
            print_str("\n\nObject? ");
            out_flush();
            i = ed_num();
            if (i >= numobj)
                break;
            if (what == 1) {
                print_str("Noun? ");
                out_flush();
                bput(base + 2u * i, ed_num());
                print_str("Adj? ");
                out_flush();
                bput(base + 2u * i + 1, ed_num());
            } else if (what == 2) {
                unsigned char w, o;
                print_str("Weight? ");
                out_flush();
                w = ed_num();
                print_str("Opt (0-3)? ");
                out_flush();
                o = ed_num();
                bput(base + i, (unsigned char)((w & 0x3F) |
                     ((o & 1) ? 0x40 : 0) | ((o & 2) ? 0x80 : 0)));
            } else {
                print_str("Loc? ");
                out_flush();
                bput(base + i, ed_num());
            }
            break;
        case 'Z':
        case 'E':
            return;
        }
    }
}

/* ---------------------------------------------------------------- */
/* Connections.  Amending a location's list writes the new pair list
 * into the free gap and repoints the location's word, so the table
 * itself never has to move. */
static void conn_menu(void)
{
    unsigned base = pget(PTR_CONEXIONES);
    unsigned char i, c;

    for (;;) {
        oric_clrscr();
        print_str("Connections\n\nA Amend\nP Print\nL LPrint\nZ Main Menu");
        print_str(menu_prompt);
        status_line(1);
        switch (c = menu_choice_any()) {
        case 'P':
        case 'L':
            if (c == 'L')
                out_printer(1);
            else
                oric_clrscr();
            print_str("Connections\n\n");
            for (i = 0; i < numloc; i++) {
                unsigned p = pget(base + 2u * i);
                print_num(i);
                out_char(':');
                while (bget(p) != 255) {
                    out_char(' ');
                    print_num(bget(p));
                    out_char('>');
                    print_num(bget(p + 1));
                    p += 2;
                }
                out_char('\n');
                if ((i & 15) == 15) {
                    out_flush();
                    if (!out_printing()) {
                        get_key();
                        oric_clrscr();
                        print_str("Connections\n\n");
                    }
                }
            }
            if (c == 'L')
                out_printer(0);
            else
                pause_key();
            break;
        case 'A': {
            unsigned p, f;
            unsigned char loc, code, type, d, k;
            char w[8];

            print_str("\n\nLoc? ");
            out_flush();
            loc = ed_num();
            if (loc >= numloc)
                break;
            f = pget(PTR_FINDATOS);
            p = f;
            print_str("Word then dest, blank ends\n");
            for (;;) {
                print_str("Verb? ");
                out_flush();
                read_line();
                if (!ibuf[0])
                    break;
                icol = 0;
                if (!in_word(w, 5))
                    break;
                code = find_word(w, &type);
                if (!code) {
                    print_str("No such word\n");
                    continue;
                }
                print_str("Dest? ");
                out_flush();
                read_line();
                d = 0;
                k = 0;
                while (ibuf[k] >= '0' && ibuf[k] <= '9') {
                    d = (unsigned char)(d * 10 + (ibuf[k] - '0'));
                    k++;
                }
                if (p + 3u >= f + freebytes())
                    break;
                bput(p++, code);
                bput(p++, d);
            }
            bput(p++, 255);
            pput(base + 2u * loc, f);
            pput(PTR_FINDATOS, p);
            break;
        }
        case 'Z':
        case 'E':
            return;
        }
    }
}

/* ---------------------------------------------------------------- */
/* Default picture colours.  The Graphics editor itself is the PAWS GRA
 * overlay, because the renderer and drawing commands do not fit here. */
static void default_colours(void)
{
    unsigned attr = pget(PTR_GRAPHATTR);
    unsigned char i, c;

    for (;;) {
        oric_clrscr();
        print_str("Default Colours\n\nA Amend\nP Print\nL LPrint\nZ Main Menu");
        print_str(menu_prompt);
        status_line(1);
        switch (c = menu_choice_any()) {
        case 'P':
        case 'L':
            if (c == 'L')
                out_printer(1);
            else
                oric_clrscr();
            print_str("Pic Paper Ink\n");
            for (i = 0; i < numloc; i++) {
                unsigned char a = bget(attr + i);
                print_num(i);
                out_char(' ');
                print_num((unsigned char)((a >> 3) & 7));
                out_char(' ');
                print_num((unsigned char)(a & 7));
                out_char('\n');
                if ((i & 15) == 15) {
                    out_flush();
                    if (!out_printing()) {
                        get_key();
                        oric_clrscr();
                        print_str("Pic Paper Ink\n");
                    }
                }
            }
            if (c == 'L')
                out_printer(0);
            else
                pause_key();
            break;
        case 'A':
            print_str("\n\nPic? ");
            out_flush();
            i = ed_num();
            if (i >= numloc)
                break;
            print_str("Paper (0-7)? ");
            out_flush();
            {
                unsigned char p = (unsigned char)(ed_num() & 7);
                print_str("Ink (0-7)? ");
                out_flush();
                bput(attr + i, (unsigned char)((p << 3) | (ed_num() & 7)));
            }
            break;
        case 'Z':
        case 'E':
            return;
        }
    }
}

/* ---------------------------------------------------------------- */
/* Default (background) colours: the 16,ink,17,paper block. */
static void colours(void)
{
    unsigned ma = MAINS + OFF_MAINATTR;

    for (;;) {
        oric_clrscr();
        print_str("Default Colours\n\nInk ");
        print_num(bget(ma + 1));
        print_str("  Paper ");
        print_num(bget(ma + 3));
        print_str("\n\nA Amend\nZ Main Menu");
        print_str(menu_prompt);
        status_line(1);
        switch (menu_choice_any()) {
        case 'A':
            print_str("\n\nInk (0-7)? ");
            out_flush();
            bput(ma + 1, (unsigned char)(ed_num() & 7));
            print_str("Paper (0-7)? ");
            out_flush();
            bput(ma + 3, (unsigned char)(ed_num() & 7));
            break;
        case 'Z':
        case 'E':
            return;
        }
    }
}

/* ---------------------------------------------------------------- */
/* Process and Response tables.  The condact parameter counts are packed
 * two bits each so the listing can walk entries of any length. */
static const unsigned char pn[27] = {
    0x55, 0x55, 0x55, 0xA9, 0x05, 0x00, 0x00, 0x00, 0x40, 0x54, 0x55, 0x69,
    0xA9, 0x94, 0xAA, 0x44, 0x56, 0x95, 0x52, 0x96, 0x9A, 0x55, 0xAA, 0x58,
    0x81, 0x14, 0x15
};


/* Read one line of decimal numbers, as used for a condact and its
 * parameters; returns how many were typed (0 for a blank line). */
static unsigned char read_nums(unsigned char *buf, unsigned char max)
{
    unsigned char n = 0, any = 0;
    unsigned v = 0;

    read_line();
    for (icol = 0; ibuf[icol]; icol++) {
        char c = ibuf[icol];
        if (c >= '0' && c <= '9') {
            v = v * 10u + (unsigned)(c - '0');
            if (v > 255u)
                v = 255u;
            any = 1;
        } else if (any) {
            if (n < max)
                buf[n++] = (unsigned char)v;
            v = 0;
            any = 0;
        }
    }
    if (any && n < max)
        buf[n++] = (unsigned char)v;
    return n;
}

static void print_proc_table(unsigned char proc)
{
    unsigned p;

    if (proc >= numpro)
        return;
    p = pget(pget(PTR_PROCESOS) + 2u * proc);
    while (bget(p) != 0) {
        unsigned q = pget(p + 2);
        unsigned char n;
        print_num(bget(p));
        out_char('/');
        print_num(bget(p + 1));
        out_char(':');
        while (bget(q) != 255) {
            unsigned char code = bget(q);
            print_num(code);
            out_char(' ');
            n = (unsigned char)((pn[code >> 2] >> ((code & 3) << 1)) & 3);
            q += 1u + n;
        }
        out_char('\n');
        p += 4;
    }
}

/* Process tables and the Response table share the entry format; Response is
 * process 0 and has no Begin/Select operations.  The Process page keeps the
 * A17C notion of a selected table, so Amend and Print act on what the writer
 * chose with S rather than asking again for every operation. */
static void proc_menu(unsigned char response)
{
    unsigned char proc;

    if (response)
        proc = 0;
    else {
        proc = sel_proc;
        if (proc >= numpro)
            proc = 0;
        sel_proc = proc;
    }

    for (;;) {
        unsigned base = pget(PTR_PROCESOS);
        unsigned char i, c;

        oric_clrscr();
        print_str(response ? "Response Table\n\n" : "Process Tables\n\n");
        if (!response)
            print_str("B Begin new Table\nS Select table\n");
        print_str("I Insert\nA Amend\nP Print\nL LPrint\nZ Main Menu");
        print_str(menu_prompt);
        status_line(1);
        switch (c = menu_choice_any()) {
        case 'B':
            if (response)
                break;
            /* A null table is the 255 end marker plus the 0,0,end entry.
             * Copy the table-address array into the gap after it, with the
             * new address appended, so no existing table has to move. */
            {
                unsigned f = pget(PTR_FINDATOS);
                unsigned n = numpro;
                unsigned j;
                if (freebytes() < 7u + 2u * n) {
                    no_room();
                    break;
                }
                bput(f, 255);
                bput(f + 1, 0);
                bput(f + 2, 0);
                pput(f + 3, f);
                for (j = 0; j < 2u * n; j++)
                    bput(f + 5u + j, bget(base + j));
                pput(f + 5u + 2u * n, f);
                pput(PTR_PROCESOS, f + 5u);
                pput(PTR_FINDATOS, f + 7u + 2u * n);
                set_count(OFF_NUMPRO, (unsigned char)(n + 1u));
                numpro = (unsigned char)(n + 1u);
                proc = sel_proc = (unsigned char)n;
            }
            break;
        case 'I':
            /* The resident editor has no room for the entry-table rebuild.
             * Pass the selected table in the byte above BSS and load the
             * process-insert module over the editor. */
#ifdef HOSTTEST
            overlay_handoff = proc;
#else
            *(volatile unsigned char *)0xBAB0 = proc;
#endif
            tape_boot_program("PAWS INS");
            break;
        case 'S':
            if (response)
                break;
            print_str("\n\nSelect table? ");
            out_flush();
            i = ed_num();
            if (i >= numpro) {
                pause_key();
            } else
                proc = sel_proc = i;
            break;
        case 'P':
        case 'L':
            if (c == 'L') {
                out_printer(1);
                print_str(response ? "Response Table\n\n" : "Process Tables\n\n");
                print_proc_table(proc);
                out_printer(0);
            } else {
                oric_clrscr();
                print_proc_table(proc);
                pause_key();
            }
            break;
        case 'A': {
            /* Retype one entry's condacts.  The new stream is written into
             * the free gap and the entry's address word repointed at it, so
             * the (variable-length) entry list never has to be rebuilt. */
            unsigned char ent, n, j, pn_i;
            unsigned e, p, f, q;
            unsigned char rb[6];

            if (proc >= numpro)
                break;
            print_str("\n\nEntry? ");
            out_flush();
            ent = ed_num();
            e = pget(base + 2u * proc);
            for (pn_i = 0; pn_i < ent && bget(e) != 0; pn_i++)
                e += 4;
            if (bget(e) == 0)
                break;
            print_str("Old: ");
            for (q = pget(e + 2); bget(q) != 255; ) {
                n = bget(q);
                if (n > 107)
                    break;
                print_num(n);
                out_char(' ');
                q += 1u + ((pn[n >> 2] >> ((n & 3) << 1)) & 3);
            }
            print_str("\n\nNew: code, then params,\none per line, blank ends.\n");
            out_flush();
            f = pget(PTR_FINDATOS);
            p = f;
            for (;;) {
                n = read_nums(rb, 6);
                if (!n)
                    break;
                j = rb[0];
                if (j == 255)
                    break;
                if (j > 107) {
                    print_str("Bad condact\n");
                    continue;
                }
                pn_i = (unsigned char)((pn[j >> 2] >> ((j & 3) << 1)) & 3);
                if (n < (unsigned char)(1u + pn_i)) {
                    print_str("Needs more params\n");
                    continue;
                }
                if (p + 1u + pn_i + 2u > f + freebytes()) {
                    print_str("No room\n");
                    break;
                }
                bput(p++, j);
                for (n = 0; n < pn_i; n++)
                    bput(p++, rb[1 + n]);
            }
            if (p == f)
                break;
            bput(p++, 255);
            pput(e + 2, f);
            pput(PTR_FINDATOS, p);
            break;
        }
        case 'Z':
        case 'E':
            return;
        }
    }
}

/* ---------------------------------------------------------------- */
static void print_dec16(unsigned v)
{
    unsigned d = 10000u;
    unsigned char n, started = 0;
    while (d) {
        n = (unsigned char)(v / d);
        if (n || started || d == 1) {
            out_char((char)('0' + n));
            started = 1;
        }
        v = (unsigned)(v % d);
        d /= 10u;
    }
}

/* PAWS' Free Memory reports the unused bytes on the page; this page also
 * shows how many the database itself is using.  Both figures are read from
 * the image header every time the page is drawn, not cached, so an insert
 * (which moves FINDATOS) and a compaction (tools/compress.py, which moves it
 * back down) both show at once. */
static void free_page(void)
{
    oric_clrscr();
    print_str("Free Memory\n\nUsed ");
    print_dec16((unsigned)(pget(PTR_FINDATOS) - MAINS));
    print_str("\nGap  ");
    print_dec16(freebytes());
    print_str("\n\nLoc ");
    print_num(numloc);
    print_str("  Msg ");
    print_num(nummsg);
    print_str("\nObj ");
    print_num(numobj);
    print_str("  Proc ");
    print_num(numpro);
    /* Last location and message used on each page, as A17C's Free Memory
     * does.  A page ends where the next page begins; with no page started
     * all entries belong to page 0. */
    {
        unsigned char pages = pages_used(), p, q;

        for (p = 0; p <= pages; p++) {
            unsigned char e = (unsigned char)(p < pages ?
                              page_first(p + 1u, 0) : numloc);
            unsigned char ms = 0, me = nummsg;

            for (q = 1; q <= p; q++) {
                unsigned char v = page_first(q, 1);
                if (v != PAGE_NONE)
                    ms = v;
            }
            for (q = p + 1u; q <= pages; q++) {
                unsigned char v = page_first(q, 1);
                if (v != PAGE_NONE) {
                    me = v;
                    break;
                }
            }
            print_str(p ? "\nPage " : "\nPage 0  Loc ");
            if (p) {
                print_num(p);
                print_str("  Loc ");
            }
            print_num(e ? (unsigned char)(e - 1u) : 0);
            print_str("  Msg ");
            print_num(me > ms ? (unsigned char)(me - 1u) : 0);
        }
    }
    pause_key();
}

static void verify_db(void)
{
    unsigned f = pget(PTR_FINDATOS);
    unsigned g = pget(PTR_INICIOGRAFICOS);
    unsigned char ok = (unsigned char)(pget(PTR_MAINTOP) == 0x9300);

    if (f < MAINS || f > 0xFFD3u || g < f || g > 0xFFD3u)
        ok = 0;
    oric_clrscr();
    print_str(ok ? "Image OK" : "Image BAD");
    pause_key();
}

/* ---------------------------------------------------------------- */

/* Sub-menus take the letter on its own.  A confirming ENTER, pressed out of
 * habit from the main pages, is left in the buffer; the next input swallows
 * exactly one such ENTER so it cannot submit a blank field or pick entry 0. */
static unsigned char menu_choice_any(void)
{
    unsigned char c;

    out_flush();
    c = get_key();
    if (c == 13 || c == 10)
        return 0;
    skip_next_enter();
    return c;
}

/* The status sits on the last two rows of the 40x28 screen, not straight
 * under the prompt: the main page has two more options than the Extra page,
 * so walking down to a fixed row keeps both menus looking the same. */
static void status_line(unsigned char dbok)
{
    unsigned char y = cy, x = cx;

    while (cy < 26)
        out_char('\n');
    if (dbok) {
        print_str(" Loc ");
        print_num(numloc);
        print_str("  Msg ");
        print_num(nummsg);
        while (cy < 27)
            out_char('\n');
        print_str("Used ");
        print_dec16((unsigned)(pget(PTR_FINDATOS) - MAINS));
        print_str(" Free ");
        print_dec16(freebytes());
    } else {
        print_str(" No database");
    }
    /* Draw the block now, then put the cursor back under the menu prompt:
     * sub-menu actions print their questions here, not over the status. */
    out_flush();
    cy = y;
    cx = x;
}

/* Page 1: the editor's own main menu.  Only Extra Options leads anywhere. */
unsigned char main_menu(unsigned char dbok)
{
    oric_clrscr();
    print_str(menu_title);
    print_str(menu_main);
    print_str(menu_tail);
    print_str(menu_prompt);
    status_line(dbok);

    {
        unsigned char c = menu_choice_any();

        if (c == 'E')
            return 2;                   /* the Extra Options page */
        if (!c)
            return 1;
        if (!dbok)
            return 1;
        switch (c) {
        case 'V': tape_boot_program("PAWS VOC"); break;
        case 'L': ed_table(PTR_LOCALIDADES, OFF_NUMLOC, "Location Text", 2); break;
        case 'M': ed_table(PTR_MENSAJES, OFF_MENSAJES, "Messages", 3); break;
        case 'N': ed_table(PTR_SYSMENSAJES, OFF_SYSMENS, "System Messages", 0); break;
        case 'O': ed_table(PTR_OBJETOS, OFF_NUMOBJ, "Object Text", 1); break;
        case 'C': conn_menu(); break;
        case 'G': tape_boot_program("PAWS GRA"); break;
        case 'D': default_colours(); break;
        case 'I': obj_field(0); break;
        case 'W': obj_field(1); break;
        case 'X': obj_field(2); break;
        case 'P': proc_menu(0); break;
        case 'R': proc_menu(1); break;   /* Response is process 0 */
        }
        return 1;
    }
}

/* Save or load the image.  The port keeps both media: T for tape, D for the
 * raw Microdisc sectors described in docs/port.md. */
static void image_io(unsigned char load, const char *name)
{
    unsigned char ok, disk;

    print_str("\n\nTape or disc (T/D)? ");
    out_flush();
    disk = (unsigned char)(get_key() == 'D');
    if (disk)
        ok = load ? disk_load_db() : disk_save_db();
    else
        ok = load ? tape_load_db(name) : tape_save_db(name);
    /* The tape ROM prints straight to the screen while it works, so give the
     * result a clean page of its own instead of writing over that output. */
    oric_clrscr();
    if (ok) {
        print_str(load ? "Loaded DB: " : "Saved DB: ");
        print_str(disk ? "disc" : "tape");
    } else {
        print_str("Failed");
    }
    pause_key();
}

/* Page 2: where the port's database work lives. */
unsigned char extra_menu(unsigned char *dbok)
{
    oric_clrscr();
    print_str(menu_title);
    print_str(menu_extra);
    print_str(menu_tail);
    print_str(menu_prompt);
    status_line(*dbok);

    switch (menu_choice_any()) {
    case 'T':
        if (*dbok) paw_play();
        return 1;
    case 'F':
        free_page();
        return 1;
    case 'S':
        if (*dbok) image_io(0, "PAWS DB");
        return 1;
    case 'H':
    case 'U':
        verify_db();
        return 1;
    case 'J':
        image_io(1, "PAWS DB");
        paw_setup();
        *dbok = paw_ok();
        return 1;
    case 'A':
        /* Save Adventure in PAWS writes interpreter + database; the port's
         * runtime is a separate build, so this saves the database under the
         * adventure name (see docs/port.md). */
        if (*dbok) image_io(0, "PAWS ADV");
        return 1;
    case 'B':
        colours();
        return 1;
    case 'E':
        return 0;                       /* back to the main menu */
    case 'Q':
        oric_clrscr();
        print_str(" Characters\n\nSet 0: ROM set\nSets in image: ");
        print_num(bget(MAINS + 329));
        pause_key();
        return 1;
    case 'K':
        oric_clrscr();
        print_str(bget(pget(MAINS + OFF_ABBREV)) == 255 ?
                  "Text is not compressed.\n\nCompression needs the\nPAWS dictionary builder,\nnot carried here." :
                  "Text is compressed.\n\nKey?");
        out_flush();
        get_key();
        return 1;
    }
    return 1;
}

#endif /* !DISKTEST && !TAPELOAD */

void paw_setup(void)
{
    numobj = bget(MAINS + OFF_NUMOBJ);
    numloc = bget(MAINS + OFF_NUMLOC);
    nummsg = bget(MAINS + OFF_MENSAJES);
    numsys = bget(MAINS + OFF_SYSMENS);
    numpro = bget(MAINS + OFF_NUMPRO);
#if !defined(HOSTTEST) && !defined(DISKTEST) && !defined(HIRESTEST)
    /* The position buffer sits in the database's free gap: saving a game must
     * not take program RAM, which the editor needs. */
    if (pget(PTR_MAINTOP) == 0x9300)
        posbuf = db + (pget(PTR_FINDATOS) - MAINS);
#endif
}

unsigned char paw_ok(void)
{
    return (unsigned char)(pget(PTR_MAINTOP) == 0x9300);
}

void paw_play(void)
{
#ifdef EDITOR
    /* The interpreter is a separate build.  Boot it over the editor while
     * leaving the current image at $4700 alone; see tape_boot_game(). */
    oric_clrscr();
    print_str("Test Adventure\n\nInsert PAWS tape,\npress key.");
    out_flush();
    get_key();
    tape_boot_program("PAWS");
#else
    paw_setup();
    play();
#endif
}

#ifdef DISKTEST
/*
 * Disc round-trip self test: fill the database area with a known pattern,
 * save it, destroy it, load it back and compare.  The result is printed on
 * the screen so an emulator screen dump can be read.
 */
static void print_hex2(unsigned char v)
{
    static const char hx[] = "0123456789ABCDEF";
    char s[3];
    s[0] = hx[v >> 4];
    s[1] = hx[v & 15];
    s[2] = 0;
    print_str(s);
}

/* Read the controller registers, then do one write and read-back, so a
 * missing or unresponsive controller shows up on screen instead of hanging.
 * The transfers go through the driver rather than poking the registers
 * directly: the driver caches the head position, and a raw restore here would
 * leave that cache and the real head disagreeing. */
static void disk_probe(void)
{
    volatile unsigned char *cmd = (volatile unsigned char *)0x0310;
    volatile unsigned char *ctl = (volatile unsigned char *)0x0314;
    volatile unsigned char *drq = (volatile unsigned char *)0x0318;

    print_str("st="); print_hex2(*cmd);
    print_str(" ctl="); print_hex2(*ctl);
    print_str(" drq="); print_hex2(*drq);
    print_str("\n");

    {
        unsigned char buf[16];
        unsigned char st = 0;
        unsigned char ok;
        unsigned k;
        ok = disk_probe_read(1, 1, buf, &st);
        print_str("rd t1s1 ok="); print_hex2(ok);
        print_str(" st="); print_hex2(st);
        print_str(" data=");
        for (k = 0; k < 8; k++)
            print_hex2(buf[k]);
        print_str("\n");
    }

    {
        unsigned char st = 0;
        unsigned char ok;
        unsigned char buf[8];
        unsigned k;

        ok = disk_probe_write(1, 1, 0xA5, &st);
        print_str("wr t1s1 ok="); print_hex2(ok);
        print_str(" st="); print_hex2(st); print_str("\n");

        ok = disk_probe_read(1, 1, buf, &st);
        print_str("rb t1s1 ok="); print_hex2(ok);
        print_str(" st="); print_hex2(st);
        print_str(" data=");
        for (k = 0; k < 4; k++)
            print_hex2(buf[k]);
        print_str("\n");
    }
    out_flush();
}

extern unsigned char disk_fail_t, disk_fail_s, disk_fail_st;

static void disk_selftest(void)
{
    unsigned i, j;
    unsigned char ok;

    oric_clrscr();
    print_str("DISK TEST RUNNING\n");
    out_flush();

    /* Give the emulator / a human time to put a disk in the drive. */
    for (j = 0; j < 10; j++)
        for (i = 0; i < 60000u; i++)
            __asm__("nop");

    disk_probe();

    for (i = 0; i < DB_LEN; i++)
        db[i] = (unsigned char)(i * 7u + (i >> 8) + 0x5A);

    ok = disk_save_db();
    print_str("save="); print_hex2(ok);
    if (!ok) {
        print_str(" t="); print_hex2(disk_fail_t);
        print_str(" s="); print_hex2(disk_fail_s);
        print_str(" st="); print_hex2(disk_fail_st);
    }
    print_str("\n");
    out_flush();

    for (i = 0; i < DB_LEN; i++)
        db[i] = 0xAA;

    if (ok) {
        ok = disk_load_db();
        print_str("load="); print_hex2(ok); print_str("\n");
        out_flush();
    }

    if (ok) {
        for (i = 0; i < DB_LEN; i++) {
            if (db[i] != (unsigned char)(i * 7u + (i >> 8) + 0x5A)) {
                disk_fail_t = (unsigned char)(i >> 8);
                disk_fail_s = (unsigned char)i;
                disk_fail_st = db[i];
                ok = 0;
                break;
            }
        }
    }

    oric_clrscr();
    if (ok) {
        print_str("DISK TEST OK\n");
    } else {
        print_str("DISK TEST FAILED t="); print_hex2(disk_fail_t);
        print_str(" s="); print_hex2(disk_fail_s);
        print_str(" st="); print_hex2(disk_fail_st);
        print_str("\n");
    }
    out_flush();
}
#endif /* DISKTEST */

#ifndef HOSTTEST
int main(void)
{
    unsigned char dbok = 0, page;

#ifndef HOSTTEST
    /* The Oric keyboard is read by the ROM interrupt handler; cc65's startup
     * leaves interrupts off, so no key would ever arrive. */
    __asm__("cli");
#endif

#ifdef DISKTEST
    disk_selftest();
    for (;;)
        ;
#endif

    paw_setup();
    dbok = (pget(PTR_MAINTOP) == 0x9300);

#if defined(EDITOR) && !defined(NOAUTOLOAD)
    /* The editor tape is one block from $0501 to $B3FF: the program, the BSS
     * gap and the image, so CLOAD"" puts the database at $4700 and RUN starts
     * the menu with it already there.  This fetch only runs when the program
     * was loaded on its own (a machine-code loader, or a tape whose block ends
     * before the image).  NOAUTOLOAD is for the emulator harness, which puts
     * the image in RAM with PAWS_RAMLOAD instead. */
    if (!dbok) {
        tape_load_db("PAWS DB");
        paw_setup();
        dbok = (unsigned char)(pget(PTR_MAINTOP) == 0x9300);
    }
#endif

#ifdef HIRESBOOT
    /* Picture at boot with no keyboard needed, so an emulator run can
     * photograph it.  The renderer only draws below row 128, which is where the
     * free strip is in this layout. */
    draw_demo();
#endif

#ifdef AUTOPLAY
    /* Emulator smoke test: play whatever database is already in memory. */
    if (dbok)
        paw_play();
#endif
#ifdef TAPELOAD
    /* The shipped block runs to $B3FF, so CLOAD"" has already placed the
     * image at $4700 by the time RUN starts.  Only fetch it when it is missing
     * (the program was loaded on its own): after a CLOAD"" of the shipped tape
     * the cassette is at its end, and asking then would wait forever. */
    if (!paw_ok()) {
        tape_load_db("PAWS DB");
        paw_setup();
    }
    if (paw_ok())
        paw_play();
    for (;;)
        ;
#endif

#if !defined(DISKTEST) && !defined(TAPELOAD)
    /* Stale loader keys would select a page on their own now that one key is
     * enough; drain them once, before the first menu is shown. */
    drain_keys();
    page = 1;
    for (;;) {
        /* Re-read the signature instead of trusting the value from boot: a
         * database can arrive later (J, or a machine-code load), and with no
         * image the menu must not try to read tables that are not there.  The
         * counts are re-read with it, or the status line would keep whatever
         * the RAM held before the image arrived. */
        dbok = paw_ok();
        if (dbok)
            paw_setup();
        if (page == 2)
            page = extra_menu(&dbok) ? 2 : 1;
        else
            page = main_menu(dbok);
    }
#endif
    return 0;
}
#endif
