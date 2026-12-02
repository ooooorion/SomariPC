/*
 * somari_play.h - the two things the port adds inside the game rather than
 * around it: a level select / sound test driven through the cartridge's own
 * select screen, and swapping the inserted cartridge without leaving the
 * executable.
 *
 * The level list, the stage list and the sound numbers are the ones Hummer
 * Team's own select screen shows. The screen is entered by the code the game
 * checks at its title screen; the port types that code and then writes the
 * selection (CPU RAM $0604) and sound number ($0605) the screen reads, so the
 * player picks a zone from the runtime menu instead of remembering a fourteen
 * -button sequence.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The select screen's entries: five zones of three stages, then the two
 * stand-alone entries. */
#define SOMARI_PLAY_ZONES 5
#define SOMARI_PLAY_STAGES 3
#define SOMARI_PLAY_FINAL 15
#define SOMARI_PLAY_SPECIAL 16
#define SOMARI_PLAY_SOUND_ROW 17

#define SOMARI_PLAY_MAX_IMAGES 16

/* Power-on: reset the script, then work out which image is in the machine. */
void somari_play_power_on(void);

/* Per-frame work (extras frame_begin): advance a queued warp. */
void somari_play_frame(void);

/* Controller bytes before latching (extras input): the warp script owns the
 * pad while it runs. */
void somari_play_input(uint8_t buttons[2]);

/* Queue a warp to a select-screen entry (0-14 zones, 15 Final, 16 Special) or
 * a sound test of `track` (0x00-0x2D). The machine restarts on the title
 * screen first: the code is only checked there. */
void somari_play_warp(int entry);
void somari_play_sound_test(int track);

/* Restart and open the cartridge's own select screen, ready to be browsed. */
void somari_play_open_select(void);

/* Hold a queued warp for `delay` frames of ordinary play first (QA: a restart
 * from a machine that is deep in a running frame). */
void somari_play_warp_after(int delay);

/* Live reskin: put another image's CHR-ROM tiles over the running game, which
 * keeps its program, RAM and mapper banks. `index` is into the images found in
 * ROMs/; the image the machine booted is the cartridge's own tiles. Applied at
 * the next frame, after `delay` frames of play when given. */
void somari_play_reskin(unsigned index);
void somari_play_reskin_after(unsigned index, int delay);

/* Tab: the next image of the running one's shape, wrapping back to its own. */
void somari_play_reskin_cycle(void);

/* The same cycle, scheduled for after `delay` frames of play (QA: the key
 * press itself cannot be driven from a headless run). */
void somari_play_reskin_cycle_after(int delay);

/* Name of the donor whose tiles are showing, or "" for the cartridge's own. */
const char *somari_play_reskin_name(void);

bool somari_play_warping(void);

/* Images in ROMs/ this executable may boot. Every Hummer Team re-skin of the
 * engine is accepted (the others run on the cycle interpreter, since only the
 * compiled image can run the native blocks). */
unsigned somari_play_image_count(void);
const char *somari_play_image_name(unsigned index);

/* The image's file, for the launcher's inserted-media roster. */
const char *somari_play_image_path(unsigned index);
unsigned somari_play_current_image(void);
bool somari_play_switch_image(unsigned index);

/* Insert another image as soon as the next frame starts (a queued swap, so a
 * command-line request and the menu action take the same path). */
void somari_play_queue_image(unsigned index);

/* Runtime menu rows and callbacks (recomp-ui builds only; NULL otherwise). */
const void *somari_play_menu_items(size_t *count);
const void *somari_play_menu_callbacks(void);

/* The menu's choices, for config.ini [Game]: "WarpZone", "WarpStage",
 * "SoundTrack". */
int somari_play_get_choice(const char *key);
void somari_play_set_choice(const char *key, int value);

#ifdef __cplusplus
}
#endif
