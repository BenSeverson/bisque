#pragma once

#include "esp_err.h"
#include <stdint.h>

/* esp_timer monotonic clock — virtualized for tests so a 12-hour firing can
 * complete in microseconds of wall time. */
int64_t esp_timer_get_time(void);

/* Test-only helpers. Not part of the real esp_timer API; tests call these
 * to set or advance the virtual clock. */
void host_clock_set(int64_t now_us);
void host_clock_advance(int64_t delta_us);

/* Periodic timers, enough for safety.c's SSR window. Nothing fires on its own:
 * host_timers_run() calls every timer that is due at the current virtual time. */
typedef void (*esp_timer_cb_t)(void *arg);
typedef struct host_timer *esp_timer_handle_t;

typedef struct {
    esp_timer_cb_t callback;
    void *arg;
    const char *name;
} esp_timer_create_args_t;

esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out_handle);
esp_err_t esp_timer_start_periodic(esp_timer_handle_t timer, uint64_t period_us);
esp_err_t esp_timer_delete(esp_timer_handle_t timer);
void host_timers_run(void);
