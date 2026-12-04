#ifndef CELESTIAL_ICONS_H
#define CELESTIAL_ICONS_H

#include "lvgl/lvgl.h"

// The celestial look: colours for the home screen and the audiobook pages.
#define CELESTIAL_BG 0x0B1026     // midnight, behind everything
#define CELESTIAL_SURFACE 0x1A2150 // cards
#define CELESTIAL_GLOW 0xA88BFF   // lavender: borders and glows
#define CELESTIAL_PINK 0xFF8AD8
#define CELESTIAL_SKY 0x8FD3FF
#define CELESTIAL_STAR 0xFFE9A8
#define CELESTIAL_WARN 0xFFB86B   // peach: books missing from a series
#define CELESTIAL_TEXT 0xF2EEFF
#define CELESTIAL_TEXT_DIM 0xB4B2D9

extern const lv_image_dsc_t icon_cel_authors;
extern const lv_image_dsc_t icon_cel_books;
extern const lv_image_dsc_t icon_cel_continue;
extern const lv_image_dsc_t icon_cel_finished;
extern const lv_image_dsc_t icon_cel_genres;
extern const lv_image_dsc_t icon_cel_library;
extern const lv_image_dsc_t icon_cel_more;
extern const lv_image_dsc_t icon_cel_series;
extern const lv_image_dsc_t icon_cel_settings;
extern const lv_image_dsc_t icon_cel_view_grid;
extern const lv_image_dsc_t icon_cel_view_list;

#endif /* CELESTIAL_ICONS_H */
