#pragma once

/**
 * A kiln controller without the board: the firmware's own firing engine, PID,
 * safety watchdog and JSON builders, wired to a simulated kiln and driven by a
 * virtual clock.
 *
 * Two builds use it. `make sim-wasm` compiles it to WebAssembly for the web
 * demo and the mock server (web_ui/mock-server/kiln.ts); tests/host links it
 * natively so ctest covers the same code.
 *
 * What is real: everything between the thermocouple reading and the SSR pin,
 * plus the pin's 2 s time-proportional window. What is not: the MAX31856
 * driver, FreeRTOS scheduling (tasks run in priority order on exact deadlines),
 * flash, and the HTTP layer.
 *
 * Every function returning a string returns JSON (or a message) that stays
 * valid until the next call.
 */

#include <stdbool.h>
#include <stdint.h>

/* Boot the controller. Call once per process or wasm instance. */
void kiln_sim_init(void);

/* Let `seconds` of virtual time pass. */
void kiln_sim_advance(uint32_t seconds);

double kiln_sim_uptime_ms(void);

/* ── Commands. NULL means accepted; otherwise the API's error message. ── */
const char *kiln_sim_start(const char *profile_json, uint32_t delay_minutes);
const char *kiln_sim_autotune_start(float setpoint, float hysteresis);
const char *kiln_sim_relay_test(uint32_t duration_s);
void kiln_sim_stop(void);
void kiln_sim_autotune_stop(void);
void kiln_sim_toggle_pause(void);
void kiln_sim_skip_segment(void);

/* Returns an esp_err_t: 0, ESP_ERR_INVALID_ARG or ESP_ERR_INVALID_STATE. */
int kiln_sim_set_pid(float kp, float ki, float kd);

/* `lid_mode` is a lid_mode_t. */
void kiln_sim_configure(float max_safe_temp, float tc_offset_c, int lid_mode);
float kiln_sim_max_safe_temp(void);

/* ── The world around the controller ─────────────────────────────────── */
void kiln_sim_set_lid(bool open);
void kiln_sim_set_temp(float temp_c);

/**
 * Break the kiln in the way that produces `code` (a firing_error_code_t), run
 * until the firmware notices, then repair it: unplug the thermocouple, make it
 * read above the limit, cut the element, weld the relay shut.
 *
 * The firmware decides the outcome, so the recorded error can differ from
 * `code`. A fault it does not watch for in its present state (a dead element
 * while holding or idle) ends in a plain emergency stop instead.
 */
void kiln_sim_fault(int code);

/* ── State ───────────────────────────────────────────────────────────── */
const char *kiln_sim_status_json(void);
const char *kiln_sim_ws_json(void);
const char *kiln_sim_autotune_json(void);
const char *kiln_sim_pid_json(void);
const char *kiln_sim_thermocouple_json(void);
bool kiln_sim_is_active(void);
bool kiln_sim_is_emergency(void);
int kiln_sim_error_code(void);
uint32_t kiln_sim_element_seconds(void);

/* ── Provided by the host ────────────────────────────────────────────── */
#ifdef __wasm__
#define KILN_HOST(name) __attribute__((import_module("host"), import_name(#name)))
#else
#define KILN_HOST(name)
#endif

KILN_HOST(log) void kiln_host_log(int level, const char *tag, const char *message);
KILN_HOST(history_start) void kiln_host_history_start(const char *profile_id, const char *profile_name);
KILN_HOST(history_sample) void kiln_host_history_sample(float temp_c);
/* `outcome` is the wire name: "complete", "error" or "aborted". */
KILN_HOST(history_end)
void kiln_host_history_end(const char *outcome, float peak_temp, uint32_t duration_s, int error_code);
