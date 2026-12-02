/* Thin wrapper around Peanut-GB, kept in its own translation unit so that
 * newlib's <time.h> (needed by Peanut-GB) never meets Magic Lantern's own
 * "struct tm" from dryos.h. */
#ifndef GBCORE_H
#define GBCORE_H

#include <stdint.h>

/* button bits, 1 = pressed (same layout as Peanut-GB's JOYPAD_* values) */
#define GBB_A       0x01
#define GBB_B       0x02
#define GBB_SELECT  0x04
#define GBB_START   0x08
#define GBB_RIGHT   0x10
#define GBB_LEFT    0x20
#define GBB_UP      0x40
#define GBB_DOWN    0x80

/* returns 0 on success; negative = bad ROM / unsupported cartridge */
int  gbc_load(const uint8_t *rom, uint32_t rom_size, uint8_t *cart_ram, uint32_t cart_ram_cap);

/* bytes of battery RAM the cartridge uses (0 if none). Valid after gbc_load(). */
uint32_t gbc_save_size(void);

void gbc_set_line_callback(void (*cb)(const uint8_t *pixels, uint8_t line));
void gbc_set_frameskip(int enable);   /* draw only every 2nd frame */
void gbc_set_buttons(uint8_t pressed);
void gbc_run_frame(void);
void gbc_tick_rtc(void);              /* call once per second */
int  gbc_last_error(void);            /* 0 = fine */

#endif
