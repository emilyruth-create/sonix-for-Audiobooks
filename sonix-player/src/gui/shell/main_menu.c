#include "main_menu.h"

#include "src/gui/settings/settings.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/morepage.h"

lv_obj_t *main_menu_screen;
static gui_config_t *grid_cfg;
static lv_obj_t *grid;

void main_menu_refresh_apps(void) {
	int count = tile_order_count(&app_tile_order, TILE_HOME);
	grid_entry_t entries[HOME_TILE_LIMIT + 2];
	for (int i = 0; i < count; i++) {
		int app = tile_order_at(&app_tile_order, TILE_HOME, i);
		entries[i] = app_tile_order.choices[app].entry;
	}
	entries[count++] = (grid_entry_t){"more", &icon_menu_more, &morepage_screen, NULL};
	entries[count++] = (grid_entry_t){"settings", &icon_menu_settings, &settings_screen, NULL};
	gridpage_set_entries(grid, grid_cfg, entries, count, 2, 3, false);
}

void main_menu_init(gui_config_t *cfg) {
	grid_cfg = cfg;
	grid = gridpage_build(main_menu_screen, cfg, NULL, 0, 2, 3, false);
	main_menu_refresh_apps();
}
