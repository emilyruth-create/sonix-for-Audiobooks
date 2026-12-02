#include "coverflow.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"
#include "src/system/playback/device_state.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"
#include "src/system/library/library.h"
#include "src/system/playback/playlist.h"

// ---------------------------------------------------------------------------
// The crate
//
// A column on the portrait display reads as a row when the player is held
// sideways. The selected sleeve faces the viewer; neighboring sleeves turn
// away, so each shows its
// outer edge nearer and its inner edge -- the one towards the middle --
// further. The inner edges converge and everything runs back towards a point
// behind the middle record.
//
// The turn is a projection, and it is continuous. A square tilted away from a
// camera does not project to a shorter square: the far edge is narrower than
// the near one, so the outline is a trapezoid, and the picture inside crowds
// towards the far edge. LVGL cannot draw that -- its transforms are affine, and
// no affine map narrows one edge against another -- so every frame of a drag
// works one out per pixel.
//
// The per-frame cost is bounded and constant. Only two records are ever part
// way through their turn -- the two either side of the middle, since anything a
// whole place away is already turned as far as it goes -- and their two heights
// always add up to the same number, so the work is exactly
//
//     CF_MID_W * (CF_MID_W + CF_LEAN_H)
//
// however fast the column is moving, and nothing at all when it is still.
//
// What gets turned is not the cover but the RECORD: a square built once per
// place, holding the card and, on it, the artwork -- or the album glyph when
// there is none. So the container turns with the picture, the glyph turns with
// the card, and a place whose cover has not arrived shows a record with nothing
// printed on it rather than somebody else's sleeve.
// ---------------------------------------------------------------------------

// Four neighbors on either side, and one more slot for fractional scroll.
#define CF_BEFORE 4
#define CF_SLOTS COVERLOADER_COVERFLOW_COUNT

// The record: the size a square is decoded, built and drawn at.
#define CF_MID_W COVER_ALBUM_THUMB_SIZE
#define CF_FRONT_SCALE ((LV_SCALE_NONE * 116 + 50) / 100)

// The height a fully turned record comes out at, and how wide its far edge is
// as a percentage of its near one. Together they are the angle.
#define CF_LEAN_H 90
#define CF_FAR_PCT 62

// How much of the colour survives at the far edge, out of 256, and how the
// light falls off on the way there.
//
// The fall is a square root of the distance rather than the distance itself,
// which keeps the near two thirds close to full colour and puts nearly all the
// darkening in the last strip, where the surface really is turning away. A
// straight-line fall to a darker far edge reads as dirt instead: a third of
// every record smeared uniformly grey, with no sense of anything being lit.
#define CF_FAR_SHADE 178

// How far apart the places are, centre to centre. Less than the middle record
// is tall on purpose: the record beside it tucks behind it, which is what gives
// the column a front and a back instead of a stack of tiles.
#define CF_PITCH_NEAR 147 // between the middle and the place next to it
#define CF_PITCH_FAR_MAX 60 // between two turned places further out

// How far the finger travels to move the column by one record.
#define CF_STEP_PX 96

// The travel that separates a tap from a drag.
#define CF_DRAG_COMMIT_PX 8

// The throw: a release carries on at the speed the finger had, slowing to a
// stop, and settles on whichever record it ended nearest.
#define CF_FLING_MS 480
#define CF_SETTLE_MS 220
#define CF_FLING_MAX_PLACES 16
#define CF_FLING_GRACE_MS 65
#define CF_FLING_STOP_MS 120

// The band at the bottom of the Musica page the opening pull has to start in,
// and the travel that hands the sheet over to the finger.
#define CF_EDGE_H 56
#define CF_EDGE_COMMIT_PX 12

// The grip at the top: how far down it sits and how big a target it is.
#define CF_BAR_HIT_W 180
#define CF_BAR_HIT_H 32

// The slide, when the finger lets go part way.
#define CF_SHEET_MS 260

// The turn, and the card behind the record.
#define CF_FLIP_MS 130
#define CF_BACK_TURN_MS 160
#define CF_BACK_W_MAX 632
#define CF_BACK_PAD 20
#define CF_BACK_H_MIN 168
#define CF_BACK_LIST_MAX 400
#define CF_BACK_ROW_H 62
#define CF_BACK_ROWS 64
#define CF_BACK_RADIUS 16

// The scroll position is kept in 16.16 of a place, so a drag moves the column
// by fractions of a record and every record's angle moves with it.
#define CF_ONE 65536

typedef struct {
	lv_obj_t *image;         // the record: the only object a place has
	lv_image_dsc_t warp_dsc; // points at `warp`
	uint8_t *face;           // the square that gets turned: card + artwork or glyph
	uint8_t *warp;           // the turned copy, RGB565A8
	int warp_max_h;          // how tall this place's turned copy can ever be
	int warp_h;              // how tall it is now, -1 for nothing drawn yet
	int index;               // the album it is bound to, -1 for none
	bool requested;
	bool settled; // the worker has answered, one way or the other
	lv_opa_t opacity; // last opacity applied to this slot's image
} cf_slot_t;

static cf_slot_t slots[CF_SLOTS];
static lv_obj_t *sheet; // the page itself, which slides in from the bottom edge
static lv_obj_t *viewport;
static lv_obj_t *bar_hit, *bar_grip;
static lv_obj_t *caption, *title_label, *artist_label;
static lv_obj_t *empty_label;
static lv_timer_t *poll_timer;

// The back of the record: the track list a tap on the middle cover turns it
// around to show.
static lv_obj_t *back_veil;
static lv_obj_t *back_card;
static lv_obj_t *back_turn;
static lv_draw_buf_t *back_turn_snapshot;
static lv_draw_buf_t *back_turn_frame;
static lv_obj_t *back_body;
static lv_obj_t *back_title;
static int back_width;
static char back_cover_path[512];
static bool back_preload_started;
static char back_album[256]; // the name as the library spells it, not as the title shows it
static lv_obj_t *back_sub;
static lv_obj_t *back_list;
static library_index_t *back_ix;
static int back_count;
static int back_rows_count;
static bool back_caching;
typedef struct {
	lv_obj_t *text;
	lv_obj_t *image;
	lv_draw_buf_t *pixels;
} cf_back_row_t;
static cf_back_row_t back_rows[CF_BACK_ROWS];
static bool flipped;
static bool flipping;

static library_index_t *albums;
static int album_count;
static int32_t scroll;
static int32_t scroll_max;
static int centre;
static bool portrait;
static int mid_x;
static int mid_y;
static int pitch_far;
static int layout_front = -1;
static int sheet_w, sheet_h;
static bool sheet_dragging;
static bool sheet_open;
static bool sheet_ready; // the buffers are allocated and the album list is open

static bool enabled;
static bool enabled_loaded;

// One window of album names and paths around the middle, so drawing the crate
// does not go to the database for every place every time.
#define CF_WINDOW 16
typedef struct {
	char name[192];
	char artist[256];
	char path[512];
	bool has_path;
} cf_row_t;
static cf_row_t window_rows[CF_WINDOW];
static int window_first = -1;
static int window_count;

static void relayout(void);
static void sheet_park(void);

static int layout_base = INT32_MIN;
static int priority_id = -1;
static bool log_timing;
static uint32_t request_started[CF_SLOTS];
static unsigned timing_count;
static uint64_t timing_total;
static uint32_t timing_max;

// ---------------------------------------------------------------------------
// the setting
// ---------------------------------------------------------------------------

static void sheet_layout(void);

bool coverflow_portrait(void) {
	return config_get_int("library", "coverflow_portrait", 0) != 0;
}

void coverflow_set_portrait(bool on) {
	config_set_int("library", "coverflow_portrait", on);
	config_save();
}

bool coverflow_enabled(void) {
	if (!enabled_loaded) {
		enabled_loaded = true;
		enabled = config_get_int("library", "coverflow", 0) != 0;
	}
	return enabled;
}

void coverflow_set_enabled(bool on) {
	if (coverflow_enabled() == on) {
		return;
	}
	enabled = on;
	config_set_int("library", "coverflow", on ? 1 : 0);
	config_save();
}

// ---------------------------------------------------------------------------
// The projection
//
// For a square standing at an angle about a horizontal axis: call t the
// distance down the finished bitmap, 0 at the near edge and 1 at the far one,
// and s the ratio of the far edge's width to the near one. The plane's depth
// grows evenly across the record but not across the screen, and dividing by it
// gives both numbers this needs:
//
//     denom = (1 - t) + t*s      how wide this row is, as a fraction of the
//                                near edge. Linear, because the sloping sides
//                                of a projected square are still straight lines.
//
//     v     = t*s / denom        which row of the source shows here. NOT t:
//                                that division is the perspective, the reason
//                                the far half of the record carries more of the
//                                picture than the near half.
//
// A plain squeeze is this with s fixed at 1.
//
// The angle is not quantised: `height` comes straight from how far the place is
// from the middle, and everything else follows from it. Fixed point 16.16, and
// 64-bit only in the per-row arithmetic -- sixty to two hundred rows, not per
// pixel.
// ---------------------------------------------------------------------------

// The far edge that goes with a height, in 16.16 of the near edge: one number
// decides the whole shape.
//
// In 16.16 and not in percent. Percent has only thirty-nine values between
// facing the viewer and fully turned, over a hundred and twenty heights, so the
// far edge moved three pixels at a time and stood still in between -- which is
// visible as a stutter at exactly the moment a record comes round to the front.
static int32_t height_to_far(int height) {
	int turn = CF_MID_W - height; // 0 flat, CF_MID_W - CF_LEAN_H fully turned
	int span = CF_MID_W - CF_LEAN_H;
	int32_t full = (int32_t)(((int64_t)CF_FAR_PCT << 16) / 100);
	return 65536 - (int32_t)(((int64_t)(65536 - full) * turn) / span);
}

// Turns `src` (a CF_MID_W square, RGB565) into a trapezoid `height` tall in
// `dst` (RGB565A8: the colour map followed by the alpha map, the alpha stride
// half the colour one -- which is what LVGL assumes, see lv_draw_sw_img.c).
//
// `near_bottom` tells the two sides apart. A record BELOW the middle leans back
// with its bottom edge nearest, so the table is walked backwards -- and the
// picture is read backwards with it, or the record comes out upside down.
// Square root in 16.16, by halving the interval. Sixteen turns, no floating
// point, and it runs once per row and not once per pixel.
static int32_t isqrt16(int32_t x) {
	if (x <= 0) {
		return 0;
	}
	int32_t lo = 0, hi = 65536;
	while (lo < hi) {
		int32_t mid = (lo + hi + 1) >> 1;
		if ((int64_t)mid * mid <= ((int64_t)x << 16)) {
			lo = mid;
		} else {
			hi = mid - 1;
		}
	}
	return lo;
}

static void warp_square(const uint16_t *src, int height, bool near_bottom, uint8_t *dst) {
	const int W = CF_MID_W;
	size_t rgb_bytes = (size_t)W * height * 2;
	const int32_t s = height_to_far(height);

	for (int y = 0; y < height; y++) {
		// The centre of the row, not its top edge: sampling the edge shifts the
		// whole picture up by half a row and loses the last one.
		int row_in_table = near_bottom ? height - 1 - y : y;
		int32_t t = (int32_t)(((int64_t)(2 * row_in_table + 1) << 16) / (2 * height));
		int32_t ts = (int32_t)(((int64_t)t * s) >> 16);
		int32_t denom = (65536 - t) + ts;
		int32_t v = (int32_t)(((int64_t)ts << 16) / denom);
		if (near_bottom) {
			v = 65536 - v;
		}
		// Brightness follows the width, so it fades at the rate the projection
		// narrows rather than at a rate of its own -- but through a square root,
		// so the near part of the record keeps its colour and the fall is
		// gathered at the far edge. A record facing the viewer has no far edge
		// to fade towards, and dividing by the span between the two edges would
		// be dividing by nothing: it keeps all its colour.
		int32_t span = 65536 - s;
		unsigned shade = 256u;
		if (span > 0) {
			int32_t lit = (int32_t)(((int64_t)(denom - s) << 16) / span); // 0 far, 65536 near
			if (lit < 0) {
				lit = 0;
			}
			shade = (unsigned)(CF_FAR_SHADE + (int)(((int64_t)(256 - CF_FAR_SHADE) * isqrt16(lit)) >> 16));
		}

		// The width in sixteenths of a pixel, so the two sloping sides land on
		// a fraction of a pixel and are drawn as one. Rounded to whole pixels
		// they were a staircase, and a staircase is what a leaning record must
		// not have: it is the one edge the eye follows all the way down.
		int32_t width16 = (int32_t)(((int64_t)W * denom) >> 12); // 16ths
		int width = (int)(width16 >> 4);
		if (width < 1) {
			width = 1;
			width16 = 16;
		}
		// What is left over after the whole pixels, split between the two sides:
		// the row overhangs by half of it at each end, not by all of it at both.
		int edge = (int)(width16 & 15);
		int x0 = (W - width) / 2;
		int line = (int)(((int64_t)v * W) >> 16);
		if (line < 0) {
			line = 0;
		} else if (line >= W) {
			line = W - 1;
		}

		const uint16_t *srow = src + (size_t)line * W;
		uint16_t *drgb = (uint16_t *)dst + (portrait ? y : y * W);
		int pixel_step = portrait ? height : 1;
		uint8_t *dalpha = dst + rgb_bytes + (size_t)y * W;
		if (portrait) {
			for (int x = 0; x < W; x++) dst[rgb_bytes + x * height + y] = 0;
			for (int x = x0; x < x0 + width; x++) dst[rgb_bytes + x * height + y] = 255;
		} else {
			memset(dalpha, 0, (size_t)x0);
			memset(dalpha + x0, 0xFF, (size_t)width);
			memset(dalpha + x0 + width, 0, (size_t)(W - x0 - width));
		}

		// The fraction of a pixel the shape overhangs by, one on each side.
		uint8_t soft = (uint8_t)(edge * 255 / 32);
		if (soft) {
			if (x0 > 0) {
				dst[rgb_bytes + (portrait ? (x0 - 1) * height + y : y * W + x0 - 1)] = soft;
			}
			if (x0 + width < W) {
				dst[rgb_bytes + (portrait ? (x0 + width) * height + y : y * W + x0 + width)] = soft;
			}
		}

		// Across the row the picture is stretched to the width this row projects
		// to: the division by depth has already been done, once, in picking that
		// width and that source row.
		int32_t step = (int32_t)(((int64_t)W << 16) / width);
		int32_t u = step / 2;
		uint16_t *d = drgb + x0 * pixel_step;
		for (int x = 0; x < width; x++) {
			int sx = u >> 16;
			u += step;
			if (sx >= W) {
				sx = W - 1;
			}
			uint16_t c = portrait ? src[sx * W + line] : srow[sx];
			unsigned r = (((c >> 11) & 0x1Fu) * shade) >> 8;
			unsigned g = (((c >> 5) & 0x3Fu) * shade) >> 8;
			unsigned b = ((c & 0x1Fu) * shade) >> 8;
			d[x * pixel_step] = (uint16_t)((r << 11) | (g << 5) | b);
		}

		// The two soft pixels take the colour of the one beside them: their
		// alpha is what draws the edge, and a black pixel under it would put a
		// dark fringe all the way down both sides.
		if (soft) {
			if (x0 > 0) {
				drgb[(x0 - 1) * pixel_step] = d[0];
			}
			if (x0 + width < W) {
				drgb[(x0 + width) * pixel_step] = d[(width - 1) * pixel_step];
			}
		}
	}
}

// ---------------------------------------------------------------------------
// The face of a record
//
// Built once per place per album: the card, and on it either the artwork or the
// album glyph. Everything the crate draws goes through here, so whatever a
// place is showing is turned by the same arithmetic -- there is no object
// standing in front of the projection, staying flat.
// ---------------------------------------------------------------------------

static uint16_t rgb565_of(lv_color_t c) {
	return (uint16_t)(((c.red & 0xF8) << 8) | ((c.green & 0xFC) << 3) | (c.blue >> 3));
}

static void face_fill(uint16_t *face, lv_color_t colour) {
	uint16_t c = rgb565_of(colour);
	int n = CF_MID_W * CF_MID_W;
	for (int i = 0; i < n; i++) {
		face[i] = c;
	}
}

// Rotate the original pixels a quarter-turn counterclockwise as they are
// printed onto the face. A moving sleeve can then read consecutive rows.
static uint16_t *face_pixel(uint16_t *face, int x, int y) {
	return face + (portrait ? (size_t)y * CF_MID_W + x : (size_t)(CF_MID_W - 1 - x) * CF_MID_W + y);
}

// Lays an ARGB8888 glyph (which is what every icon in this player is) over the
// card, tinted, with its own alpha.
//
// Drawn at its own size, one pixel to one pixel. The glyph handed in must be
// rasterised at the size it is drawn at (icon_album_big): enlarging a small
// icon to fill a 210 px record puts a staircase on every curve.
static void face_draw_glyph(uint16_t *face, const lv_image_dsc_t *glyph, lv_color_t tint, unsigned opa) {
	int gw = (int)glyph->header.w;
	int gh = (int)glyph->header.h;
	if (gw <= 0 || gh <= 0 || gw > CF_MID_W || gh > CF_MID_W) {
		return;
	}
	int ox = (CF_MID_W - gw) / 2;
	int oy = (CF_MID_W - gh) / 2;
	unsigned tr = tint.red, tg = tint.green, tb = tint.blue;

	for (int y = 0; y < gh; y++) {
		const uint8_t *srow = glyph->data + (size_t)y * glyph->header.stride;
		for (int x = 0; x < gw; x++) {
			unsigned a = srow[x * 4 + 3] * opa / 255;
			if (!a) {
				continue;
			}
			uint16_t *dst = face_pixel(face, ox + x, oy + y);
			uint16_t c = *dst;
			unsigned r = ((c >> 11) & 0x1F) << 3;
			unsigned g = ((c >> 5) & 0x3F) << 2;
			unsigned b = (c & 0x1F) << 3;
			r = (tr * a + r * (255 - a)) / 255;
			g = (tg * a + g * (255 - a)) / 255;
			b = (tb * a + b * (255 - a)) / 255;
			*dst = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
		}
	}
}

// The artwork, centred on the card. Whatever size it came back at: a sleeve
// that is not square keeps its shape and the card shows around it, which is
// what a record with a smaller label printed on it looks like.
static void face_draw_cover(uint16_t *face, const cover_image_t *cover) {
	int w = (int)cover->dsc.header.w;
	int h = (int)cover->dsc.header.h;
	if (!cover->pixels || w <= 0 || h <= 0) {
		return;
	}
	int stride = (int)cover->dsc.header.stride / 2;
	int ox = (CF_MID_W - w) / 2;
	int oy = (CF_MID_W - h) / 2;
	int x0 = ox < 0 ? -ox : 0;
	int y0 = oy < 0 ? -oy : 0;
	int x1 = ox + w > CF_MID_W ? CF_MID_W - ox : w;
	int y1 = oy + h > CF_MID_W ? CF_MID_W - oy : h;

	for (int y = y0; y < y1; y++) {
		const uint16_t *srow = (const uint16_t *)cover->pixels + (size_t)y * stride;
		for (int x = x0; x < x1; x++) {
			*face_pixel(face, ox + x, oy + y) = srow[x];
		}
	}
}

// The record with its sleeve printed on it. The cover is not kept afterwards:
// what the crate draws from is the face.
static void face_paint(cf_slot_t *slot, const cover_image_t *cover) {
	if (!slot->face) {
		return;
	}
	face_fill((uint16_t *)slot->face, theme()->surface);
	face_draw_cover((uint16_t *)slot->face, cover);
	slot->warp_h = -1; // the turned copy is out of date
}

// The empty record: the card and the album glyph, and nothing else.
static void face_reset(cf_slot_t *slot) {
	if (!slot->face) {
		return;
	}
	face_fill((uint16_t *)slot->face, theme()->surface);
	face_draw_glyph((uint16_t *)slot->face, &icon_album_big, theme()->text_secondary, 90);
	slot->warp_h = -1; // the turned copy is out of date
}

// ---------------------------------------------------------------------------
// the album window
// ---------------------------------------------------------------------------

typedef struct {
	int written;
} fill_t;

static bool window_fill_cb(const char *name, const char *path, const char *artist, void *user) {
	fill_t *fill = user;
	if (fill->written >= CF_WINDOW) {
		return false;
	}
	cf_row_t *row = &window_rows[fill->written++];
	snprintf(row->name, sizeof(row->name), "%s", name ? name : "");
	snprintf(row->artist, sizeof(row->artist), "%s", artist ? artist : "");
	row->has_path = path && path[0];
	snprintf(row->path, sizeof(row->path), "%s", row->has_path ? path : "");
	return true;
}

// Makes sure `index` is inside the cached window, re-reading it if not. A
// screenful at a time rather than a row at a time: the crate is walked, so the
// next read is nearly always the one after this.
static void window_cover(int index) {
	if (!albums || album_count <= 0) {
		window_first = -1;
		window_count = 0;
		return;
	}
	if (window_first >= 0 && index >= window_first && index < window_first + window_count) {
		return;
	}

	int first = index - CF_WINDOW / 2;
	if (first + CF_WINDOW > album_count) {
		first = album_count - CF_WINDOW;
	}
	if (first < 0) {
		first = 0;
	}

	fill_t fill = {0};
	library_index_window(albums, first, CF_WINDOW, window_fill_cb, &fill);
	window_first = fill.written > 0 ? first : -1;
	window_count = fill.written;
}

static const cf_row_t *album_at(int index) {
	if (index < 0 || index >= album_count) {
		return NULL;
	}
	window_cover(index);
	if (window_first < 0 || index < window_first || index >= window_first + window_count) {
		return NULL;
	}
	return &window_rows[index - window_first];
}

// ---------------------------------------------------------------------------
// the places
// ---------------------------------------------------------------------------

// An album keeps the same loader slot as it moves around the visible window.
static int slot_id(int i) {
	int base = layout_base == INT32_MIN ? 0 : layout_base;
	return COVERLOADER_COVERFLOW_BASE + (base % CF_SLOTS + i) % CF_SLOTS;
}

// Where the middle of a place sits, as an offset down the column. `d` is 16.16
// places and may be anything in between.
static int place_offset(int32_t d) {
	int32_t away = d < 0 ? -d : d;
	int32_t near_part = LV_MIN(away, CF_ONE);
	// Ease out of the central gap to match the spacing of the folded stack.
	int32_t eased = near_part + (int32_t)(((int64_t)near_part * (CF_ONE - near_part)) >> 16);
	int32_t px = (int32_t)(((int64_t)away * pitch_far + (int64_t)eased * (CF_PITCH_NEAR - pitch_far)) >> 16);
	// Rotating the player clockwise maps increasing display Y to the left.
	return d < 0 ? px : -px;
}

static int place_fold(int32_t d) {
	int32_t t = LV_MIN(abs(d), CF_ONE);
	int32_t squared = (int32_t)(((int64_t)t * t) >> 16);
	return (int)(((int64_t)squared * (3 * CF_ONE - 2 * t)) >> 16);
}

static int place_scale(int fold) {
	return LV_SCALE_NONE + (int)(((int64_t)(CF_FRONT_SCALE - LV_SCALE_NONE) * (CF_ONE - fold)) >> 16);
}

// The outermost record fades over one place before its slot is recycled.
// Smoothstep keeps the opacity continuous at both ends as the drag reverses.
static lv_opa_t place_opacity(int32_t d) {
	int32_t away = d < 0 ? -d : d;
	int full = CF_BEFORE * CF_ONE;
	if (away <= full) {
		return LV_OPA_COVER;
	}
	if (away >= full + CF_ONE) {
		return LV_OPA_TRANSP;
	}
	int t = (full + CF_ONE - away) >> 8;
	return (lv_opa_t)((t * t * (768 - 2 * t) * 255u + (1u << 23)) >> 24);
}

// The tallest a place can ever be drawn. Only the two either side of the middle
// come round to facing the viewer; the rest are always turned as far as they
// go, and their turned copy is a third of the size.
static int slot_max_height(int i) {
	int away = i <= CF_BEFORE ? CF_BEFORE - i : i - CF_BEFORE - 1;
	return away == 0 ? CF_MID_W : CF_LEAN_H;
}

// Turns a place's face to the height its position asks for, and hands the
// result to LVGL. Does nothing when the height has not moved: the picture on
// screen is already the right one.
static void slot_turn(int i, int height) {
	cf_slot_t *slot = &slots[i];
	if (!slot->face || !slot->warp) {
		return;
	}
	if (height > slot->warp_max_h) {
		height = slot->warp_max_h;
	}
	if (slot->warp_h != height) {
		warp_square((const uint16_t *)slot->face, height, (i <= CF_BEFORE) != portrait, slot->warp);
		slot->warp_h = height;
	} else if (slot->warp_dsc.data == slot->warp) {
		return;
	}
	slot->warp_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
	slot->warp_dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;
	slot->warp_dsc.header.w = portrait ? height : CF_MID_W;
	slot->warp_dsc.header.h = portrait ? CF_MID_W : height;
	slot->warp_dsc.header.stride = slot->warp_dsc.header.w * 2;
	slot->warp_dsc.data_size = (uint32_t)CF_MID_W * height * 3;
	slot->warp_dsc.data = slot->warp;
	// The image cache is off in this build (LV_CACHE_DEF_SIZE is 0), so the same
	// descriptor with new contents and a new height is simply read again.
	lv_image_set_src(slot->image, &slot->warp_dsc);
}

static void slot_bind(int i) {
	cf_slot_t *slot = &slots[i];
	int base = scroll >> 16;
	int index = base + i - CF_BEFORE;
	int32_t d = (i - CF_BEFORE) * CF_ONE - (scroll - (base << 16));

	const cf_row_t *album = album_at(index);
	if (!album) {
		if (slot->index != -1) {
			if (slot->requested) {
				coverloader_release(slot_id(i));
				slot->requested = false;
			}
			slot->index = -1;
			slot->settled = false;
		}
		lv_obj_set_hidden(slot->image, true);
		return;
	}
	lv_opa_t opacity = place_opacity(d);
	if (slot->opacity != opacity) {
		slot->opacity = opacity;
		lv_obj_set_style_image_opa(slot->image, opacity, 0);
	}
	if (i != CF_BEFORE || (!flipping && !flipped)) {
		lv_obj_set_hidden(slot->image, opacity == LV_OPA_TRANSP);
	}

	if (slot->index != index) {
		if (slot->requested) {
			coverloader_release(slot_id(i));
			slot->requested = false;
		}
		slot->index = index;
		slot->settled = false;
		// A record this place has never held. What shows until its sleeve
		// arrives is a blank record -- the card and the album glyph, turned by
		// the same arithmetic as everything else. The five that merely moved up
		// a place do not come through here: faces_rotate() brought their faces
		// with them.
		face_reset(slot);
	}

	// Everything else is asked for straight away, moving or not. Holding the
	// requests back while the column moved is what emptied the crate during a
	// scroll.
	if (!slot->requested && !slot->settled) {
		if (album->has_path) {
			int id = slot_id(i);
			if (log_timing) {
				request_started[id - COVERLOADER_COVERFLOW_BASE] = lv_tick_get();
			}
			coverloader_request(id, album->path, CF_MID_W);
			slot->requested = true;
			lv_timer_resume(poll_timer);
		} else {
			slot->settled = true;
		}
	}

	int fold = place_fold(d);
	int height = CF_MID_W - ((fold * (CF_MID_W - CF_LEAN_H)) >> 16);
	slot_turn(i, height);
	if (slot->warp_h > 0) {
		height = slot->warp_h;
	}
	int offset = (portrait ? -place_offset(d) : place_offset(d)) - height / 2;
	lv_obj_set_pos(slot->image, portrait ? mid_x + offset : mid_x - CF_MID_W / 2,
				   portrait ? mid_y - CF_MID_W / 2 : mid_y + offset);
	if (i != CF_BEFORE || (!flipping && !flipped)) {
		lv_image_set_scale(slot->image, place_scale(fold));
	}
}

// ---------------------------------------------------------------------------
// Moving the column without losing the pictures
//
// When the selection advances by one place, most of the faces are already
// loaded in adjacent slots. Rebinding each slot from scratch would throw
// those faces away and ask for them again, emptying the
// crate for as long as the finger keeps moving.
//
// Move the turned bitmap with the face whenever the destination can use
// it. The two full-height buffers stay reserved for slots that can face
// forward. This avoids rebuilding the whole stack at every crossed album.
// ---------------------------------------------------------------------------

static void faces_rotate(int delta) {
	cf_slot_t old[CF_SLOTS];
	bool warp_used[CF_SLOTS] = {0};
	memcpy(old, slots, sizeof(old));
	for (int i = 0; i < CF_SLOTS; i++) {
		int to = i - delta;
		if ((to < 0 || to >= CF_SLOTS) && old[i].requested) {
			coverloader_release(slot_id(i));
		}
	}

	for (int i = 0; i < CF_SLOTS; i++) {
		int from = (i + delta + CF_SLOTS) % CF_SLOTS;
		cf_slot_t *slot = &slots[i];
		slot->face = old[from].face;
		slot->warp = NULL;
		slot->warp_h = -1;
		bool retained = from == i + delta;
		slot->index = retained ? old[from].index : -1;
		slot->settled = retained && old[from].settled;
		slot->requested = retained && old[from].requested;
		if (retained && old[from].warp_max_h == slot->warp_max_h) {
			slot->warp = old[from].warp;
			warp_used[from] = true;
			if ((i <= CF_BEFORE) == (from <= CF_BEFORE)) {
				slot->warp_h = old[from].warp_h;
			}
		}
	}
	for (int i = 0; i < CF_SLOTS; i++) {
		cf_slot_t *slot = &slots[i];
		if (slot->warp) {
			continue;
		}
		for (int from = 0; from < CF_SLOTS; from++) {
			if (!warp_used[from] && old[from].warp_max_h == slot->warp_max_h) {
				slot->warp = old[from].warp;
				warp_used[from] = true;
				break;
			}
		}
	}
}

static void stack_covers(int closest) {
	if (layout_front == closest) {
		return;
	}
	if (layout_front >= 0) {
		lv_obj_move_foreground(slots[closest].image);
		layout_front = closest;
		return;
	}
	layout_front = closest;
	// At the midpoint the two foremost sleeves clear one another. Switch
	// depth there so an incoming sleeve never jumps on top of its neighbor.
	int centre_twice = 2 * CF_BEFORE + 1;
	int order = 0;
	for (int distance = CF_SLOTS * 2 - 1; distance > 0; distance -= 2) {
		int left = (centre_twice - distance) / 2;
		int right = (centre_twice + distance) / 2;
		int farther = closest == CF_BEFORE ? right : left;
		int nearer = closest == CF_BEFORE ? left : right;
		if (farther >= 0 && farther < CF_SLOTS) {
			lv_obj_move_to_index(slots[farther].image, order++);
		}
		if (nearer >= 0 && nearer < CF_SLOTS) {
			lv_obj_move_to_index(slots[nearer].image, order++);
		}
	}
}

static void relayout(void) {
	int base = scroll >> 16;
	if (layout_base != INT32_MIN && base != layout_base && slots[0].face) {
		int delta = base - layout_base;
		if (delta > -CF_SLOTS && delta < CF_SLOTS) {
			faces_rotate(delta);
		} else {
			for (int i = 0; i < CF_SLOTS; i++) {
				if (slots[i].requested) {
					coverloader_release(slot_id(i));
					slots[i].requested = false;
				}
				slots[i].index = -1;
				slots[i].settled = false;
				face_reset(&slots[i]);
			}
		}
	}
	layout_base = base;

	int closest = CF_BEFORE + (scroll - (base << 16) >= CF_ONE / 2);
	stack_covers(closest);
	int id = slot_id(closest);
	if (id != priority_id) {
		coverloader_prioritize(id);
		priority_id = id;
	}
	slot_bind(closest);
	for (int i = 0; i < CF_SLOTS; i++) {
		if (i != closest) {
			slot_bind(i);
		}
	}
}

static void refresh_title(void) {
	const cf_row_t *album = album_at(centre);
	// The row's name is the album's value (name and key, see library.h).
	char shown[256];
	library_album_title(album ? album->name : "", shown, sizeof(shown));
	lv_label_set_text(title_label, shown);
	lv_label_set_text(artist_label, album ? album->artist : "");
	lv_obj_set_hidden(artist_label, !album || !album->artist[0]);
	if (album_count <= 0) {
		lv_obj_set_hidden(empty_label, false);
	} else {
		lv_obj_set_hidden(empty_label, true);
	}
}

// Moves the column to an absolute position and redraws it. The name under the
// crate follows the record nearest the middle, so it changes halfway between
// two rather than only when everything has come to rest.
static void scroll_set(int64_t value) {
	if (value < 0) {
		value = 0;
	}
	if (value > scroll_max) {
		value = scroll_max;
	}
	if (value == scroll) {
		return;
	}
	scroll = value;
	int nearest = (int)(((int64_t)scroll + CF_ONE / 2) >> 16);
	relayout();
	if (nearest != centre) {
		centre = nearest;
		refresh_title();
	}
}

static void scroll_anim_cb(void *var, int32_t v) {
	(void)var;
	scroll_set(v);
}

// The column has come to rest.
static void scroll_idle(void) {
	relayout();
	lv_timer_resume(poll_timer);
}

static void scroll_anim_done_cb(lv_anim_t *a) {
	(void)a;
	scroll_idle();
}

// Collects whatever the worker has finished. The timer pauses itself the moment
// nothing is outstanding, so a crate sitting still costs nothing.
static void poll_cb(lv_timer_t *timer) {
	(void)timer;
	lv_timer_pause(poll_timer);
	if (!sheet_ready) {
		return;
	}

	bool waiting = false;
	bool changed = false;
	for (int i = 0; i < CF_SLOTS; i++) {
		cf_slot_t *slot = &slots[i];
		if (!slot->requested || slot->settled) {
			continue;
		}
		cover_image_t image;
		bool finished = false;
		int id = slot_id(i);
		if (coverloader_take(id, &image, &finished)) {
			// Print the sleeve onto the record, then release its pixel buffer.
			face_paint(slot, &image);
			cover_free(&image);
			if (log_timing) {
				uint32_t elapsed = lv_tick_elaps(request_started[id - COVERLOADER_COVERFLOW_BASE]);
				timing_total += elapsed;
				timing_count++;
				if (elapsed > timing_max) {
					timing_max = elapsed;
				}
			}
			changed = true;
		}
		if (finished) {
			slot->requested = false;
			slot->settled = true;
		} else {
			waiting = true;
		}
	}
	if (changed) {
		relayout();
	}
	if (waiting) {
		lv_timer_resume(poll_timer);
	}
}

// ---------------------------------------------------------------------------
// The back of the record
//
// A tap on the middle cover turns it round: the record narrows to nothing about
// its middle -- and since the card is printed on the same bitmap as the sleeve,
// the whole thing turns and not only what is on it -- and the back opens out of
// nothing in its place, the same way. Closing runs the two steps backwards.
//
// The back carries the album's tracks and nothing else: no artwork and no
// glyph, because the picture is the thing that has just been turned over. It is
// built out of the same pieces popover.c uses: a black veil at sixty per cent,
// a surface-coloured card with a sixteen-pixel radius, no border, no shadow and
// no outline of LVGL's, rows separated by a hairline of the secondary text
// colour at twenty per cent.
// ---------------------------------------------------------------------------

typedef struct {
	int written;
	char artist[192];
} track_fill_t;

static bool back_cover_matches(const char *path) {
	if (!back_preload_started) {
		return false;
	}
	if (strcmp(back_cover_path, path) == 0) {
		return true;
	}
	uint64_t selected, album;
	return cover_known_id(path, &selected) && cover_known_id(back_cover_path, &album) && selected == album;
}

static void track_clicked_cb(lv_event_t *e) {
	if (player_sheet_drag_active() || switcher_back_drag_active()) {
		return; // a swipe across the list, not a tap
	}
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	if (!back_ix || index < 0 || index >= back_count) {
		return;
	}

	// The queue is this album, so next and previous walk the record rather than
	// the folder the file happens to live in. The handle is cloned, not handed
	// over: the card keeps its own to draw from.
	if (device_state_play_index(library_index_clone(back_ix), index)) {
		char path[512];
		if (playlist_current_path(path, sizeof(path)) && back_cover_matches(path)) {
			player_stage_album_cover(path, back_cover_path);
			// The player now owns the handoff, including work still decoding.
			back_preload_started = false;
		}
		// Say which record is playing: "play consecutive albums" needs to know
		// what is ending to pick what comes next. The name comes from back_album
		// and not from the title label: the label is in LV_LABEL_LONG_DOT, which
		// overwrites its own buffer with dots, so a name too long for the card
		// would be looked up in the library as "Somethin..." and never found.
		playlist_set_album(back_album);
		player_refresh_now_playing();
	}
	sheet_park();
	switch_screen(player_screen);
}

static void back_rotate_text(lv_obj_t *text, int x) {
	lv_obj_align(text, LV_ALIGN_CENTER, x, 0);
	lv_obj_set_style_transform_pivot_x(text, lv_pct(50), 0);
	lv_obj_set_style_transform_pivot_y(text, lv_pct(50), 0);
	lv_obj_set_style_transform_rotation(text, -900, 0);
}

static void back_row_release(cf_back_row_t *row) {
	lv_image_set_src(row->image, NULL);
	lv_draw_buf_destroy(row->pixels);
	row->pixels = NULL;
	lv_obj_set_hidden(row->text, false);
}

// Keep the visible rows and a small lookahead in panel-native pixels.
static void back_cache_rows(void) {
	if (portrait || back_caching) {
		return;
	}
	back_caching = true;
	int scroll_x = LV_MAX(0, lv_obj_get_scroll_x(back_list));
	int first = LV_MAX(0, scroll_x / CF_BACK_ROW_H - 1);
	int last = LV_MIN(back_rows_count, (scroll_x + lv_obj_get_width(back_list)) / CF_BACK_ROW_H + 2);
	for (int i = 0; i < back_rows_count; i++) {
		if ((i < first - 2 || i >= last + 2) && back_rows[i].pixels) {
			back_row_release(&back_rows[i]);
		}
	}
	for (int i = first; i < last; i++) {
		cf_back_row_t *row = &back_rows[i];
		if (row->pixels) {
			continue;
		}
		lv_obj_set_style_transform_rotation(row->text, 0, 0);
		lv_draw_buf_t *text = lv_snapshot_take(row->text, LV_COLOR_FORMAT_ARGB8888);
		lv_obj_set_style_transform_rotation(row->text, -900, 0);
		if (!text) {
			break;
		}
		row->pixels = lv_draw_buf_create(text->header.h, text->header.w, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
		if (row->pixels) {
			lv_draw_rotate(text->data, row->pixels->data, text->header.w, text->header.h,
						   text->header.stride, row->pixels->header.stride,
						   LV_DISPLAY_ROTATION_90, LV_COLOR_FORMAT_ARGB8888);
			lv_image_set_src(row->image, row->pixels);
			lv_obj_set_hidden(row->text, true);
		}
		lv_draw_buf_destroy(text);
		if (!row->pixels) {
			break;
		}
	}
	back_caching = false;
}

static void back_list_scroll_cb(lv_event_t *e) {
	(void)e;
	if (flipped && !flipping) {
		back_cache_rows();
	}
}

static bool track_fill_cb(const char *name, const char *path, const char *artist, void *user) {
	track_fill_t *fill = user;
	if (fill->written >= CF_BACK_ROWS) {
		return false;
	}
	if (fill->written == 0) {
		if (artist && artist[0]) {
			snprintf(fill->artist, sizeof(fill->artist), "%s", artist);
		}
		if (path) {
			snprintf(back_cover_path, sizeof(back_cover_path), "%s", path);
		}
	}
	int number = ++fill->written;

	lv_obj_t *row = lv_obj_create(back_list);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row, portrait ? lv_pct(100) : CF_BACK_ROW_H, portrait ? CF_BACK_ROW_H : lv_pct(100));
	lv_obj_set_style_radius(row, 8, 0);
	lv_obj_add_style(row, &theme_style_card_pressed, LV_STATE_PRESSED);
	lv_obj_set_scrollable(row, false);
	lv_obj_set_clickable(row, true);
	lv_obj_add_event_cb(row, track_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)(number - 1));

	cf_back_row_t *cached = &back_rows[number - 1];
	lv_obj_t *text = lv_obj_create(row);
	cached->text = text;
	lv_obj_remove_style_all(text);
	lv_obj_set_size(text, back_width - 2 * CF_BACK_PAD, lv_font_get_line_height(&font_ui_24));
	lv_obj_set_flex_flow(text, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(text, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(text, 12, 0);
	lv_obj_set_scrollable(text, false);
	lv_obj_set_clickable(text, false);
	if (portrait) lv_obj_center(text);
	else back_rotate_text(text, 0);
	cached->image = lv_image_create(row);
	lv_obj_set_clickable(cached->image, false);
	lv_obj_center(cached->image);

	// The running number stands in for the artwork the rows do not carry: it is
	// what makes the list read as the back of one record rather than as a
	// fragment of the library.
	lv_obj_t *num = lv_label_create(text);
	lv_obj_set_width(num, 34);
	lv_obj_set_style_text_align(num, LV_TEXT_ALIGN_RIGHT, 0);
	lv_obj_add_style(num, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(num, &font_ui_22, 0);
	lv_label_set_text_fmt(num, "%d", number);

	lv_obj_t *label = lv_label_create(text);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_obj_set_flex_grow(label, 1);
	// One line, always. LV_LABEL_LONG_DOT wraps before it truncates, and a long
	// title on two lines grows the row into the one under it.
	lv_obj_set_height(label, lv_font_get_line_height(&font_ui_24));
	lv_obj_set_style_text_color(label, theme()->text_primary, 0);
	lv_obj_set_style_text_font(label, &font_ui_24, 0);
	lv_label_set_text(label, name ? name : "");

	// A hairline under every row but the last, drawn as a child of the row so it
	// travels with it and needs no second pass over the list.
	lv_obj_t *sep = lv_obj_create(row);
	lv_obj_remove_style_all(sep);
	lv_obj_set_size(sep, portrait ? lv_pct(100) : 1, portrait ? 1 : lv_pct(100));
	lv_obj_set_style_bg_color(sep, theme()->text_secondary, 0);
	lv_obj_set_style_bg_opa(sep, LV_OPA_20, 0);
	lv_obj_set_ignore_layout(sep, true);
	lv_obj_align(sep, portrait ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_RIGHT_MID, 0, 0);
	return true;
}

static void back_close_index(void) {
	for (int i = 0; i < back_rows_count; i++) {
		cf_back_row_t *row = &back_rows[i];
		back_row_release(row);
		*row = (cf_back_row_t){0};
	}
	back_rows_count = 0;
	if (back_preload_started) {
		coverloader_cancel_album_prefetch();
		back_preload_started = false;
	}
	back_cover_path[0] = '\0';
	if (back_ix) {
		library_index_close(back_ix);
		back_ix = NULL;
	}
	back_count = 0;
}

static void back_fill(const char *album) {
	back_close_index();
	lv_obj_clean(back_list);
	snprintf(back_album, sizeof(back_album), "%s", album ? album : "");
	char shown[sizeof(back_album)];
	library_album_title(back_album, shown, sizeof(shown));
	lv_label_set_text(back_title, shown);
	lv_label_set_text(back_sub, "");
	if (!back_album[0]) {
		return;
	}

	back_ix =
		library_index_open(LIBRARY_LIST_TRACKS, LIBRARY_FILTER_ALBUM, back_album, LIBRARY_ORDER_DEFAULT, false);
	if (!back_ix) {
		return;
	}
	track_fill_t fill = {0};
	library_index_window(back_ix, 0, CF_BACK_ROWS, track_fill_cb, &fill);
	back_count = library_index_count(back_ix);
	back_rows_count = fill.written;
	if (fill.artist[0]) {
		lv_label_set_text(back_sub, fill.artist);
	}
	if (fill.written > 0) {
		// The last row keeps no hairline: a line under the final entry reads as
		// a row that failed to load.
		lv_obj_t *last = lv_obj_get_child(back_list, fill.written - 1);
		if (last) {
			lv_obj_t *sep = lv_obj_get_child(last, -1);
			if (sep) {
				lv_obj_set_hidden(sep, true);
			}
		}
	}

	lv_obj_update_layout(back_body);
	int header_width = lv_obj_get_height(back_body);
	if (portrait) {
		int list_h = LV_MIN(fill.written * CF_BACK_ROW_H, sheet_h - header_width - 140);
		lv_obj_set_size(back_card, back_width, header_width + list_h + 2 * CF_BACK_PAD);
		lv_obj_align(back_body, LV_ALIGN_TOP_MID, 0, CF_BACK_PAD);
		lv_obj_set_size(back_list, back_width - 2 * CF_BACK_PAD, list_h);
		lv_obj_align(back_list, LV_ALIGN_TOP_MID, 0, header_width + CF_BACK_PAD);
		lv_obj_scroll_to_y(back_list, 0, LV_ANIM_OFF);
		return;
	}
	int list_width = LV_MIN(fill.written * CF_BACK_ROW_H, LV_MIN(CF_BACK_LIST_MAX, sheet_w - 134));
	int width = LV_MAX(CF_BACK_H_MIN, header_width + list_width + 2 * CF_BACK_PAD);
	int left = (width - header_width - list_width) / 2;
	lv_obj_set_width(back_card, width);
	back_rotate_text(back_body, left + header_width / 2 - width / 2);
	lv_obj_set_size(back_list, list_width, back_width - 2 * CF_BACK_PAD);
	lv_obj_set_pos(back_list, left + header_width, CF_BACK_PAD);
	lv_obj_scroll_to_x(back_list, 0, LV_ANIM_OFF);
	lv_obj_update_layout(back_card);
	back_cache_rows();
}

static void card_turn_release(void) {
	lv_obj_set_hidden(back_turn, true);
	lv_image_set_src(back_turn, NULL);
	if (back_turn_snapshot) {
		lv_draw_buf_destroy(back_turn_snapshot);
		back_turn_snapshot = NULL;
	}
	if (back_turn_frame) {
		lv_draw_buf_destroy(back_turn_frame);
		back_turn_frame = NULL;
	}
}

// Take one snapshot of the already sideways card for the width animation.
static bool card_turn_prepare(void) {
	if (portrait) return false;
	lv_obj_set_hidden(back_card, false);
	back_turn_snapshot = lv_snapshot_take(back_card, LV_COLOR_FORMAT_ARGB8888);
	if (back_turn_snapshot) {
		back_turn_frame = lv_draw_buf_create(back_turn_snapshot->header.w, back_turn_snapshot->header.h,
											LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
	}
	if (!back_turn_frame) {
		card_turn_release();
		return false;
	}
	return true;
}

// In panel coordinates the flip squeezes just the rows of the snapshot.
// Complete scanlines can be copied directly, with no layer transform or
// glyph rasterisation during the turn.
static void card_width_cb(void *obj, int32_t width) {
	lv_obj_t *image = obj;
	lv_obj_set_hidden(image, width == 0);
	if (!width) {
		return;
	}

	const lv_draw_buf_t *src = back_turn_snapshot;
	if (width == back_width) {
		lv_image_set_src(image, src);
	} else {
		int height = LV_MAX(1, (int)src->header.h * width / back_width);
		lv_draw_buf_t *dst = back_turn_frame;
		uint32_t stride = src->header.stride;
		lv_draw_buf_reshape(dst, LV_COLOR_FORMAT_ARGB8888, src->header.w, height, stride);
		uint32_t step = ((uint32_t)src->header.h << 16) / height;
		uint32_t row = step / 2;
		for (int y = 0; y < height; y++, row += step) {
			memcpy(dst->data + y * stride, src->data + (row >> 16) * stride, stride);
		}
		lv_image_set_src(image, dst);
	}

	lv_obj_set_x(image, (mid_x - sheet_w / 2) * (back_width - width) / back_width);
}

static void record_width_cb(void *obj, int32_t v) {
	lv_obj_t *image = (lv_obj_t *)obj;
	// LVGL reserves zero as a special value. One is effectively edge-on.
	if (portrait) lv_image_set_scale_x(image, LV_MAX(1, v));
	else lv_image_set_scale_y(image, LV_MAX(1, v));
}

static void back_grown_cb(lv_anim_t *a) {
	(void)a;
	card_turn_release();
	lv_obj_set_hidden(back_card, false);
	flipping = false;
	if (back_cover_path[0]) {
		player_prefetch_album_cover(back_cover_path);
		back_preload_started = true;
	}
}

static void record_narrowed_cb(lv_anim_t *a) {
	(void)a;
	lv_obj_set_hidden(slots[CF_BEFORE].image, true);

	lv_obj_set_hidden(back_veil, false);
	lv_obj_move_foreground(back_veil);
	lv_obj_move_foreground(bar_hit);
	if (!back_turn_snapshot) {
		back_grown_cb(NULL);
		return;
	}

	lv_anim_t g;
	lv_anim_init(&g);
	lv_anim_set_var(&g, back_turn);
	lv_anim_set_exec_cb(&g, card_width_cb);
	lv_anim_set_values(&g, 0, back_width);
	lv_anim_set_duration(&g, CF_BACK_TURN_MS);
	lv_anim_set_path_cb(&g, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&g, back_grown_cb);
	lv_anim_start(&g);
}

static void flip_open(void) {
	const cf_row_t *album = album_at(centre);
	if (!album || flipping || flipped || album_count <= 0) {
		return;
	}
	flipping = true;
	flipped = true;
	back_fill(album->name);
	card_turn_prepare();
	lv_obj_set_hidden(back_card, true);

	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, slots[CF_BEFORE].image);
	lv_anim_set_exec_cb(&a, record_width_cb);
	lv_anim_set_values(&a, CF_FRONT_SCALE, 1);
	lv_anim_set_duration(&a, CF_FLIP_MS);
	lv_anim_set_completed_cb(&a, record_narrowed_cb);
	lv_anim_start(&a);
}

static void record_widened_cb(lv_anim_t *a) {
	(void)a;
	flipping = false;
	relayout();
}

static void card_shrunk_cb(lv_anim_t *a) {
	(void)a;
	lv_obj_set_hidden(back_veil, true);
	lv_obj_set_hidden(back_card, true);
	card_turn_release();
	back_close_index();
	lv_obj_set_hidden(slots[CF_BEFORE].image, false);

	lv_anim_t a2;
	lv_anim_init(&a2);
	lv_anim_set_var(&a2, slots[CF_BEFORE].image);
	lv_anim_set_exec_cb(&a2, record_width_cb);
	lv_anim_set_values(&a2, 1, CF_FRONT_SCALE);
	lv_anim_set_duration(&a2, CF_FLIP_MS);
	lv_anim_set_completed_cb(&a2, record_widened_cb);
	lv_anim_start(&a2);
}

static void flip_close(bool animate) {
	if ((!flipped && !flipping) || (animate && flipping)) {
		return;
	}
	flipped = false;
	lv_anim_delete(back_turn, card_width_cb);
	lv_anim_delete(slots[CF_BEFORE].image, record_width_cb);

	if (!animate) {
		lv_obj_set_hidden(back_veil, true);
		lv_obj_set_hidden(back_card, true);
		card_turn_release();
		lv_obj_set_hidden(slots[CF_BEFORE].image, false);
		record_widened_cb(NULL);
		back_close_index();
		return;
	}

	flipping = true;
	if (!card_turn_prepare()) {
		card_shrunk_cb(NULL);
		return;
	}
	lv_obj_set_hidden(back_card, true);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, back_turn);
	lv_anim_set_exec_cb(&a, card_width_cb);
	lv_anim_set_values(&a, back_width, 0);
	lv_anim_set_duration(&a, CF_BACK_TURN_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_in);
	lv_anim_set_completed_cb(&a, card_shrunk_cb);
	lv_anim_start(&a);
}

static void back_veil_clicked_cb(lv_event_t *e) {
	(void)e;
	flip_close(true);
}

// ---------------------------------------------------------------------------
// The sheet
//
// Not a page. It comes up over the Musica grid the way the control centre comes
// down over whatever is underneath, and by the same three calls: the gesture
// moves it a pixel at a time, and only the last stretch after the release is
// animated. Its buffers exist only while it is up.
//
// They come from big_alloc() and not from malloc(), because "exist only while it
// is up" has to mean the kernel gets the pages back. A face is under the C
// library's mmap threshold, so free() would only move it to a free list and the
// resident set would stay where it was. See the note over big_alloc().
// ---------------------------------------------------------------------------

static size_t face_bytes(void) { return (size_t)CF_MID_W * CF_MID_W * 2; }

static size_t warp_bytes(const cf_slot_t *slot) { return (size_t)CF_MID_W * slot->warp_max_h * 3; }

static void buffers_free(void) {
	if (timing_count) {
		printf("coverflow: %u covers displayed, %u ms average, %u ms max\n",
			   timing_count, (unsigned)(timing_total / timing_count), timing_max);
		timing_count = 0;
		timing_total = 0;
		timing_max = 0;
	}
	for (int i = 0; i < CF_SLOTS; i++) {
		cf_slot_t *slot = &slots[i];
		if (slot->requested) {
			coverloader_release(slot_id(i));
			slot->requested = false;
		}
		lv_image_set_src(slot->image, NULL);
		big_free(slot->face, face_bytes());
		big_free(slot->warp, warp_bytes(slot));
		slot->face = NULL;
		slot->warp = NULL;
		slot->warp_h = -1;
		slot->index = -1;
		slot->settled = false;
	}

}

static bool buffers_alloc(void) {
	for (int i = 0; i < CF_SLOTS; i++) {
		cf_slot_t *slot = &slots[i];
		slot->warp_max_h = slot_max_height(i);
		slot->face = big_alloc(face_bytes());
		slot->warp = big_alloc(warp_bytes(slot));
		if (!slot->face || !slot->warp) {
			buffers_free();
			return false;
		}
		slot->index = -1;
		slot->warp_h = -1;
		slot->settled = false;
		slot->requested = false;
		face_reset(slot);
	}
	return true;
}

// Everything the sheet has to have in hand before it becomes visible, whether
// it is being animated in or dragged in a pixel at a time.
// The record in the middle when the crate was last put away, by its value
// rather than its place, so albums added or removed in between do not move it.
// Kept in [library] coverflow_album across restarts.
static char remembered[256];
static bool remembered_loaded;

static void remember_centre(void) {
	const cf_row_t *row = album_at(centre);
	if (!row || !row->name[0] || strcmp(row->name, remembered) == 0) {
		return;
	}
	snprintf(remembered, sizeof(remembered), "%s", row->name);
	config_set("library", "coverflow_album", remembered);
	config_save();
}

static bool sheet_prepare(void) {
	if (sheet_ready) {
		return true;
	}
	if (portrait != coverflow_portrait()) sheet_layout();
	if (!library_is_open()) {
		gui_notify_no_card();
		return false;
	}
	if (!buffers_alloc()) {
		return false;
	}

	albums = library_index_open(LIBRARY_LIST_ALBUMS, LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
	album_count = albums ? library_index_count(albums) : 0;
	scroll_max = album_count > 0 ? (int32_t)(album_count - 1) << 16 : 0;
	window_first = -1;
	window_count = 0;
	scroll = 0;
	centre = 0;
	if (!remembered_loaded) {
		remembered_loaded = true;
		snprintf(remembered, sizeof(remembered), "%s", config_get("library", "coverflow_album", ""));
	}
	int at = remembered[0] ? library_index_find_name(albums, remembered) : -1;
	if (at > 0 && at < album_count) {
		scroll = (int32_t)at << 16;
		centre = at;
	}
	layout_base = INT32_MIN;
	sheet_ready = true;

	relayout();
	refresh_title();
	lv_timer_resume(poll_timer);

	lv_obj_set_hidden(sheet, false);
	lv_obj_move_foreground(sheet);
	// The sheet is above the clock and battery as it reaches the top edge.
	lv_obj_move_foreground(bar_hit);
	return true;
}

// Puts everything down. Called when the sheet has finished sliding away, and
// when something else takes the screen from under it.
static void sheet_park(void) {
	lv_anim_delete(sheet, NULL);
	lv_anim_delete(NULL, scroll_anim_cb);
	sheet_open = false;
	sheet_dragging = false;
	lv_obj_set_hidden(sheet, true);
	if (!sheet_ready) {
		return;
	}
	flip_close(false);
	back_close_index();
	remember_centre();
	lv_timer_pause(poll_timer);
	buffers_free();
	if (albums) {
		library_index_close(albums);
		albums = NULL;
	}
	album_count = 0;
	window_first = -1;
	window_count = 0;
	layout_base = INT32_MIN;
	sheet_ready = false;

	lv_obj_set_y(sheet, sheet_h);
}

static void owner_unloading(lv_event_t *e) {
	(void)e;
	if (sheet_ready) {
		sheet_park();
	}
}

static void sheet_anim_y_cb(void *obj, int32_t v) { lv_obj_set_y((lv_obj_t *)obj, v); }

static void sheet_slide_done(lv_anim_t *a) {
	(void)a;
	if (!sheet_open) {
		sheet_park();
	}
}

static void sheet_slide_to(int y, bool animate) {
	lv_anim_delete(sheet, sheet_anim_y_cb);
	if (!animate) {
		lv_obj_set_y(sheet, y);
		sheet_slide_done(NULL);
		return;
	}
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, sheet);
	lv_anim_set_exec_cb(&a, sheet_anim_y_cb);
	lv_anim_set_values(&a, lv_obj_get_y_aligned(sheet), y);
	lv_anim_set_duration(&a, CF_SHEET_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, sheet_slide_done);
	lv_anim_start(&a);
}

static int drag_from_y;

static bool sheet_drag_begin(void) {
	if (sheet_dragging) {
		return true;
	}
	lv_anim_delete(sheet, sheet_anim_y_cb);
	if (!sheet_open && !sheet_prepare()) {
		return false;
	}
	sheet_dragging = true;
	drag_from_y = sheet_open ? 0 : sheet_h;
	lv_obj_set_y(sheet, drag_from_y);
	return true;
}

static void sheet_drag_update(int dy) {
	if (!sheet_dragging) {
		return;
	}
	int y = drag_from_y + dy;
	if (y < 0) {
		y = 0;
	}
	if (y > sheet_h) {
		y = sheet_h;
	}
	lv_obj_set_y(sheet, y);
}

static void sheet_drag_end(void) {
	if (!sheet_dragging) {
		return;
	}
	sheet_dragging = false;

	// A quarter of the travel decides it, in whichever direction the gesture
	// started: the same point of no return as the control centre.
	int y = lv_obj_get_y_aligned(sheet);
	int travel = y - drag_from_y;
	bool open = drag_from_y == 0 ? travel < sheet_h / 4 : travel < -sheet_h / 4;

	sheet_open = open;
	sheet_slide_to(open ? 0 : sheet_h, true);
}

void coverflow_open(void) {
	if (sheet_open) {
		return;
	}
	if (!sheet_prepare()) {
		return;
	}
	sheet_open = true;
	lv_obj_set_y(sheet, sheet_h);
	sheet_slide_to(0, true);
}

// ---------------------------------------------------------------------------
// the gesture on the column
// ---------------------------------------------------------------------------

static int32_t fling_target(int32_t velocity) {
	int64_t coast = (int64_t)velocity * CF_FLING_MS / CF_STEP_PX;
	int32_t limit = CF_FLING_MAX_PLACES * CF_ONE;
	int64_t target = scroll + LV_CLAMP(-limit, coast, limit);
	target = LV_CLAMP(0, target, scroll_max);
	return (int32_t)(((target + CF_ONE / 2) >> 16) << 16);
}

typedef struct {
	lv_point_t start;
	int32_t scroll_at_press;
	int last_axis;
	uint32_t last_motion_at;
	int32_t velocity; // 16.16 pixels per millisecond
	bool tracking;
	bool engaged;
} cf_drag_t;

static void sample_motion(cf_drag_t *drag, int axis, uint32_t now) {
	int distance = axis - drag->last_axis;
	if (!distance) {
		return;
	}
	uint32_t elapsed = now - drag->last_motion_at;
	bool reversing = drag->velocity && ((distance < 0) != (drag->velocity < 0));
	// A tiny wobble at lift should not replace the direction of a fast swipe.
	if (reversing && abs(distance) <= 2 && elapsed < CF_FLING_GRACE_MS) {
		return;
	}
	// Give hardware events that arrive in one batch a reasonable interval.
	int32_t sample = (int32_t)((int64_t)distance * CF_ONE / LV_MAX(8u, elapsed));
	if (!drag->velocity || elapsed >= CF_FLING_STOP_MS || reversing) {
		drag->velocity = sample;
	} else {
		drag->velocity += (sample - drag->velocity) / 4;
	}
	drag->last_axis = axis;
	drag->last_motion_at = now;
}

static int32_t release_velocity(const cf_drag_t *drag, uint32_t now) {
	uint32_t idle = now - drag->last_motion_at;
	if (idle <= CF_FLING_GRACE_MS) {
		return drag->velocity;
	}
	if (idle >= CF_FLING_STOP_MS) {
		return 0;
	}
	return (int32_t)((int64_t)drag->velocity * (CF_FLING_STOP_MS - idle) /
					 (CF_FLING_STOP_MS - CF_FLING_GRACE_MS));
}

static int32_t coast_path(const lv_anim_t *a) {
	// A quadratic ease-out has zero speed at the final album and continues
	// moving through the slow tail of a long throw.
	int64_t remain = (int64_t)(a->duration - a->act_time) * CF_ONE / a->duration;
	return a->end_value + (int32_t)(((int64_t)(a->start_value - a->end_value) *
									remain * remain) / ((int64_t)CF_ONE * CF_ONE));
}

static void settle_scroll(int32_t velocity) {
	int32_t target = fling_target(velocity);
	int32_t travel = abs(target - scroll);
	if (!travel) {
		scroll_idle();
		return;
	}

	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, &scroll);
	lv_anim_set_exec_cb(&a, scroll_anim_cb);
	lv_anim_set_values(&a, scroll, target);
	lv_anim_set_duration(&a, CF_SETTLE_MS + (uint32_t)(((int64_t)travel * 68) >> 16));
	lv_anim_set_path_cb(&a, coast_path);
	lv_anim_set_completed_cb(&a, scroll_anim_done_cb);
	lv_anim_start(&a);
}

static void column_drag_cb(lv_event_t *e) {
	static cf_drag_t drag;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_event_code_t code = lv_event_get_code(e);
	lv_point_t point;
	lv_indev_get_point(indev, &point);
	uint32_t now = lv_tick_get();

	if (code == LV_EVENT_PRESSED) {
		lv_anim_delete(NULL, scroll_anim_cb);
		drag = (cf_drag_t){
			.start = point,
			.scroll_at_press = scroll,
			.last_axis = portrait ? -point.x : point.y,
			.last_motion_at = now,
			.tracking = album_count > 0 && !flipped && !flipping,
		};
		return;
	}
	if (!drag.tracking) {
		return;
	}
	if (code == LV_EVENT_PRESS_LOST) {
		drag.tracking = false;
		settle_scroll(0);
		return;
	}

	int axis = portrait ? -point.x : point.y;
	int along = axis - (portrait ? -drag.start.x : drag.start.y);
	int across = portrait ? point.y - drag.start.y : point.x - drag.start.x;
	if (!drag.engaged && abs(along) >= CF_DRAG_COMMIT_PX && abs(along) > abs(across)) {
		drag.engaged = true;
	}
	if (drag.engaged) {
		sample_motion(&drag, axis, now);
		scroll_set(drag.scroll_at_press + (int64_t)along * CF_ONE / CF_STEP_PX);
	}

	if (code != LV_EVENT_RELEASED) {
		return;
	}
	drag.tracking = false;
	if (!drag.engaged && abs(across) < CF_DRAG_COMMIT_PX &&
		!player_sheet_drag_active() && !switcher_back_drag_active()) {
		lv_area_t middle;
		int nearest = CF_BEFORE + centre - (scroll >> 16);
		lv_obj_t *front = slots[nearest].image;
		lv_obj_get_coords(front, &middle);
		int scale = (int)lv_image_get_scale_y(front) - LV_SCALE_NONE;
		lv_area_increase(&middle, (lv_area_get_width(&middle) * scale) / (2 * LV_SCALE_NONE),
						 (lv_area_get_height(&middle) * scale) / (2 * LV_SCALE_NONE));
		if (point.x >= middle.x1 && point.x <= middle.x2 && point.y >= middle.y1 && point.y <= middle.y2) {
			scroll_set(centre * CF_ONE);
			flip_open();
			return;
		}
	}
	settle_scroll(drag.engaged ? release_velocity(&drag, now) : 0);
}

// ---------------------------------------------------------------------------
// the grip at the top
//
// The way out. The sheet follows the finger down and stays wherever it is let
// go of, exactly as it followed the finger up on the way in.
// ---------------------------------------------------------------------------

static void bar_drag_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_event_code_t code = lv_event_get_code(e);

	if (code == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &start);
		tracking = !flipping;
		return;
	}
	if (!tracking) {
		return;
	}

	lv_point_t p;
	lv_indev_get_point(indev, &p);

	if (code == LV_EVENT_PRESSING) {
		if (!sheet_dragging) {
			flip_close(false);
			sheet_drag_begin();
		}
		sheet_drag_update(p.y - start.y);
		return;
	}
	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		tracking = false;
		sheet_drag_end();
	}
}

// ---------------------------------------------------------------------------
// the pull that brings the sheet up
//
// There is no strip along the bottom of the Musica page: an object pinned to
// the bottom edge would sit over the last few pixels of the two bottom tiles
// and eat the taps that land there. The gesture lives on the grid itself
// instead -- the object the tiles bubble their presses to -- and refuses to
// start unless the finger went down in the bottom band. A tap is untouched
// either way, because nothing happens until the finger has travelled upwards.
// ---------------------------------------------------------------------------

// True from the moment the upward pull is recognised until one tick after the
// gesture's last event. The pull starts on a tile of the Musica grid, and that
// tile gets its CLICKED all the same when the finger lifts: without this the
// sheet comes up with a page opened behind it.
static bool edge_committed;

bool coverflow_drag_active(void) { return edge_committed; }

// Runs from lv_async_call, a tick after RELEASED and the CLICKED that follows
// it: the tap this flag exists to swallow has already been discarded by then.
static void edge_committed_clear_cb(void *unused) {
	(void)unused;
	edge_committed = false;
}

// A page that scrolls would take the pull from the bottom edge as a scroll of
// its own. While a press that started in the band is being watched, the page
// is made unscrollable, and so is the way up to its parents, so LVGL finds
// nothing to scroll and the pull moves the sheet alone. The page gets back
// exactly what it had when the finger lifts, or as soon as the finger heads
// down instead, which is a scroll of the page and not a pull.
static lv_obj_t *held_page;
static bool held_scrollable;
static bool held_chain_ver;

static void page_hold(lv_obj_t *page) {
	held_page = page;
	held_scrollable = lv_obj_is_scrollable(page);
	held_chain_ver = lv_obj_is_scroll_chain_ver(page);
	lv_obj_set_scrollable(page, false);
	lv_obj_set_scroll_chain_ver(page, false);
}

static void page_release(void) {
	if (!held_page) {
		return;
	}
	lv_obj_set_scrollable(held_page, held_scrollable);
	lv_obj_set_scroll_chain_ver(held_page, held_chain_ver);
	held_page = NULL;
}

static void edge_drag_cb(lv_event_t *e) {
	static bool tracking;
	static bool armed;
	static lv_point_t start;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_event_code_t code = lv_event_get_code(e);
	int band = (int)(uintptr_t)lv_event_get_user_data(e);

	if (code == LV_EVENT_PRESSED) {
		page_release();
		lv_indev_get_point(indev, &start);
		tracking = coverflow_enabled() && !sheet_open && start.y >= band;
		armed = false;
		if (tracking) {
			page_hold(lv_event_get_current_target(e));
		}
		return;
	}
	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		page_release();
	}
	if (!tracking) {
		return;
	}

	lv_point_t p;
	lv_indev_get_point(indev, &p);
	int dy = p.y - start.y;

	if (code == LV_EVENT_PRESSING) {
		if (!armed) {
			if (dy >= CF_EDGE_COMMIT_PX) {
				tracking = false;
				page_release();
				return;
			}
			int dx = p.x - start.x;
			int adx = dx < 0 ? -dx : dx;
			if (dy > -CF_EDGE_COMMIT_PX || -dy <= adx) {
				return;
			}
			if (!sheet_drag_begin()) {
				tracking = false;
				page_release();
				return;
			}
			armed = true;
			edge_committed = true;
		}
		// The travel that armed it counts, so the sheet is already under the
		// finger rather than a dozen pixels behind it.
		sheet_drag_update(dy);
		return;
	}
	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		tracking = false;
		if (armed) {
			armed = false;
			sheet_drag_end();
			lv_async_call(edge_committed_clear_cb, NULL);
		}
	}
}

void coverflow_attach_edge(lv_obj_t *grid, gui_config_t *cfg) {
	if (!grid) {
		return;
	}
	void *band = (void *)(uintptr_t)(cfg->screen_height - CF_EDGE_H);
	lv_obj_add_event_cb(grid, edge_drag_cb, LV_EVENT_PRESSED, band);
	lv_obj_add_event_cb(grid, edge_drag_cb, LV_EVENT_PRESSING, band);
	lv_obj_add_event_cb(grid, edge_drag_cb, LV_EVENT_RELEASED, band);
	lv_obj_add_event_cb(grid, edge_drag_cb, LV_EVENT_PRESS_LOST, band);
}

// ---------------------------------------------------------------------------
// building it
// ---------------------------------------------------------------------------

// The theme changed under the page.
//
// The placeholders carry the old card color in their pixels, so a palette
// change repaints the cached faces as well as the title.
static void refresh_theme(void) {
	lv_obj_set_style_text_color(title_label, theme()->text_primary, 0);
	lv_obj_set_style_bg_color(bar_grip, theme()->text_primary, 0);
	for (int i = 0; i < back_rows_count; i++) {
		cf_back_row_t *row = &back_rows[i];
		back_row_release(row);
		lv_obj_set_style_text_color(lv_obj_get_child(row->text, 1), theme()->text_primary, 0);
	}
	if (back_rows_count) {
		back_cache_rows();
	}
	if (!sheet_ready) {
		return;
	}
	for (int i = 0; i < CF_SLOTS; i++) {
		if (slots[i].requested) {
			coverloader_release(slot_id(i));
			slots[i].requested = false;
		}
		slots[i].index = -1;
		slots[i].settled = false;
		face_reset(&slots[i]);
	}
	layout_base = INT32_MIN;
	relayout();
	lv_timer_resume(poll_timer);
}

static void sheet_layout(void) {
	portrait = coverflow_portrait();
	back_width = LV_MIN(CF_BACK_W_MAX, portrait ? sheet_w - 64 : sheet_h - 96);
	lv_obj_set_width(back_body, back_width - 2 * CF_BACK_PAD);
	lv_obj_set_flex_flow(back_list, portrait ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
	lv_obj_set_scroll_dir(back_list, portrait ? LV_DIR_VER : LV_DIR_HOR);
	if (portrait) {
		const int artwork_top = LV_MAX(CF_BAR_HIT_H, sheet_h / 3 - CF_MID_W / 2);
		lv_obj_set_size(viewport, sheet_w, CF_MID_W * 116 / 100 + 12);
		lv_obj_set_pos(viewport, 0, artwork_top);
		mid_x = sheet_w / 2;
		mid_y = (CF_MID_W * 116 / 100 + 12) / 2;
		pitch_far = 45;
		lv_obj_set_width(caption, sheet_w - 48);
		lv_obj_align(caption, LV_ALIGN_TOP_MID, 0, artwork_top + 2 * mid_y + 8);
		lv_obj_set_style_transform_rotation(caption, 0, 0);
	} else {
		int artwork_margin = 46;
		int viewport_h = sheet_h - 2 * artwork_margin;
		lv_obj_set_size(viewport, sheet_w * 74 / 100, viewport_h);
		lv_obj_set_pos(viewport, 0, artwork_margin);
		mid_x = sheet_w * 38 / 100;
		mid_y = viewport_h / 2;
		pitch_far = LV_CLAMP(30, (mid_y - CF_PITCH_NEAR - CF_LEAN_H / 2 - 6) / (CF_BEFORE - 1), CF_PITCH_FAR_MAX);

		// In the sideways view this sits below the centered sleeve, with the
		// name above the artist. The grabber and the sheet keep their own axes.
		lv_obj_set_width(caption, viewport_h);
		lv_obj_align(caption, LV_ALIGN_CENTER, sheet_w * 31 / 100, 0);
		lv_obj_set_style_transform_pivot_x(caption, lv_pct(50), 0);
		lv_obj_set_style_transform_pivot_y(caption, lv_pct(50), 0);
		lv_obj_set_style_transform_rotation(caption, -900, 0);
	}
	lv_obj_set_style_text_align(title_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_align(artist_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_max_height(title_label, lv_font_get_line_height(&font_ui_24_bold), 0);
	lv_obj_set_style_max_height(artist_label, lv_font_get_line_height(&font_ui_18), 0);
}

void coverflow_init(gui_config_t *cfg) {
	log_timing = getenv("SONIX_COVERFLOW_TIMING") != NULL;
	sheet_w = cfg->screen_width;
	sheet_h = cfg->screen_height;
	back_width = LV_MIN(CF_BACK_W_MAX, sheet_h - 96);

	sheet = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(sheet);
	lv_obj_add_style(sheet, &theme_style_screen, 0);
	lv_obj_set_size(sheet, cfg->screen_width, cfg->screen_height);
	lv_obj_set_pos(sheet, 0, sheet_h);
	lv_obj_set_scrollable(sheet, false);
	lv_obj_set_hidden(sheet, true);
	// The sheet covers the page underneath: a press that lands on it must not
	// reach through to whatever it is covering.
	lv_obj_set_clickable(sheet, true);
	lv_obj_set_press_lock(sheet, true);
	lv_obj_add_event_cb(sheet, column_drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(sheet, column_drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(sheet, column_drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(sheet, column_drag_cb, LV_EVENT_PRESS_LOST, NULL);

	// The grip stays at the top edge, ahead of the artwork.
	bar_hit = lv_obj_create(sheet);
	lv_obj_remove_style_all(bar_hit);
	lv_obj_set_size(bar_hit, CF_BAR_HIT_W, CF_BAR_HIT_H);
	lv_obj_align(bar_hit, LV_ALIGN_TOP_MID, 0, 0);
	lv_obj_set_scrollable(bar_hit, false);
	lv_obj_set_clickable(bar_hit, true);
	lv_obj_set_press_lock(bar_hit, true);
	lv_obj_add_event_cb(bar_hit, bar_drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(bar_hit, bar_drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(bar_hit, bar_drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(bar_hit, bar_drag_cb, LV_EVENT_PRESS_LOST, NULL);

	bar_grip = lv_obj_create(bar_hit);
	lv_obj_remove_style_all(bar_grip);
	lv_obj_set_size(bar_grip, 40, 6);
	lv_obj_set_style_radius(bar_grip, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_opa(bar_grip, LV_OPA_60, 0);
	lv_obj_set_clickable(bar_grip, false);
	lv_obj_set_scrollable(bar_grip, false);
	lv_obj_align(bar_grip, LV_ALIGN_TOP_MID, 0, 4);

	// Everything that scrolls lives in here and is clipped to it, which is how a
	// record on its way past the top edge stops at the grip instead of sliding
	// over it.
	viewport = lv_obj_create(sheet);
	lv_obj_remove_style_all(viewport);
	lv_obj_set_scrollable(viewport, false);
	lv_obj_set_clickable(viewport, false);

	for (int i = 0; i < CF_SLOTS; i++) {
		cf_slot_t *slot = &slots[i];
		slot->index = -1;
		slot->warp_h = -1;
		slot->image = lv_image_create(viewport);
		slot->opacity = LV_OPA_COVER;
		lv_obj_set_style_image_opa(slot->image, slot->opacity, 0);
		lv_obj_set_clickable(slot->image, false);
		lv_image_set_pivot(slot->image, lv_pct(50), lv_pct(50));
		lv_obj_set_hidden(slot->image, true);
	}

	caption = lv_obj_create(sheet);
	lv_obj_remove_style_all(caption);
	lv_obj_set_height(caption, LV_SIZE_CONTENT);
	lv_obj_set_scrollable(caption, false);
	lv_obj_set_clickable(caption, false);
	lv_obj_set_flex_flow(caption, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(caption, 7, 0);

	title_label = lv_label_create(caption);
	lv_obj_set_width(title_label, lv_pct(100));
	lv_obj_set_style_text_font(title_label, &font_ui_24_bold, 0);
	lv_label_set_long_mode(title_label, LV_LABEL_LONG_DOT);
	artist_label = lv_label_create(caption);
	lv_obj_set_width(artist_label, lv_pct(100));
	lv_obj_set_style_text_font(artist_label, &font_ui_18, 0);
	lv_obj_add_style(artist_label, &theme_style_text_dim, 0);
	lv_label_set_long_mode(artist_label, LV_LABEL_LONG_DOT);

	empty_label = lv_label_create(sheet);
	lv_label_set_long_mode(empty_label, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(empty_label, cfg->screen_width - 2 * cfg->padding);
	lv_obj_set_style_text_align(empty_label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_add_style(empty_label, &theme_style_text_dim, 0);
	lv_label_set_text(empty_label, tr("library_empty_note"));
	lv_obj_align(empty_label, LV_ALIGN_CENTER, 0, 0);
	lv_obj_set_hidden(empty_label, true);

	// The back of the record. Built once and kept hidden: it is the same card
	// every time, only its contents change.
	back_veil = lv_obj_create(sheet);
	lv_obj_remove_style_all(back_veil);
	lv_obj_set_size(back_veil, lv_pct(100), lv_pct(100));
	lv_obj_set_style_bg_color(back_veil, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(back_veil, LV_OPA_60, 0);
	lv_obj_set_scrollable(back_veil, false);
	lv_obj_set_clickable(back_veil, true);
	lv_obj_set_hidden(back_veil, true);
	lv_obj_add_event_cb(back_veil, back_veil_clicked_cb, LV_EVENT_CLICKED, NULL);

	back_card = lv_obj_create(back_veil);
	lv_obj_add_style(back_card, &theme_style_card, 0);
	lv_obj_set_size(back_card, CF_BACK_H_MIN, back_width);
	lv_obj_set_style_radius(back_card, CF_BACK_RADIUS, 0);
	// theme_style_card sets three colours and nothing else, so what LVGL's own
	// default put on the object -- a two-pixel border, a five-pixel radius, an
	// outline on focus -- is still there until it is taken off by hand.
	lv_obj_set_style_border_width(back_card, 0, 0);
	lv_obj_set_style_outline_width(back_card, 0, 0);
	lv_obj_set_style_shadow_width(back_card, 0, 0);
	lv_obj_set_style_pad_all(back_card, 0, 0);
	lv_obj_center(back_card);
	lv_obj_set_scrollable(back_card, false);
	// A tap on the card is not a tap on the veil: the list under it is scrolled
	// with a finger, and every scroll would otherwise close the card.
	lv_obj_set_event_bubble(back_card, false);
	lv_obj_set_clickable(back_card, true);

	back_turn = lv_image_create(back_veil);
	lv_obj_center(back_turn);
	lv_obj_set_hidden(back_turn, true);
	lv_obj_set_clickable(back_turn, false);

	// The live track list keeps its full layout while the snapshot animates.
	back_body = lv_obj_create(back_card);
	lv_obj_remove_style_all(back_body);
	lv_obj_set_width(back_body, back_width - 2 * CF_BACK_PAD);
	lv_obj_set_height(back_body, LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(back_body, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_row(back_body, 0, 0);
	lv_obj_align(back_body, LV_ALIGN_CENTER, 0, 0);
	lv_obj_set_scrollable(back_body, false);
	lv_obj_set_event_bubble(back_body, true);

	// The shared style and not a colour of its own. This card is built once at
	// startup and only ever has its text replaced, so a hand-set colour here
	// was the palette of the moment the player booted in -- and stayed that way
	// for the life of the process, while everything around it followed the
	// theme. The album name on the back of the record was white on white.
	back_title = lv_label_create(back_body);
	lv_label_set_long_mode(back_title, LV_LABEL_LONG_DOT);
	lv_obj_set_width(back_title, lv_pct(100));
	lv_obj_add_style(back_title, &theme_style_text, 0);
	lv_obj_set_style_text_font(back_title, &font_ui_28, 0);

	back_sub = lv_label_create(back_body);
	lv_label_set_long_mode(back_sub, LV_LABEL_LONG_DOT);
	lv_obj_set_width(back_sub, lv_pct(100));
	lv_obj_add_style(back_sub, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(back_sub, &font_ui_22, 0);
	lv_obj_set_style_pad_top(back_sub, 2, 0);
	lv_obj_set_style_pad_bottom(back_sub, 12, 0);

	// The list moves along the panel X axis, which is vertical when held sideways.
	back_list = lv_obj_create(back_card);
	lv_obj_remove_style_all(back_list);
	lv_obj_set_flex_flow(back_list, LV_FLEX_FLOW_ROW);
	lv_obj_set_scroll_dir(back_list, LV_DIR_HOR);
	lv_obj_set_scrollbar_mode(back_list, LV_SCROLLBAR_MODE_OFF);
	lv_obj_add_event_cb(back_list, back_list_scroll_cb, LV_EVENT_SCROLL, NULL);

	// One frame, not a couple of hundred milliseconds: while the column is
	// being scrolled this is what decides how long a record entering from an
	// edge stays blank AFTER its cover has already been read. It pauses itself
	// the moment nothing is outstanding, so a crate standing still costs
	// nothing at all.
	poll_timer = lv_timer_create(poll_cb, 16, NULL);
	lv_timer_pause(poll_timer);

	refresh_theme();
	theme_register_refresh(refresh_theme);
	sheet_layout();
	lv_display_add_event_cb(lv_obj_get_display(sheet), owner_unloading, LV_EVENT_SCREEN_UNLOAD_START, NULL);

	coverloader_start();
}
