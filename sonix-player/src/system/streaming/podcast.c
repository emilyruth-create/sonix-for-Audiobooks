#include "podcast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "src/system/core/config.h"
#include "src/system/net/http.h"
#include "src/system/core/json.h"
#include "src/system/core/lang.h"
#include "src/system/core/sha1.h"
#include "src/system/streaming/podcastrss.h"
#include "src/system/streaming/podcastsubs.h"
#include "src/system/streaming/streamkeys.h"

// The default endpoint. Configurable for the same reason the Qobuz and Tidal
// ones are: point it at a fake server and exercise the whole flow without
// spending real calls.
#define PODCAST_API_DEFAULT "https://api.podcastindex.org/api/1.0"

// The most a response is expected to carry. A page of sixty episodes with long
// descriptions stays well under half a megabyte, but the lists can now ask for
// up to 240 at once because the directory has no offset parameter. Four
// megabytes covers the worst case and still cuts off anything else.
#define PODCAST_BODY_MAX (4 * 1024 * 1024)
#define PODCAST_TIMEOUT_SECS 15

static __thread char last_error[256];

const char *podcast_last_error(void) { return last_error; }

static void set_error(const char *what) { snprintf(last_error, sizeof(last_error), "%s", what ? what : ""); }

void podcast_set_last_error(const char *what) { set_error(what); }

static bool index_configured(void) { return streamkeys_podcast_key() && streamkeys_podcast_secret(); }

// The ceiling the directory accepts for `max`: a thousand, per its docs. The
// lists ask for more than one screenful at a time when scrolled to the bottom,
// since the directory has no offset, so the right limit here is the API's and
// not that of a single on-screen page.
#define PODCAST_API_MAX 1000

static const char *api_base(void) { return config_get("podcast", "api_base", PODCAST_API_DEFAULT); }

// The ISO code of the interface language, so a user running the player in
// Italian does not get an all-English chart. The directory takes a
// comma-separated list: the regional tags many Brazilian and Chinese feeds
// declare are listed beside the bare code.
//
// The table lives here rather than in lang.c because this is its only caller:
// lang.c works in language names, which is what a menu needs, and teaching it
// ISO codes for one caller would put weight in the wrong place.
static const struct {
	const char *name;
	const char *language;
	const char *storefront;
} podcast_regions[] = {
	{"English", "en", "gb"},
	{"Italiano", "it", "it"},
	{"Deutsch", "de", "de"},
	{"Fran\xC3\xA7\x61is", "fr", "fr"},
	{"Espa\xC3\xB1ol", "es", "es"},
	{"Japanese", "ja", "jp"},
	{"Nederlands", "nl", "nl"},
	{"Polski", "pl", "pl"},
	{"Russian", "ru", "ru"},
	{"Chinese", "zh,zh-cn", "tw"},
	{"Portugu\xC3\xAAs BR", "pt,pt-br", "br"},
	{"\xC4\x8C" "e\xC5\xA1tina", "cs", "cz"},
};

static size_t interface_region(void) {
	const char *current = lang_current();
	for (size_t i = 0; i < sizeof(podcast_regions) / sizeof(podcast_regions[0]); i++) {
		if (current && strcmp(current, podcast_regions[i].name) == 0) {
			return i;
		}
	}
	return 0;
}

static const char *interface_language_code(void) { return podcast_regions[interface_region()].language; }

// ---------------------------------------------------------------------------
// the signed request
// ---------------------------------------------------------------------------

// Fetches `path` (which starts with /) and returns the body for the caller to
// free. NULL on error, with last_error already written.
static char *api_get(const char *path) {
	const char *key = streamkeys_podcast_key();
	const char *secret = streamkeys_podcast_secret();
	if (!key || !secret) {
		set_error(tr("api_keys_unavailable"));
		return NULL;
	}

	// Wall-clock seconds. Podcast Index tolerates a few minutes of skew and
	// answers 401 beyond that; the 401 handling below recognises that case.
	long now = (long)time(NULL);

	char joined[256];
	snprintf(joined, sizeof(joined), "%s%s%ld", key, secret, now);
	char signature[SHA1_HEX_LEN];
	sha1_hex(joined, strlen(joined), signature);

	// The User-Agent is not politeness: the directory requires it and refuses
	// requests without one.
	char headers[512];
	snprintf(headers, sizeof(headers),
			 "X-Auth-Key: %s\r\n"
			 "X-Auth-Date: %ld\r\n"
			 "Authorization: %s\r\n"
			 "User-Agent: " HTTP_USER_AGENT "\r\n",
			 key, now, signature);

	char url[PODCAST_URL_MAX + 256];
	snprintf(url, sizeof(url), "%s%s", api_base(), path);

	char *body = NULL;
	size_t len = 0;
	int status = 0;

	// want_error_body is true, which matters: with it http_get_ex returns true
	// on a 4xx and hands over the body, where the directory explains itself.
	// It also means the status has to be checked below rather than in the
	// failure branch, which now only sees an unreachable network and 5xx.
	if (!http_get_ex(url, headers, true, &body, &len, PODCAST_BODY_MAX, PODCAST_TIMEOUT_SECS, &status)) {
		if (status >= 500) {
			set_error(tr("podcast_the_podcast_directory_is_not_answering"));
		} else if (status > 0) {
			snprintf(last_error, sizeof(last_error), tr("podcast_directory_status"), status);
		} else {
			const char *why = http_last_error();
			set_error(why && why[0] ? why : tr("podcast_i_cannot_reach_the_podcast_directory"));
		}
		free(body);
		return NULL;
	}

	if (status >= 400) {
		if (status == 401 || status == 403) {
			// A 401 from this directory means two very different things. The
			// first is wrong keys. The second is the clock: the signature
			// contains the time, the directory allows only a few minutes of
			// skew, and this device loses the time at every power-off and gets
			// it back from NTP as soon as there is a network. A player started
			// without Wi-Fi believes it is 1970 and has every request refused.
			//
			// A year before 2020 is the unmistakable sign that NTP has not run
			// yet, so the keys are not at fault and saying so points at the
			// right fix.
			struct tm tm_now;
			time_t t = (time_t)now;
			if (gmtime_r(&t, &tm_now) && tm_now.tm_year + 1900 < 2020) {
				set_error(tr("podcast_clock_behind"));
			} else {
				set_error(tr("podcast_the_podcast_directory_refused_the_keys"));
			}
		} else {
			snprintf(last_error, sizeof(last_error), tr("podcast_directory_status"), status);
		}
		free(body);
		return NULL;
	}

	last_error[0] = '\0';
	return body;
}

// ---------------------------------------------------------------------------
// from JSON to structs
// ---------------------------------------------------------------------------

static void read_feed(const json_doc_t *doc, int obj, podcast_feed_t *out) {
	memset(out, 0, sizeof(*out));
	out->id = json_obj_llong(doc, obj, "id", 0);
	json_obj_str(doc, obj, "title", out->title, sizeof(out->title));
	json_obj_str(doc, obj, "author", out->author, sizeof(out->author));

	// "image" is the podcast's own, "artwork" the already-square one the
	// directory derives. Prefer artwork when present: the list thumbnails are
	// square and a rectangular cover looks distorted in them.
	if (!json_obj_str(doc, obj, "artwork", out->image, sizeof(out->image)) || !out->image[0]) {
		json_obj_str(doc, obj, "image", out->image, sizeof(out->image));
	}
	out->episode_count = (int)json_obj_long(doc, obj, "episodeCount", 0);
	json_obj_str(doc, obj, "url", out->url, sizeof(out->url));
}

static void read_episode(const json_doc_t *doc, int obj, podcast_episode_t *out) {
	memset(out, 0, sizeof(*out));
	out->id = json_obj_llong(doc, obj, "id", 0);
	out->feed_id = json_obj_llong(doc, obj, "feedId", 0);
	json_obj_str(doc, obj, "title", out->title, sizeof(out->title));
	json_obj_str(doc, obj, "feedTitle", out->feed_title, sizeof(out->feed_title));
	json_obj_str(doc, obj, "enclosureUrl", out->enclosure, sizeof(out->enclosure));
	json_obj_str(doc, obj, "enclosureType", out->mime, sizeof(out->mime));
	out->published = json_obj_long(doc, obj, "datePublished", 0);
	out->duration_secs = (int)json_obj_long(doc, obj, "duration", 0);

	// The episode's own artwork when it has one, the podcast's otherwise. Many
	// episodes have none and the field comes back empty rather than absent.
	if (!json_obj_str(doc, obj, "image", out->image, sizeof(out->image)) || !out->image[0]) {
		json_obj_str(doc, obj, "feedImage", out->image, sizeof(out->image));
	}
}

// How many entries the directory sent in the last response, before the
// unusable ones (episodes with no audio) were dropped. This is the count that
// says whether the response was full up to the requested ceiling, and so
// whether there is probably more to ask for; judging that on the cleaned count
// is wrong, because a single discard mid-page makes it look short when it is
// not. Per thread, like last_error.
static __thread int last_raw_count;

int podcast_last_raw_count(void) { return last_raw_count; }

// The path every list shares: fetch, check that the directory said yes, and
// walk the named array.
static int fetch_list(const char *path, const char *array_key, void *out, int max, bool episodes) {
	last_raw_count = 0;
	char *body = api_get(path);
	if (!body) {
		return -1;
	}

	json_doc_t doc;
	if (!json_parse(body, &doc)) {
		set_error(tr("podcast_directory_unparsable"));
		free(body);
		return -1;
	}

	int root = json_root(&doc);

	// The directory answers 200 even when it found nothing: the truth is in
	// "status", which is the string "true" or "false".
	char status[16] = "";
	if (json_obj_str(&doc, root, "status", status, sizeof(status)) && status[0] &&
		(status[0] == 'f' || status[0] == 'F')) {
		char description[200] = "";
		json_obj_str(&doc, root, "description", description, sizeof(description));
		set_error(description[0] ? description : tr("podcast_the_podcast_directory_found_nothing"));
		json_free(&doc);
		free(body);
		return -1;
	}

	int arr = json_get(&doc, root, array_key);
	int count = 0;
	int len = json_len(&doc, arr);
	last_raw_count = len;
	for (int i = 0; i < len && count < max; i++) {
		int item = json_at(&doc, arr, i);
		if (item < 0) {
			continue;
		}
		if (episodes) {
			podcast_episode_t *e = &((podcast_episode_t *)out)[count];
			read_episode(&doc, item, e);
			// An episode with no audio is not an episode: showing it would
			// give a row that does nothing when touched.
			if (e->id != 0 && e->enclosure[0]) {
				count++;
			}
		} else {
			podcast_feed_t *f = &((podcast_feed_t *)out)[count];
			read_feed(&doc, item, f);
			if (f->id != 0 && f->title[0]) {
				count++;
			}
		}
	}

	json_free(&doc);
	free(body);
	return count;
}

// ---------------------------------------------------------------------------
// the calls
// ---------------------------------------------------------------------------

// Whether a query is the address of a feed rather than words to search for.
static bool looks_like_address(const char *query) {
	return strncasecmp(query, "http://", 7) == 0 || strncasecmp(query, "https://", 8) == 0;
}

#define APPLE_SEARCH_MAX 200
#define APPLE_CHART_MAX 100

static bool apple_get(const char *path, char **body, json_doc_t *doc) {
	char url[2048];
	const char *base = config_get("podcast", "apple_base", "https://itunes.apple.com");
	if (snprintf(url, sizeof(url), "%s%s", base, path) >= (int)sizeof(url)) {
		set_error(tr("podcast_i_cannot_reach_the_podcast_directory"));
		return false;
	}
	*body = NULL;
	if (!http_get(url, body, NULL, PODCAST_BODY_MAX, PODCAST_TIMEOUT_SECS)) {
		const char *why = http_last_error();
		set_error(why && why[0] ? why : tr("podcast_i_cannot_reach_the_podcast_directory"));
		free(*body);
		return false;
	}
	if (!json_parse(*body, doc)) {
		set_error(tr("podcast_directory_unparsable"));
		free(*body);
		return false;
	}
	set_error(NULL);
	return true;
}

static bool read_apple_feed(const json_doc_t *doc, int item, podcast_feed_t *out) {
	memset(out, 0, sizeof(*out));
	// Give the decoder one extra byte so an overlong address can be rejected.
	char url[PODCAST_FEED_URL_MAX + 1];
	if (!json_obj_str(doc, item, "feedUrl", url, sizeof(url)) ||
		!looks_like_address(url) || strlen(url) >= sizeof(out->url) ||
		!json_obj_str(doc, item, "collectionName", out->title, sizeof(out->title)) || !out->title[0]) {
		return false;
	}
	memcpy(out->url, url, strlen(url) + 1);
	json_obj_str(doc, item, "artistName", out->author, sizeof(out->author));
	json_obj_str(doc, item, "artworkUrl100", out->image, sizeof(out->image));
	out->episode_count = (int)json_obj_long(doc, item, "trackCount", 0);
	out->id = podcastrss_feed_id(out->url);
	return true;
}

static int apple_results(const char *path, const long long *chart_ids, int chart_count,
						 podcast_feed_t *out, int max) {
	char *body;
	json_doc_t doc;
	if (!apple_get(path, &body, &doc)) return -1;
	int results = json_get(&doc, json_root(&doc), "results");
	if (results < 0 || doc.toks[results].type != JSON_ARRAY) {
		set_error(tr("podcast_directory_unparsable"));
		json_free(&doc);
		free(body);
		return -1;
	}
	int len = json_len(&doc, results), count = 0;
	last_raw_count = chart_ids ? chart_count : len;

	// Batch lookup can return shows out of order and include their publishers.
	int ranked[APPLE_CHART_MAX];
	if (chart_ids) {
		for (int i = 0; i < chart_count; i++) ranked[i] = -1;
		for (int i = 0; i < len; i++) {
			int item = json_at(&doc, results, i);
			long long id = json_obj_llong(&doc, item, "collectionId", 0);
			for (int rank = 0; rank < chart_count; rank++) {
				if (id == chart_ids[rank]) {
					ranked[rank] = item;
					break;
				}
			}
		}
	}
	int available = chart_ids ? chart_count : len;
	for (int i = 0; i < available && count < max; i++) {
		int item = chart_ids ? ranked[i] : json_at(&doc, results, i);
		if (item < 0 || !read_apple_feed(&doc, item, &out[count])) continue;
		bool duplicate = false;
		for (int j = 0; j < count; j++) {
			if (out[j].id == out[count].id) {
				duplicate = true;
				break;
			}
		}
		if (duplicate) continue;
		podcastrss_remember(out[count].id, out[count].url);
		count++;
	}
	json_free(&doc);
	free(body);
	return count;
}

static int apple_chart(podcast_feed_t *out, int max) {
	const char *storefront = podcast_regions[interface_region()].storefront;
	int limit = max < APPLE_CHART_MAX ? max : APPLE_CHART_MAX;
	char chart[96];
	snprintf(chart, sizeof(chart), "/%s/rss/toppodcasts/limit=%d/json", storefront, limit);
	char *body;
	json_doc_t doc;
	if (!apple_get(chart, &body, &doc)) return -1;
	int feed = json_get(&doc, json_root(&doc), "feed");
	int entries = json_get(&doc, feed, "entry");
	if (feed < 0) {
		set_error(tr("podcast_directory_unparsable"));
		json_free(&doc);
		free(body);
		return -1;
	}

	long long ids[APPLE_CHART_MAX];
	int count = 0;
	int raw_count = json_len(&doc, entries);
	char lookup[1500];
	size_t used = (size_t)snprintf(lookup, sizeof(lookup), "/lookup?country=%s&entity=podcast&id=", storefront);
	for (int i = 0; i < raw_count && count < limit; i++) {
		int entry = json_at(&doc, entries, i);
		int attributes = json_get(&doc, json_get(&doc, entry, "id"), "attributes");
		char digits[16];
		if (!json_obj_str(&doc, attributes, "im:id", digits, sizeof(digits))) continue;
		char *end;
		long long id = strtoll(digits, &end, 10);
		if (*end || id <= 0) continue;
		int written = snprintf(lookup + used, sizeof(lookup) - used, "%s%lld", count ? "," : "", id);
		if (written < 0 || (size_t)written >= sizeof(lookup) - used) break;
		used += (size_t)written;
		ids[count++] = id;
	}
	json_free(&doc);
	free(body);
	int n = count ? apple_results(lookup, ids, count, out, max) : 0;
	last_raw_count = raw_count;
	return n;
}

int podcast_search(const char *query, podcast_feed_t *out, int max) {
	last_raw_count = 0;
	if (!query || !query[0] || !out || max <= 0) {
		return -1;
	}
	// An address: the catalogue's podcast when it has one, the feed itself
	// read otherwise.
	if (looks_like_address(query)) {
		last_raw_count = 1;
		if (index_configured() && podcast_feed_by_url(query, out) > 0) {
			return 1;
		}
		if (!podcastrss_read_feed(query, out)) {
			return -1;
		}
		podcastsubs_keep_address(out->id, query);
		return 1;
	}
	char encoded[512];
	http_url_encode(query, encoded, sizeof(encoded));

	char path[640];
	if (!index_configured()) {
		const char *storefront = podcast_regions[interface_region()].storefront;
		snprintf(path, sizeof(path), "/search?country=%s&media=podcast&entity=podcast&limit=%d&term=%s",
				 storefront, max < APPLE_SEARCH_MAX ? max : APPLE_SEARCH_MAX, encoded);
		return apple_results(path, NULL, 0, out, max);
	}
	// No `clean`: it would drop podcasts marked explicit, which is not the
	// player's choice to make for the listener.
	snprintf(path, sizeof(path), "/search/byterm?q=%s&max=%d", encoded, max > PODCAST_API_MAX ? PODCAST_API_MAX : max);
	return fetch_list(path, "feeds", out, max, false);
}

int podcast_trending(podcast_feed_t *out, int max) {
	last_raw_count = 0;
	if (!out || max <= 0) {
		return -1;
	}
	if (!index_configured()) return apple_chart(out, max);
	char path[128];
	// The interface language alone, not ",en": with English appended the chart
	// filled up with American podcasts, which always trend, and the requested
	// language disappeared among them. When that language yields nothing at
	// all, fall back to English: a foreign chart beats an empty page.
	snprintf(path, sizeof(path), "/podcasts/trending?max=%d&lang=%s",
			 max > PODCAST_API_MAX ? PODCAST_API_MAX : max, interface_language_code());
	int n = fetch_list(path, "feeds", out, max, false);
	if (n == 0 && strcmp(interface_language_code(), "en") != 0) {
		snprintf(path, sizeof(path), "/podcasts/trending?max=%d&lang=en",
				 max > PODCAST_API_MAX ? PODCAST_API_MAX : max);
		n = fetch_list(path, "feeds", out, max, false);
	}
	return n;
}

// A podcast read from its feed is found by its address, which the reader
// holds only for the feeds met since startup: the others are asked of the
// database it was kept in.
static void rss_find(long long feed_id) {
	char url[PODCAST_FEED_URL_MAX];
	if (!podcastrss_url_for(feed_id, url, sizeof(url)) && podcastsubs_address(feed_id, url, sizeof(url))) {
		podcastrss_remember(feed_id, url);
	}
}

int podcast_episodes(long long feed_id, podcast_episode_t *out, int max) {
	if (feed_id <= 0 || !out || max <= 0) {
		return -1;
	}
	if (podcastrss_is_id(feed_id)) {
		rss_find(feed_id);
		int n = podcastrss_episodes(feed_id, out, max, &last_raw_count);
		char url[PODCAST_FEED_URL_MAX];
		char saved[PODCAST_FEED_URL_MAX];
		if (n > 0 && podcastrss_url_for(feed_id, url, sizeof(url)) &&
			!podcastsubs_address(feed_id, saved, sizeof(saved))) {
			podcastsubs_keep_address(feed_id, url);
		}
		return n;
	}
	char path[128];
	snprintf(path, sizeof(path), "/episodes/byfeedid?id=%lld&max=%d", feed_id,
			 max > PODCAST_API_MAX ? PODCAST_API_MAX : max);
	return fetch_list(path, "items", out, max, true);
}

bool podcast_feed(long long feed_id, podcast_feed_t *out) {
	if (feed_id <= 0 || !out) {
		return false;
	}
	if (podcastrss_is_id(feed_id)) {
		rss_find(feed_id);
		return podcastrss_feed(feed_id, out);
	}
	char path[128];
	snprintf(path, sizeof(path), "/podcasts/byfeedid?id=%lld", feed_id);

	char *body = api_get(path);
	if (!body) {
		return false;
	}
	json_doc_t doc;
	if (!json_parse(body, &doc)) {
		set_error(tr("podcast_directory_unparsable"));
		free(body);
		return false;
	}
	// Here the field is "feed", not "feeds": it is a single object.
	int feed = json_get(&doc, json_root(&doc), "feed");
	bool ok = false;
	if (feed >= 0) {
		read_feed(&doc, feed, out);
		ok = out->id != 0;
	}
	json_free(&doc);
	free(body);
	if (!ok) {
		set_error(tr("podcast_gone"));
	}
	return ok;
}

int podcast_feed_by_url(const char *url, podcast_feed_t *out) {
	if (!url || !url[0] || !out) {
		return -1;
	}
	if (!index_configured()) return 0;
	char encoded[1200];
	http_url_encode(url, encoded, sizeof(encoded));
	char path[1300];
	snprintf(path, sizeof(path), "/podcasts/byfeedurl?url=%s", encoded);

	char *body = api_get(path);
	if (!body) {
		return -1;
	}
	json_doc_t doc;
	if (!json_parse(body, &doc)) {
		set_error(tr("podcast_directory_unparsable"));
		free(body);
		return -1;
	}
	// A match is the single object "feed"; no match is "feed" as an empty
	// array, with status still "true".
	int found = 0;
	int feed = json_get(&doc, json_root(&doc), "feed");
	if (feed >= 0) {
		// An empty array reads as no id at all.
		read_feed(&doc, feed, out);
		if (out->id > 0) {
			found = 1;
			// The address asked for is the one the user knows the podcast by;
			// the catalogue may hold a newer one after a move, and that is the
			// one worth keeping.
			if (!out->url[0]) {
				snprintf(out->url, sizeof(out->url), "%s", url);
			}
		}
	}
	json_free(&doc);
	free(body);
	return found;
}

bool podcast_episode(long long episode_id, podcast_episode_t *out) {
	if (episode_id <= 0 || !out) {
		return false;
	}
	// Read from a feed: only its feed knows it (podcast_episode_in_feed).
	if (podcastrss_is_id(episode_id)) {
		set_error(tr("podcast_episode_gone"));
		return false;
	}
	char path[128];
	snprintf(path, sizeof(path), "/episodes/byid?id=%lld", episode_id);

	char *body = api_get(path);
	if (!body) {
		return false;
	}
	json_doc_t doc;
	if (!json_parse(body, &doc)) {
		set_error(tr("podcast_directory_unparsable"));
		free(body);
		return false;
	}
	int episode = json_get(&doc, json_root(&doc), "episode");
	bool ok = false;
	if (episode >= 0) {
		read_episode(&doc, episode, out);
		ok = out->id != 0;
	}
	json_free(&doc);
	free(body);
	if (!ok) {
		set_error(tr("podcast_episode_gone"));
	}
	return ok;
}

bool podcast_episode_in_feed(long long feed_id, long long episode_id, podcast_episode_t *out) {
	if (podcastrss_is_id(episode_id)) {
		rss_find(feed_id);
		return podcastrss_episode(feed_id, episode_id, out);
	}
	return podcast_episode(episode_id, out);
}

// ---------------------------------------------------------------------------
// the two skip intervals
// ---------------------------------------------------------------------------

// Only the three values the buttons can draw: a hand-edited config file must
// not be able to give the player a seven-hundred-second skip behind an icon
// that says ten.
static int clamp_skip(int value) {
	if (value == PODCAST_SKIP_LONG) {
		return PODCAST_SKIP_LONG;
	}
	if (value == PODCAST_SKIP_HUGE) {
		return PODCAST_SKIP_HUGE;
	}
	return PODCAST_SKIP_SHORT;
}

// The defaults are not the audiobook ones (-10/+10): on a podcast the forward
// skip is almost always used to jump a sponsor read, and thirty seconds is that
// length.
int podcast_skip_back(void) { return clamp_skip(config_get_int("podcast", "skip_back", PODCAST_SKIP_SHORT)); }

int podcast_skip_forward(void) { return clamp_skip(config_get_int("podcast", "skip_forward", PODCAST_SKIP_LONG)); }

void podcast_set_skip_back(int seconds) { config_set_int("podcast", "skip_back", clamp_skip(seconds)); }

void podcast_set_skip_forward(int seconds) { config_set_int("podcast", "skip_forward", clamp_skip(seconds)); }

int podcast_speed_permille(void) {
	long value = config_get_int("podcast", "speed", 1000);
	if (value < 250 || value > 4000) {
		value = 1000;
	}
	return (int)value;
}

void podcast_set_speed_permille(int permille) {
	if (permille < 250 || permille > 4000) {
		permille = 1000;
	}
	config_set_int("podcast", "speed", permille);
}

double podcast_speed(void) { return (double)podcast_speed_permille() / 1000.0; }

bool podcast_stop_at_episode_end(void) { return config_get_int("podcast", "stop_episode_end", 0) != 0; }

void podcast_set_stop_at_episode_end(bool on) { config_set_int("podcast", "stop_episode_end", on ? 1 : 0); }
