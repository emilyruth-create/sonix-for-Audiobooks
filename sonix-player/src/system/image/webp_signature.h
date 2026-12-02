#ifndef SONIX_WEBP_SIGNATURE_H
#define SONIX_WEBP_SIGNATURE_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

static inline bool image_is_webp(const void *data, size_t size) {
	const unsigned char *bytes = data;
	return size >= 12 && !memcmp(bytes, "RIFF", 4) && !memcmp(bytes + 8, "WEBP", 4);
}

#endif
