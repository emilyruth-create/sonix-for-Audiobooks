#ifndef RADIOPAGE_H
#define RADIOPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// Radio hub, station lists and search. Favourites, recent and custom lists
// remain browsable while Wi-Fi is disconnected.
extern lv_obj_t *radiopage_screen;
extern lv_obj_t *radiolist_screen;
extern lv_obj_t *radiosearch_screen;

void radiopage_init(gui_config_t *cfg);

#endif /* RADIOPAGE_H */
