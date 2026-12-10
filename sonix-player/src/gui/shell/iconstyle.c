#include "iconstyle.h"

#include "src/gui/shell/celestial_icons.h"
#include "src/gui/shell/iconset_flat.h"
#include "src/gui/shell/iconset_line.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"

#define MAX_ICONS 96
#define DEFAULT_TINT_STEP 8   // 100%
#define DEFAULT_SIZE_STEP 3   // 100%
#define DEFAULT_BRIGHT_STEP 6 // 100%
#define DEFAULT_HUE_STEP 16   // 240 degrees, a blue

static lv_obj_t *icons[MAX_ICONS];
static int icon_slot[MAX_ICONS]; // which slot's art it shows, or -1
static int icon_count;

// ---------------------------------------------------------------------------
// The sets
// ---------------------------------------------------------------------------

typedef struct {
	const char *name;
	const lv_image_dsc_t *art[ICON_SLOT_COUNT];
} icon_pack_t;

static const icon_pack_t PACKS[] = {
	{"Celestial",
	 {[ICON_SLOT_BOOKS] = &icon_cel_books, [ICON_SLOT_MORE] = &icon_cel_more, [ICON_SLOT_SETTINGS] = &icon_cel_settings,
	  [ICON_SLOT_LIBRARY] = &icon_cel_library, [ICON_SLOT_CONTINUE] = &icon_cel_continue, [ICON_SLOT_SERIES] = &icon_cel_series,
	  [ICON_SLOT_AUTHORS] = &icon_cel_authors, [ICON_SLOT_GENRES] = &icon_cel_genres, [ICON_SLOT_FINISHED] = &icon_cel_finished,
	  [ICON_SLOT_VIEW_GRID] = &icon_cel_view_grid, [ICON_SLOT_VIEW_LIST] = &icon_cel_view_list}},
	{"Line",
	 {[ICON_SLOT_BOOKS] = &icon_line_books, [ICON_SLOT_MORE] = &icon_line_more, [ICON_SLOT_SETTINGS] = &icon_line_settings, [ICON_SLOT_LIBRARY] = &icon_line_library, [ICON_SLOT_CONTINUE] = &icon_line_continue, [ICON_SLOT_SERIES] = &icon_line_series, [ICON_SLOT_AUTHORS] = &icon_line_authors, [ICON_SLOT_GENRES] = &icon_line_genres, [ICON_SLOT_FINISHED] = &icon_line_finished, [ICON_SLOT_VIEW_GRID] = &icon_line_view_grid, [ICON_SLOT_VIEW_LIST] = &icon_line_view_list}},
	{"Flat",
	 {[ICON_SLOT_BOOKS] = &icon_flat_books, [ICON_SLOT_MORE] = &icon_flat_more, [ICON_SLOT_SETTINGS] = &icon_flat_settings, [ICON_SLOT_LIBRARY] = &icon_flat_library, [ICON_SLOT_CONTINUE] = &icon_flat_continue, [ICON_SLOT_SERIES] = &icon_flat_series, [ICON_SLOT_AUTHORS] = &icon_flat_authors, [ICON_SLOT_GENRES] = &icon_flat_genres, [ICON_SLOT_FINISHED] = &icon_flat_finished, [ICON_SLOT_VIEW_GRID] = &icon_flat_view_grid, [ICON_SLOT_VIEW_LIST] = &icon_flat_view_list}},
	{"Classic",
	 {[ICON_SLOT_BOOKS] = &icon_menu_audiobooks, [ICON_SLOT_MORE] = &icon_menu_more, [ICON_SLOT_SETTINGS] = &icon_menu_settings,
	  [ICON_SLOT_LIBRARY] = &icon_menu_audiobook_library, [ICON_SLOT_CONTINUE] = &icon_menu_audiobook_continue, [ICON_SLOT_SERIES] = &icon_menu_audiobook_series,
	  [ICON_SLOT_AUTHORS] = &icon_menu_audiobook_author, [ICON_SLOT_GENRES] = &icon_menu_genre, [ICON_SLOT_FINISHED] = &icon_book_finished,
	  [ICON_SLOT_VIEW_GRID] = &icon_menu_all, [ICON_SLOT_VIEW_LIST] = &icon_list_queue}},
};
#define PACK_COUNT ((int)(sizeof(PACKS) / sizeof(PACKS[0])))

static int pack;

int iconstyle_pack_count(void) { return PACK_COUNT; }
const char *iconstyle_pack_name(int p) { return p >= 0 && p < PACK_COUNT ? PACKS[p].name : ""; }

// Which slot a picture belongs to, in any set; -1 for a picture that is in none.
static int slot_of(const void *src) {
	if (!src) {
		return -1;
	}
	for (int p = 0; p < PACK_COUNT; p++) {
		for (int slot = 0; slot < ICON_SLOT_COUNT; slot++) {
			if (PACKS[p].art[slot] == src) {
				return slot;
			}
		}
	}
	return -1;
}

const lv_image_dsc_t *iconstyle_art(icon_slot_t slot) {
	if (slot < 0 || slot >= ICON_SLOT_COUNT) {
		return NULL;
	}
	return PACKS[pack].art[slot];
}

static iconstyle_mode_t mode;
static int hue_step = DEFAULT_HUE_STEP;
static int tint_step = DEFAULT_TINT_STEP;
static int size_step = DEFAULT_SIZE_STEP;
static int bright_step = DEFAULT_BRIGHT_STEP;
static bool loaded;

static int clamp(int v, int steps) {
	return v < 0 ? 0 : v >= steps ? steps - 1 : v;
}

static void style_one(lv_obj_t *icon) {
	if (mode == ICONSTYLE_ORIGINAL) {
		lv_obj_set_style_image_recolor_opa(icon, LV_OPA_TRANSP, 0);
	} else {
		lv_color_t colour;
		switch (mode) {
		case ICONSTYLE_ACCENT:
			colour = theme()->accent;
			break;
		case ICONSTYLE_TEXT:
			colour = theme()->text_primary;
			break;
		default:
			colour = lv_color_hsv_to_rgb((uint16_t)(hue_step * 15), 70, 100);
			break;
		}
		int tint_pct = 20 + tint_step * 10;
		lv_obj_set_style_image_recolor(icon, colour, 0);
		lv_obj_set_style_image_recolor_opa(icon, (lv_opa_t)(tint_pct * 255 / 100), 0);
	}
	int bright_pct = 40 + bright_step * 10;
	lv_obj_set_style_image_opa(icon, (lv_opa_t)(bright_pct * 255 / 100), 0);
	int size_pct = 70 + size_step * 10;
	lv_image_set_scale(icon, (uint32_t)(256 * size_pct / 100));
}

static void restyle_all(void) {
	for (int i = 0; i < icon_count; i++) {
		if (icon_slot[i] >= 0) {
			lv_image_set_src(icons[i], PACKS[pack].art[icon_slot[i]]);
		}
		style_one(icons[i]);
	}
}

static void load(void) {
	if (loaded) {
		return;
	}
	loaded = true;
	pack = clamp((int)config_get_int("ui", "icon_pack", 0), PACK_COUNT);
	mode = (iconstyle_mode_t)clamp((int)config_get_int("ui", "icon_mode", ICONSTYLE_ORIGINAL), 4);
	hue_step = clamp((int)config_get_int("ui", "icon_hue", DEFAULT_HUE_STEP), ICONSTYLE_HUE_STEPS);
	tint_step = clamp((int)config_get_int("ui", "icon_tint", DEFAULT_TINT_STEP), ICONSTYLE_TINT_STEPS);
	size_step = clamp((int)config_get_int("ui", "icon_size", DEFAULT_SIZE_STEP), ICONSTYLE_SIZE_STEPS);
	bright_step = clamp((int)config_get_int("ui", "icon_bright", DEFAULT_BRIGHT_STEP), ICONSTYLE_BRIGHT_STEPS);
}

void iconstyle_save(void) {
	config_set_int("ui", "icon_pack", pack);
	config_set_int("ui", "icon_mode", mode);
	config_set_int("ui", "icon_hue", hue_step);
	config_set_int("ui", "icon_tint", tint_step);
	config_set_int("ui", "icon_size", size_step);
	config_set_int("ui", "icon_bright", bright_step);
	config_save();
}

void iconstyle_init(void) {
	load();
	// The accent changes with the theme, and an accent-tinted icon follows it.
	theme_register_refresh(restyle_all);
}

void iconstyle_apply(lv_obj_t *icon) {
	if (!icon) {
		return;
	}
	load();
	int at = -1;
	for (int i = 0; i < icon_count; i++) {
		if (icons[i] == icon) {
			at = i;
			break;
		}
	}
	if (at < 0 && icon_count < MAX_ICONS) {
		at = icon_count++;
		icons[at] = icon;
		icon_slot[at] = slot_of(lv_image_get_src(icon));
	}
	if (at >= 0 && icon_slot[at] >= 0) {
		lv_image_set_src(icon, PACKS[pack].art[icon_slot[at]]);
	}
	style_one(icon);
}

void iconstyle_set_art(lv_obj_t *icon, icon_slot_t slot) {
	if (!icon) {
		return;
	}
	load();
	int at = -1;
	for (int i = 0; i < icon_count; i++) {
		if (icons[i] == icon) {
			at = i;
			break;
		}
	}
	if (at < 0 && icon_count < MAX_ICONS) {
		at = icon_count++;
		icons[at] = icon;
	}
	if (at >= 0) {
		icon_slot[at] = slot;
	}
	lv_image_set_src(icon, PACKS[pack].art[slot]);
	style_one(icon);
}

int iconstyle_get_pack(void) {
	load();
	return pack;
}

void iconstyle_set_pack(int p) {
	load();
	pack = clamp(p, PACK_COUNT);
	iconstyle_save();
	restyle_all();
}

iconstyle_mode_t iconstyle_get_mode(void) {
	load();
	return mode;
}

void iconstyle_set_mode(iconstyle_mode_t m) {
	load();
	mode = m;
	iconstyle_save();
	restyle_all();
}

#define STEP_ACCESSORS(name, var, steps)                  \
	int iconstyle_get_##name##_step(void) {               \
		load();                                           \
		return var;                                       \
	}                                                     \
	void iconstyle_set_##name##_step(int step) {          \
		load();                                           \
		var = clamp(step, steps);                         \
		restyle_all();                                    \
	}

STEP_ACCESSORS(hue, hue_step, ICONSTYLE_HUE_STEPS)
STEP_ACCESSORS(tint, tint_step, ICONSTYLE_TINT_STEPS)
STEP_ACCESSORS(size, size_step, ICONSTYLE_SIZE_STEPS)
STEP_ACCESSORS(bright, bright_step, ICONSTYLE_BRIGHT_STEPS)

void iconstyle_reset(void) {
	load();
	pack = 0;
	mode = ICONSTYLE_ORIGINAL;
	hue_step = DEFAULT_HUE_STEP;
	tint_step = DEFAULT_TINT_STEP;
	size_step = DEFAULT_SIZE_STEP;
	bright_step = DEFAULT_BRIGHT_STEP;
	iconstyle_save();
	restyle_all();
}
