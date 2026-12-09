/*
 * Process Insert overlay.
 *
 * Loaded over the editor at $0501.  The database stays at $4700 and the
 * selected table number is passed in the byte at $BAB0, which is outside the
 * BSS the editor relocates to $B800.  On exit this program asks for the
 * program-only editor tape and reloads it; the database is not touched by
 * that load.
 */
#include "paw.h"

#define OFF_NUMPRO 328
#define PTR_PROCESOS 0xFFD9
#define PTR_FINDATOS 0xFFED
#define PTR_INICIOGRAFICOS 0xFFEF

#define HANDOFF ((volatile unsigned char *)0xBAB0)

unsigned char *db = (unsigned char *)DB_BASE;
unsigned char *posbuf;      /* oric-editor's tape helpers only reference it */

static unsigned pget(unsigned a);

unsigned char paw_ok(void)
{
    return (unsigned char)(pget(0xFFFD) == MAINS);
}

/* Condact opcode -> parameter count, packed two bits each. */
static const unsigned char pn[27] = {
    0x55, 0x55, 0x55, 0xA9, 0x05, 0x00, 0x00, 0x00, 0x40, 0x54, 0x55, 0x69,
    0xA9, 0x94, 0xAA, 0x44, 0x56, 0x95, 0x52, 0x96, 0x9A, 0x55, 0xAA, 0x58,
    0x81, 0x14, 0x15
};

static unsigned bget(unsigned a)
{
    return db[a - MAINS];
}

static void bput(unsigned a, unsigned char v)
{
    db[a - MAINS] = v;
}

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

static unsigned char read_num(void)
{
    unsigned char c, any = 0;
    unsigned v = 0;

    for (;;) {
        c = get_key();
        if (c == 13)
            break;
        if ((c == 8 || c == 127) && any) {
            v /= 10;
            any = (unsigned char)(v != 0);
            echo_backspace();
        } else if (c >= '0' && c <= '9') {
            v = v * 10u + (unsigned)(c - '0');
            if (v > 255u)
                v = 255u;
            out_char((char)c);
            out_flush();
            any = 1;
        }
    }
    out_char('\n');
    out_flush();
    return (unsigned char)v;
}

static unsigned char read_condact(unsigned char *rb)
{
    unsigned char c, n = 0, any = 0;
    unsigned v = 0;

    for (;;) {
        c = get_key();
        if (c == 13)
            break;
        if (c >= '0' && c <= '9') {
            v = v * 10u + (unsigned)(c - '0');
            if (v > 255u)
                v = 255u;
            out_char((char)c);
            out_flush();
            any = 1;
        } else if ((c == ' ' || c == ',') && any) {
            if (n < 6)
                rb[n++] = (unsigned char)v;
            v = 0;
            any = 0;
            out_char(' ');
            out_flush();
        } else if ((c == 8 || c == 127) && any) {
            /* Keep editing simple: the line is short and already echoed. */
            v /= 10;
            any = (unsigned char)(v != 0);
            echo_backspace();
        }
    }
    if (any && n < 6)
        rb[n++] = (unsigned char)v;
    out_char('\n');
    out_flush();
    return n;
}

int main(void)
{
    unsigned char sel, npro, entries, insert, i, n, need, code, np;
    unsigned char rb[6];
    unsigned table, q, p, f, nt, marker, out;
    unsigned limit;

    drain_keys();
    sel = *HANDOFF;
    npro = (unsigned char)bget(MAINS + OFF_NUMPRO);

    oric_clrscr();
    print_str("Insert Process Entry\n\n");
    if (sel >= npro) {
        print_str("No selected table");
        goto done;
    }

    print_str("Table "); print_num(sel);
    print_str("\nVerb? ");
    out_flush();
    code = read_num();
    print_str("Noun? ");
    out_flush();
    np = read_num();

    print_str("\nCode + params, one line,\nblank ends.\n");
    out_flush();
    f = pget(PTR_FINDATOS);
    p = f;
    for (;;) {
        n = read_condact(rb);
        if (!n)
            break;
        if (rb[0] > 107) {
            print_str("Bad condact\n");
            continue;
        }
        need = (unsigned char)((pn[rb[0] >> 2] >> ((rb[0] & 3) << 1)) & 3);
        if (n < (unsigned char)(1u + need)) {
            print_str("Needs more params\n");
            continue;
        }
        if (p + 1u + need > pget(PTR_INICIOGRAFICOS)) {
            print_str("No room\n");
            break;
        }
        bput(p++, rb[0]);
        for (i = 0; i < need; i++)
            bput(p++, rb[1 + i]);
    }
    bput(p++, 255);

    /* Locate the selected table and count its four-byte entries. */
    table = pget(pget(PTR_PROCESOS) + 2u * sel);
    entries = 0;
    q = table;
    while (bget(q) != 0) {
        entries++;
        q += 4;
    }

    /* Insert in (verb, noun) order, after entries with the same pair. */
    insert = 0;
    q = table;
    for (i = 0; i < entries; i++) {
        if (bget(q) > code || (bget(q) == code && bget(q + 1) > np))
            break;
        insert++;
        q += 4;
    }

    if (p + 4u * (entries + 1u) + 5u > pget(PTR_INICIOGRAFICOS)) {
        print_str("\nNo room in the gap");
        goto done;
    }
    nt = p;
    out = nt;
    q = table;
    for (i = 0; i < entries; i++) {
        if (i == insert) {
            bput(out++, code);
            bput(out++, np);
            pput(out, f);
            out += 2;
        }
        bput(out++, bget(q));
        bput(out++, bget(q + 1));
        pput(out, pget(q + 2));
        out += 2;
        q += 4;
    }
    if (insert == entries) {
        bput(out++, code);
        bput(out++, np);
        pput(out, f);
        out += 2;
    }
    marker = out;
    bput(out++, 255);
    bput(out++, 0);
    bput(out++, 0);
    pput(out, marker);
    out += 2;

    limit = pget(PTR_INICIOGRAFICOS);
    if (out > limit) {
        print_str("\nNo room in the gap");
        goto done;
    }
    pput(pget(PTR_PROCESOS) + 2u * sel, nt);
    pput(PTR_FINDATOS, out);

    print_str("\nInserted. Save the database\nbefore testing.");
done:
    print_str("\n\nInsert PAWS editor tape,\npress key.");
    out_flush();
    get_key();
    tape_boot_program("PAWS");
    return 0;
}
