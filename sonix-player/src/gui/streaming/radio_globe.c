#include "radio_globe.h"

#include <math.h>
#include <string.h>
#include <strings.h>

#include "globe.h"
#include "radio_geodata.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"

#define GLOBE_RENDER_SIZE 200
#define GLOBE_DISPLAY_SIZE (GLOBE_RENDER_SIZE * 2)
#define CAPTION_GAP 6
#define FLAG_DISPLAY_WIDTH ((FLAG_WIDTH * 9 + 5) / 10)
#define FLAG_DISPLAY_HEIGHT ((FLAG_HEIGHT * 9 + 5) / 10)
#define RAD (3.14159265358979323846 / 180.0)

static lv_obj_t *panel, *globe, *flag, *place_label, *country_label;
static radio_station_t location;
static bool has_location;
static uint16_t flag_data[FLAG_WIDTH * FLAG_HEIGHT];
static const lv_image_dsc_t flag_image = {
	.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
			   .w = FLAG_WIDTH, .h = FLAG_HEIGHT, .stride = FLAG_WIDTH * 2},
	.data_size = sizeof(flag_data), .data = (const uint8_t *)flag_data,
};

static const char *nearest_city(void) {
	if (!location.has_coordinates) return NULL;
	const double lat = location.latitude * RAD;
	const double sin_lat = sin(lat), cos_lat = cos(lat);
	double best = cos(0.4 * RAD); // about 45 km
	const char *name = NULL;
	for (size_t i = 0; i < sizeof(cities) / sizeof(cities[0]); i++) {
		if (location.country[0] && strcasecmp(location.country, cities[i].code) != 0) continue;
		double city_lat = cities[i].lat / 100.0;
		if (fabs(location.latitude - city_lat) > 0.4) continue;
		double lon_distance = (location.longitude - cities[i].lon / 100.0) * RAD;
		double match = sin_lat * sin(city_lat * RAD) + cos_lat * cos(city_lat * RAD) * cos(lon_distance);
		if (match > best) {
			best = match;
			name = cities[i].name;
		}
	}
	return name;
}

static bool country_center(float *latitude, float *longitude) {
	for (size_t i = 0; i < sizeof(centroids) / sizeof(centroids[0]); i++) {
		if (strcasecmp(location.country, centroids[i].code) == 0) {
			*latitude = centroids[i].lat / 100.0f;
			*longitude = centroids[i].lon / 100.0f;
			return true;
		}
	}
	return false;
}

static const char *update_flag(void) {
	lv_obj_set_hidden(flag, true);
	for (size_t i = 0; i < sizeof(countries) / sizeof(countries[0]); i++) {
		if (strcasecmp(location.country, countries[i].code) != 0) continue;
		const uint8_t *indices = flag_pixels + i * FLAG_WIDTH * FLAG_HEIGHT / 2;
		for (int j = 0; j < FLAG_WIDTH * FLAG_HEIGHT; j += 2) {
			uint8_t pair = indices[j / 2];
			flag_data[j] = flag_palettes[i][pair >> 4];
			flag_data[j + 1] = flag_palettes[i][pair & 15];
		}
		lv_obj_set_hidden(flag, false);
		lv_obj_invalidate(flag);
		return countries[i].name;
	}
	return location.country_name[0] ? location.country_name : location.country;
}

static void update_caption(void) {
	char country[sizeof(location.country_name)];
	radio_country_label(update_flag(), location.country, country, sizeof(country));
	const char *city = nearest_city();
	const char *region = location.region;
	const char *place = city ? city : region;
	bool separate_place = *place && strcasecmp(place, country) != 0;

	lv_label_set_text(place_label, separate_place ? place : "");
	lv_obj_set_hidden(place_label, !separate_place);
	lv_label_set_text(country_label, country[0] ? country : tr("radio_location_unknown"));
	lv_obj_set_hidden(lv_obj_get_parent(country_label), !country[0] && separate_place);
}

void radio_globe_init(lv_obj_t *parent, int panel_width, int cover_height) {
	int size = LV_MIN(GLOBE_DISPLAY_SIZE, LV_MIN(panel_width, cover_height) - 56);
	int globe_margin = (panel_width - size) / 2;
	panel = lv_obj_create(parent);
	lv_obj_remove_style_all(panel);
	lv_obj_set_size(panel, panel_width - 56, LV_SIZE_CONTENT);
	lv_obj_align(panel, LV_ALIGN_TOP_MID, 0, globe_margin);
	lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(panel, CAPTION_GAP, 0);
	lv_obj_set_clickable(panel, false);
	lv_obj_set_scrollable(panel, false);
	lv_obj_set_hidden(panel, true);

	globe = globe_create(panel, GLOBE_RENDER_SIZE);
	if (globe) lv_obj_set_size(globe, size, size);

	lv_obj_t *caption = lv_obj_create(panel);
	lv_obj_remove_style_all(caption);
	lv_obj_set_size(caption, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(caption, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(caption, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(caption, 2, 0);
	lv_obj_set_clickable(caption, false);
	lv_obj_set_scrollable(caption, false);

	place_label = lv_label_create(caption);
	lv_obj_set_width(place_label, lv_pct(100));
	lv_obj_add_style(place_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(place_label, &font_ui_24_bold, 0);
	lv_obj_set_style_text_align(place_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(place_label, LV_LABEL_LONG_WRAP);

	lv_obj_t *main_line = lv_obj_create(caption);
	lv_obj_remove_style_all(main_line);
	lv_obj_set_size(main_line, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_style_max_width(main_line, panel_width - 56, 0);
	lv_obj_set_style_pad_column(main_line, 10, 0);
	lv_obj_set_flex_flow(main_line, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(main_line, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_clickable(main_line, false);
	lv_obj_set_scrollable(main_line, false);

	flag = lv_image_create(main_line);
	lv_obj_set_size(flag, FLAG_DISPLAY_WIDTH, FLAG_DISPLAY_HEIGHT);
	lv_image_set_inner_align(flag, LV_IMAGE_ALIGN_STRETCH);
	lv_image_set_src(flag, &flag_image);
	lv_obj_set_clickable(flag, false);

	country_label = lv_label_create(main_line);
	lv_obj_set_style_max_width(country_label, panel_width - 56 - FLAG_DISPLAY_WIDTH - 10, 0);
	lv_obj_add_style(country_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(country_label, &font_ui_22, 0);
	lv_obj_set_style_text_align(country_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_label_set_long_mode(country_label, LV_LABEL_LONG_WRAP);
}

void radio_globe_show(const radio_station_t *station) {
	if (!panel || !station) return;
	bool coordinates = station->has_coordinates && fabs(station->latitude) <= 90 && fabs(station->longitude) <= 180;
	if (has_location && !strcmp(station->country, location.country) &&
		!strcmp(station->country_name, location.country_name) && !strcmp(station->region, location.region) &&
		coordinates == location.has_coordinates &&
		(!coordinates || (station->latitude == location.latitude && station->longitude == location.longitude))) return;

	location = *station;
	location.has_coordinates = coordinates;
	has_location = true;
	float lat = location.latitude, lon = location.longitude;
	update_caption();
	if (coordinates) {
		globe_set_location(globe, lat, lon, true);
	} else if (country_center(&lat, &lon)) {
		globe_set_country(globe, location.country, lat, lon, true);
	} else {
		globe_clear_location(globe);
	}
	lv_obj_set_hidden(panel, false);
}

void radio_globe_hide(void) {
	if (!panel || lv_obj_is_hidden(panel)) return;
	lv_obj_set_hidden(panel, true);
	globe_set_active(globe, false);
	has_location = false;
}

bool radio_globe_caption_bottom(int32_t *bottom) {
	if (!panel || lv_obj_is_hidden(panel)) return false;
	lv_area_t area;
	lv_obj_get_coords(panel, &area);
	*bottom = area.y2;
	return true;
}

void radio_globe_tick(bool active) {
	if (!panel || lv_obj_is_hidden(panel)) return;
	globe_set_background(globe, theme()->cover_bg);
	globe_set_active(globe, active);
	if (active) globe_update_daylight(globe);
}
