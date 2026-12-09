/*
 * Microdisc sector storage for the PAWS port.
 *
 * The database image is 27904 bytes = exactly 109 sectors of 256 bytes.  It
 * is kept in a reserved area of the disk (track 1 onwards, track 0 left free)
 * with a small signature sector in front, so saving and loading never depends
 * on a DOS being resident.  Sectors are read and written through the WD1793
 * controller the way the Microdisc interface exposes it:
 *
 *   $0310  command (write) / status (read)
 *   $0311  track register
 *   $0312  sector register
 *   $0313  data register
 *   $0314  control (write) / INTRQ in bit 7 (read, 1 = command finished)
 *   $0318  DRQ in bit 7 (read, 1 = byte ready)
 *
 * Register map and command encoding verified against Oricutron's disk.c.
 * This stores raw sectors: it is not a Sedoric/Jasmin file, which is
 * documented as a limitation in docs/port.md.
 */
#include "paw.h"

#define FDC_CMD   (*(unsigned char *)0x0310)
#define FDC_TRK   (*(unsigned char *)0x0311)
#define FDC_SEC   (*(unsigned char *)0x0312)
#define FDC_DATA  (*(unsigned char *)0x0313)
#define FDC_CTRL  (*(unsigned char *)0x0314)
#define FDC_DRQ   (*(volatile unsigned char *)0x0318)

#define CMD_RESTORE 0x00
#define CMD_READ    0x80
#define CMD_WRITE   0xA0

#define STATUS_MASK 0x34        /* RNF (0x10) and write error (0x20) */

/* Control register value used before every command:
 *   bit 1 set  = internal ROM enabled (the Oric's own ROM stays mapped)
 *   bit 7 set  = no controller EPROM overlay
 *   bit 0 clear = controller interrupts off
 * Writing 0 here would map the controller ROM over $E000-$FFFF, which
 * replaces the Oric's interrupt vector - the driver does not need it. */
#define CTRL_ROM 0x82

/* Layout on a 42-track Microdisc disk (17 sectors of 256 bytes per track):
 *
 *   track 0            left free for a boot sector / DOS
 *   track 1, sector 1  signature sector ("PAWSDB", length)
 *   track 2 onwards    109 sectors of database image (tracks 2..8)
 */
#define SIG_TRACK   1
#define SIG_SECTOR  1
#define FIRST_TRACK 2
#define SPT         17
#define DB_SECTORS  (DB_LEN / 256)

#define SIG_NAME "PAWSDB"

static unsigned char secbuf[256];

#ifdef DISKTEST
/* Where the last failed transfer was, so the self test can print it. */
unsigned char disk_fail_t, disk_fail_s, disk_fail_st;
#endif

/* Reading the control register gives /INTRQ in bit 7: it goes low when a
 * data command has finished.  (The Type I commands do not raise it at all,
 * so they are followed by a short settle delay instead.) */
#define WAIT_SPINS 6000         /* bounded so a missing disk cannot hang */

static unsigned char wait_intrq(void)
{
    unsigned n;
    for (n = 0; n < WAIT_SPINS; n++) {
        if (!(FDC_CTRL & 0x80))
            return 1;
    }
    return 0;
}

static void settle(void)
{
    unsigned n;
    for (n = 0; n < 1500u; n++)
        ;
}

/* Wait for the next data byte.  The Microdisc exposes the controller's
 * active-low DRQ in bit 7, so a low bit means a byte is waiting. */
static unsigned char wait_drq(void)
{
    unsigned n;
    for (n = 0; n < WAIT_SPINS; n++) {
        if (!(FDC_DRQ & 0x80))
            return 1;
    }
    return 0;
}

/* Where the driver believes the head is; 0xFF means unknown.  Saving or
 * loading the whole database is 109 sequential sectors, so without this every
 * transfer would restore to track 0 and step all the way out again. */
static unsigned char head_track = 0xFF;

/* Position the head.  A restore is used to get back to track 0 (it depends
 * only on the track counter, not the data register or a seek-complete
 * signal), then step-ins reach the wanted track.  Steps are only issued when
 * the head actually has to move. */
static unsigned char seek(unsigned char track)
{
    FDC_CTRL = CTRL_ROM;        /* drive 0, side 0 */

    /* 0xFF is above every real track, so an unknown head position is handled
     * by the same comparison as moving backwards. */
    if (track < head_track) {
        FDC_CMD = CMD_RESTORE;
        settle();
        head_track = 0;
    }

    while (head_track < track) {
        FDC_CMD = 0x40;         /* step in */
        settle();
        head_track++;
    }
    return 1;
}

#ifndef TAPELOAD
/* Reading a database back is the editor's job (its `J` option).  The finished
 * adventure never loads one from disc - its saved position goes through the
 * tape routines - so the game build leaves the reader out: the picture code
 * needs the room. */
static unsigned char read_sector(unsigned char track, unsigned char sector)
{
    unsigned i;
    if (!seek(track))
        return 0;
    FDC_TRK = track;
    FDC_SEC = sector;
    FDC_CMD = CMD_READ;
    for (i = 0; i < 256; i++) {
        if (!wait_drq())
            return 0;
        secbuf[i] = FDC_DATA;
    }
    if (!wait_intrq())
        return 0;
    return (unsigned char)(!(FDC_CMD & STATUS_MASK));
}
#endif /* !TAPELOAD */

static unsigned char write_sector(unsigned char track, unsigned char sector)
{
    unsigned i;
    if (!seek(track))
        return 0;
    FDC_TRK = track;
    FDC_SEC = sector;
    FDC_CMD = CMD_WRITE;
    for (i = 0; i < 256; i++) {
        if (!wait_drq())
            return 0;
        FDC_DATA = secbuf[i];
    }
    if (!wait_intrq())
        return 0;
    return (unsigned char)(!(FDC_CMD & STATUS_MASK));
}

static void sector_address(unsigned s, unsigned char *tr, unsigned char *se)
{
    *tr = (unsigned char)(FIRST_TRACK + s / SPT);
    *se = (unsigned char)(1 + s % SPT);
}

#ifdef DISKTEST
/* Test hook: write one sector of a fixed byte, with the controller status. */
unsigned char disk_probe_write(unsigned char t, unsigned char s,
                               unsigned char v, unsigned char *status)
{
    unsigned i;
    unsigned char ok;
    for (i = 0; i < 256; i++)
        secbuf[i] = v;
    ok = write_sector(t, s);
    *status = FDC_CMD;
    return ok;
}

/* Test hook: read one sector and hand back the controller status, so a
 * failing transfer can be told apart from a mislaid sector on screen. */
unsigned char disk_probe_read(unsigned char t, unsigned char s,
                              unsigned char *dst, unsigned char *status)
{
    unsigned char ok = read_sector(t, s);
    unsigned i;
    for (i = 0; i < 16; i++)
        dst[i] = secbuf[i];
    *status = FDC_CMD;
    return ok;
}

#endif

unsigned char disk_save_db(void)
{
    unsigned i, s;
    unsigned char tr, se;

    for (i = 0; i < 256; i++)
        secbuf[i] = 0;
    for (i = 0; i < 6; i++)
        secbuf[i] = (unsigned char)SIG_NAME[i];
    secbuf[6] = (unsigned char)DB_SECTORS;
    secbuf[7] = DB_LEN & 0xFF;
    secbuf[8] = DB_LEN >> 8;
    if (!write_sector(SIG_TRACK, SIG_SECTOR)) {
#ifdef DISKTEST
        disk_fail_t = SIG_TRACK; disk_fail_s = SIG_SECTOR; disk_fail_st = FDC_CMD;
#endif
        return 0;
    }

    for (s = 0; s < DB_SECTORS; s++) {
        sector_address(s, &tr, &se);
        for (i = 0; i < 256; i++)
            secbuf[i] = db[s * 256u + i];
        if (!write_sector(tr, se)) {
#ifdef DISKTEST
            disk_fail_t = tr; disk_fail_s = se; disk_fail_st = FDC_CMD;
#endif
            return 0;
        }
    }
    return 1;
}

#ifndef TAPELOAD
unsigned char disk_load_db(void)
{
    unsigned i, s;
    unsigned char tr, se;

    if (!read_sector(SIG_TRACK, SIG_SECTOR))
        return 0;
    if (secbuf[0] != 'P' || secbuf[1] != 'A' ||
        secbuf[2] != 'W' || secbuf[3] != 'S' ||
        secbuf[4] != 'D' || secbuf[5] != 'B' ||
        secbuf[7] != (DB_LEN & 0xFF) || secbuf[8] != (DB_LEN >> 8))
        return 0;

    for (s = 0; s < DB_SECTORS; s++) {
        sector_address(s, &tr, &se);
        if (!read_sector(tr, se)) {
#ifdef DISKTEST
            disk_fail_t = tr; disk_fail_s = se; disk_fail_st = FDC_CMD;
#endif
            return 0;
        }
        for (i = 0; i < 256; i++)
            db[s * 256u + i] = secbuf[i];
    }
    return 1;
}
#endif /* !TAPELOAD */
