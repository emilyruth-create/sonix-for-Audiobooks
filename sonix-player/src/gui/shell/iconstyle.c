#include "iconstyle.h"

#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"

#define MAX_ICONS 96
#define DEFAULT_TINT_STEP 8   // 100%
#define DEFAULT_SIZE_STEP 3   // 100%
#define DEFAULT_BRIGHT_STEP 6 // 100%
#define DEFAULT_HUE_STEP 16   // 240 degrees, a blue

static lv_obj_t *icons[MAX_ICONS];
static int icon_count;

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
		style_one(icons[i]);
	}
}

static void load(void) {
	if (loaded) {
		return;
	}
	loaded = true;
	mode = (iconstyle_mode_t)clamp((int)config_get_int("ui", "icon_mode", ICONSTYLE_ORIGINAL), 4);
	hue_step = clamp((int)config_get_int("ui", "icon_hue", DEFAULT_HUE_STEP), ICONSTYLE_HUE_STEPS);
	tint_step = clamp((int)config_get_int("ui", "icon_tint", DEFAULT_TINT_STEP), ICONSTYLE_TINT_STEPS);
	size_step = clamp((int)config_get_int("ui", "icon_size", DEFAULT_SIZE_STEP), ICONSTYLE_SIZE_STEPS);
	bright_step = clamp((int)config_get_int("ui", "icon_bright", DEFAULT_BRIGHT_STEP), ICONSTYLE_BRIGHT_STEPS);
}

void iconstyle_save(void) {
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
	bool known = false;
	for (int i = 0; i < icon_count; i++) {
		if (icons[i] == icon) {
			known = true;
			break;
		}
	}
	if (!known && icon_count < MAX_ICONS) {
		icons[icon_count++] = icon;
	}
	style_one(icon);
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
	mode = ICONSTYLE_ORIGINAL;
	hue_step = DEFAULT_HUE_STEP;
	tint_step = DEFAULT_TINT_STEP;
	size_step = DEFAULT_SIZE_STEP;
	bright_step = DEFAULT_BRIGHT_STEP;
	iconstyle_save();
	restyle_all();
}
