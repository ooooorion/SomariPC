/*
 * somari_wide.h - widescreen presentation for the Somari port.
 *
 * The machine still draws its 256x240 picture exactly as the console does.
 * The compositor here only widens what the window presents: it paints the
 * columns outside the native picture from the cartridge's own nametables,
 * using the scroll, pattern table and mask the PPU actually rendered that
 * line with, then lays the native picture over the centre.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Register the compositor with the cycle host. Call once at startup. */
void somari_wide_init(void);

/* Enable or disable the wide margins (a stock 256-wide picture ignores it). */
void somari_wide_set_enabled(bool enabled);
bool somari_wide_enabled(void);

/* Descriptive statistics for the debug console. */
void somari_wide_stats(unsigned *composed, unsigned *declined);

#ifdef __cplusplus
}
#endif
