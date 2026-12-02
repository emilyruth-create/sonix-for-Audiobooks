#include "streaming.h"

#include "lvgl/lvgl.h"

#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/streaming/podcastpage.h"
#include "src/gui/streaming/qobuzpage.h"
#include "src/gui/streaming/radiopage.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/streaming/tidalpage.h"

lv_obj_t *streaming_screen;

static lv_obj_t *tile_grid;
static gui_config_t *grid_cfg;

void streaming_refresh_apps(void) {
	if (!tile_grid) return;
	grid_entry_t entries[TILE_ORDER_MAX];
	int count = tile_order_count(&app_tile_order, TILE_STREAMING);
	for (int i = 0; i < count; i++) {
		entries[i] = app_tile_order.choices[tile_order_at(&app_tile_order, TILE_STREAMING, i)].entry;
	}
	gridpage_set_entries(tile_grid, grid_cfg, entries, count, 2, 3, true);
	lv_obj_scroll_to_y(tile_grid, 0, LV_ANIM_OFF);
}

static void show_scroll_hint(lv_event_t *e) {
	gridpage_hint_scroll(lv_event_get_user_data(e));
}

void streaming_init(gui_config_t *cfg) {
	qobuzpage_init(cfg);
	tidalpage_init(cfg);
	podcastpage_init(cfg);

	grid_cfg = cfg;
	tile_grid = gridpage_build(streaming_screen, cfg, NULL, 0, 2, 3, true);
	gridpage_set_scrolling(tile_grid);
	streaming_refresh_apps();
	lv_obj_add_event_cb(streaming_screen, show_scroll_hint, LV_EVENT_SCREEN_LOADED, tile_grid);
	settingsrow_title(streaming_screen, cfg, "streaming");
	morepage_add_rearrange(streaming_screen, cfg);
}
