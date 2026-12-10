#include "main_menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/library/audiobooks.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/settings/settings.h"
#include "src/gui/shell/celestial_icons.h"
#include "src/gui/shell/iconstyle.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/library/audiobookdb.h"
#include "src/system/playback/audiobook.h"
#include "src/system/playback/device_state.h"

// The home screen of an audiobook player: one big card that carries on with
// the book being listened to, a bar into the books, and More and Settings.
// The colours, the card surfaces and the wallpaper all come from the theme
// (Settings > Appearance), so every theme and wallpaper picked there shows here.
//
// The other apps are not gone: More holds them.

lv_obj_t *main_menu_screen;

#define CARD_RADIUS 26
#define GAP 14
#define BAR_HEIGHT 96
#define SMALL_HEIGHT 112
#define REFRESH_MS 2000
#define COVER_POLL_MS 150

static gui_config_t *home_cfg;

static lv_obj_t *card;
static lv_obj_t *card_cover;
static lv_obj_t *card_cover_glyph;
static int cover_px; // the side of the square the artwork is drawn in
static lv_obj_t *card_kicker;
static lv_obj_t *card_title;
static lv_obj_t *card_author;
static lv_obj_t *card_left;
static lv_obj_t *card_track;
static lv_obj_t *card_fill;
static lv_obj_t *card_play;

static char shown_book[512];
static cover_image_t cover_image;
static bool cover_held;
static bool cover_waiting;
static lv_timer_t *cover_timer;
static lv_timer_t *refresh_timer;

// ---------------------------------------------------------------------------
// the Continue card
// ---------------------------------------------------------------------------

static void format_left(char *out, size_t size, double seconds) {
	int minutes = (int)(seconds / 60.0 + 0.5);
	if (minutes >= 60) {
		snprintf(out, size, "%dh %02dm %s", minutes / 60, minutes % 60, tr("home_left"));
	} else {
		snprintf(out, size, "%dm %s", minutes < 1 ? 1 : minutes, tr("home_left"));
	}
}

static void drop_cover(void) {
	coverloader_release(COVERLOADER_HOME_CARD);
	if (cover_held) {
		lv_image_set_src(card_cover, NULL);
		cover_free(&cover_image);
		cover_held = false;
	}
	cover_waiting = false;
	lv_obj_set_hidden(card_cover_glyph, false);
}

static void cover_timer_cb(lv_timer_t *timer) {
	if (!cover_waiting) {
		lv_timer_pause(timer);
		return;
	}
	bool finished = false;
	cover_image_t image;
	if (coverloader_take(COVERLOADER_HOME_CARD, &image, &finished)) {
		cover_image = image;
		cover_held = true;
		cover_waiting = false;
		lv_image_set_src(card_cover, &cover_image.dsc);
		lv_obj_set_hidden(card_cover_glyph, true);
		lv_timer_pause(timer);
	} else if (finished) {
		cover_waiting = false; // no jacket: the glyph stays
		lv_timer_pause(timer);
	}
}

// The book to carry on with: the one loaded in the player, or else the one
// listened to last that is not finished.
static bool row_cb(const char *name, const char *path, void *user) {
	(void)name;
	snprintf(user, 512, "%s", path ? path : "");
	return false;
}

static bool pick_book(char *book, size_t size, char *file, size_t file_size) {
	file[0] = '\0';
	if (audiobook_current_book(book, size, file, file_size) && book[0]) {
		return true;
	}
	book[0] = '\0';
	audiobookdb_index_t *ix = audiobookdb_index_open(AUDIOBOOK_LIST_CONTINUE, NULL, AUDIOBOOK_ORDER_PLAYED, true);
	if (ix) {
		char first[512] = "";
		audiobookdb_index_window(ix, 0, 1, row_cb, first);
		audiobookdb_index_close(ix);
		snprintf(book, size, "%s", first);
	}
	return book[0] != '\0';
}

static void card_refresh(void) {
	char book[512];
	char file[512];
	bool have = gui_card_available() && pick_book(book, sizeof(book), file, sizeof(file));
	lv_obj_set_style_text_color(card_kicker, theme()->accent, 0);

	if (!have) {
		if (shown_book[0]) {
			drop_cover();
		}
		shown_book[0] = '\0';
		lv_label_set_text(card_kicker, tr("home_start"));
		lv_label_set_text(card_title, tr("home_pick_book"));
		lv_label_set_text(card_author, "");
		lv_label_set_text(card_left, "");
		lv_label_set_text(card_track, "");
		lv_obj_set_width(card_fill, 0);
		return;
	}

	if (strcmp(book, shown_book) != 0) {
		drop_cover();
		snprintf(shown_book, sizeof(shown_book), "%s", book);
		char first[512];
		coverloader_request(COVERLOADER_HOME_CARD, audiobooks_cover_source(book, first, sizeof(first)), cover_px);
		cover_waiting = true;
		lv_timer_resume(cover_timer);
	}

	char title[256] = "";
	char author[256] = "";
	audiobookdb_book_info(book, title, sizeof(title), author, sizeof(author), NULL);
	if (!title[0]) {
		const char *slash = strrchr(book, '/');
		snprintf(title, sizeof(title), "%s", slash ? slash + 1 : book);
	}
	lv_obj_set_style_text_color(card_kicker, theme()->accent, 0);
	lv_label_set_text(card_kicker, tr("home_continue"));
	lv_label_set_text(card_title, title);
	lv_label_set_text(card_author, author);

	// Where it stands: the live position when this book is the one loaded,
	// else where it was left.
	double total = 0, heard = 0;
	bool known;
	if (file[0]) {
		device_state_t state;
		device_state_get(&state);
		double at = strcmp(state.current_file, file) == 0 ? state.progress_current_secs : 0;
		known = audiobookdb_book_progress(book, file, at, &total, &heard);
	} else {
		known = audiobookdb_book_progress_saved(book, &total, &heard);
	}

	if (known && total > 0) {
		char left[64];
		format_left(left, sizeof(left), total - heard);
		lv_label_set_text(card_left, left);
		lv_label_set_text_fmt(card_track, "%d%%", (int)(heard * 100.0 / total));
		int track_w = lv_obj_get_width(lv_obj_get_parent(card_fill));
		lv_obj_set_width(card_fill, (int)(track_w * (heard / total)));
	} else {
		lv_label_set_text(card_left, tr("home_measuring"));
		lv_label_set_text(card_track, "");
		lv_obj_set_width(card_fill, 0);
	}
}

static void card_clicked_cb(lv_event_t *e) {
	(void)e;
	if (shown_book[0]) {
		audiobooks_resume(shown_book);
	} else {
		switch_screen(audiobooks_screen);
	}
}

static void refresh_timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (lv_screen_active() == main_menu_screen) {
		card_refresh();
	}
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	lv_obj_update_layout(card);
	card_refresh();
	lv_timer_resume(refresh_timer);
}

static void unloaded_cb(lv_event_t *e) {
	(void)e;
	lv_timer_pause(refresh_timer);
}

// ---------------------------------------------------------------------------
// building
// ---------------------------------------------------------------------------

// A card in the theme's own card style, so the surface, border and corner
// choices from Appearance apply to it like to every other page.
static void glass(lv_obj_t *obj, lv_opa_t opa) {
	(void)opa;
	lv_obj_add_style(obj, &theme_style_card, 0);
	lv_obj_add_style(obj, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_shadow_width(obj, 0, 0);
	lv_obj_set_scrollable(obj, false);
}

// colour: 0 = the theme's text, 1 = its dimmer text. An accent label is
// coloured at refresh time, from the accent in force.
static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, int colour) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_add_style(label, colour == 1 ? &theme_style_text_dim : &theme_style_text, 0);
	lv_label_set_text(label, "");
	return label;
}

static lv_obj_t *small_button(lv_obj_t *parent, const lv_image_dsc_t *icon, const char *label_key, lv_obj_t **target) {
	lv_obj_t *button = lv_btn_create(parent);
	glass(button, LV_OPA_70);
	lv_obj_set_flex_grow(button, 1);
	lv_obj_set_height(button, SMALL_HEIGHT);
	lv_obj_set_flex_flow(button, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(button, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(button, 6, 0);
	lv_obj_t *image = lv_image_create(button);
	lv_image_set_src(image, icon);
	iconstyle_apply(image);
	lv_obj_t *label = text(button, &font_ui_22, 0);
	lv_label_set_text(label, tr(label_key));
	lv_obj_add_event_cb(button, switch_screen_cb, LV_EVENT_CLICKED, *target);
	return button;
}

static void build(gui_config_t *cfg) {
	int w = (int)cfg->screen_width;
	int h = (int)cfg->screen_height;
	lv_obj_t *s = main_menu_screen;
	lv_obj_add_style(s, &theme_style_screen, 0);
	lv_obj_set_scrollable(s, false);

	int top = cfg->padding + cfg->top_bar_height + 6;
	int inner = w - 2 * cfg->padding;
	int card_h = h - top - cfg->padding - BAR_HEIGHT - SMALL_HEIGHT - 2 * GAP;

	// --- the Continue card
	card = lv_btn_create(s);
	glass(card, LV_OPA_80);
	lv_obj_set_size(card, inner, card_h);
	lv_obj_set_pos(card, cfg->padding, top);
	lv_obj_set_style_pad_all(card, 20, 0);
	lv_obj_add_event_cb(card, card_clicked_cb, LV_EVENT_CLICKED, NULL);

	// From the top: the cover filling whatever is left, then the title and author, then the time left and the bar and play button that sit
	// at the very bottom.
	int content_w = inner - 40;
	int content_h = card_h - 40;
	int play_size = 84;
	int title_lh = lv_font_get_line_height(&font_ui_28);
	int author_lh = lv_font_get_line_height(&font_ui_22);
	int info_h = 2 * title_lh + author_lh + 4;
	int bottom_h = play_size + 14;
	int cover_top = 0;
	int cover_h = content_h - cover_top - info_h - bottom_h - 12;
	if (cover_h < 120) {
		cover_h = 120;
	}
	cover_px = cover_h < content_w ? cover_h : content_w;

	lv_obj_t *frame = lv_obj_create(card);
	lv_obj_remove_style_all(frame);
	lv_obj_set_size(frame, content_w, cover_h);
	lv_obj_align(frame, LV_ALIGN_TOP_LEFT, 0, cover_top);
	lv_obj_set_style_radius(frame, 18, 0);
	lv_obj_set_style_clip_corner(frame, true, 0);
	lv_obj_add_style(frame, &theme_style_panel, 0);
	lv_obj_set_clickable(frame, false);
	card_cover_glyph = lv_image_create(frame);
	lv_image_set_src(card_cover_glyph, &icon_cel_books);
	iconstyle_apply(card_cover_glyph);
	lv_obj_center(card_cover_glyph);
	card_cover = lv_image_create(frame);
	lv_obj_set_size(card_cover, cover_px, cover_px);
	lv_image_set_inner_align(card_cover, LV_IMAGE_ALIGN_CENTER);
	lv_obj_center(card_cover);

	// "Continue listening", as a small tag on the corner of the cover so the
	// cover can have the whole top of the card.
	card_kicker = text(card, &font_ui_20, 0);
	lv_obj_add_style(card_kicker, &theme_style_panel, 0);
	lv_obj_set_style_radius(card_kicker, 12, 0);
	lv_obj_set_style_pad_hor(card_kicker, 12, 0);
	lv_obj_set_style_pad_ver(card_kicker, 4, 0);
	lv_obj_align(card_kicker, LV_ALIGN_TOP_LEFT, 10, 10);

	// Title over author, bottom-anchored just above the bar and play button.
	lv_obj_t *info = lv_obj_create(card);
	lv_obj_remove_style_all(info);
	lv_obj_set_size(info, content_w, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(info, 2, 0);
	lv_obj_set_scrollable(info, false);
	lv_obj_set_clickable(info, false);
	lv_obj_align(info, LV_ALIGN_BOTTOM_LEFT, 0, -bottom_h);
	card_title = text(info, &font_ui_28, 0);
	lv_obj_set_width(card_title, content_w);
	lv_label_set_long_mode(card_title, LV_LABEL_LONG_DOT);
	lv_obj_set_style_max_height(card_title, 2 * title_lh, 0);
	card_author = text(info, &font_ui_22, 1);
	lv_obj_set_width(card_author, content_w);
	lv_label_set_long_mode(card_author, LV_LABEL_LONG_DOT);
	lv_obj_set_style_max_height(card_author, author_lh, 0);

	// Time left in the whole book, over a thin glowing bar.
	card_left = text(card, &font_ui_32, 0);
	lv_obj_align(card_left, LV_ALIGN_BOTTOM_LEFT, 0, -36);
	card_track = text(card, &font_ui_20, 1);
	lv_obj_align(card_track, LV_ALIGN_BOTTOM_RIGHT, -104, -40);

	lv_obj_t *track = lv_obj_create(card);
	lv_obj_remove_style_all(track);
	lv_obj_set_size(track, inner - 40 - 100, 8);
	lv_obj_align(track, LV_ALIGN_BOTTOM_LEFT, 0, -8);
	lv_obj_set_style_radius(track, 4, 0);
	lv_obj_add_style(track, &theme_style_slider_track, 0);
	lv_obj_set_clickable(track, false);
	card_fill = lv_obj_create(track);
	lv_obj_remove_style_all(card_fill);
	lv_obj_set_size(card_fill, 0, 8);
	lv_obj_set_style_radius(card_fill, 4, 0);
	lv_obj_add_style(card_fill, &theme_style_accent_bg, 0);
	lv_obj_set_clickable(card_fill, false);

	card_play = lv_obj_create(card);
	lv_obj_remove_style_all(card_play);
	lv_obj_set_size(card_play, 84, 84);
	lv_obj_align(card_play, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
	lv_obj_set_style_radius(card_play, LV_RADIUS_CIRCLE, 0);
	lv_obj_add_style(card_play, &theme_style_accent_bg, 0);
	lv_obj_set_clickable(card_play, false);
	lv_obj_t *play = lv_image_create(card_play);
	lv_image_set_src(play, &icon_play);
	lv_obj_set_style_image_recolor(play, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(play, LV_OPA_COVER, 0);
	lv_obj_align(play, LV_ALIGN_CENTER, 3, 0);

	// --- My books
	lv_obj_t *bar = lv_btn_create(s);
	glass(bar, LV_OPA_70);
	lv_obj_set_size(bar, inner, BAR_HEIGHT);
	lv_obj_set_pos(bar, cfg->padding, top + card_h + GAP);
	lv_obj_set_style_pad_hor(bar, 18, 0);
	lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(bar, 16, 0);
	lv_obj_add_event_cb(bar, switch_screen_cb, LV_EVENT_CLICKED, audiobooks_screen);
	lv_obj_t *bar_icon = lv_image_create(bar);
	lv_image_set_src(bar_icon, &icon_cel_books);
	iconstyle_apply(bar_icon);
	lv_obj_t *bar_label = text(bar, &font_ui_28, 0);
	lv_label_set_text(bar_label, tr("home_my_books"));
	lv_obj_set_flex_grow(bar_label, 1);
	lv_obj_t *chev = lv_image_create(bar);
	lv_image_set_src(chev, &icon_chevron_right);
	lv_obj_add_style(chev, &theme_style_icon, 0);

	// --- More apps and Settings
	lv_obj_t *row = lv_obj_create(s);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, inner, SMALL_HEIGHT);
	lv_obj_set_pos(row, cfg->padding, top + card_h + GAP + BAR_HEIGHT + GAP);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(row, GAP, 0);
	lv_obj_set_scrollable(row, false);
	small_button(row, &icon_cel_more, "home_more_apps", &morepage_screen);
	small_button(row, &icon_cel_settings, "settings", &settings_screen);

	cover_timer = lv_timer_create(cover_timer_cb, COVER_POLL_MS, NULL);
	lv_timer_pause(cover_timer);
	refresh_timer = lv_timer_create(refresh_timer_cb, REFRESH_MS, NULL);
	lv_timer_pause(refresh_timer);
	lv_obj_add_event_cb(s, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(s, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

void main_menu_init(gui_config_t *cfg) {
	home_cfg = cfg;
	build(cfg);
}
