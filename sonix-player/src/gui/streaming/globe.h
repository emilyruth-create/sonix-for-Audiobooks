#ifndef SONIX_GLOBE_H
#define SONIX_GLOBE_H

#include "lvgl/lvgl.h"

lv_obj_t *globe_create(lv_obj_t *parent, uint16_t size);
void globe_set_location(lv_obj_t *globe, float latitude, float longitude, bool animate);
void globe_set_country(lv_obj_t *globe, const char *code, float latitude, float longitude, bool animate);
void globe_clear_location(lv_obj_t *globe);
void globe_set_background(lv_obj_t *globe, lv_color_t background);
void globe_set_active(lv_obj_t *globe, bool active);
void globe_update_daylight(lv_obj_t *globe);

#endif
