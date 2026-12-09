#ifndef PAWS_H
#define PAWS_H

/* Where the PAWS database image lives on the Oric.
 *
 * The image is the complete Spectrum layout $9300..$FFFF (27904 bytes): the
 * tables grow up from $9300, the graphics area ends at $FFD3 and PAWS keeps
 * its table pointers in $FFD9..$FFFD.
 *
 * The image has to sit below $B400: in TEXT mode the Oric ULA fetches the
 * character shapes from $B400-$B7FF, so anything placed there is treated as
 * glyph data and nothing can be read on screen.  $4700 + 27904 = $B400, so the
 * image ends exactly where the character set begins:
 *
 *   $0501-$46FF  program, data, bss
 *   $4700-$B3FF  PAWS database image
 *   $B400-$B7FF  character set (ROM, must not be touched)
 *   $B800-$BB7F  stack
 *   $BB80-$BFDF  TEXT screen
 */
#define MAINS   0x9300u

#if defined(DISKTEST)
/* The disc self test writes a pattern over the whole database area and saves
 * and loads it, so it uses the real window ($4700-$B3FF, 109 sectors) - the
 * same one the editor and the game use.  Its code and BSS must therefore stay
 * below $4700, which is why the build links with the same config as they do. */
#define DB_BASE 0x4700u
#define DB_LEN  27904u
#elif defined(HIRESTEST)
/* The picture build keeps no database at all: its window sits above the code
 * and below the character set so the renderer can use the space the image
 * would occupy in the game build. */
#define DB_BASE 0xB000u
#define DB_LEN  0x400u
#else
#define DB_BASE 0x4700u
#define DB_LEN  27904u
#endif

extern unsigned char *db;
extern unsigned char flags[256];
/* The RAM-save / position buffer lives in the free gap of the database image
 * (see paw.c), so it costs no program RAM.  In the test builds, where there is
 * no real image, posbuf points at a static array instead. */
extern unsigned char *posbuf;

/* text engine (text.c) */
extern unsigned char cx, cy;
void text_reset(void);
void out_char(char c);
void out_flush(void);
void echo_backspace(void);
void print_str(const char *s);
void print_num(unsigned char v);
void sysmess(unsigned char n);
void text_setink(unsigned char n);
void text_setpaper(unsigned char n);

/* hardware (oric.c or the host harness) */
void hw_clear(void);
void hw_gotoxy(unsigned char x, unsigned char y);
void hw_put(char c, unsigned char x, unsigned char y);
void hw_attr(unsigned char a, unsigned char x, unsigned char y);
void hw_scroll(void);
unsigned char get_key(void);
void skip_next_enter(void);
void drain_keys(void);
void oric_clrscr(void);

#ifdef EDITOR
/* printer (oric.c): data on VIA port A, strobe on port B bit 4 */
void printer_init(void);
void printer_put(char c);
unsigned char tape_save_screen(const char *name);
#endif

/* printer sink (text.c): print_str/out_char go to the printer, not the screen.
 * The editor menus are also built into the host test, which has no printer. */
void out_printer(unsigned char on);
unsigned char out_printing(void);

/* persistence */
unsigned char paw_ok(void);
unsigned char tape_save_db(const char *name);
unsigned char tape_load_db(const char *name);
unsigned char tape_save_pos(const char *name);
unsigned char tape_load_pos(const char *name);
void tape_boot_program(const char *name);
unsigned char disk_save_db(void);
unsigned char disk_load_db(void);
unsigned char disk_probe_write(unsigned char t, unsigned char s,
                               unsigned char v, unsigned char *status);
unsigned char disk_probe_read(unsigned char t, unsigned char s,
                              unsigned char *dst, unsigned char *status);

/* HIRES display (hires.c) - only the strip below the database is drawn */
void hires_enter(void);
void hires_leave(void);
void hires_clear(void);
void hires_plot(unsigned int x, unsigned int y);
void hires_pnt(unsigned int x, unsigned int y, unsigned char mode);
unsigned char *hires_byte(unsigned int x, unsigned int y);
unsigned char hires_mask(unsigned int x);
void hires_test(void);

/* drawstring decoder and renderer (draw.c) */
void draw_reset(void);
unsigned int draw_string(const unsigned char *s, unsigned int room);
void draw_demo(void);
const unsigned char *draw_demo_data(unsigned int *len);

void save_game(unsigned char disk);
void load_game(unsigned char disk);
void ramsave(void);
void ramload(unsigned char flg);

/* engine entry points */
void paw_setup(void);
void paw_play(void);

/* editor menu (only built when the menu is, i.e. not in the game tape) */
unsigned char main_menu(unsigned char dbok);
unsigned char extra_menu(unsigned char *dbok);

#endif
