/*
 * somari_pause.c - Start on a still screen opens the port's menu.
 *
 * The cartridge's title screen (and its select screen) answers a Start press
 * with a small choice: start playing, or jump to the level select. Sonic 3's
 * title screen works the same way, so this is where the port puts it too.
 *
 * It answers Start on the title screen and nowhere else. The still picture
 * test alone was not enough for that: a level whose camera is not moving, the
 * boot logo and the cartridge's own select screen all hold still too, and a
 * Start taken there stops the game from doing what it should. The screen the
 * engine is on is readable from zero page instead - $0007 is left at zero by
 * the title screen and is written with a running value on every other one (the
 * boot logo and the level intro included), so "$0007 stayed zero for a while"
 * is what arms the menu. The still test is kept on top of it as a second lock.
 * Nothing here decides for the game: a Start press on the armed title screen is
 * taken (and the menu's own Start-Game action feeds it back), and any press
 * anywhere else is passed through untouched.
 */
#include "somari_pause.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cyc_mod.h"
#include "cyc_render.h"
#include "somari_play.h"

#define PAD_START 0x10u

/* How long the picture must hold still before Start opens the menu, and how
 * many frames a Start press is fed to the game after "Start game". A running
 * level scrolls on almost every frame; the title screen only shimmers a pixel
 * now and then, so movement has to persist for a couple of frames before it
 * counts as a level. */
#define STILL_FRAMES 24
#define MOVE_RUN 2
#define INJECT_FRAMES 6
#define REOPEN_COOLDOWN 20

/* Zero page byte the engine leaves at zero on the title screen only, and how
 * many frames it must stay there: everywhere else it carries a value that moves
 * every frame, so a short run of zeros cannot happen outside the title. */
#define TITLE_ADDR 0x0007
#define TITLE_VALUE 0x00u
#define TITLE_FRAMES 10

/* Three scanlines across the picture: a level moves all of them, a menu none. */
#define SAMPLE_ROWS 3

/* Only a windowed build can show the overlay (and answer it), so a headless
 * host leaves Start to the game unless --title-menu on asks otherwise. */
#ifdef CYC_WITH_RECOMP_UI
static bool s_enabled = true;
#else
static bool s_enabled = false;
#endif
static bool s_open;
static bool s_still_screen;
static bool s_title_screen;
static int s_still;
static int s_title_run;
static int s_move_run;
static int s_sample[SAMPLE_ROWS][2];
static bool s_have_sample;
static uint8_t s_prev_pad;
static int s_inject;
static int s_cooldown;
static int s_log;

void somari_pause_set_enabled(bool enabled)
{
    s_enabled = enabled;
    if (!enabled) s_open = false;
}

static void sample_scroll(int out[SAMPLE_ROWS][2])
{
    static const int rows[SAMPLE_ROWS] = { 60, 120, 180 };
    for (int i = 0; i < SAMPLE_ROWS; i++) {
        out[i][0] = cyc_render_line_scroll_x(rows[i]);
        out[i][1] = cyc_render_line_scroll_y(rows[i]);
    }
}

void somari_pause_power_on(void)
{
    s_open = false;
    s_still_screen = false;
    s_title_screen = false;
    s_still = 0;
    s_title_run = 0;
    s_move_run = 0;
    s_have_sample = false;
    s_prev_pad = 0;
    s_inject = 0;
    s_cooldown = 0;
}

void somari_pause_frame(void)
{
    int now[SAMPLE_ROWS][2];
    sample_scroll(now);
    bool moved = !s_have_sample || memcmp(now, s_sample, sizeof now) != 0;
    memcpy(s_sample, now, sizeof now);
    s_have_sample = true;
    if (moved) {
        if (s_move_run < MOVE_RUN) s_move_run++;
    } else {
        s_move_run = 0;
    }
    if (s_move_run >= MOVE_RUN) s_still = 0;
    else if (!moved && s_still < 10000) s_still++;
    s_still_screen = s_still >= STILL_FRAMES;

    if (cyc_mod_peek(TITLE_ADDR) == TITLE_VALUE) {
        if (s_title_run < TITLE_FRAMES) s_title_run++;
    } else {
        s_title_run = 0;
    }
    s_title_screen = s_title_run >= TITLE_FRAMES;

    if (s_inject > 0) s_inject--;
    if (s_cooldown > 0) s_cooldown--;

    if (getenv("SOMARI_DEBUG_TITLE") && (++s_log >= 30)) {
        s_log = 0;
        fprintf(stderr, "[pause] still=%d still_screen=%d title=%d tag=%02X scroll=%d,%d open=%d\n", s_still,
                s_still_screen, s_title_screen, (unsigned)cyc_mod_peek(TITLE_ADDR), s_sample[1][0],
                s_sample[1][1], s_open);
    }
}

bool somari_pause_is_open(void)
{
    return s_open;
}

void somari_pause_close(void)
{
    s_open = false;
    /* A Start still held while the menu closes must not reopen it. */
    s_cooldown = REOPEN_COOLDOWN;
}

void somari_pause_start_game(void)
{
    somari_pause_close();
    s_inject = INJECT_FRAMES;
}

void somari_pause_level_select(void)
{
    somari_pause_close();
    somari_play_open_select();
}

void somari_pause_input(uint8_t buttons[2])
{
    if (s_open) return;   /* the host does not run the machine while it is open */
    if (!s_enabled) return;

    uint8_t pad = buttons[0];
    uint8_t pressed = (uint8_t)(pad & ~s_prev_pad);
    s_prev_pad = pad;

    if (s_inject > 0) {
        /* The menu's "Start game": hand the press to the game, which is
         * waiting for it on its title screen. */
        buttons[0] = (uint8_t)((buttons[0] & ~PAD_START) | PAD_START);
        return;
    }
    if (s_cooldown > 0 || !s_title_screen || !s_still_screen) return;
    if (somari_play_warping()) return;
    if (!(pressed & PAD_START)) return;

    s_open = true;
    /* The game must not act on this press as well. */
    buttons[0] = (uint8_t)(buttons[0] & ~PAD_START);
    if (getenv("SOMARI_DEBUG_TITLE"))
        fprintf(stderr, "[pause] title menu opened (still=%d title=%d)\n", s_still, s_title_run);
}
