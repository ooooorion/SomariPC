/*
 * somari_host.c - the game's additions to the cycle host.
 *
 * Everything the port adds to the stock NESRecomp host lives here: the
 * widescreen picture modes, the persisted display choice and the game's own
 * command-line/debug options. The host keeps turbo, rewind, save states, the
 * debug console and the launcher; this file only supplies what is specific to
 * Somari.
 */
#include "cyc_host_extras.h"

#include <stdlib.h>

#include "hw_internal.h"

#include "cyc_render.h"
#include "cyc_video.h"
#include "somari_wide.h"

#include <stdio.h>
#include <string.h>

/* Same values as recomp_runtime_ui.h's RecompRuntimeUiViewMode bits; kept
 * local so a headless build without recomp-ui still links. */
#define SOMARI_VIEW_NATIVE 1u
#define SOMARI_VIEW_16_9 2u
#define SOMARI_VIEW_ADAPTIVE 4u

static int s_mode = NES_VIDEO_FIT;
static bool s_initialized;

static void apply_mode(int mode)
{
    s_mode = mode;
    somari_wide_set_enabled(mode != NES_VIDEO_STOCK);
    cyc_video_set_mode(mode);
}

static int view_mode_from_aspect(int mode)
{
    switch (mode) {
    case NES_VIDEO_STOCK: return SOMARI_VIEW_NATIVE;
    case NES_VIDEO_16_9: return SOMARI_VIEW_16_9;
    default: return SOMARI_VIEW_ADAPTIVE;
    }
}

static int aspect_from_view_mode(int mode)
{
    switch (mode) {
    case SOMARI_VIEW_NATIVE: return NES_VIDEO_STOCK;
    case SOMARI_VIEW_16_9: return NES_VIDEO_16_9;
    default: return NES_VIDEO_FIT;
    }
}

static int get_view_mode(void *ctx)
{
    (void)ctx;
    return view_mode_from_aspect(s_mode);
}

static bool set_view_mode(void *ctx, int mode)
{
    (void)ctx;
    apply_mode(aspect_from_view_mode(mode));
    return true;
}

/* config.ini [Game]: one row, the picture the player last chose. */
static void load_setting(void *ctx, const char *key, const char *value)
{
    (void)ctx;
    if (!key || strcmp(key, "Aspect") != 0) return;
    int mode;
    if (nes_video_geometry_parse(value, &mode)) apply_mode(mode);
}

static void save_settings(void *ctx, FILE *f)
{
    (void)ctx;
    if (!f) return;
    fprintf(f, "Aspect = %s\n", nes_video_geometry_name(s_mode));
}

/* Optional: print the PRG window and the CPU's last PC for debugging a
 * variant that hangs. Enabled with SOMARI_DEBUG_BANKS=1. */
static void frame_begin(void *ctx)
{
    (void)ctx;
    if (!getenv("SOMARI_DEBUG_BANKS")) return;
    fprintf(stderr, "[banks] %05X %05X %05X %05X %05X %05X %05X %05X\n", (unsigned)hw_cart.prg_off[0],
            (unsigned)hw_cart.prg_off[1], (unsigned)hw_cart.prg_off[2], (unsigned)hw_cart.prg_off[3],
            (unsigned)hw_cart.prg_off[4], (unsigned)hw_cart.prg_off[5], (unsigned)hw_cart.prg_off[6],
            (unsigned)hw_cart.prg_off[7]);
}

static void power_on(void *ctx)
{
    (void)ctx;
    if (!s_initialized) {
        somari_wide_init();
        s_initialized = true;
    }
    /* The window may already exist (launcher -> game); restate the mode so the
     * first presented frame uses it. */
    apply_mode(s_mode);
}

static bool option(void *ctx, const char *name, const char *value)
{
    (void)ctx;
    if (strcmp(name, "--widescreen") != 0) return false;
    int mode;
    if (!nes_video_geometry_parse(value, &mode)) return false;
    apply_mode(mode);
    return true;
}

static const CycHostOption options[] = {
    { "--widescreen", true, "stock|4:3|16:9|21:9|32:9|fit  presented picture width" },
};

const CycHostExtras *cyc_host_extras(void)
{
    static const CycHostExtras extras = {
        .view_modes = SOMARI_VIEW_NATIVE | SOMARI_VIEW_16_9 | SOMARI_VIEW_ADAPTIVE,
        .get_view_mode = get_view_mode,
        .set_view_mode = set_view_mode,
        .load_setting = load_setting,
        .save_settings = save_settings,
        .power_on = power_on,
        .frame_begin = frame_begin,
        .options = options,
        .option_count = sizeof(options) / sizeof(options[0]),
        .option = option,
        .initial_fit_width = 426,
    };
    return &extras;
}
