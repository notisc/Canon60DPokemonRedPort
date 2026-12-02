/* Game Boy core glue (Peanut-GB, MIT licence, (c) Mahyar Koshkouei) */

#define ENABLE_SOUND 0
#define ENABLE_LCD 1
#define PEANUT_GB_12_COLOUR 0          /* only 4 shades needed */
#define PEANUT_GB_HIGH_LCD_ACCURACY 0  /* faster; fine for Pokemon */
#define PEANUT_GB_USE_INTRINSICS 1

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "peanut_gb.h"
#include "gbcore.h"

static struct gb_s gb;
static const uint8_t *g_rom;
static uint32_t g_rom_size;
static uint8_t *g_cram;
static uint32_t g_cram_cap;
static int g_error;

static uint8_t rom_read(struct gb_s *g, const uint_fast32_t addr)
{
    (void)g;
    return (addr < g_rom_size) ? g_rom[addr] : 0xFF;
}

static uint8_t cram_read(struct gb_s *g, const uint_fast32_t addr)
{
    (void)g;
    return (addr < g_cram_cap) ? g_cram[addr] : 0xFF;
}

static void cram_write(struct gb_s *g, const uint_fast32_t addr, const uint8_t val)
{
    (void)g;
    if (addr < g_cram_cap) g_cram[addr] = val;
}

static void on_error(struct gb_s *g, const enum gb_error_e e, const uint16_t addr)
{
    (void)g; (void)addr;
    g_error = (int)e + 1;   /* emulation stops; caller shows the code */
}

static void (*g_line_cb)(const uint8_t *, uint8_t);

static void lcd_line(struct gb_s *g, const uint8_t *pixels, const uint_fast8_t line)
{
    (void)g;
    if (g_line_cb) g_line_cb(pixels, (uint8_t)line);
}

int gbc_load(const uint8_t *rom, uint32_t rom_size, uint8_t *cart_ram, uint32_t cart_ram_cap)
{
    g_rom = rom; g_rom_size = rom_size;
    g_cram = cart_ram; g_cram_cap = cart_ram_cap;
    g_error = 0;
    if (rom_size < 0x8000) return -1;

    enum gb_init_error_e r = gb_init(&gb, rom_read, cram_read, cram_write, on_error, NULL);
    if (r != GB_INIT_NO_ERROR) return -2;

    gb_init_lcd(&gb, lcd_line);
    gb.direct.interlace = 0;
    gb.direct.frame_skip = 0;
    return 0;
}

uint32_t gbc_save_size(void)
{
    size_t sz = 0;
    if (gb_get_save_size_s(&gb, &sz) != 0) return 0;
    return (uint32_t)sz;
}

void gbc_set_line_callback(void (*cb)(const uint8_t *, uint8_t)) { g_line_cb = cb; }
void gbc_set_frameskip(int enable) { gb.direct.frame_skip = enable ? 1 : 0; }
void gbc_set_buttons(uint8_t pressed) { gb.direct.joypad = (uint8_t)~pressed; }
void gbc_run_frame(void) { gb_run_frame(&gb); }
void gbc_tick_rtc(void) { /* Peanut-GB ticks its RTC internally now */ }
int  gbc_last_error(void) { return g_error; }
