#ifndef RADIO_GLOBE_H
#define RADIO_GLOBE_H

#include "lvgl/lvgl.h"
#include "src/system/streaming/radio.h"

void radio_globe_init(lv_obj_t *parent, int panel_width, int cover_height);
void radio_globe_show(const radio_station_t *station);
void radio_globe_hide(void);
void radio_globe_tick(bool active);
bool radio_globe_caption_bottom(int32_t *bottom);

#endif
