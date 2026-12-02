#ifndef GUI_MOREPAGE_H
#define GUI_MOREPAGE_H

#include "src/gui/shell/gui.h"
#include "src/gui/shell/tileorder.h"

#include "lvgl/lvgl.h"

// The editable app grid opened from the main menu.
extern lv_obj_t *morepage_screen;

void morepage_add_rearrange(lv_obj_t *screen, gui_config_t *cfg);
void morepage_init(gui_config_t *cfg);
extern tile_order_t app_tile_order;

#endif /* GUI_MOREPAGE_H */
