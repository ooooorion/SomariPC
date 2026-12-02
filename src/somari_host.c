/*
 * somari_host.c - the game's additions to the cycle host.
 *
 * Everything the port adds to the stock NESRecomp host lives here: the
 * widescreen picture modes, the persisted display choice, the level
 * select/sound test and cartridge swap (somari_play.c) and the game's own
 * command-line/debug options. The host keeps turbo, rewind, save states, the
 * debug console and the launcher; this file only supplies what is specific to
 * Somari.
 */
#include "cyc_host_extras.h"

#include <stdlib.h>

#include "hw_internal.h"

#include "cyc_render.h"
#include "cyc_video.h"

#ifdef CYC_WITH_RECOMP_UI
#include <SDL.h>
#endif
#include "somari_pause.h"
#include "somari_play.h"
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

/* config.ini [Game]: the picture and the level-select/sound-test choices the
 * player last made. */
static void load_setting(void *ctx, const char *key, const char *value)
{
    (void)ctx;
    if (!key || !value) return;
    if (strcmp(key, "Aspect") == 0) {
        int mode;
        if (nes_video_geometry_parse(value, &mode)) apply_mode(mode);
        return;
    }
    somari_play_set_choice(key, atoi(value));
}

static void save_settings(void *ctx, FILE *f)
{
    (void)ctx;
    if (!f) return;
    fprintf(f, "Aspect = %s\n", nes_video_geometry_name(s_mode));
    fprintf(f, "WarpZone = %d\n", somari_play_get_choice("WarpZone"));
    fprintf(f, "WarpStage = %d\n", somari_play_get_choice("WarpStage"));
    fprintf(f, "SoundTrack = %d\n", somari_play_get_choice("SoundTrack"));
}

/* Optional: print the PRG window and the CPU's last PC for debugging a
 * variant that hangs. Enabled with SOMARI_DEBUG_BANKS=1. */
static void frame_begin(void *ctx)
{
    (void)ctx;
    somari_pause_frame();
    somari_play_frame();
    if (!getenv("SOMARI_DEBUG_BANKS")) return;
    fprintf(stderr, "[banks] %05X %05X %05X %05X %05X %05X %05X %05X\n", (unsigned)hw_cart.prg_off[0],
            (unsigned)hw_cart.prg_off[1], (unsigned)hw_cart.prg_off[2], (unsigned)hw_cart.prg_off[3],
            (unsigned)hw_cart.prg_off[4], (unsigned)hw_cart.prg_off[5], (unsigned)hw_cart.prg_off[6],
            (unsigned)hw_cart.prg_off[7]);
}

/* The warp script types on the pad itself, so it takes the controller while it
 * runs (the player is watching the game's own screens). */
static void input(void *ctx, uint8_t buttons[2])
{
    (void)ctx;
    somari_pause_input(buttons);
    somari_play_input(buttons);
}

#ifdef CYC_WITH_RECOMP_UI
static bool pause_open(void *ctx)
{
    (void)ctx;
    return somari_pause_is_open();
}

static void pause_render(void *ctx)
{
    (void)ctx;
    somari_pause_render();
}
#endif

static void power_on(void *ctx)
{
    (void)ctx;
    if (!s_initialized) {
        somari_wide_init();
        s_initialized = true;
    }
    somari_play_power_on();
    somari_pause_power_on();
    /* The window may already exist (launcher -> game); restate the mode so the
     * first presented frame uses it. */
    apply_mode(s_mode);
}

/* 0-17 are the select screen's own entries: 0-14 the five zones' three
 * stages, 15 the final zone, 16 the special stage, 17 the sound row. */
static bool warp_option(const char *value, bool sound)
{
    if (!value || !*value) return false;
    char *end = NULL;
    long n = strtol(value, &end, 0);
    if (end == value || n < 0 || n > 0x2D) return false;
    long delay = 0;
    if (*end == '@') {
        char *dend = NULL;
        delay = strtol(end + 1, &dend, 0);
        if (dend == end + 1 || *dend || delay < 0) return false;
        end = dend;
    }
    if (sound) somari_play_sound_test((int)n);
    else somari_play_warp((int)n);
    somari_play_warp_after((int)delay);
    return true;
}

/* The window hands the game its SDL events (cyc_host_extras.h event); Tab
 * swaps the tiles. The runtime menu and the port's own overlay never forward
 * events here, so Tab belongs to the game while it is playing. */
#ifdef CYC_WITH_RECOMP_UI
static void game_event(void *ctx, const void *event, int player)
{
    (void)ctx;
    (void)player;
    const SDL_Event *ev = (const SDL_Event *)event;
    if (!ev) return;
    static bool logged;
    if (!logged && getenv("SOMARI_DEBUG_WARP")) {
        logged = true;
        fprintf(stderr, "[reskin] the host forwards window events (first type=%u)\n", (unsigned)ev->type);
    }
    if (ev->type != SDL_KEYDOWN || ev->key.repeat) return;
    if (ev->key.keysym.scancode != SDL_SCANCODE_TAB) return;
    if (ev->key.keysym.mod & (KMOD_CTRL | KMOD_ALT | KMOD_GUI)) return;
    somari_play_reskin_cycle();
}
#endif

/* --reskin INDEX[@FRAME]: swap in another image's CHR-ROM, at boot or after
 * that many frames of play. */
static bool reskin_option(const char *value)
{
    if (!value || !*value) return false;
    if (strncmp(value, "cycle", 5) == 0) {   /* "cycle[@FRAME]": what Tab does */
        long after = 0;
        if (value[5] == '@') {
            char *dend = NULL;
            after = strtol(value + 6, &dend, 0);
            if (dend == value + 6 || *dend || after < 0) return false;
        } else if (value[5]) {
            return false;
        }
        somari_play_reskin_cycle_after((int)after);
        return true;
    }
    char *end = NULL;
    long n = strtol(value, &end, 0);
    if (end == value || n < 0 || n > 0xFF) return false;
    long delay = 0;
    if (*end == '@') {
        char *dend = NULL;
        delay = strtol(end + 1, &dend, 0);
        if (dend == end + 1 || *dend || delay < 0) return false;
    } else if (*end) {
        return false;
    }
    somari_play_reskin_after((unsigned)n, (int)delay);
    return true;
}

static bool option(void *ctx, const char *name, const char *value)
{
    (void)ctx;
    if (strcmp(name, "--widescreen") == 0) {
        int mode;
        if (!nes_video_geometry_parse(value, &mode)) return false;
        apply_mode(mode);
        return true;
    }
    if (strcmp(name, "--title-menu") == 0) {
        if (!value) return false;
        if (strcmp(value, "on") == 0) { somari_pause_set_enabled(true); return true; }
        if (strcmp(value, "off") == 0) { somari_pause_set_enabled(false); return true; }
        return false;
    }
    if (strcmp(name, "--level-select") == 0) {
        somari_play_open_select();
        return true;
    }
    if (strcmp(name, "--warp") == 0) return warp_option(value, false);
    if (strcmp(name, "--sound-test") == 0) return warp_option(value, true);
    if (strcmp(name, "--reskin") == 0) return reskin_option(value);
    if (strcmp(name, "--cart") == 0) {
        char *end = NULL;
        long n = value ? strtol(value, &end, 0) : -1;
        if (!value || end == value || (end && *end) || n < 0) return false;
        somari_play_queue_image((unsigned)n);
        return true;
    }
    return false;
}

static const CycHostOption options[] = {
    { "--widescreen", true, "stock|4:3|16:9|21:9|32:9|fit  presented picture width" },
    { "--warp", true, "ENTRY  start at select-screen entry 0-17 (zone*3+stage, 15 final, 16 special)" },
    { "--sound-test", true, "TRACK  restart, open the sound test and play 0x00-0x2D" },
    { "--cart", true, "INDEX  boot another image from ROMs/ as if it were inserted" },
    { "--reskin", true, "INDEX[@FRAME]  put another image's CHR-ROM tiles over the running game; cycle[@FRAME] is one Tab" },
    { "--title-menu", true, "on|off  Start on a still screen opens the port's menu (default on)" },
    { "--level-select", false, "restart and open the cartridge's own level select screen" },
};

/* The launcher's inserted-media roster: every cartridge found in ROMs/, with its
 * own name beside it, so several can be inserted and the player boots whichever
 * slot they pick (the launcher hands that slot back as the launch argument, so
 * the machine and Tab's ring both start from it). Fewer than two images leaves
 * the launcher's card exactly as it was. */
static CycHostMedia s_media[SOMARI_PLAY_MAX_IMAGES];

static void build_media(CycHostExtras *extras)
{
    unsigned count = somari_play_image_count();
    if (count > SOMARI_PLAY_MAX_IMAGES) count = SOMARI_PLAY_MAX_IMAGES;
    for (unsigned i = 0; i < count; i++) {
        s_media[i].path = somari_play_image_path(i);
        s_media[i].label = somari_play_image_name(i);
    }
    extras->media = count > 1 ? s_media : NULL;
    extras->media_count = count > 1 ? (size_t)count : 0;
    if (getenv("SOMARI_DEBUG_WARP"))
        fprintf(stderr, "[media] roster %u entr%s for the launcher\n", extras->media_count,
                extras->media_count == 1 ? "y" : "ies");
}

const CycHostExtras *cyc_host_extras(void)
{
    static CycHostExtras extras;
    static bool built;
    if (!built) {
        built = true;
        extras.view_modes = SOMARI_VIEW_NATIVE | SOMARI_VIEW_16_9 | SOMARI_VIEW_ADAPTIVE;
        extras.get_view_mode = get_view_mode;
        extras.set_view_mode = set_view_mode;
        extras.load_setting = load_setting;
        extras.save_settings = save_settings;
        extras.power_on = power_on;
        extras.frame_begin = frame_begin;
        extras.input = input;
#ifdef CYC_WITH_RECOMP_UI
        /* The title-screen menu: the host pauses the machine while it is open
         * and hands its keyboard/gamepad navigation to ImGui. */
        extras.ui_is_open = pause_open;
        extras.ui_render = pause_render;
        extras.event = game_event;
#endif
        extras.options = options;
        extras.option_count = sizeof(options) / sizeof(options[0]);
        extras.option = option;
        extras.initial_fit_width = 426;
        build_media(&extras);
        extras.menu_items = (const struct RecompRuntimeUiItem *)somari_play_menu_items(&extras.menu_item_count);
        extras.menu_callbacks = (const struct RecompRuntimeUiCallbacks *)somari_play_menu_callbacks();
    }
    return &extras;
}
