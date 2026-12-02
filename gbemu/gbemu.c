/* Game Boy emulator module for Magic Lantern (Canon EOS 60D 1.1.1)
 * Emulation core: Peanut-GB (MIT). Module glue: this file.
 *
 * ROM is NOT bundled. Put your own dump on the card as
 *     ML/DATA/POKERED.GB      (or ML/DATA/GAME.GB)
 * Battery save goes to  ML/DATA/<same name>.SAV
 */

#include <module.h>
#include <dryos.h>
#include <bmp.h>
#include <config.h>
#include <menu.h>
#include <font.h>
#include <fio-ml.h>
#include <mem.h>
#include <timer.h>
#include <string.h>

#include "gbcore.h"

#define ROM_PATH_1   "ML/DATA/POKERED.GB"
#define SAVE_PATH_1  "ML/DATA/POKERED.SAV"
#define ROM_PATH_2   "ML/DATA/GAME.GB"
#define SAVE_PATH_2  "ML/DATA/GAME.SAV"

#define MAX_ROM_SIZE   (2 * 1024 * 1024)
#define CART_RAM_CAP   (32 * 1024)

extern int menu_redraw_blocked;

static CONFIG_INT("gbemu.scale2x",   scale2x,   1);
static CONFIG_INT("gbemu.frameskip", frameskip, 1);

static volatile int gb_running = 0;

/* ---- input state (written by keypress CBR, read by emulation task) ---- */
static volatile uint8_t  dpad_bits = 0;
static volatile uint8_t  btn_a = 0, btn_b = 0;
static volatile int      start_until = 0, select_until = 0;  /* ms clock */
static volatile int      save_request = 0;
static volatile int      turbo = 0;
#define TAP_MS 120   /* these 60D buttons send no release event: emulate a tap */

/* ---- display ---- */
#define GB_W 160
#define GB_H 144
static uint8_t *bvram = 0;
static int org_x, org_y;
static uint8_t shade[4];

static void draw_line(const uint8_t *px, uint8_t line)
{
    if (!bvram || line >= GB_H) return;

    if (scale2x)
    {
        uint8_t *r0 = bvram + (org_y + line * 2) * BMPPITCH + org_x;
        uint8_t *r1 = r0 + BMPPITCH;
        for (int x = 0; x < GB_W; x++)
        {
            uint8_t c = shade[px[x] & 3];
            r0[2*x] = r0[2*x+1] = c;
            r1[2*x] = r1[2*x+1] = c;
        }
    }
    else
    {
        uint8_t *r0 = bvram + (org_y + line) * BMPPITCH + org_x;
        for (int x = 0; x < GB_W; x++)
            r0[x] = shade[px[x] & 3];
    }
}

/* ---- file helpers ---- */
static int file_exists(const char *path)
{
    uint32_t sz = 0;
    return FIO_GetFileSize(path, &sz) == 0 && sz > 0;
}

static uint8_t *read_whole_file(const char *path, uint32_t *size_out)
{
    uint32_t sz = 0;
    if (FIO_GetFileSize(path, &sz) != 0 || sz == 0 || sz > MAX_ROM_SIZE) return 0;

    uint8_t *buf = fio_malloc(sz);
    if (!buf) buf = malloc(sz);
    if (!buf) return 0;

    FILE *f = FIO_OpenFile(path, O_RDONLY | O_SYNC);
    if (!f) { free(buf); return 0; }

    uint32_t done = 0;
    while (done < sz)
    {
        uint32_t chunk = sz - done;
        if (chunk > 64 * 1024) chunk = 64 * 1024;
        int r = FIO_ReadFile(f, buf + done, chunk);
        if (r <= 0) break;
        done += r;
    }
    FIO_CloseFile(f);

    if (done != sz) { free(buf); return 0; }
    *size_out = sz;
    return buf;
}

static void write_save(const char *path, const uint8_t *ram, uint32_t size)
{
    if (!size) return;
    FILE *f = FIO_CreateFile(path);
    if (!f) return;
    FIO_WriteFile(f, ram, size);
    FIO_CloseFile(f);
}

/* ---- screen furniture ---- */
static void draw_help(void)
{
    int y = org_y + (scale2x ? GB_H * 2 : GB_H) + 10;
    bmp_printf(FONT(FONT_SMALL, COLOR_WHITE, COLOR_BLACK), 20, y,      "D-pad: cross keys     A: SET     B: half-press shutter");
    bmp_printf(FONT(FONT_SMALL, COLOR_WHITE, COLOR_BLACK), 20, y + 16, "Start: Q     Select: INFO     Turbo (toggle): zoom-in (+)");
    bmp_printf(FONT(FONT_SMALL, COLOR_WHITE, COLOR_BLACK), 20, y + 32, "Save now: PLAY     Save + quit: MENU");
}

static void show_msg(const char *m)
{
    bmp_fill(COLOR_BLACK, 0, 0, 720, 480);
    bmp_printf(FONT_LARGE, 40, 200, "%s", m);
}

/* ---- main task ---- */
static void gb_task(void *unused)
{
    const char *rom_path  = ROM_PATH_1;
    const char *save_path = SAVE_PATH_1;
    uint8_t *rom = 0, *cram = 0;
    uint32_t rom_size = 0, save_size = 0;

    gb_running = 1;
    menu_redraw_blocked = 1;
    dpad_bits = btn_a = btn_b = 0;
    start_until = select_until = 0;
    save_request = 0; turbo = 0;

    if (!file_exists(rom_path))
    {
        rom_path = ROM_PATH_2; save_path = SAVE_PATH_2;
    }

    rom = read_whole_file(rom_path, &rom_size);
    if (!rom)
    {
        show_msg("ROM not found: ML/DATA/POKERED.GB");
        msleep(3000);
        goto cleanup;
    }

    cram = malloc(CART_RAM_CAP);
    if (!cram) { show_msg("Out of memory"); msleep(3000); goto cleanup; }
    memset(cram, 0xFF, CART_RAM_CAP);

    if (gbc_load(rom, rom_size, cram, CART_RAM_CAP) != 0)
    {
        show_msg("Unsupported ROM");
        msleep(3000);
        goto cleanup;
    }

    save_size = gbc_save_size();
    if (save_size > CART_RAM_CAP) save_size = CART_RAM_CAP;

    /* load battery save if present */
    if (save_size && file_exists(save_path))
    {
        uint32_t sz = 0;
        uint8_t *s = read_whole_file(save_path, &sz);
        if (s)
        {
            memcpy(cram, s, sz < save_size ? sz : save_size);
            free(s);
        }
    }

    /* 4 shades: lightest to darkest */
    shade[0] = COLOR_WHITE;
    shade[1] = COLOR_GRAY(70);
    shade[2] = COLOR_GRAY(25);
    shade[3] = COLOR_BLACK;

    org_x = scale2x ? (720 - GB_W * 2) / 2 : (720 - GB_W) / 2;
    org_y = scale2x ? 60 : 120;

    bmp_fill(COLOR_BLACK, 0, 0, 720, 480);
    draw_help();

    gbc_set_line_callback(draw_line);
    gbc_set_frameskip(frameskip);

    int next_100us = get_ms_clock() * 100;  /* pacing in 1/100 ms */
    int last_rtc = get_ms_clock();
    int tick = 0;

    TASK_LOOP
    {
        if (!gui_menu_shown()) break;      /* MENU key closes the menu => quit */
        if (gbc_last_error()) {
            bmp_printf(FONT_LARGE, 40, 20, "Emulation error %d", gbc_last_error());
            break;
        }

        int now = get_ms_clock();
        uint8_t m = dpad_bits;
        if (btn_a) m |= GBB_A;
        if (btn_b) m |= GBB_B;
        if ((int)(start_until  - now) > 0) m |= GBB_START;
        if ((int)(select_until - now) > 0) m |= GBB_SELECT;
        gbc_set_buttons(m);

        bvram = bmp_vram();
        if (!bvram) { msleep(20); continue; }
        gbc_run_frame();

        if (save_request)
        {
            save_request = 0;
            write_save(save_path, cram, save_size);
            bmp_printf(FONT(FONT_SMALL, COLOR_WHITE, COLOR_BLACK), 20, 460, "Saved.   ");
        }

        if (now - last_rtc >= 1000) { gbc_tick_rtc(); last_rtc += 1000; }

        /* pace to 59.73 Hz unless turbo */
        next_100us += 1674;
        if (turbo)
        {
            next_100us = get_ms_clock() * 100;
            if ((++tick & 3) == 0) msleep(1);
        }
        else
        {
            int ahead_ms = (next_100us - get_ms_clock() * 100) / 100;
            if (ahead_ms >= 8) msleep(ahead_ms - 4);
            else if ((++tick & 3) == 0) msleep(1);          /* always let other tasks run */
            if (ahead_ms < -200) next_100us = get_ms_clock() * 100;  /* too slow: don't try to catch up */
        }
    }

    write_save(save_path, cram, save_size);

cleanup:
    if (cram) free(cram);
    if (rom) free(rom);
    bvram = 0;
    clrscr();
    menu_redraw_blocked = 0;
    gb_running = 0;
}

static MENU_SELECT_FUNC(gb_start)
{
    if (gb_running) return;
    task_create("gbemu_task", 0x1c, 0x4000, gb_task, (void*)0);
}

static struct menu_entry gb_menu[] =
{
    {
        .name = "Game Boy",
        .select = gb_start,
        .help = "Runs ML/DATA/POKERED.GB. Controls are shown on screen.",
        .children = (struct menu_entry[])
        {
            {
                .name = "2x scale",
                .priv = &scale2x,
                .max = 1,
                .help = "Draw the 160x144 screen at double size.",
            },
            {
                .name = "Frameskip",
                .priv = &frameskip,
                .max = 1,
                .help = "Draw every 2nd frame (faster on a slow CPU).",
            },
            MENU_EOL,
        }
    }
};

static unsigned int gb_init()
{
    menu_add("Games", gb_menu, COUNT(gb_menu));
    return 0;
}

static unsigned int gb_deinit()
{
    return 0;
}

/* Key mapping. Return 0 = key consumed, 1 = let ML/Canon handle it. */
static unsigned int gb_keypress(unsigned int key)
{
    if (!gb_running) return 1;

    int now = get_ms_clock();

    switch (key)
    {
        /* D-pad: cross keys (press + a common UNPRESS_UDLR release) */
        case MODULE_KEY_PRESS_UP:         dpad_bits = GBB_UP;               break;
        case MODULE_KEY_PRESS_DOWN:       dpad_bits = GBB_DOWN;             break;
        case MODULE_KEY_PRESS_LEFT:       dpad_bits = GBB_LEFT;             break;
        case MODULE_KEY_PRESS_RIGHT:      dpad_bits = GBB_RIGHT;            break;
        case MODULE_KEY_PRESS_UP_LEFT:    dpad_bits = GBB_UP | GBB_LEFT;    break;
        case MODULE_KEY_PRESS_UP_RIGHT:   dpad_bits = GBB_UP | GBB_RIGHT;   break;
        case MODULE_KEY_PRESS_DOWN_LEFT:  dpad_bits = GBB_DOWN | GBB_LEFT;  break;
        case MODULE_KEY_PRESS_DOWN_RIGHT: dpad_bits = GBB_DOWN | GBB_RIGHT; break;
        case MODULE_KEY_UNPRESS_UDLR:     dpad_bits = 0;                    break;
        case MODULE_KEY_JOY_CENTER:                                         break;

        /* A = SET, B = half-press shutter (both have real press/release) */
        case MODULE_KEY_PRESS_SET:          btn_a = 1; break;
        case MODULE_KEY_UNPRESS_SET:        btn_a = 0; break;
        case MODULE_KEY_PRESS_HALFSHUTTER:  btn_b = 1; break;
        case MODULE_KEY_UNPRESS_HALFSHUTTER:btn_b = 0; break;

        /* Start = Q, Select = INFO (no release event => timed tap) */
        case MODULE_KEY_Q:     start_until  = now + TAP_MS; break;
        case MODULE_KEY_INFO:  select_until = now + TAP_MS; break;

        /* extras */
        case MODULE_KEY_PLAY:         save_request = 1; break;
        case MODULE_KEY_PRESS_ZOOMIN: turbo = !turbo;   break;

        /* MENU is passed through: ML closes its menu, the task sees that,
         * writes the save file and exits. */
        case MODULE_KEY_MENU: return 1;

        /* swallow everything else that could disturb the menu/camera */
        case MODULE_KEY_PRESS_FULLSHUTTER:
        case MODULE_KEY_UNPRESS_FULLSHUTTER:
        case MODULE_KEY_WHEEL_UP:
        case MODULE_KEY_WHEEL_DOWN:
        case MODULE_KEY_WHEEL_LEFT:
        case MODULE_KEY_WHEEL_RIGHT:
        case MODULE_KEY_TRASH:
        case MODULE_KEY_RATE:
        case MODULE_KEY_LV:
        case MODULE_KEY_PICSTYLE:
            break;

        default:
            return 1;
    }
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(gb_init)
    MODULE_DEINIT(gb_deinit)
MODULE_INFO_END()

MODULE_CBRS_START()
    MODULE_CBR(CBR_KEYPRESS, gb_keypress, 0)
MODULE_CBRS_END()

MODULE_CONFIGS_START()
    MODULE_CONFIG(scale2x)
    MODULE_CONFIG(frameskip)
MODULE_CONFIGS_END()
