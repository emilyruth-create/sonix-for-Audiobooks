#include "globe.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "src/gui/shell/theme.h"

#define RAD (3.14159265358979323846 / 180.0)
#define FRAME_MS 35
#define TURN_MS 1000
#define RETURN_MS 2500
#define DAYLIGHT_SECONDS (5 * 60)
#define EDGE_SCALE 256

typedef struct {
	uint16_t indices[3];
	int8_t normal[3];
	uint8_t land; // number of land samples out of seven
} globe_face_t;

typedef struct {
	char code[3];
	uint16_t first, count;
} globe_country_t;

#include "globe_mesh.h"

typedef struct { float x, y, z; } vector_t;
typedef struct { int16_t x, y; } point_t;
typedef enum { STATIONARY, TURNING, DRAGGING, WAITING_TO_RETURN } motion_t;

typedef struct {
	lv_obj_t *image;
	lv_timer_t *timer;
	lv_image_dsc_t frame;
	uint16_t *pixels;
	point_t points[sizeof(globe_vertices) / sizeof(globe_vertices[0])];
	uint16_t face_colors[sizeof(globe_faces) / sizeof(globe_faces[0])];
	uint16_t size, background;
	float yaw, pitch;
	float target_yaw, target_pitch;
	float start_yaw, start_pitch, yaw_travel;
	vector_t marker, sun;
	const globe_country_t *country;
	uint32_t motion_since;
	lv_point_t touch;
	time_t daylight_bucket;
	motion_t motion;
	bool active, dirty, colors_dirty, has_location, positioned, turn_when_active;
} globe_t;

static vector_t geographic(float latitude, float longitude) {
	float lat = latitude * RAD, lon = longitude * RAD;
	return (vector_t){cosf(lat) * sinf(lon), sinf(lat), cosf(lat) * cosf(lon)};
}

static float dot(vector_t a, vector_t b) {
	return a.x * b.x + a.y * b.y + a.z * b.z;
}

static uint16_t rgb565(int r, int g, int b) {
	return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}

static vector_t sun_position(time_t now) {
	struct tm utc;
	if (!gmtime_r(&now, &utc)) return geographic(0, 0);
	double hours = utc.tm_hour + utc.tm_min / 60.0;
	double year = 360 * RAD / 365 * (utc.tm_yday + (hours - 12) / 24);
	double declination = 0.006918 - 0.399912 * cos(year) + 0.070257 * sin(year)
						- 0.006758 * cos(2 * year) + 0.000907 * sin(2 * year)
						- 0.002697 * cos(3 * year) + 0.001480 * sin(3 * year);
	double minutes = 229.18 * (0.000075 + 0.001868 * cos(year) - 0.032077 * sin(year)
							  - 0.014615 * cos(2 * year) - 0.040849 * sin(2 * year));
	return geographic(declination / RAD, 180 - hours * 15 - minutes / 4);
}

static void swap_points(point_t *a, point_t *b) {
	point_t temp = *a;
	*a = *b;
	*b = temp;
}

static int edge_slope(point_t a, point_t b) {
	return a.y == b.y ? 0 : (b.x - a.x) * EDGE_SCALE / (b.y - a.y);
}

static void span(globe_t *globe, int y, int left, int right, uint16_t color) {
	uint16_t *p = globe->pixels + y * globe->size + left;
	for (int x = left; x <= right; x++) *p++ = color;
}

static void triangle(globe_t *globe, point_t a, point_t b, point_t c, uint16_t color) {
	if (a.y > b.y) swap_points(&a, &b);
	if (b.y > c.y) swap_points(&b, &c);
	if (a.y > b.y) swap_points(&a, &b);
	if (a.y == c.y) {
		span(globe, a.y, LV_MIN(a.x, LV_MIN(b.x, c.x)), LV_MAX(a.x, LV_MAX(b.x, c.x)), color);
		return;
	}

	int long_slope = edge_slope(a, c);
	int upper_slope = edge_slope(a, b);
	int lower_slope = edge_slope(b, c);
	int long_x = a.x * EDGE_SCALE, short_x = long_x;
	for (int y = a.y; y <= c.y; y++) {
		if (y == b.y) short_x = b.x * EDGE_SCALE;
		int left = LV_MIN(long_x, short_x) / EDGE_SCALE;
		int right = LV_MAX(long_x, short_x) / EDGE_SCALE;
		span(globe, y, left, right, color);
		long_x += long_slope;
		short_x += y < b.y ? upper_slope : lower_slope;
	}
}

static void draw_marker(globe_t *globe, vector_t east, vector_t north, vector_t front, float radius) {
	if (!globe->has_location || globe->country || dot(globe->marker, front) <= 0) return;
	int x = globe->size / 2 + lroundf(radius * dot(globe->marker, east));
	int y = globe->size / 2 - lroundf(radius * dot(globe->marker, north));
	uint16_t amber = rgb565(255, 182, 86);
	uint16_t outline = rgb565(62, 42, 34);
	const int pin_radius = 6;
	for (int dy = -pin_radius; dy <= pin_radius; dy++) {
		for (int dx = -pin_radius; dx <= pin_radius; dx++) {
			int distance2 = dx * dx + dy * dy;
			int px = x + dx, py = y + dy;
			if (distance2 > pin_radius * pin_radius || px < 0 || py < 0 ||
				px >= globe->size || py >= globe->size) continue;
			globe->pixels[py * globe->size + px] = distance2 < 25 ? amber : outline;
		}
	}
}

// Face normals and the sun share Earth coordinates. The camera only changes
// projection and visibility, so spinning the globe never relights a face.
static void shade_faces(globe_t *globe) {
	size_t next_cell = 0, end_cell = 0;
	if (globe->country) {
		next_cell = globe->country->first;
		end_cell = next_cell + globe->country->count;
	}
	const lv_color_t land = lv_color_make(112, 175, 127);
	const lv_color_t sea = lv_color_make(72, 131, 175);
	const lv_color_t yellow = lv_color_mix(lv_color_hex(0xffd060), theme_accent_preset(THEME_ACCENT_YELLOW), LV_OPA_60);
	for (size_t i = 0; i < sizeof(globe_faces) / sizeof(globe_faces[0]); i++) {
		bool selected = next_cell < end_cell && globe_country_faces[next_cell] == i;
		if (selected) next_cell++;
		const globe_face_t *face = &globe_faces[i];
		vector_t normal = {face->normal[0], face->normal[1], face->normal[2]};
		float sun = dot(normal, globe->sun) / 127;
		float direct = LV_MAX(0.f, sun);
		float daylight = LV_CLAMP(0.f, (sun + 0.12f) * 3, 1.f);
		unsigned variation = ((i * 21u) ^ (i >> 3)) & 7;
		float night_light = selected ? 0.85f : 0.40f;
		float brightness = (0.70f + 0.23f * direct + variation * 0.015f) *
						   (night_light + (1.f - night_light) * daylight);
		lv_color_t base = selected ? yellow : (face->land >= 4 ? land : sea);
		globe->face_colors[i] = rgb565(base.red * brightness, base.green * brightness, base.blue * brightness);
	}
	globe->colors_dirty = false;
}

static void render_globe(globe_t *globe) {
	if (!globe->active || !globe->pixels) return;
	if (globe->colors_dirty) shade_faces(globe);
	const int size = globe->size;
	const float radius = size / 2.0f - 2;
	float lat = globe->pitch * RAD, lon = globe->yaw * RAD;
	float sine_lat = sinf(lat), cosine_lat = cosf(lat);
	float sine_lon = sinf(lon), cosine_lon = cosf(lon);
	vector_t east = {cosine_lon, 0, -sine_lon};
	vector_t north = {-sine_lat * sine_lon, cosine_lat, -sine_lat * cosine_lon};
	vector_t front = {cosine_lat * sine_lon, sine_lat, cosine_lat * cosine_lon};

	for (int i = 0; i < size * size; i++) globe->pixels[i] = globe->background;
	for (size_t i = 0; i < sizeof(globe_vertices) / sizeof(globe_vertices[0]); i++) {
		vector_t vertex = {globe_vertices[i][0], globe_vertices[i][1], globe_vertices[i][2]};
		globe->points[i].x = size / 2 + lroundf(dot(vertex, east) * (radius / 32767));
		globe->points[i].y = size / 2 - lroundf(dot(vertex, north) * (radius / 32767));
	}
	for (size_t i = 0; i < sizeof(globe_faces) / sizeof(globe_faces[0]); i++) {
		const globe_face_t *face = &globe_faces[i];
		vector_t normal = {face->normal[0], face->normal[1], face->normal[2]};
		if (dot(normal, front) <= 0) continue;
		triangle(globe, globe->points[face->indices[0]], globe->points[face->indices[1]],
				 globe->points[face->indices[2]], globe->face_colors[i]);
	}
	draw_marker(globe, east, north, front, radius);
	globe->dirty = false;
	lv_obj_invalidate(globe->image);
}

static void queue_frame(globe_t *globe) {
	lv_timer_set_period(globe->timer, FRAME_MS);
	lv_timer_resume(globe->timer);
}

static void start_turn(globe_t *globe) {
	globe->turn_when_active = false;
	globe->start_yaw = globe->yaw;
	globe->start_pitch = globe->pitch;
	globe->yaw_travel = remainderf(globe->target_yaw - globe->yaw, 360);
	if (fabsf(globe->yaw_travel) < 0.05f && fabsf(globe->target_pitch - globe->pitch) < 0.05f) {
		globe->motion = STATIONARY;
		return;
	}
	globe->motion = TURNING;
	globe->motion_since = lv_tick_get();
	queue_frame(globe);
	lv_timer_reset(globe->timer);
}

static void frame_timer(lv_timer_t *timer) {
	globe_t *globe = lv_timer_get_user_data(timer);
	uint32_t elapsed = lv_tick_elaps(globe->motion_since);
	if (globe->motion == WAITING_TO_RETURN && elapsed >= RETURN_MS) {
		start_turn(globe);
		elapsed = 0;
	}
	if (globe->motion == TURNING) {
		float t = LV_MIN(1.f, elapsed / (float)TURN_MS);
		float eased = t * t * (3 - 2 * t);
		globe->yaw = remainderf(globe->start_yaw + globe->yaw_travel * eased, 360);
		globe->pitch = globe->start_pitch + (globe->target_pitch - globe->start_pitch) * eased;
		globe->dirty = true;
		if (t >= 1) globe->motion = STATIONARY;
	}
	if (globe->dirty) render_globe(globe);
	if (globe->motion == WAITING_TO_RETURN) {
		lv_timer_set_period(timer, RETURN_MS - elapsed);
		lv_timer_reset(timer);
	} else if (globe->motion != TURNING) {
		lv_timer_pause(timer);
	}
}

static void touch_cb(lv_event_t *event) {
	globe_t *globe = lv_event_get_user_data(event);
	lv_indev_t *indev = lv_indev_active();
	if (!indev || !globe->active) return;
	lv_point_t point;
	lv_indev_get_point(indev, &point);
	switch (lv_event_get_code(event)) {
	case LV_EVENT_PRESSED:
		globe->motion = DRAGGING;
		globe->touch = point;
		break;
	case LV_EVENT_PRESSING:
		if (globe->motion != DRAGGING || (point.x == globe->touch.x && point.y == globe->touch.y)) return;
		globe->yaw = remainderf(globe->yaw - (point.x - globe->touch.x) * 0.65f, 360);
		globe->pitch = LV_CLAMP(-90.f, globe->pitch + (point.y - globe->touch.y) * 0.65f, 90.f);
		globe->touch = point;
		globe->dirty = true;
		queue_frame(globe);
		break;
	case LV_EVENT_RELEASED:
	case LV_EVENT_PRESS_LOST:
		if (globe->motion != DRAGGING) return;
		globe->motion = globe->has_location ? WAITING_TO_RETURN : STATIONARY;
		globe->motion_since = lv_tick_get();
		queue_frame(globe);
		break;
	default:
		break;
	}
}

static void delete_cb(lv_event_t *event) {
	globe_t *globe = lv_event_get_user_data(event);
	lv_timer_delete(globe->timer);
	free(globe->pixels);
	free(globe);
}

lv_obj_t *globe_create(lv_obj_t *parent, uint16_t size) {
	if (size < 24 || size > 400) return NULL;
	globe_t *globe = calloc(1, sizeof(*globe));
	if (!globe) return NULL;
	globe->image = lv_image_create(parent);
	globe->size = size;
	globe->yaw = -17;
	globe->pitch = 23;
	globe->daylight_bucket = (time_t)-1;
	globe->dirty = true;
	lv_obj_set_size(globe->image, size, size);
	lv_image_set_inner_align(globe->image, LV_IMAGE_ALIGN_STRETCH);
	lv_image_set_antialias(globe->image, false);
	lv_obj_set_user_data(globe->image, globe);
	lv_obj_set_clickable(globe->image, true);
	lv_obj_set_press_lock(globe->image, true);
	lv_obj_set_scrollable(globe->image, false);
	lv_obj_set_scroll_chain_hor(globe->image, false);
	lv_obj_set_scroll_chain_ver(globe->image, false);
	lv_obj_set_event_bubble(globe->image, false);
	globe->timer = lv_timer_create(frame_timer, FRAME_MS, globe);
	if (!globe->timer) {
		lv_obj_delete(globe->image);
		free(globe);
		return NULL;
	}
	lv_timer_pause(globe->timer);
	lv_obj_add_event_cb(globe->image, touch_cb, LV_EVENT_PRESSED, globe);
	lv_obj_add_event_cb(globe->image, touch_cb, LV_EVENT_PRESSING, globe);
	lv_obj_add_event_cb(globe->image, touch_cb, LV_EVENT_RELEASED, globe);
	lv_obj_add_event_cb(globe->image, touch_cb, LV_EVENT_PRESS_LOST, globe);
	lv_obj_add_event_cb(globe->image, delete_cb, LV_EVENT_DELETE, globe);
	return globe->image;
}

static void set_location(lv_obj_t *image, float latitude, float longitude, const globe_country_t *country,
						 bool animate) {
	if (!image) return;
	if (!(fabsf(latitude) <= 90 && fabsf(longitude) <= 180)) {
		globe_clear_location(image);
		return;
	}
	globe_t *globe = lv_obj_get_user_data(image);
	globe->marker = geographic(latitude, longitude);
	globe->has_location = true;
	if (globe->country != country) globe->colors_dirty = true;
	globe->country = country;
	globe->target_yaw = longitude;
	globe->target_pitch = latitude;
	globe->dirty = true;
	if (animate && globe->positioned) {
		globe->turn_when_active = true;
		if (globe->active) start_turn(globe);
	} else {
		globe->yaw = longitude;
		globe->pitch = latitude;
		globe->motion = STATIONARY;
	}
	globe->positioned = true;
	if (globe->active) queue_frame(globe);
}

void globe_set_location(lv_obj_t *image, float latitude, float longitude, bool animate) {
	set_location(image, latitude, longitude, NULL, animate);
}

void globe_set_country(lv_obj_t *image, const char *code, float latitude, float longitude, bool animate) {
	for (size_t i = 0; i < sizeof(globe_countries) / sizeof(globe_countries[0]); i++) {
		if (strcasecmp(globe_countries[i].code, code) == 0) {
			set_location(image, latitude, longitude, &globe_countries[i], animate);
			return;
		}
	}
	globe_clear_location(image);
}

void globe_clear_location(lv_obj_t *image) {
	if (!image) return;
	globe_t *globe = lv_obj_get_user_data(image);
	globe->has_location = false;
	if (globe->country) globe->colors_dirty = true;
	globe->country = NULL;
	globe->turn_when_active = false;
	globe->motion = STATIONARY;
	globe->dirty = true;
	if (globe->active) queue_frame(globe);
}

void globe_set_background(lv_obj_t *image, lv_color_t background) {
	if (!image) return;
	globe_t *globe = lv_obj_get_user_data(image);
	uint16_t color = lv_color_to_u16(background);
	if (globe->background == color) return;
	globe->background = color;
	globe->dirty = true;
	if (globe->active) queue_frame(globe);
}

void globe_set_active(lv_obj_t *image, bool active) {
	if (!image) return;
	globe_t *globe = lv_obj_get_user_data(image);
	if (globe->active == active) return;
	if (!active) {
		globe->active = false;
		globe->turn_when_active = globe->has_location;
		globe->motion = STATIONARY;
		lv_timer_pause(globe->timer);
		lv_image_set_src(image, NULL);
		free(globe->pixels);
		globe->pixels = NULL;
		return;
	}

	globe->frame = (lv_image_dsc_t){
		.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = globe->size,
				   .h = globe->size, .stride = globe->size * 2},
		.data_size = (uint32_t)globe->size * globe->size * 2,
	};
	globe->pixels = malloc(globe->frame.data_size);
	if (!globe->pixels) return;
	globe->frame.data = (const uint8_t *)globe->pixels;
	globe->active = true;
	globe->positioned = true;
	globe->dirty = true;
	globe_update_daylight(image);
	lv_obj_update_layout(image);
	render_globe(globe);
	lv_image_set_src(image, &globe->frame);
	if (globe->turn_when_active) start_turn(globe);
}

void globe_update_daylight(lv_obj_t *image) {
	if (!image) return;
	globe_t *globe = lv_obj_get_user_data(image);
	if (!globe->active) return;
	time_t now = time(NULL);
	time_t bucket = now / DAYLIGHT_SECONDS;
	if (globe->daylight_bucket == bucket) return;
	globe->daylight_bucket = bucket;
	globe->sun = sun_position(now);
	globe->colors_dirty = true;
	globe->dirty = true;
	queue_frame(globe);
}
