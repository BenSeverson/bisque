#pragma once

/**
 * Reading a firing profile out of a request body, and judging whether it may be
 * fired. The write direction is build_profile_json() in api_json.h.
 *
 * Free of esp_http_server and of global state, like api_json.c, so the kiln
 * simulator (simulator/kiln/) accepts and refuses exactly what a device does.
 */

#include "cJSON.h"
#include "firing_types.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Inverse of build_profile_json(). Returns false when the id is missing. */
bool profile_from_json(const cJSON *root, firing_profile_t *out);

/**
 * Check that a profile is safe to fire: bounded segments, finite in-range
 * targets and ramp rates, nothing above `max_safe` (°C). On failure a
 * human-readable reason goes into `err`, which the API sends as the 400 body.
 */
bool validate_profile(const firing_profile_t *p, float max_safe, char *err, size_t errlen);

#ifdef __cplusplus
}
#endif
