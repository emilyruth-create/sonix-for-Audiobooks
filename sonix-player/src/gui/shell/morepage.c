#include "morepage.h"

#include <string.h>

#include "src/gui/audio/dacpage.h"
#include "src/gui/audio/metronomepage.h"
#include "src/gui/ebook/ebookpage.h"
#include "src/gui/flappybird/flappybird.h"
#include "src/gui/gearboy/gearboypage.h"
#include "src/gui/library/audiobooks.h"
#include "src/gui/library/filespage.h"
#include "src/gui/library/music.h"
#include "src/gui/library/statspage.h"
#include "src/gui/library/stats_icon.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/nowplaying/ipodmode.h"
#include "src/gui/settings/musictiles.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/stopwatch.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/streaming/streaming.h"
#include "src/gui/streaming/podcastpage.h"
#include "src/gui/streaming/qobuzpage.h"
#include "src/gui/streaming/radiopage.h"
#include "src/gui/streaming/tidalpage.h"
#include "src/gui/wireless/wireless.h"

lv_obj_t *morepage_screen;

static lv_obj_t *tile_grid, *editor_screen;
static gui_config_t *grid_cfg;

static void open_ipod(void) { ipod_mode_open(grid_cfg); }

static const tile_choice_t tiles[] = {
	{"streaming", {"streaming", &icon_menu_streaming, &streaming_screen, NULL}},
	{"dac", {"dac", &icon_menu_dac, &dacpage_screen, NULL}},
	{"books", {"books", &icon_menu_books, NULL, ebookpage_open}},
#if GB_CORE
	{"gearboy", {"gearboy", &icon_menu_gearboy, &gearboypage_screen, NULL}},
#endif
	{"files", {"file_explorer", &icon_menu_file_explorer, NULL, filespage_open}},
	{"flappybird", {"flappy_bird", &icon_menu_flappy_bird, NULL, flappybird_open}},
	{"metronome", {"metronome", &icon_menu_metronome, &metronomepage_screen, NULL}},
	{"stopwatch", {"stopwatch", &icon_menu_stopwatch, &stopwatch_screen, NULL}},
	{"ipod", {"ipod", &icon_menu_ipod, NULL, open_ipod}},
	{"music", {"music", &icon_menu_music, &music_screen, NULL}},
	{"stats", {"stats", &icon_menu_stats, &statspage_screen, NULL}},
	{"wireless", {"wireless", &icon_menu_wireless, &wireless_screen, NULL}},
	{"audiobooks", {"audiobooks", &icon_menu_audiobooks, &audiobooks_screen, NULL}},
	{"tidal", {"tidal", &icon_menu_tidal, &tidal_screen, NULL}, false, true},
	{"qobuz", {"qobuz", &icon_menu_qobuz, &qobuz_screen, NULL}, false, true},
	{"radio", {"radio", &icon_menu_radio, &radiopage_screen, NULL}, false, true},
	{"podcasts", {"podcasts", &icon_menu_podcast, &podcast_screen, NULL}, false, true},
};

static void rebuild(void);

tile_order_t app_tile_order = {
	.section = "more", .choices = tiles, .count = sizeof(tiles) / sizeof(tiles[0]),
	.default_home = "music,stats,wireless,audiobooks", .streaming_container = "streaming", .changed = rebuild,
};

static void rebuild(void) {
	// The home screen is the audiobook one now and has no app tiles, so the
	// apps Rearrange puts on Home come first here, then the rest of More.
	// Audiobooks is left out: the home screen is it. "Not in use" hides an app.
	grid_entry_t entries[TILE_ORDER_MAX];
	int count = 0;
	static const int groups[] = {TILE_HOME, TILE_VISIBLE};
	for (int g = 0; g < 2; g++) {
		int n = tile_order_count(&app_tile_order, groups[g]);
		for (int i = 0; i < n && count < TILE_ORDER_MAX; i++) {
			const grid_entry_t *entry = &tiles[tile_order_at(&app_tile_order, groups[g], i)].entry;
			if (entry->label && strcmp(entry->label, "audiobooks") == 0) {
				continue;
			}
			entries[count++] = *entry;
		}
	}
	gridpage_set_entries(tile_grid, grid_cfg, entries, count, 2, 3, true);
	lv_obj_scroll_to_y(tile_grid, 0, LV_ANIM_OFF);
	main_menu_refresh_apps();
	streaming_refresh_apps();
}

static void show_scroll_hint(lv_event_t *e) {
	gridpage_hint_scroll(lv_event_get_user_data(e));
}

static void edit_cb(lv_event_t *e) {
	(void)e;
	if (editor_screen && !switcher_back_drag_active() && !player_sheet_drag_active()) switch_screen(editor_screen);
}

void morepage_add_rearrange(lv_obj_t *screen, gui_config_t *cfg) {
	lv_obj_t *edit = lv_button_create(screen);
	lv_obj_set_size(edit, 56, 56);
	lv_obj_set_style_bg_opa(edit, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(edit, 0, 0);
	lv_obj_set_style_shadow_width(edit, 0, 0);
	lv_obj_set_style_pad_all(edit, 0, 0);
	lv_obj_align(edit, LV_ALIGN_TOP_RIGHT, -cfg->padding, cfg->padding + cfg->top_bar_height);
	lv_obj_add_event_cb(edit, edit_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *icon = lv_image_create(edit);
	lv_image_set_src(icon, &icon_reorder);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);
}

void morepage_init(gui_config_t *cfg) {
	grid_cfg = cfg;
	tile_grid = gridpage_build(morepage_screen, cfg, NULL, 0, 2, 3, true);
	gridpage_set_scrolling(tile_grid);
	rebuild();
	lv_obj_add_event_cb(morepage_screen, show_scroll_hint, LV_EVENT_SCREEN_LOADED, tile_grid);

	settingsrow_title(morepage_screen, cfg, "more");
	editor_screen = tile_editor_create(cfg, &app_tile_order, "more_rearrange");
	morepage_add_rearrange(morepage_screen, cfg);
}
