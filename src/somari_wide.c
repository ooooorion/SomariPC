/*
 * somari_wide.c - extend the picture beyond the NES's 256-pixel viewport.
 *
 * Somari scrolls across the cartridge's two nametables, so the columns just
 * outside the hardware viewport are usually resident in CIRAM. The compositor
 * reads what the PPU actually rendered for a line (cyc_render_line_*,
 * cyc_core.h) rather than the game's camera variables, and paints the margin
 * tiles from the same nametable, attribute and pattern bytes the PPU would
 * have fetched a few pixels further along.
 *
 * Which of the two 1 KiB CIRAM tables is the horizontal neighbour depends on
 * how the cartridge drives CIRAM A10 at the time, and Somari changes that
 * between its status-bar split and the playfield. Instead of trusting the
 * mirroring register after the frame has ended, the compositor scores both
 * arrangements against the picture the PPU really drew and uses the one that
 * reproduces it; an arrangement that reproduces nothing (a title screen, a
 * fixed cutscene) leaves the frame to the native picture.
 *
 * Nothing here feeds back into the machine: collisions, enemy activation and
 * save data stay exactly as the original game left them.
 */
#include "somari_wide.h"

#include "cyc_core.h"
#include "cyc_render.h"
#include "cyc_video.h"
#include "hw_internal.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NATIVE_WIDTH 256
#define NATIVE_HEIGHT 240
#define CIRAM_TABLE 0x400

static bool s_enabled = true;
static unsigned s_composed;
static unsigned s_declined;

/* The two nametable arrangements a two-table cartridge can drive. */
typedef enum {
    ARRANGE_STACKED = 0,    /* table A = upper half, table B = lower half */
    ARRANGE_SIDE_BY_SIDE,   /* table A = left screen, table B = right screen */
    ARRANGE_COUNT
} WideArrangement;

/* CIRAM offset of the 1 KiB table holding (h, v) in one arrangement. */
static int table_offset(WideArrangement arrangement, int h, int v)
{
    if (arrangement == ARRANGE_SIDE_BY_SIDE) return h * CIRAM_TABLE;
    return v * CIRAM_TABLE;
}

/* One background pixel from CIRAM and the pattern tables. */
static uint32_t background_pixel(const uint8_t *ciram, size_t ciram_len, WideArrangement arrangement,
                                 int h, int v, int row, int col, int fine_x, int fine_y,
                                 uint16_t pattern, const uint32_t *palette)
{
    int base = table_offset(arrangement, h, v);
    if (base < 0 || (size_t)(base + 0x400) > ciram_len) return palette[0];
    uint8_t tile = ciram[base + row * 32 + col];
    uint8_t attr = ciram[base + 0x3C0 + (row >> 2) * 8 + (col >> 2)];
    int shift = ((row & 2) << 1) | (col & 2);
    int pal = (attr >> shift) & 3;
    uint16_t tile_base = (uint16_t)(pattern + tile * 16 + fine_y);
    uint8_t lo = cyc_render_chr(tile_base);
    uint8_t hi = cyc_render_chr((uint16_t)(tile_base + 8));
    int bit = 7 - fine_x;
    int pixel = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
    return pixel ? palette[pal * 4 + pixel] : palette[0];
}

/* How well an arrangement reproduces the native picture's background. Sprites
 * sit on top of a few pixels, so a good arrangement still scores well below
 * 100% on those rows; a wrong one scores near the backdrop-only floor. */
static unsigned arrangement_score(const uint8_t *ciram, size_t ciram_len, WideArrangement arrangement,
                                  const uint32_t *native, const uint32_t *palette, int y_includes_line)
{
    unsigned matches = 0, total = 0;
    for (int y = 0; y < NATIVE_HEIGHT; y += 6) {
        uint8_t mask = cyc_render_line_mask(y);
        if (!(mask & 0x08)) continue;
        int sx = cyc_render_line_scroll_x(y);
        int sy = cyc_render_line_scroll_y(y);
        if (y_includes_line) sy = (sy + y) & 0x1FF;
        uint16_t pattern = cyc_render_line_bg_table(y);
        int row = (sy & 0xFF) >> 3;
        int fine_y = sy & 7;
        int v = (sy >> 8) & 1;
        for (int x = 0; x < NATIVE_WIDTH; x += 4) {
            int wx = (sx + x) & 0x1FF;
            uint32_t expected = background_pixel(ciram, ciram_len, arrangement, (wx >> 8) & 1, v, row,
                                                 (wx & 0xFF) >> 3, wx & 7, fine_y, pattern, palette);
            total++;
            if (expected == native[(size_t)y * NATIVE_WIDTH + x]) matches++;
            if (getenv("SOMARI_WIDE_DEBUG") && total <= 4)
                fprintf(stderr, "[somari_wide]   s y=%d x=%d sx=%d sy=%d v=%d row=%d col=%d tile=%02X exp=%08X nat=%08X\n",
                        y, x, sx, sy, v, row, (wx & 0xFF) >> 3,
                        ciram[table_offset(arrangement, (wx >> 8) & 1, v) + row * 32 + ((wx & 0xFF) >> 3)],
                        expected, native[(size_t)y * NATIVE_WIDTH + x]);
        }
    }
    if (getenv("SOMARI_WIDE_DEBUG") && y_includes_line == 0 && arrangement == ARRANGE_STACKED)
        fprintf(stderr, "[somari_wide] score %u/%u\n", matches, total);
    return total ? matches * 100u / total : 0;
}

/* The colour the game uses for open sky: the most common colour of the native
 * picture's top band. Somari paints its sky with tiles, so the backdrop entry
 * alone would leave the widened margins black. */
static uint32_t sky_color(const uint32_t *native, int height, const uint32_t *palette)
{
    enum { SLOTS = 24 };
    uint32_t colors[SLOTS];
    unsigned counts[SLOTS];
    int used = 0;
    int band = height < 32 ? height : 32;
    for (int y = 0; y < band; y++) {
        for (int x = 0; x < NATIVE_WIDTH; x++) {
            uint32_t c = native[(size_t)y * NATIVE_WIDTH + x];
            int slot = -1;
            for (int i = 0; i < used; i++)
                if (colors[i] == c) { slot = i; break; }
            if (slot < 0) {
                if (used == SLOTS) continue;
                slot = used++;
                colors[slot] = c;
                counts[slot] = 0;
            }
            counts[slot]++;
        }
    }
    int best = -1;
    for (int i = 0; i < used; i++)
        if (best < 0 || counts[i] > counts[best]) best = i;
    return best < 0 ? palette[0] : colors[best];
}

static int wide_render(uint32_t *out, int width, int height, int native_x0, const uint32_t *native,
                       void *user)
{
    (void)user;
    if (!s_enabled || width <= NATIVE_WIDTH || height <= 0) return 0;
    if (native_x0 < 0 || native_x0 + NATIVE_WIDTH > width) { s_declined++; return 0; }

    size_t ciram_len = 0;
    const uint8_t *ciram = cyc_ppu_ciram(&ciram_len);
    if (!ciram || ciram_len < 2 * CIRAM_TABLE) { s_declined++; return 0; }

    uint32_t palette[32];
    for (int i = 0; i < 32; i++) palette[i] = cyc_render_color(i);

    unsigned score[ARRANGE_COUNT][2];
    for (int a = 0; a < ARRANGE_COUNT; a++)
        for (int mode = 0; mode < 2; mode++)
            score[a][mode] = arrangement_score(ciram, ciram_len, (WideArrangement)a, native, palette, mode);

    int best_a = 0, best_mode = 0;
    for (int a = 0; a < ARRANGE_COUNT; a++)
        for (int mode = 0; mode < 2; mode++)
            if (score[a][mode] > score[best_a][best_mode]) { best_a = a; best_mode = mode; }
    WideArrangement arrangement = (WideArrangement)best_a;
    const int y_includes_line = best_mode;
    if (getenv("SOMARI_WIDE_DEBUG")) {
        fprintf(stderr, "[somari_wide] pal0..3=%08X %08X %08X %08X chr0..3=%02X %02X %02X %02X\n",
                palette[0], palette[1], palette[2], palette[3], cyc_render_chr(0), cyc_render_chr(1),
                cyc_render_chr(2), cyc_render_chr(3));
        int y = 100;
        fprintf(stderr, "[somari_wide] y100 sx=%d sy=%d pat=%04X mask=%02X native0=%08X\n",
                cyc_render_line_scroll_x(y), cyc_render_line_scroll_y(y), cyc_render_line_bg_table(y),
                (unsigned)cyc_render_line_mask(y), native[(size_t)y * NATIVE_WIDTH]);
    }
    if (getenv("SOMARI_WIDE_DEBUG"))
        fprintf(stderr, "[somari_wide] stacked=%u/%u side=%u/%u chosen=%d mode=%d mirror=%u\n",
                score[ARRANGE_STACKED][0], score[ARRANGE_STACKED][1], score[ARRANGE_SIDE_BY_SIDE][0],
                score[ARRANGE_SIDE_BY_SIDE][1], best_a, best_mode, (unsigned)hw_cart.mirroring);
    /* A picture these arrangements cannot reproduce is not a scrolled playfield. */
    if (score[best_a][best_mode] < 55) {
        s_declined++;
        return 0;
    }

    const uint32_t sky = sky_color(native, height, palette);

    for (int y = 0; y < height; y++) {
        uint32_t *row = out + (size_t)y * (size_t)width;
        uint8_t mask = cyc_render_line_mask(y);
        if (!(mask & 0x08) || y >= NATIVE_HEIGHT) {
            for (int x = 0; x < width; x++) row[x] = sky;
            continue;
        }
        int sx = cyc_render_line_scroll_x(y);
        int sy = cyc_render_line_scroll_y(y);
        uint16_t pattern = cyc_render_line_bg_table(y);
        if (y_includes_line) sy = (sy + y) & 0x1FF;
        int row_in_table = (sy & 0xFF) >> 3;
        int fine_y = sy & 7;
        int v = (sy >> 8) & 1;

        for (int x = 0; x < width; x++) {
            /* A stacked cartridge (Somari) scrolls its window inside one 1 KiB
             * table, so the columns beside the viewport are the same table's
             * wrap-around, not a second screen. A side-by-side cartridge does
             * have a real neighbour in the other table. */
            int wx = (sx + (x - native_x0)) & (arrangement == ARRANGE_STACKED ? 0xFF : 0x1FF);
            int h = (wx >> 8) & 1;
            int col = (wx & 0xFF) >> 3;
            int base = table_offset(arrangement, h, v);
            uint8_t tile = ciram[base + row_in_table * 32 + col];
            uint32_t color;
            if (tile == 0xFF || tile == 0x00) {
                /* Not streamed yet (the cartridge keeps a little scenery
                 * ahead of and behind the viewport): show open sky. */
                color = sky;
            } else {
                color = background_pixel(ciram, ciram_len, arrangement, h, v, row_in_table, col, wx & 7,
                                         fine_y, pattern, palette);
                if (color == palette[0]) color = sky;
            }
            row[x] = color;
        }
    }

    /* The native pass stays authoritative for everything the hardware drew:
     * sprites, sprite-zero timing, HUD updates and the original play area. */
    for (int y = 0; y < NATIVE_HEIGHT && y < height; y++)
        memcpy(out + (size_t)y * (size_t)width + native_x0, native + (size_t)y * NATIVE_WIDTH,
               NATIVE_WIDTH * sizeof(*out));

    s_composed++;
    return 1;
}

void somari_wide_init(void)
{
    cyc_render_set_compositor(wide_render, NULL);
}

void somari_wide_set_enabled(bool enabled)
{
    s_enabled = enabled;
}

bool somari_wide_enabled(void)
{
    return s_enabled;
}

void somari_wide_stats(unsigned *composed, unsigned *declined)
{
    if (composed) *composed = s_composed;
    if (declined) *declined = s_declined;
}
