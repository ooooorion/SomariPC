/*
 * somari_pause.h - the port's title-screen menu.
 *
 * Sonic 3's title screen answers Start with a small menu; this port does the
 * same for the Hummer Team engine. The overlay is game-owned: the cycle host
 * pauses the machine while it is open, routes ImGui's keyboard and gamepad
 * navigation to it, and keeps presenting the frozen picture behind it
 * (cyc_host_extras.h ui_is_open / ui_render).
 *
 * The overlay only answers Start on the cartridge's title screen. It takes no
 * Start press anywhere else - not in a level (even one that is standing still),
 * not on the boot logo, not on the cartridge's own select screen - so the game
 * always gets its own Start.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Power-on/reset: back to the title screen, menu closed. */
void somari_pause_power_on(void);

/* Per-frame work (extras frame_begin): the still-screen test and the pending
 * Start press. */
void somari_pause_frame(void);

/* Controller bytes before latching (extras input): Start opens the menu. */
void somari_pause_input(uint8_t buttons[2]);

/* The overlay's state, for the host's ui_is_open / ui_render. */
bool somari_pause_is_open(void);
void somari_pause_close(void);

/* Off: Start belongs to the game (QA routes and scripted captures, which press
 * Start at the title screen themselves). */
void somari_pause_set_enabled(bool enabled);

/* The menu's two actions, from the overlay's buttons. */
void somari_pause_start_game(void);
void somari_pause_level_select(void);

/* Draw the overlay inside the host's ImGui frame (windowed builds only; the
 * implementation lives in somari_pause_imgui.cpp). */
void somari_pause_render(void);

#ifdef __cplusplus
}
#endif
