#pragma once

/**
 * Internal helpers for the safety watchdog. NOT a public API — exposed only so
 * the host test harness (tests/host/) can unit-test the pure decision logic
 * without compiling the full safety.c translation unit (which pulls in GPIO,
 * esp_timer and an endless FreeRTOS task loop).
 *
 * Anything declared here is permitted to change without notice.
 */

#include "app_config.h"
#include "lid_state.h"
#include "thermocouple.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TEMP_FAULT_TIMEOUT_US ((int64_t)APP_TEMP_FAULT_TIMEOUT_MS * 1000LL)

/* What safety_task should do about the thermocouple on this tick. */
typedef enum {
    /* Reading is fault-free: clear the fault bit and run the over-temp check. */
    SAFETY_TC_OK = 0,
    /* Faulted, but still inside the APP_TEMP_FAULT_TIMEOUT_MS grace period. */
    SAFETY_TC_FAULT_GRACE,
    /* Faulted for longer than the grace period: trip the emergency stop. */
    SAFETY_TC_FAULT_TRIP,
} safety_tc_state_t;

/**
 * Advance the thermocouple fault-debounce timer by one tick.
 *
 * `*last_valid_reading_us` is the timestamp the grace period is measured from.
 * safety_task seeds it with esp_timer_get_time() at task start so a fault
 * present at boot still gets the full grace period; this function only ever
 * moves it forward to a real reading's timestamp.
 *
 * A cached reading that no producer has written yet is all zeroes — fault == 0
 * *and* timestamp_us == 0 — so a `timestamp_us > 0` guard is required before
 * adopting it, or the boot seed is clobbered with 0 and the grace period
 * collapses to nothing (see issue #120). safety_task runs at a higher priority
 * than temp_read_task, so it always observes that unset reading at least once.
 *
 * Pure: no globals, no I/O.
 */
safety_tc_state_t safety_tc_watchdog_step(const thermocouple_reading_t *reading, int64_t now_us,
                                          int64_t *last_valid_reading_us);

/* Consecutive "closed" samples required before heat is allowed back on. At
 * safety_task's 500 ms cadence this is ~1 s. */
#define LID_CLOSE_DEBOUNCE_SAMPLES 2

typedef struct {
    lid_state_t state; /* debounced result; seed with LID_STATE_OPEN */
    int close_samples; /* consecutive raw-closed samples seen so far */
} lid_debounce_t;

/**
 * Advance the lid debounce by one sample and return the debounced state.
 *
 * Deliberately asymmetric: an open reading is believed immediately, while a
 * closed reading must repeat LID_CLOSE_DEBOUNCE_SAMPLES times before the lid is
 * declared shut. Cutting heat is cheap and restoring it should be deliberate,
 * so the asymmetry both fails safe and stops a bouncing or marginal switch from
 * chattering the SSR.
 *
 * Seed `state` with LID_STATE_OPEN: at boot the true position is unknown, and
 * assuming open costs at most ~1 s before the first firing can start.
 *
 * `raw_open` is the polarity-corrected pin reading, not the raw level — see
 * APP_LID_SWITCH_ACTIVE_HIGH. Pure: no globals, no I/O.
 */
lid_state_t safety_lid_debounce_step(lid_debounce_t *d, bool raw_open);

/**
 * Map a raw pin level onto "is the lid open", per the configured polarity.
 *
 * Pure, and separated from the GPIO read purely so it is host-testable: the
 * polarity mapping lived inline in safety.c, which tests/host/ does not compile,
 * and it shipped inverted — the default read a shut lid as open and a broken
 * wire as shut, which is the exact opposite of the fail-safe the default exists
 * to provide.
 *
 * `open_is_low` is APP_LID_SWITCH_OPEN_IS_LOW. The default (false) is
 * normally-closed wiring against the internal pull-up: a shut lid holds the
 * contact closed and pulls the input LOW, so open — and any broken wire — is
 * the pulled-up HIGH.
 */
bool safety_lid_level_is_open(int level, bool open_is_low);

/* Period of safety_task's loop. */
#define SAFETY_TICK_MS 500

/* safety_task is these two calls in a loop: begin once, then a tick every
 * SAFETY_TICK_MS. They are separate for the reason firing_tick() is — a host
 * build can drive the real watchdog from a virtual clock (simulator/kiln/). */

/** Seed the fault-debounce origin and release the SSR interlock. */
void safety_supervise_begin(void);

/** One supervision pass: lid, thermocouple, over-temp, stalled control loop. */
void safety_tick(void);

#ifdef __cplusplus
}
#endif
