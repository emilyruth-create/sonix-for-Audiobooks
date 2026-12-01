#include "music.h"

#include "lvgl/lvgl.h"

#include "src/gui/library/browser.h"
#include "src/gui/library/libraryscan.h"
#include "src/gui/nowplaying/coverflow.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/library/medialist.h"
#include "src/gui/settings/musicsettings.h"
#include "src/gui/library/playlistpage.h"
#include "src/gui/library/search.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"

lv_obj_t *music_screen;

// The index tiles load their list from the database and then switch screen,
// so each gets a tiny opener instead of a target screen pointer.
static void open_all_tracks(void) { medialist_open(tr("music_all_tracks"), LIBRARY_LIST_TRACKS, LIBRARY_FILTER_NONE, NULL); }
static void open_albums(void) { medialist_open(tr("albums"), LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL); }
static void open_artists(void) { medialist_open(tr("artists"), LIBRARY_LIST_ARTISTS, LIBRARY_FILTER_NONE, NULL); }
static void open_album_artists(void) {
	medialist_open(tr("music_album_artists"), LIBRARY_LIST_ALBUM_ARTISTS, LIBRARY_FILTER_NONE, NULL);
}
static void open_genres(void) { medialist_open(tr("music_genres"), LIBRARY_LIST_GENRES, LIBRARY_FILTER_NONE, NULL); }
static void open_years(void) { medialist_open(tr("music_year"), LIBRARY_LIST_YEARS, LIBRARY_FILTER_NONE, NULL); }
static void open_favourites(void) {
	medialist_open(tr("favourites"), LIBRARY_LIST_FAVOURITES, LIBRARY_FILTER_NONE, NULL);
}
static void open_most_played(void) {
	medialist_open(tr("music_most_played"), LIBRARY_LIST_MOST_PLAYED, LIBRARY_FILTER_NONE, NULL);
}
static void open_browse(void) { switch_screen(browser_screen); }
static void open_playlists(void) { playlistpage_open(); }

static lv_obj_t *tile_grid;
static gui_config_t *grid_cfg;

static const tile_choice_t TILES[] = {
	{"all", {"music_all_tracks", &icon_menu_all, NULL, open_all_tracks}},
	{"albums", {"albums", &icon_menu_album, NULL, open_albums}},
	{"artists", {"artists", &icon_menu_artist, NULL, open_artists}},
	{"album_artists", {"music_album_artists", &icon_menu_album_artist, NULL, open_album_artists}},
	{"genres", {"music_genres", &icon_menu_genre, NULL, open_genres}},
	{"years", {"music_year", &icon_menu_year, NULL, open_years}},
	{"favourites", {"favourites", &icon_menu_favourites, NULL, open_favourites}},
	{"most_played", {"music_most_played", &icon_menu_most_played, NULL, open_most_played}},
	{"playlists", {"playlists", &icon_menu_playlist, NULL, open_playlists}},
	{"browse", {"music_browse", &icon_menu_explorer, NULL, open_browse}},
	{"coverflow", {"cover_flow", &icon_menu_coverflow, NULL, coverflow_open}, true},
};

static void music_rebuild_tiles(void);

tile_order_t music_tile_order = {
	.section = "music", .choices = TILES, .count = sizeof(TILES) / sizeof(TILES[0]),
	.changed = music_rebuild_tiles,
};

static void music_rebuild_tiles(void) {
	if (!tile_grid || !grid_cfg) return;
	int count = tile_order_count(&music_tile_order, TILE_VISIBLE);
	grid_entry_t entries[TILE_ORDER_MAX];
	for (int i = 0; i < count; i++) {
		entries[i] = TILES[tile_order_at(&music_tile_order, TILE_VISIBLE, i)].entry;
	}
	gridpage_set_entries(tile_grid, grid_cfg, entries, count, 2, 3, true);
	lv_obj_scroll_to_y(tile_grid, 0, LV_ANIM_OFF);
}

static void search_cb(lv_event_t *e) {
	(void)e;
	search_open();
}

// With no tracks indexed the tiles would all open empty lists: the page says
// a scan is needed instead, and the button asks which folders to scan.
static lv_obj_t *empty_panel;

static void scan_cb(lv_event_t *e) {
	(void)e;
	libraryscan_choose_folders();
}

// "More below": a chevron that drops off the bottom edge as the page opens
// with tiles under the fold. One short animation of a small picture, moved and
// faded together, and hidden again once it is over.
#define MORE_HINT_TRAVEL 40	   // from just above the edge to past it
#define MORE_HINT_DELAY_MS 150 // long enough for the page to be seen first
#define MORE_HINT_MS 450

static lv_obj_t *more_hint;

static void more_hint_exec(void *obj, int32_t y) {
	lv_obj_set_style_translate_y(obj, y, 0);
	lv_obj_set_style_image_opa(obj, (lv_opa_t)(LV_OPA_COVER - y * LV_OPA_COVER / MORE_HINT_TRAVEL), 0);
}

static void more_hint_done(lv_anim_t *a) {
	(void)a;
	lv_obj_set_hidden(more_hint, true);
}

static void more_hint_play(void) {
	if (!more_hint) {
		return;
	}
	lv_anim_delete(more_hint, more_hint_exec);
	more_hint_exec(more_hint, 0);
	lv_obj_set_hidden(more_hint, false);
	lv_obj_move_foreground(more_hint);

	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, more_hint);
	lv_anim_set_exec_cb(&a, more_hint_exec);
	lv_anim_set_values(&a, 0, MORE_HINT_TRAVEL);
	lv_anim_set_delay(&a, MORE_HINT_DELAY_MS);
	lv_anim_set_duration(&a, MORE_HINT_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
	lv_anim_set_completed_cb(&a, more_hint_done);
	lv_anim_start(&a);
}

// The tiles, or what stands in for them: a note that the card is missing --
// the index lives on it -- or the scan panel while nothing is indexed.
static void show_tiles_or_panel(void) {
	if (!gui_card_available()) {
		gridpage_show_no_card(tile_grid, empty_panel, show_tiles_or_panel);
		return;
	}
	bool empty = !library_scan_running() && library_track_count() == 0;
	gridpage_show_empty(tile_grid, empty_panel, empty);
	// More tiles than the screen holds: the scrollbar shows for a moment, and
	// the chevron, while there is more below where the page stands.
	if (!empty) {
		gridpage_hint_scroll(tile_grid);
		lv_obj_update_layout(tile_grid);
		if (lv_obj_get_scroll_bottom(tile_grid) > 0) {
			more_hint_play();
		}
	}
}

static void screen_loaded_cb(lv_event_t *e) {
	(void)e;
	show_tiles_or_panel();
}

// The corner buttons share everything but icon and action.
static lv_obj_t *corner_button(gui_config_t *cfg, int slot, const lv_image_dsc_t *glyph) {
	lv_obj_t *button = lv_btn_create(music_screen);
	lv_obj_set_size(button, 56, 56);
	lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(button, 0, 0);
	lv_obj_set_style_shadow_width(button, 0, 0);
	lv_obj_set_style_pad_all(button, 0, 0);
	lv_obj_align(button, LV_ALIGN_TOP_RIGHT, -cfg->padding - slot * (56 + 6), cfg->padding + cfg->top_bar_height);

	lv_obj_t *icon = lv_image_create(button);
	lv_image_set_src(icon, glyph);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);

	return button;
}

void music_init(gui_config_t *cfg) {
	// Built empty and filled from the saved order. With more tiles than the
	// three rows other sections have, the page scrolls to the rest.
	grid_cfg = cfg;
	lv_obj_t *grid = gridpage_build(music_screen, cfg, NULL, 0, 2, 3, true);
	tile_grid = grid;
	gridpage_set_scrolling(grid);
	music_rebuild_tiles();

	// The pull from the bottom edge that opens the album carousel. It goes on
	// the grid because that is where a tile's press stops bubbling.
	coverflow_attach_edge(grid, cfg);

	// Two buttons in the corner, so the heading has to be told to clear them.
	settingsrow_title_corner_slots(settingsrow_title(music_screen, cfg, "music"), cfg, 2);

	lv_obj_t *settings_btn = corner_button(cfg, 0, &icon_music_settings);
	lv_obj_add_event_cb(settings_btn, switch_screen_cb, LV_EVENT_CLICKED, musicsettings_screen);

	lv_obj_t *search_btn = corner_button(cfg, 1, &icon_search);
	lv_obj_add_event_cb(search_btn, search_cb, LV_EVENT_CLICKED, NULL);

	empty_panel = gridpage_empty_panel(music_screen, cfg, &icon_music_note, "music_no_database", scan_cb);

	// Over the tiles but never in the way: a press goes through it to the tile,
	// or to the pull from the bottom edge. Floating, because on its way down it
	// leaves the screen, and a child past the edge makes the screen itself
	// scrollable -- its scrollbar came up over the page's for the length of the
	// animation.
	more_hint = lv_image_create(music_screen);
	lv_image_set_src(more_hint, &icon_chevron_down);
	lv_obj_add_style(more_hint, &theme_style_icon, 0);
	lv_obj_align(more_hint, LV_ALIGN_BOTTOM_MID, 0, -MORE_HINT_TRAVEL / 2);
	lv_obj_set_clickable(more_hint, false);
	lv_obj_set_floating(more_hint, true);
	lv_obj_set_hidden(more_hint, true);
	lv_obj_add_event_cb(music_screen, screen_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
}
