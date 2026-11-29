#include "gridpage.h"

#include <stdlib.h>
#include <string.h>

#include "lvgl/lvgl.h"
#include "lvgl/src/misc/lv_text_private.h"

#include "src/gui/library/stats_icon.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/device/usb.h"

#define GRID_GAP 14
#define TILE_RADIUS 12 // Adwaita card radius
#define SIMPLE_DARK_TILE_RADIUS 24
#define SIMPLE_DARK_SUBMENU_ICON_HEIGHT 86
#define TILE_PADDING 8
#define SIMPLE_DARK_SUBMENU_DROP 3

static void unavailable_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active()) {
		return; // this was a swipe across the tile, not a tap on it
	}

	const char *label = lv_event_get_user_data(e);
	char message[160];

	// tr() on the way in as well: what is stored on the tile is the tag, and
	// the message has to name the tile the way the tile does.
	lv_snprintf(message, sizeof(message), tr("grid_not_yet_available"), tr(label));
	gui_notify_popup(message);
}

static void action_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active() || coverflow_drag_active()) {
		return; // a swipe, not a tap
	}

	void (*action)(void) = (void (*)(void))lv_event_get_user_data(e);
	action();
}

// The two children add_tile() puts on every tile, in the order it makes them.
#define TILE_ICON_CHILD 0
#define TILE_LABEL_CHILD 1

static const struct {
	const lv_image_dsc_t *original;
	const lv_image_dsc_t *simple;
} simple_icons[] = {
	{&icon_menu_music, &icon_home_music},
	{&icon_menu_stats, &icon_home_stats},
	{&icon_menu_wireless, &icon_home_wireless},
	{&icon_menu_audiobooks, &icon_home_audiobooks},
	{&icon_menu_more, &icon_home_more},
	{&icon_menu_settings, &icon_home_settings},
	{&icon_menu_all, &icon_simpledark_all_tracks},
	{&icon_menu_album, &icon_simpledark_albums},
	{&icon_menu_artist, &icon_simpledark_artists},
	{&icon_menu_album_artist, &icon_simpledark_album_artists},
	{&icon_menu_genre, &icon_simpledark_genres},
	{&icon_menu_year, &icon_simpledark_years},
	{&icon_menu_favourites, &icon_simpledark_favourites},
	{&icon_menu_most_played, &icon_simpledark_most_played},
	{&icon_menu_playlist, &icon_simpledark_playlists},
	{&icon_menu_explorer, &icon_simpledark_browse},
	{&icon_menu_wifi_settings, &icon_simpledark_wi_fi},
	{&icon_menu_bluetooth, &icon_simpledark_bluetooth},
	{&icon_menu_airplay, &icon_simpledark_airplay},
	{&icon_menu_wifi_transfer, &icon_simpledark_transfer},
	{&icon_menu_sonixlink, &icon_simpledark_sonixlink},
	{&icon_menu_dlna, &icon_simpledark_dlna},
	{&icon_menu_audiobook_library, &icon_simpledark_library},
	{&icon_menu_audiobook_series, &icon_simpledark_series},
	{&icon_menu_audiobook_author, &icon_simpledark_authors},
	{&icon_menu_audiobook_continue, &icon_simpledark_continue},
	{&icon_menu_streaming, &icon_simpledark_streaming},
	{&icon_menu_dac, &icon_simpledark_dac},
	{&icon_menu_books, &icon_simpledark_books},
	{&icon_menu_gearboy, &icon_simpledark_gearboy},
	{&icon_menu_file_explorer, &icon_simpledark_file_manager},
	{&icon_menu_flappy_bird, &icon_simpledark_flappy_bird},
	{&icon_menu_metronome, &icon_simpledark_metronome},
	{&icon_menu_tidal, &icon_simpledark_tidal},
	{&icon_menu_qobuz, &icon_simpledark_qobuz},
	{&icon_menu_radio, &icon_simpledark_radio},
	{&icon_menu_podcast, &icon_simpledark_podcasts},
};

typedef struct gridpage_layout {
	lv_obj_t *grid;
	gui_config_t *cfg;
	int top;
	int columns;
	int rows;
	struct gridpage_layout *next;
} gridpage_layout_t;

static gridpage_layout_t *grid_pages;
static bool grids_are_simple;

static void tile_refresh_icon(lv_obj_t *image, bool simple) {
	const lv_image_dsc_t *art = lv_obj_get_user_data(image);
	if (simple) {
		for (size_t i = 0; i < sizeof(simple_icons) / sizeof(simple_icons[0]); i++) {
			if (simple_icons[i].original == art) {
				art = simple_icons[i].simple;
				break;
			}
		}
	}
	lv_image_set_src(image, art);
}

static int icon_visible_top(const lv_obj_t *image, const lv_image_dsc_t *art) {
	int inset = (lv_obj_get_height(image) - (int)art->header.h) / 2;
	for (uint32_t y = 0; y < art->header.h; y++) {
		const uint8_t *row = art->data + (size_t)y * art->header.stride;
		for (uint32_t x = 0; x < art->header.w; x++) {
			if (row[x * 4 + 3] >= LV_OPA_50) {
				return LV_MAX(0, inset + (int)y);
			}
		}
	}
	return 0;
}

// Match the label renderer's wrapping and baseline. The last visible glyph
// can end above or below the baseline, depending on the localized caption.
static int caption_visible_bottom(lv_obj_t *label) {
	const lv_font_t *font = lv_obj_get_style_text_font(label, 0);
	const char *text = lv_label_get_text(label);
	uint32_t remaining = (uint32_t)strlen(text);
	lv_text_attributes_t attrs = {
		.letter_space = lv_obj_get_style_text_letter_space(label, 0),
		.max_width = lv_obj_get_content_width(label),
	};
	int line_step = font->line_height + lv_obj_get_style_text_line_space(label, 0);
	int baseline = font->line_height - font->base_line;
	int bottom = 0;
	while (remaining && attrs.max_width > 0) {
		uint32_t end = lv_text_get_next_line(text, remaining, font, NULL, &attrs);
		if (!end) {
			break;
		}
		for (uint32_t i = 0; i < end;) {
			uint32_t letter = lv_text_encoded_next(text, &i);
			lv_font_glyph_dsc_t glyph;
			if (lv_font_get_glyph_dsc(font, &glyph, letter, 0) && glyph.box_h && glyph.box_w) {
				bottom = LV_MAX(bottom, baseline - glyph.ofs_y);
			}
		}
		text += end;
		remaining -= end;
		baseline += line_step;
	}
	return bottom;
}

static void balance_tile_content(lv_event_t *e) {
	lv_obj_t *tile = lv_event_get_target(e);
	lv_obj_t *image = lv_obj_get_child(tile, TILE_ICON_CHILD);
	lv_obj_t *label = lv_obj_get_child(tile, TILE_LABEL_CHILD);
	if (!image || !label || lv_obj_get_style_height(image, 0) != SIMPLE_DARK_SUBMENU_ICON_HEIGHT) {
		return;
	}
	const lv_image_dsc_t *art = lv_image_get_src(image);
	if (!art || art->header.cf != LV_COLOR_FORMAT_ARGB8888) {
		return;
	}
	int ink_bottom = caption_visible_bottom(label);
	if (!ink_bottom) {
		return;
	}
	int top_blank = icon_visible_top(image, art);
	int bottom_blank = LV_MAX(0, lv_obj_get_height(label) - ink_bottom);
	int top = TILE_PADDING + LV_MAX(0, bottom_blank - top_blank) + SIMPLE_DARK_SUBMENU_DROP;
	int bottom = TILE_PADDING + LV_MAX(0, top_blank - bottom_blank) - SIMPLE_DARK_SUBMENU_DROP;
	if (lv_obj_get_style_pad_top(tile, 0) != top) {
		lv_obj_set_style_pad_top(tile, top, 0);
	}
	if (lv_obj_get_style_pad_bottom(tile, 0) != bottom) {
		lv_obj_set_style_pad_bottom(tile, bottom, 0);
	}
}

void gridpage_set_tile(lv_obj_t *grid, int index, const lv_image_dsc_t *icon, const char *label) {
	if (!grid || index < 0 || index >= (int)lv_obj_get_child_count(grid)) {
		return;
	}
	lv_obj_t *tile = lv_obj_get_child(grid, index);
	if (!tile) {
		return;
	}
	if (icon) {
		lv_obj_t *image = lv_obj_get_child(tile, TILE_ICON_CHILD);
		lv_obj_set_user_data(image, (void *)icon);
		tile_refresh_icon(image, theme_get_mode() == THEME_MODE_SIMPLE_DARK);
	}
	if (label) {
		lv_label_set_text(lv_obj_get_child(tile, TILE_LABEL_CHILD), tr(label));
	}
}

static void add_tile(lv_obj_t *grid, const grid_entry_t *entry) {
	lv_obj_t *tile = lv_btn_create(grid);
	lv_obj_add_style(tile, &theme_style_card, 0);
	lv_obj_add_style(tile, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_shadow_width(tile, 0, 0);
	lv_obj_set_style_pad_all(tile, TILE_PADDING, 0);

	// Presses bubble up to the grid so a swipe can start on a tile: the whole
	// page has to be draggable, not just the gaps between the tiles.
	lv_obj_set_event_bubble(tile, true);

	lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_gap(tile, 8, 0);
	lv_obj_set_scrollable(tile, false);

	// The tile artwork keeps its own colours, so unlike the interface glyphs it
	// is not run through the theme's recolour.
	lv_obj_t *icon = lv_image_create(tile);
	lv_obj_set_user_data(icon, (void *)entry->icon);

	// The caption wraps rather than running out of the tile: a translated label
	// such as "Album-Interpreten" does not fit on one line. Centred, because a
	// tile is read as a block under its picture.
	lv_obj_t *label = lv_label_create(tile);
	lv_label_set_text(label, tr(entry->label));
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, &font_ui_24_bold, 0);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_event_cb(tile, balance_tile_content, LV_EVENT_LAYOUT_CHANGED, NULL);

	if (entry->target) {
		lv_obj_add_event_cb(tile, switch_screen_cb, LV_EVENT_CLICKED, *entry->target);
	} else if (entry->action) {
		lv_obj_add_event_cb(tile, action_cb, LV_EVENT_CLICKED, (void *)entry->action);
	} else {
		lv_obj_add_event_cb(tile, unavailable_cb, LV_EVENT_CLICKED, (void *)entry->label);
		lv_obj_set_style_opa(icon, LV_OPA_40, 0);
		lv_obj_add_style(label, &theme_style_text_dim, 0);
	}
}

// Divide whole pixels between the tracks so SimpleDark has the same gap on
// both edges even when the grid's available size is not evenly divisible.
static int track_extent(int available, int tracks, int index, bool simple) {
	return simple ? available * (index + 1) / tracks - available * index / tracks : available / tracks;
}

static void gridpage_refresh_layout(const gridpage_layout_t *layout, bool simple) {
	lv_obj_t *grid = layout->grid;
	int columns = layout->columns;
	int rows = layout->rows;
	int gap = simple ? THEME_SIMPLE_DARK_GAP : GRID_GAP;
	int padding = simple ? gap : layout->cfg->padding;
	int height = layout->cfg->screen_height - layout->top;
	int width = layout->cfg->screen_width - 2 * padding - (columns - 1) * gap;
	int usable_height = height - 2 * padding - (rows - 1) * gap;
	bool compact_caption = simple && layout->top > layout->cfg->top_bar_height;
	lv_obj_set_height(grid, height);
	lv_obj_set_y(grid, layout->top);
	lv_obj_set_style_pad_all(grid, padding, 0);
	lv_obj_set_style_pad_gap(grid, gap, 0);

	int count = (int)lv_obj_get_child_count(grid);
	for (int i = 0; i < count; i++) {
		lv_obj_t *tile = lv_obj_get_child(grid, i);
		lv_obj_set_size(tile, track_extent(width, columns, i % columns, simple),
							   track_extent(usable_height, rows, (i / columns) % rows, simple));
		lv_obj_set_style_radius(tile, simple ? SIMPLE_DARK_TILE_RADIUS : TILE_RADIUS, 0);
		lv_obj_t *image = lv_obj_get_child(tile, TILE_ICON_CHILD);
		tile_refresh_icon(image, simple);
		// The artwork still draws at its original size. Trim the transparent
		// vertical margins so the caption can sit closer to the glyph.
		lv_obj_set_height(image, compact_caption ? SIMPLE_DARK_SUBMENU_ICON_HEIGHT : LV_SIZE_CONTENT);
		if (!compact_caption) {
			lv_obj_set_style_pad_ver(tile, TILE_PADDING, 0);
		}
	}
}

static void gridpage_refresh_theme(void) {
	bool simple = theme_get_mode() == THEME_MODE_SIMPLE_DARK;
	if (simple == grids_are_simple) {
		return;
	}
	grids_are_simple = simple;
	for (gridpage_layout_t *layout = grid_pages; layout; layout = layout->next) {
		gridpage_refresh_layout(layout, simple);
	}
}

static void gridpage_delete_cb(lv_event_t *e) {
	gridpage_layout_t *layout = lv_event_get_user_data(e);
	if (lv_event_get_target(e) != layout->grid) {
		return;
	}
	gridpage_layout_t **link = &grid_pages;
	while (*link != layout) {
		link = &(*link)->next;
	}
	*link = layout->next;
	free(layout);
}

void gridpage_set_entries(lv_obj_t *grid, gui_config_t *cfg, const grid_entry_t *entries, int count, int columns,
						  int rows, bool clear_corner_buttons) {
	if (!grid) {
		return;
	}
	gridpage_layout_t *layout = lv_obj_get_user_data(grid);
	layout->cfg = cfg;
	layout->top = clear_corner_buttons ? settingsrow_content_top(cfg) : cfg->top_bar_height;
	layout->columns = columns;
	layout->rows = rows;
	lv_obj_clean(grid);
	for (int i = 0; i < count; i++) {
		add_tile(grid, &entries[i]);
	}
	gridpage_refresh_layout(layout, theme_get_mode() == THEME_MODE_SIMPLE_DARK);
}

lv_obj_t *gridpage_build(lv_obj_t *screen, gui_config_t *cfg, const grid_entry_t *entries, int count, int columns,
						 int rows, bool clear_corner_buttons) {
	lv_obj_add_style(screen, &theme_style_screen, 0);

	gridpage_layout_t *layout = calloc(1, sizeof(*layout));
	if (!layout) {
		return NULL;
	}
	lv_obj_t *grid = lv_obj_create(screen);
	layout->grid = grid;
	layout->next = grid_pages;
	grid_pages = layout;
	lv_obj_set_user_data(grid, layout);
	lv_obj_add_event_cb(grid, gridpage_delete_cb, LV_EVENT_DELETE, layout);

	static bool refresh_registered;
	if (!refresh_registered) {
		grids_are_simple = theme_get_mode() == THEME_MODE_SIMPLE_DARK;
		theme_register_refresh(gridpage_refresh_theme);
		refresh_registered = true;
	}
	lv_obj_set_width(grid, lv_pct(100));
	lv_obj_set_align(grid, LV_ALIGN_TOP_LEFT);
	lv_obj_set_style_bg_opa(grid, 0, 0);
	lv_obj_set_style_border_width(grid, 0, 0);
	lv_obj_set_style_radius(grid, 0, 0);
	lv_obj_set_scrollable(grid, false);

	lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
	// START on the main axis, not CENTER: the tile size is computed for a full
	// `columns` x `rows` grid, so a page with fewer entries reads as that grid
	// with empty places. Centring would drift an odd tile into the middle of
	// its row, giving that page a shape no other one has.
	lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);

	gridpage_set_entries(grid, cfg, entries, count, columns, rows, clear_corner_buttons);

	// The player can be pulled in from any tiled page.
	player_sheet_attach_drag(grid, true);
	// Presses die here (the tiles bubble only one level up), so the grid must
	// carry the swipe-back drag itself, like the lists do.
	switcher_attach_back_gesture(grid);

	// Handed back for the same reason: a caller that wants a gesture of its own
	// on the page has to put it on this object, because nothing below it
	// bubbles any further.
	return grid;
}

void gridpage_set_scrolling(lv_obj_t *grid) {
	if (!grid) {
		return;
	}
	lv_obj_set_scrollable(grid, true);
	lv_obj_set_scroll_dir(grid, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_ACTIVE);
	// No give past either end, so the page does not bounce under a pull from
	// the bottom edge, which belongs to the album carousel
	// (coverflow_attach_edge).
	lv_obj_set_scroll_elastic(grid, false);
}

// How long the scrollbar stays up when a page that scrolls is shown: long
// enough to be seen, short enough not to sit over the tiles.
#define SCROLL_HINT_MS 1500

static lv_timer_t *scroll_hint_timer;
static lv_obj_t *scroll_hint_grid;

static void scroll_hint_end_cb(lv_timer_t *timer) {
	(void)timer;
	scroll_hint_timer = NULL; // a repeat count of one deletes the timer after this call
	if (scroll_hint_grid) {
		lv_obj_set_scrollbar_mode(scroll_hint_grid, LV_SCROLLBAR_MODE_ACTIVE);
		scroll_hint_grid = NULL;
	}
}

void gridpage_hint_scroll(lv_obj_t *grid) {
	if (!grid || !lv_obj_is_scrollable(grid)) {
		return;
	}
	// The page's real size: on its first showing nothing has laid it out yet.
	lv_obj_update_layout(grid);
	if (lv_obj_get_scroll_top(grid) + lv_obj_get_scroll_bottom(grid) <= 0) {
		return; // everything fits, nothing to hint at
	}
	if (scroll_hint_timer) {
		lv_timer_delete(scroll_hint_timer);
		scroll_hint_timer = NULL;
		if (scroll_hint_grid && scroll_hint_grid != grid) {
			lv_obj_set_scrollbar_mode(scroll_hint_grid, LV_SCROLLBAR_MODE_ACTIVE);
		}
	}
	scroll_hint_grid = grid;
	lv_obj_set_scrollbar_mode(grid, LV_SCROLLBAR_MODE_ON);
	scroll_hint_timer = lv_timer_create(scroll_hint_end_cb, SCROLL_HINT_MS, NULL);
	lv_timer_set_repeat_count(scroll_hint_timer, 1);
}

// What the empty panel was built with, so it can go back to saying "scan"
// after it has said "no card", and the check that waits for the card.
typedef struct {
	const lv_image_dsc_t *icon;
	const char *text;
	lv_timer_t *card_timer;
	void (*card_back)(void);
} empty_panel_t;

// How often a panel saying "no card" looks for the card again.
#define CARD_CHECK_MS 1000

lv_obj_t *gridpage_empty_panel(lv_obj_t *screen, gui_config_t *cfg, const lv_image_dsc_t *icon, const char *text,
							   lv_event_cb_t scan_cb) {
	int top = settingsrow_content_top(cfg);

	lv_obj_t *panel = lv_obj_create(screen);
	lv_obj_remove_style_all(panel);
	lv_obj_set_size(panel, lv_pct(100), cfg->screen_height - top);
	lv_obj_align(panel, LV_ALIGN_TOP_LEFT, 0, top);
	lv_obj_set_style_pad_hor(panel, cfg->padding * 2, 0);
	lv_obj_set_style_pad_bottom(panel, cfg->padding * 2, 0);
	lv_obj_set_style_pad_row(panel, 22, 0);
	lv_obj_set_scrollable(panel, false);
	lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_hidden(panel, true);

	lv_obj_t *picture = lv_image_create(panel);
	lv_image_set_src(picture, icon);
	lv_obj_add_style(picture, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(picture, LV_OPA_COVER, 0);

	lv_obj_t *label = lv_label_create(panel);
	lv_label_set_text(label, tr(text));
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(label, lv_pct(100));
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, &font_ui_24, 0);

	lv_obj_t *button = lv_btn_create(panel);
	lv_obj_set_size(button, 240, 68);
	lv_obj_add_style(button, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_style_bg_color(button, theme()->accent, 0);
	lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_shadow_width(button, 0, 0);
	lv_obj_add_event_cb(button, scan_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *button_label = lv_label_create(button);
	lv_label_set_text(button_label, tr("scan"));
	lv_obj_set_style_text_font(button_label, &font_ui_24, 0);
	lv_obj_set_style_text_color(button_label, lv_color_white(), 0);
	lv_obj_center(button_label);

	empty_panel_t *state = calloc(1, sizeof(*state));
	if (state) {
		state->icon = icon;
		state->text = text;
	}
	lv_obj_set_user_data(panel, state);

	return panel;
}

// The panel's picture, line and button, in the order gridpage_empty_panel()
// creates them.
static void empty_panel_say(lv_obj_t *panel, const lv_image_dsc_t *icon, const char *text, bool button) {
	lv_image_set_src(lv_obj_get_child(panel, 0), icon);
	lv_label_set_text(lv_obj_get_child(panel, 1), tr(text));
	lv_obj_set_hidden(lv_obj_get_child(panel, 2), !button);
}

static void stop_card_check(empty_panel_t *state) {
	if (state && state->card_timer) {
		lv_timer_pause(state->card_timer);
	}
}

static void card_check_cb(lv_timer_t *timer) {
	lv_obj_t *panel = lv_timer_get_user_data(timer);
	empty_panel_t *state = lv_obj_get_user_data(panel);
	// Only while the panel is up on the page on show; a page left behind looks
	// again when it is opened.
	if (!state || lv_obj_is_hidden(panel) || lv_obj_get_screen(panel) != lv_screen_active()) {
		lv_timer_pause(timer);
		return;
	}
	if (gui_card_available()) {
		lv_timer_pause(timer);
		if (state->card_back) {
			state->card_back();
		}
	}
}

void gridpage_show_no_card(lv_obj_t *grid, lv_obj_t *panel, void (*card_back)(void)) {
	if (grid) {
		lv_obj_set_hidden(grid, true);
	}
	if (!panel) {
		return;
	}
	empty_panel_say(panel, &icon_sd_card, usb_storage_active() ? "usb_storage_shared" : "sd_card_missing", false);
	lv_obj_set_hidden(panel, false);

	empty_panel_t *state = lv_obj_get_user_data(panel);
	if (!state) {
		return;
	}
	state->card_back = card_back;
	if (!state->card_timer) {
		state->card_timer = lv_timer_create(card_check_cb, CARD_CHECK_MS, panel);
	}
	lv_timer_resume(state->card_timer);
}

void gridpage_show_empty(lv_obj_t *grid, lv_obj_t *panel, bool empty) {
	if (grid) {
		if (empty) {
			lv_obj_set_hidden(grid, true);
		} else {
			lv_obj_set_hidden(grid, false);
		}
	}
	if (panel) {
		empty_panel_t *state = lv_obj_get_user_data(panel);
		stop_card_check(state);
		if (state) {
			empty_panel_say(panel, state->icon, state->text, true);
		}
		if (empty) {
			// The accent may have changed since the panel was built.
			lv_obj_set_style_bg_color(lv_obj_get_child(panel, 2), theme()->accent, 0);
			lv_obj_set_hidden(panel, false);
		} else {
			lv_obj_set_hidden(panel, true);
		}
	}
}
