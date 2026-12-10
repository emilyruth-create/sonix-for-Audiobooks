#include "iconstylepage.h"

#include <stdint.h>
#include <stdio.h>

#include "src/gui/shell/celestial_icons.h"
#include "src/gui/shell/iconstyle.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"

// Appearance > Icons: the colour, tint strength, size and brightness of every
// icon the player draws. Four sample icons at the top show the result while a
// slider is dragged.

lv_obj_t *iconstylepage_screen;

static lv_obj_t *pack_pill[8];
static lv_obj_t *mode_pill[4];
static lv_obj_t *hue_slider, *hue_val;
static lv_obj_t *tint_slider, *tint_val;
static lv_obj_t *size_slider, *size_val;
static lv_obj_t *bright_slider, *bright_val;

static void refresh_values(void) {
	char buf[16];
	iconstyle_mode_t mode = iconstyle_get_mode();
	for (int i = 0; i < iconstyle_pack_count() && i < 8; i++) {
		settingsrow_pill_active(pack_pill[i], iconstyle_get_pack() == i);
	}
	for (int i = 0; i < 4; i++) {
		settingsrow_pill_active(mode_pill[i], (int)mode == i);
	}
	snprintf(buf, sizeof(buf), "%d\xC2\xB0", iconstyle_get_hue_step() * 15);
	lv_label_set_text(hue_val, buf);
	snprintf(buf, sizeof(buf), "%d%%", 20 + iconstyle_get_tint_step() * 10);
	lv_label_set_text(tint_val, buf);
	snprintf(buf, sizeof(buf), "%d%%", 70 + iconstyle_get_size_step() * 10);
	lv_label_set_text(size_val, buf);
	snprintf(buf, sizeof(buf), "%d%%", 40 + iconstyle_get_bright_step() * 10);
	lv_label_set_text(bright_val, buf);
}

static void sync_sliders(void) {
	lv_slider_set_value(hue_slider, iconstyle_get_hue_step(), LV_ANIM_OFF);
	lv_slider_set_value(tint_slider, iconstyle_get_tint_step(), LV_ANIM_OFF);
	lv_slider_set_value(size_slider, iconstyle_get_size_step(), LV_ANIM_OFF);
	lv_slider_set_value(bright_slider, iconstyle_get_bright_step(), LV_ANIM_OFF);
	refresh_values();
}

static void pack_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	iconstyle_set_pack((int)(intptr_t)lv_event_get_user_data(e));
	refresh_values();
}

static void mode_cb(lv_event_t *e) {
	if (switcher_back_drag_active()) {
		return;
	}
	iconstyle_set_mode((iconstyle_mode_t)(intptr_t)lv_event_get_user_data(e));
	refresh_values();
}

static void hue_cb(lv_event_t *e) {
	(void)e;
	iconstyle_set_hue_step((int)lv_slider_get_value(hue_slider));
	// Moving the hue is asking for the custom colour.
	if (iconstyle_get_mode() != ICONSTYLE_CUSTOM) {
		iconstyle_set_mode(ICONSTYLE_CUSTOM);
	}
	refresh_values();
}

static void tint_cb(lv_event_t *e) {
	(void)e;
	iconstyle_set_tint_step((int)lv_slider_get_value(tint_slider));
	refresh_values();
}

static void size_cb(lv_event_t *e) {
	(void)e;
	iconstyle_set_size_step((int)lv_slider_get_value(size_slider));
	refresh_values();
}

static void bright_cb(lv_event_t *e) {
	(void)e;
	iconstyle_set_bright_step((int)lv_slider_get_value(bright_slider));
	refresh_values();
}

static void released_cb(lv_event_t *e) {
	(void)e;
	iconstyle_save();
}

static void reset_cb(lv_event_t *e) {
	(void)e;
	iconstyle_reset();
	sync_sliders();
}

void iconstylepage_init(gui_config_t *cfg) {
	lv_obj_t *container = settingsrow_page(iconstylepage_screen, cfg, "Icons");

	// A few sample icons that follow every change below.
	lv_obj_t *samples = lv_obj_create(container);
	lv_obj_remove_style_all(samples);
	lv_obj_set_size(samples, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(samples, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(samples, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_ver(samples, 8, 0);
	lv_obj_set_scrollable(samples, false);
	lv_obj_set_style_min_height(samples, 150, 0);
	const lv_image_dsc_t *const sample_icons[] = {&icon_cel_books, &icon_cel_series, &icon_cel_genres, &icon_cel_settings};
	for (int i = 0; i < 4; i++) {
		lv_obj_t *icon = lv_image_create(samples);
		lv_image_set_src(icon, sample_icons[i]);
		iconstyle_apply(icon);
	}

	settingsrow_heading(container, "Icon set");
	lv_obj_t *pack_pills;
	settingsrow_pills(container, "Icon art", &pack_pills);
	for (int i = 0; i < iconstyle_pack_count() && i < 8; i++) {
		pack_pill[i] = settingsrow_pill(pack_pills, iconstyle_pack_name(i), i, pack_cb);
	}

	settingsrow_heading(container, "Colour");
	lv_obj_t *mode_pills;
	settingsrow_pills(container, "Icon colour", &mode_pills);
	mode_pill[ICONSTYLE_ORIGINAL] = settingsrow_pill(mode_pills, "Original", ICONSTYLE_ORIGINAL, mode_cb);
	mode_pill[ICONSTYLE_ACCENT] = settingsrow_pill(mode_pills, "Accent", ICONSTYLE_ACCENT, mode_cb);
	mode_pill[ICONSTYLE_TEXT] = settingsrow_pill(mode_pills, "Text", ICONSTYLE_TEXT, mode_cb);
	mode_pill[ICONSTYLE_CUSTOM] = settingsrow_pill(mode_pills, "Custom", ICONSTYLE_CUSTOM, mode_cb);

	settingsrow_slider(container, "Custom hue", ICONSTYLE_HUE_STEPS, &hue_val, &hue_slider, hue_cb);
	lv_obj_add_event_cb(hue_slider, released_cb, LV_EVENT_RELEASED, NULL);
	settingsrow_slider(container, "Tint strength", ICONSTYLE_TINT_STEPS, &tint_val, &tint_slider, tint_cb);
	lv_obj_add_event_cb(tint_slider, released_cb, LV_EVENT_RELEASED, NULL);

	settingsrow_heading(container, "Size and brightness");
	settingsrow_slider(container, "Icon size", ICONSTYLE_SIZE_STEPS, &size_val, &size_slider, size_cb);
	lv_obj_add_event_cb(size_slider, released_cb, LV_EVENT_RELEASED, NULL);
	settingsrow_slider(container, "Brightness", ICONSTYLE_BRIGHT_STEPS, &bright_val, &bright_slider, bright_cb);
	lv_obj_add_event_cb(bright_slider, released_cb, LV_EVENT_RELEASED, NULL);

	settingsrow_action(container, "Reset icons", reset_cb, NULL);

	sync_sliders();
	theme_register_refresh(refresh_values);
}
