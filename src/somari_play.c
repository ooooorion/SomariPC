/*
 * somari_play.c - level select, sound test and cartridge swapping.
 *
 * Somari's engine carries a hidden select screen: at the title screen the game
 * checks for Left, Down, B, A, Right, Up, A, B, Up, Down, Up, Down, Start and
 * then lists five zones of three stages, the final zone, the special stage and
 * a sound test. That screen is the game's own level loader, so using it is
 * exactly the warp a player would get from the cartridge - no level data is
 * patched and no code is injected.
 *
 * The port types that code itself and then writes the two bytes the screen
 * reads (the selected entry and the sound number), so the runtime menu can
 * offer "Zone / Stage / Warp" and "Track / Play" instead of a fourteen-button
 * sequence. The code is only checked at the title screen, so a warp restarts
 * the machine first; the transport writes are plain CPU RAM stores between
 * frames (cyc_mod_poke), not changes to the program.
 *
 * The same file swaps the inserted cartridge: every Hummer Team re-skin runs
 * the same engine, so one executable boots any of them. Only the image this
 * build compiled its native blocks from runs those blocks; an accepted other
 * image runs on the framework's cycle-accurate interpreter, exactly as the
 * framework documents for multi-image builds.
 */
#include "somari_play.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cyc_core.h"
#include "cyc_mod.h"
#include "cyc_recomp.h"
#include "cyc_run.h"

#ifdef CYC_WITH_RECOMP_UI
#include "cyc_ui.h"
#include "recomp_runtime_ui.h"
#endif

#if defined(_WIN32)
#include <windows.h>
#endif

/* NES pad bits, MSB first: A B Select Start Up Down Left Right. */
#define PAD_A 0x80u
#define PAD_B 0x40u
#define PAD_START 0x10u
#define PAD_UP 0x08u
#define PAD_DOWN 0x04u
#define PAD_LEFT 0x02u
#define PAD_RIGHT 0x01u

/* CPU RAM the select screen keeps its state in. The screen writes these where
 * the cartridge's RAM layout puts them; they hold the highlighted entry and
 * the sound number, which the screen reads when the player confirms. */
#define SELECT_ENTRY_ADDR 0x0604
#define SELECT_SOUND_ADDR 0x0605

/* ---- warp script ------------------------------------------------------- */

enum {
    WARP_IDLE = 0,
    WARP_RESTART,   /* the machine was just reset: let the title come up */
    WARP_CODE,      /* type the select-screen code on the title screen */
    WARP_SCREEN,    /* the game is drawing its select screen */
    WARP_SELECT,    /* write the choice, then confirm it */
    WARP_CONFIRM,
    WARP_DONE
};

/* Frames each part of the sequence lasts, each measured against the cartridge:
 * the title accepts the code from about frame 150 after power-on (a code typed
 * at 100 is missed), the code is still read at three frames per press, and the
 * select screen ignores the pad until about 120 frames after the code, so 140
 * leaves margin. Together this is ~7 s instead of ~13 s. */
#define WARP_RESTART_FRAMES 170
#define WARP_HOLD_FRAMES 3
#define WARP_RELEASE_FRAMES 3
#define WARP_SCREEN_FRAMES 140
#define WARP_CONFIRM_FRAMES 8

typedef struct {
    int state;
    int frame;      /* frames spent in this state */
    int entry;      /* select-screen entry to confirm */
    int sound;      /* sound number to set first, or -1 */
    bool browse;    /* stop on the select screen instead of confirming */
} WarpScript;

static WarpScript s_warp;
static int s_warp_delay;   /* frames to leave the machine alone before starting */

static const uint8_t k_select_code[] = {
    PAD_LEFT, PAD_DOWN, PAD_B, PAD_A, PAD_RIGHT, PAD_UP, PAD_A, PAD_B, PAD_UP, PAD_DOWN,
    PAD_UP,   PAD_DOWN, PAD_START,
};
#define SELECT_CODE_LEN ((int)(sizeof k_select_code / sizeof k_select_code[0]))

/* ---- cartridge images -------------------------------------------------- */

typedef struct {
    char path[1024];
    char name[128];
    uint32_t prg_hash;
    uint32_t chr_len;   /* CHR-ROM bytes; a reskin donor needs the running one's */
} PlayImage;

static PlayImage s_images[SOMARI_PLAY_MAX_IMAGES];
static unsigned s_image_count;
static unsigned s_image_current;
static bool s_images_scanned;
static int s_pending_image = -1;   /* queued swap, taken at the next frame */

/* ---- live reskin -------------------------------------------------------
 * The engine keeps its tiles in CHR-ROM and everything else in PRG, so another
 * cartridge's tile set can be dropped in over the running game: the tile data
 * is replaced in place and the PPU's tile cache reloaded, and the program, its
 * RAM and the mapper's bank registers are untouched. That only makes sense
 * between images of the same shape, so a donor has to carry exactly the CHR-ROM
 * the running image does (all the Hummer Team dumps here are 256K page/256K
 * tiles). */
static int s_pending_reskin = -1;  /* queued tile swap, taken at the next frame */
static int s_reskin_delay;         /* frames to leave the machine alone first */
static int s_cycle_in[8];          /* QA: Tab-equivalent cycles, after N frames */
static unsigned s_cycle_len;
static unsigned s_reskin = 0;      /* image whose tiles are showing (0 = base) */
static bool s_reskin_named;        /* s_reskin is a donor, not the base image */

/* 2166136261 * 16777619 in the same order hw_machine.c's cyc_prg_hash uses. */
static uint32_t fnv1a_prg(const uint8_t *data, size_t len)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) h = (h ^ data[i]) * 16777619u;
    return h;
}

static bool read_image(const char *path, uint8_t **out, size_t *out_size, uint32_t *prg_hash,
                       unsigned *mapper, uint32_t *chr_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long size = ftell(f);
    if (size <= 16) { fclose(f); return false; }
    rewind(f);
    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    if (!buf) { fclose(f); return false; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) { free(buf); return false; }
    if (memcmp(buf, "NES\x1a", 4) != 0) { free(buf); return false; }
    size_t prg_len = (size_t)buf[4] * 16384u;
    if (prg_len == 0 || 16 + prg_len > (size_t)size) { free(buf); return false; }
    if (prg_hash) *prg_hash = fnv1a_prg(buf + 16, prg_len);
    if (mapper) *mapper = (unsigned)((buf[7] & 0xF0) | (buf[6] >> 4));
    if (chr_len) *chr_len = (uint32_t)buf[5] * 8192u;
    *out = buf;
    *out_size = (size_t)size;
    return true;
}

static void add_image(const char *path)
{
    if (s_image_count == SOMARI_PLAY_MAX_IMAGES) return;
    uint8_t *buf = NULL;
    size_t size = 0;
    uint32_t hash = 0;
    uint32_t chr_len = 0;
    unsigned mapper = 0;
    if (!read_image(path, &buf, &size, &hash, &mapper, &chr_len)) return;
    free(buf);
    /* The 卡聖 dumps name their MMC3 clone in the header (mapper 121/187) and
     * their board is not the one the payload programs, so the machine cannot
     * parse them; they stay out of the list rather than fail after a swap. */
    if (mapper != 4) return;
    for (unsigned i = 0; i < s_image_count; i++)
        if (s_images[i].prg_hash == hash) return;   /* the same dump twice */
    PlayImage *img = &s_images[s_image_count++];
    snprintf(img->path, sizeof img->path, "%s", path);
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '\\' || *p == '/') base = p + 1;
    snprintf(img->name, sizeof img->name, "%s", base);
    char *dot = strrchr(img->name, '.');
    if (dot && dot != img->name) *dot = 0;
    img->prg_hash = hash;
    img->chr_len = chr_len;
}

#if defined(_WIN32)
static void scan_dir(const char *dir)
{
    char pattern[1200];
    snprintf(pattern, sizeof pattern, "%s\\*.nes", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        char path[1200];
        snprintf(path, sizeof path, "%s\\%s", dir, fd.cFileName);
        add_image(path);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}
#endif

/* ROMs/ beside the executable (a packaged build), else beside the working
 * directory (a build tree run from the project root). */
static void scan_images(void)
{
    if (s_images_scanned) return;
    s_images_scanned = true;
#if defined(_WIN32)
    const char *dirs[] = { "ROMs", "roms", "..\\ROMs" };
    for (size_t i = 0; i < sizeof dirs / sizeof dirs[0]; i++) scan_dir(dirs[i]);
    char exe[1024];
    DWORD n = GetModuleFileNameA(NULL, exe, (DWORD)sizeof exe);
    if (n > 0 && n < sizeof exe) {
        char *slash = strrchr(exe, '\\');
        if (slash) {
            *slash = 0;
            char dir[1200];
            snprintf(dir, sizeof dir, "%s\\ROMs", exe);
            scan_dir(dir);
        }
    }
#endif
}

unsigned somari_play_image_count(void)
{
    scan_images();
    return s_image_count;
}

const char *somari_play_image_name(unsigned index)
{
    scan_images();
    return index < s_image_count ? s_images[index].name : "";
}

/* Which inserted image the machine is running, derived from the payload's hash
 * every time it is asked for: power_on can run before the host has loaded the
 * image, and a swap changes it, so a value cached there can be stale. */
static unsigned current_index(void)
{
    scan_images();
    uint32_t hash = cyc_prg_hash();
    for (unsigned i = 0; i < s_image_count; i++)
        if (s_images[i].prg_hash == hash) return i;
    return s_image_current < s_image_count ? s_image_current : 0;
}

unsigned somari_play_current_image(void)
{
    return current_index();
}

const char *somari_play_image_path(unsigned index)
{
    scan_images();
    return index < s_image_count ? s_images[index].path : "";
}

void somari_play_queue_image(unsigned index)
{
    s_pending_image = (int)index;
}

/* ---- live reskin ------------------------------------------------------- */

static bool debug_warp(void);

/* Replace the running cartridge's CHR-ROM with `index`'s, keeping PRG, RAM,
 * mapper banks and timing. False when the donor is a different shape, which is
 * the only thing that can go wrong: the payload the machine accepts is
 * geometry-checked, so a mismatch leaves the picture as it was. */
static bool reskin_apply(unsigned index)
{
    scan_images();
    if (index >= s_image_count) return false;
    size_t need = cyc_mod_copy_cart_payload(NULL, 0);
    if (need == 0) return false;
    uint8_t *image = NULL;
    size_t image_size = 0;
    if (!read_image(s_images[index].path, &image, &image_size, NULL, NULL, NULL)) return false;
    size_t prg = (size_t)image[4] * 16384u;
    size_t chr = (size_t)image[5] * 8192u;
    bool fits = chr > 0 && 16 + prg + chr <= image_size && need == prg + chr;
    uint8_t *payload = fits ? (uint8_t *)malloc(need) : NULL;
    bool ok = false;
    if (payload && cyc_mod_copy_cart_payload(payload, need) == need) {
        memcpy(payload + prg, image + 16 + prg, chr);
        ok = cyc_mod_apply_cart_payload(payload, need);
    }
    free(payload);
    free(image);
    if (ok) {
        s_reskin = index;
        s_reskin_named = index != current_index();
#ifdef CYC_WITH_RECOMP_UI
        cyc_ui_set_toast("Reskin", s_images[index].name);
#endif
    }
    if (debug_warp())
        fprintf(stderr, "[reskin] %s -> %s (%s)\n", s_images[index].name, ok ? "applied" : "refused",
                fits ? "same shape" : "different CHR size");
    return ok;
}

void somari_play_reskin(unsigned index)
{
    s_pending_reskin = (int)index;
}

void somari_play_reskin_cycle_after(int delay)
{
    if (s_cycle_len < (unsigned)(sizeof s_cycle_in / sizeof s_cycle_in[0]))
        s_cycle_in[s_cycle_len++] = delay > 0 ? delay : 0;
}

void somari_play_reskin_after(unsigned index, int delay)
{
    s_pending_reskin = (int)index;
    s_reskin_delay = delay > 0 ? delay : 0;
}

/* The next image of the running one's shape, wrapping back to the cartridge's
 * own tiles: Tab walks through every cartridge inserted as a donor. */
void somari_play_reskin_cycle(void)
{
    scan_images();
    if (somari_play_warping()) return;
    s_image_current = current_index();
    if (s_image_count == 0) return;
    uint32_t want = s_images[s_image_current].chr_len;
    if (want == 0) return;
    if (s_reskin >= s_image_count) s_reskin = s_image_current;
    /* One lap of the ring, from the tiles that are showing: the cartridge's own
     * set comes last, so Tab always lands on a donor before wrapping back. */
    for (unsigned step = 1; step <= s_image_count; step++) {
        unsigned index = (s_reskin + step) % s_image_count;
        if (index == s_reskin) break;
        if (index == s_image_current) {
            s_pending_reskin = (int)index;   /* the cartridge's own tiles */
            return;
        }
        if (s_images[index].chr_len == want) {
            s_pending_reskin = (int)index;
            return;
        }
    }
}

const char *somari_play_reskin_name(void)
{
    return s_reskin_named && s_reskin < s_image_count ? s_images[s_reskin].name : "";
}

bool somari_play_switch_image(unsigned index)
{
    scan_images();
    if (index >= s_image_count || index == s_image_current) return false;
    uint8_t *buf = NULL;
    size_t size = 0;
    if (!read_image(s_images[index].path, &buf, &size, NULL, NULL, NULL)) return false;
    bool ok = cyc_load_ines(buf, size);
    free(buf);
    if (!ok) return false;
    /* A different cartridge is a different program: restart it, and keep the
     * native blocks for the image they were compiled from. The machine's
     * power-on (cyc_power_on, as at start-up) resets the PPU, APU and cycle
     * scheduler too; a CPU-only reset would leave them mid-frame. */
    cyc_power_on(0);
    cyc_run_power_on();
    cyc_run_native = cyc_prg_hash() == cyc_native_prg_hash;
    s_image_current = index;
    /* Different tiles belong to a different image: start the new one whole. */
    s_reskin = index;
    s_reskin_named = false;
    s_pending_reskin = -1;
#ifdef CYC_WITH_RECOMP_UI
    cyc_ui_set_toast("Cartridge", s_images[index].name);
#endif
    return true;
}

/* ---- warp script ------------------------------------------------------- */

static int pad_for_state(void)
{
    switch (s_warp.state) {
    case WARP_CODE: {
        int press = s_warp.frame / (WARP_HOLD_FRAMES + WARP_RELEASE_FRAMES);
        int phase = s_warp.frame % (WARP_HOLD_FRAMES + WARP_RELEASE_FRAMES);
        if (press >= SELECT_CODE_LEN || phase >= WARP_HOLD_FRAMES) return 0;
        return k_select_code[press];
    }
    case WARP_CONFIRM:
        /* The sound row plays its number on A; every other entry starts its
         * stage on Start. */
        return s_warp.sound >= 0 ? PAD_A : PAD_START;
    default:
        return 0;
    }
}

static int confirm_frames(void)
{
    return WARP_CONFIRM_FRAMES;
}

static bool debug_warp(void)
{
    return getenv("SOMARI_DEBUG_WARP") != NULL;
}

static void start_warp(int entry, int sound, bool browse)
{
    if (debug_warp()) fprintf(stderr, "[warp] queue entry=%d sound=%d browse=%d\n", entry, sound, browse);
    memset(&s_warp, 0, sizeof s_warp);
    s_warp.state = WARP_RESTART;
    s_warp.entry = entry;
    s_warp.sound = sound;
    s_warp.browse = browse;
    s_warp.frame = 0;
}

/* QA: start the sequence after `delay` frames of ordinary play, to exercise a
 * restart from a machine that is deep in a running frame (--warp 12@600). */
void somari_play_warp_after(int delay)
{
    s_warp_delay = delay > 0 ? delay : 0;
}

void somari_play_warp(int entry)
{
    if (entry < 0) entry = 0;
    if (entry > SOMARI_PLAY_SOUND_ROW) entry = SOMARI_PLAY_SOUND_ROW;
    start_warp(entry, -1, false);
}

void somari_play_sound_test(int track)
{
    if (track < 0) track = 0;
    if (track > 0x2D) track = 0x2D;
    start_warp(SOMARI_PLAY_SOUND_ROW, track, false);
}

void somari_play_open_select(void)
{
    start_warp(0, -1, true);
}

bool somari_play_warping(void)
{
    /* A delayed sequence has not started yet: the player still owns the pad. */
    if (s_warp_delay > 0) return false;
    return s_warp.state != WARP_IDLE && s_warp.state != WARP_DONE;
}

void somari_play_power_on(void)
{
    /* A warp queued from the command line must survive the host's power-on
     * (options are parsed before the machine starts), so only a warp the
     * script already finished is dropped here. */
    if (s_warp.state == WARP_DONE) memset(&s_warp, 0, sizeof s_warp);
    scan_images();
    /* The host has just loaded an image: find it so the menu shows which
     * cartridge is in the machine. */
    s_image_current = current_index();
    s_reskin = s_image_current;
    s_reskin_named = false;
    /* A reskin queued from the command line must survive this power-on too. */
}

void somari_play_frame(void)
{
    if (s_pending_image >= 0) {
        unsigned index = (unsigned)s_pending_image;
        s_pending_image = -1;
        somari_play_switch_image(index);
    }
    /* The cartridge in the machine is what Tab's ring starts from, whoever
     * chose it (the launcher's roster, --cart, or a swap): while the tiles on
     * screen are the cartridge's own, its index is the ring's anchor. */
    if (!s_reskin_named) s_reskin = current_index();
    if (s_cycle_len > 0) {
        unsigned keep = 0, fire = 0;
        for (unsigned i = 0; i < s_cycle_len; i++) {
            if (s_cycle_in[i] > 0) s_cycle_in[keep++] = --s_cycle_in[i];
            else fire++;
        }
        s_cycle_len = keep;
        for (unsigned i = 0; i < fire; i++) somari_play_reskin_cycle();
    }
    if (s_pending_reskin >= 0) {
        if (s_reskin_delay > 0) {
            s_reskin_delay--;
        } else {
            unsigned index = (unsigned)s_pending_reskin;
            s_pending_reskin = -1;
            if (index == s_image_current) {
                /* Back to the cartridge's own tiles. */
                reskin_apply(index);
                s_reskin_named = false;
            } else {
                reskin_apply(index);
            }
        }
    }
    if (s_warp.state == WARP_IDLE || s_warp.state == WARP_DONE) return;
    if (s_warp_delay > 0) {
        s_warp_delay--;
        return;
    }
    s_warp.frame++;

    switch (s_warp.state) {
    case WARP_RESTART:
        if (s_warp.frame == 1) {
            /* The full power-on the host performs at start-up: resetting only
             * the CPU from a running frame leaves the PPU and the APU on a
             * different clock, which corrupts the picture. */
            cyc_power_on(0);
            cyc_run_power_on();
        }
        if (s_warp.frame >= WARP_RESTART_FRAMES) {
            s_warp.state = WARP_CODE;
            s_warp.frame = 0;
        }
        break;
    case WARP_CODE:
        if (s_warp.frame >= SELECT_CODE_LEN * (WARP_HOLD_FRAMES + WARP_RELEASE_FRAMES)) {
            s_warp.state = WARP_SCREEN;
            s_warp.frame = 0;
        }
        break;
    case WARP_SCREEN:
        if (s_warp.frame >= WARP_SCREEN_FRAMES) {
            /* Browsing stops here: the player picks a stage on the screen. */
            s_warp.state = s_warp.browse ? WARP_DONE : WARP_SELECT;
            s_warp.frame = 0;
        }
        break;
    case WARP_SELECT: {
        /* The screen reads both bytes when the player confirms, so they are
         * written in the frame the confirmation starts. */
        if (debug_warp())
            fprintf(stderr, "[warp] select entry=%d sound=%d at frame %ld\n", s_warp.entry, s_warp.sound,
                    (long)s_warp.frame);
        cyc_mod_poke(SELECT_ENTRY_ADDR, (uint8_t)s_warp.entry);
        if (s_warp.sound >= 0) cyc_mod_poke(SELECT_SOUND_ADDR, (uint8_t)s_warp.sound);
        s_warp.state = WARP_CONFIRM;
        s_warp.frame = 0;
        break;
    }
    case WARP_CONFIRM:
        if (s_warp.frame >= confirm_frames()) {
            s_warp.state = WARP_DONE;
            s_warp.frame = 0;
        }
        break;
    default:
        break;
    }
}

void somari_play_input(uint8_t buttons[2])
{
    if (!somari_play_warping()) return;
    buttons[0] = (uint8_t)pad_for_state();
    buttons[1] = 0;
}

/* ---- runtime menu ------------------------------------------------------ */

#ifdef CYC_WITH_RECOMP_UI

static const char *const k_zone_choices[SOMARI_PLAY_ZONES + 2] = {
    "Green Hill Zone", "Marble Zone", "Spring Yard Zone", "Labyrinth Zone", "Star Light Zone",
    "Final Zone", "Special Stage",
};
static const char *const k_stage_choices[SOMARI_PLAY_STAGES] = { "1", "2", "3" };

/* Everything the select screen can play: stop, the eleven sound effects and
 * the fourteen music tracks. */
static const int k_sound_values[] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B,
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x2B, 0x2C, 0x2D,
};
#define SOUND_COUNT ((int)(sizeof k_sound_values / sizeof k_sound_values[0]))

static const char *const k_sound_choices[SOUND_COUNT] = {
    "00  stop", "01", "02", "03", "04", "05", "06", "07", "08", "09", "0A", "0B",
    "20  music 1", "21  music 2", "22  music 3", "23  music 4", "24  music 5", "25  music 6",
    "26  music 7", "27  music 8", "28  music 9", "29  music 10", "2A  music 11", "2B  music 12",
    "2C  music 13", "2D  music 14",
};

static int s_zone;
static int s_stage;
static int s_track;

static RecompRuntimeUiItem s_items[SOMARI_PLAY_MAX_IMAGES + 8];
static size_t s_item_count;
static char s_cart_labels[SOMARI_PLAY_MAX_IMAGES][96];
static const char *s_cart_choices[SOMARI_PLAY_MAX_IMAGES];
static bool s_menu_built;

static bool key_is(const RecompRuntimeUiItem *item, const char *key)
{
    return item->key && strcmp(item->key, key) == 0;
}

static void build_menu(void)
{
    if (s_menu_built) return;
    s_menu_built = true;
    unsigned images = somari_play_image_count();

    RecompRuntimeUiItem *it = &s_items[s_item_count++];
    *it = (RecompRuntimeUiItem){ "game.level.zone", "Level Select", "Zone",
                                 "The stage the warp starts.", RECOMP_RUNTIME_UI_CHOICE, 0,
                                 SOMARI_PLAY_ZONES + 1, 1, k_zone_choices,
                                 sizeof k_zone_choices / sizeof k_zone_choices[0], NULL };
    it = &s_items[s_item_count++];
    *it = (RecompRuntimeUiItem){ "game.level.stage", "Level Select", "Stage", "Act of the zone.",
                                 RECOMP_RUNTIME_UI_CHOICE, 0, SOMARI_PLAY_STAGES - 1, 1,
                                 k_stage_choices, SOMARI_PLAY_STAGES, NULL };
    it = &s_items[s_item_count++];
    *it = (RecompRuntimeUiItem){ "game.level.warp", "Level Select", "Warp to stage",
                                 "Restarts the cartridge, enters the game's own level select and "
                                 "starts the chosen stage.",
                                 RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, NULL, 0, NULL };
    it = &s_items[s_item_count++];
    *it = (RecompRuntimeUiItem){ "game.sound.track", "Sound Test", "Track",
                                 "Sound the select screen plays (effects 01-0B, music 20-2D).",
                                 RECOMP_RUNTIME_UI_CHOICE, 0, SOUND_COUNT - 1, 1, k_sound_choices,
                                 SOUND_COUNT, NULL };
    it = &s_items[s_item_count++];
    *it = (RecompRuntimeUiItem){ "game.sound.play", "Sound Test", "Play",
                                 "Restarts the cartridge, opens the sound test and plays the track.",
                                 RECOMP_RUNTIME_UI_ACTION, 0, 0, 0, NULL, 0, NULL };
    if (images > 0) {
        for (unsigned i = 0; i < images; i++) {
            snprintf(s_cart_labels[i], sizeof s_cart_labels[i], "%s", somari_play_image_name(i));
            s_cart_choices[i] = s_cart_labels[i];
        }
        it = &s_items[s_item_count++];
        *it = (RecompRuntimeUiItem){ "game.cart.image", "Cartridge", "Inserted image",
                                     "Boot another Hummer Team re-skin without restarting the "
                                     "program. Images other than this build's run on the cycle "
                                     "interpreter.",
                                     RECOMP_RUNTIME_UI_CHOICE, 0, (int)images - 1, 1, s_cart_choices,
                                     images, NULL };
    }
}

static int menu_get(void *ctx, const RecompRuntimeUiItem *item, int *out)
{
    (void)ctx;
    if (key_is(item, "game.level.zone")) { *out = s_zone; return 1; }
    if (key_is(item, "game.level.stage")) { *out = s_stage; return 1; }
    if (key_is(item, "game.sound.track")) { *out = s_track; return 1; }
    if (key_is(item, "game.cart.image")) { *out = (int)somari_play_current_image(); return 1; }
    return 0;
}

static int menu_set(void *ctx, const RecompRuntimeUiItem *item, int value)
{
    (void)ctx;
    if (key_is(item, "game.level.zone")) {
        if (value < 0 || value > SOMARI_PLAY_ZONES + 1) return 0;
        s_zone = value;
        return 1;
    }
    if (key_is(item, "game.level.stage")) {
        if (value < 0 || value >= SOMARI_PLAY_STAGES) return 0;
        s_stage = value;
        return 1;
    }
    if (key_is(item, "game.sound.track")) {
        if (value < 0 || value >= SOUND_COUNT) return 0;
        s_track = value;
        return 1;
    }
    if (key_is(item, "game.cart.image")) {
        return somari_play_switch_image((unsigned)value) ? 1 : 0;
    }
    return 0;
}

static int warp_entry(void)
{
    if (s_zone < SOMARI_PLAY_ZONES) return s_zone * SOMARI_PLAY_STAGES + s_stage;
    return s_zone == SOMARI_PLAY_ZONES ? SOMARI_PLAY_FINAL : SOMARI_PLAY_SPECIAL;
}

static int menu_run(void *ctx, const RecompRuntimeUiItem *item)
{
    (void)ctx;
    if (key_is(item, "game.level.warp")) {
        somari_play_warp(warp_entry());
        return 1;
    }
    if (key_is(item, "game.sound.play")) {
        somari_play_sound_test(k_sound_values[s_track]);
        return 1;
    }
    return 0;
}

static const RecompRuntimeUiCallbacks s_menu_callbacks = {
    .context = NULL,
    .get_value = menu_get,
    .set_value = menu_set,
    .run_action = menu_run,
};

#endif /* CYC_WITH_RECOMP_UI */

const void *somari_play_menu_items(size_t *count)
{
#ifdef CYC_WITH_RECOMP_UI
    build_menu();
    if (count) *count = s_item_count;
    return s_items;
#else
    if (count) *count = 0;
    return NULL;
#endif
}

const void *somari_play_menu_callbacks(void)
{
#ifdef CYC_WITH_RECOMP_UI
    return &s_menu_callbacks;
#else
    return NULL;
#endif
}

/* ---- persisted choices ------------------------------------------------- */

int somari_play_get_choice(const char *key)
{
#ifdef CYC_WITH_RECOMP_UI
    if (!key) return 0;
    if (strcmp(key, "WarpZone") == 0) return s_zone;
    if (strcmp(key, "WarpStage") == 0) return s_stage;
    if (strcmp(key, "SoundTrack") == 0) return s_track;
#else
    (void)key;
#endif
    return 0;
}

void somari_play_set_choice(const char *key, int value)
{
#ifdef CYC_WITH_RECOMP_UI
    if (!key) return;
    if (strcmp(key, "WarpZone") == 0) s_zone = value < 0 ? 0 : value > SOMARI_PLAY_ZONES + 1 ? SOMARI_PLAY_ZONES + 1 : value;
    else if (strcmp(key, "WarpStage") == 0) s_stage = value < 0 ? 0 : value >= SOMARI_PLAY_STAGES ? SOMARI_PLAY_STAGES - 1 : value;
    else if (strcmp(key, "SoundTrack") == 0) s_track = value < 0 ? 0 : value >= SOUND_COUNT ? SOUND_COUNT - 1 : value;
#else
    (void)key;
    (void)value;
#endif
}
