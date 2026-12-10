#ifndef ICONSTYLE_H
#define ICONSTYLE_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// How the icons look: their colour, how strongly it is applied, their size and
// their brightness. Set on Settings > Appearance > Icons, kept in [ui], and
// applied to every icon that has been handed to iconstyle_apply -- the home
// screen, the book browser and the app grids -- the moment a setting changes.

typedef enum {
	ICONSTYLE_ORIGINAL = 0, // the icon as drawn
	ICONSTYLE_ACCENT = 1,   // tinted with the theme's accent
	ICONSTYLE_TEXT = 2,     // tinted with the theme's text colour
	ICONSTYLE_CUSTOM = 3,   // tinted with a hue of one's own
} iconstyle_mode_t;

// Steps of the sliders, so the page and the module agree on them.
#define ICONSTYLE_HUE_STEPS 24   // 0..345 degrees, 15 apart
#define ICONSTYLE_TINT_STEPS 9   // 20%..100%, 10 apart
#define ICONSTYLE_SIZE_STEPS 7   // 70%..130%, 10 apart
#define ICONSTYLE_BRIGHT_STEPS 7 // 40%..100%, 10 apart

// ---------------------------------------------------------------------------
// Icon sets: the art itself
// ---------------------------------------------------------------------------
//
// An icon set is one drawing for each of the audiobook player's own icons.
// Picking another set on Appearance > Icons redraws all of them at once; the
// colour, size and brightness below apply on top of whichever set is chosen.
// A set is one entry in the table in iconstyle.c, so adding one is adding a
// line there and the pictures it names.
typedef enum {
	ICON_SLOT_BOOKS,
	ICON_SLOT_MORE,
	ICON_SLOT_SETTINGS,
	ICON_SLOT_LIBRARY,
	ICON_SLOT_CONTINUE,
	ICON_SLOT_SERIES,
	ICON_SLOT_AUTHORS,
	ICON_SLOT_GENRES,
	ICON_SLOT_FINISHED,
	ICON_SLOT_VIEW_GRID,
	ICON_SLOT_VIEW_LIST,
	ICON_SLOT_COUNT,
} icon_slot_t;

int iconstyle_pack_count(void);
const char *iconstyle_pack_name(int pack);
int iconstyle_get_pack(void);
void iconstyle_set_pack(int pack);

// The drawing for `slot` in the set in use.
const lv_image_dsc_t *iconstyle_art(icon_slot_t slot);

// Puts the art for `slot` on `icon` and keeps it up to date when the set is
// changed. For an icon whose picture changes while the page is up.
void iconstyle_set_art(lv_obj_t *icon, icon_slot_t slot);

void iconstyle_init(void);

// Puts the current look on `icon` (an image) and remembers it, so that later
// changes reach it too. An icon showing the picture of one of the sets is
// switched to the same slot's picture in the set in use. Safe to call again
// for the same icon.
void iconstyle_apply(lv_obj_t *icon);

iconstyle_mode_t iconstyle_get_mode(void);
void iconstyle_set_mode(iconstyle_mode_t mode);

// Each of these is a slider position, 0 .. STEPS - 1.
int iconstyle_get_hue_step(void);
void iconstyle_set_hue_step(int step);
int iconstyle_get_tint_step(void);
void iconstyle_set_tint_step(int step);
int iconstyle_get_size_step(void);
void iconstyle_set_size_step(int step);
int iconstyle_get_bright_step(void);
void iconstyle_set_bright_step(int step);

// The step setters change the look at once but only keep it in memory, so a
// slider being dragged does not rewrite the config on every move. Call this
// when the finger lifts.
void iconstyle_save(void);

void iconstyle_reset(void);

#endif // ICONSTYLE_H
