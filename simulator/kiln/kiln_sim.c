#include "kiln_sim.h"
#include "kiln_plant.h"

#include "api_json.h"
#include "app_config.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "firing_engine.h"
#include "firing_engine_internal.h"
#include "firing_history.h"
#include "ota_manager.h"
#include "profile_json.h"
#include "safety.h"
#include "safety_internal.h"
#include "thermocouple.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

/* Arbitrary: the pins only have to be distinct. */
#define PIN_SSR  1
#define PIN_VENT 2
#define PIN_LID  3
#define PIN_WDT  4

#define STEP_MS         100  /* the SSR window timer, the fastest thing here */
#define TEMP_READ_MS    250  /* temp_read_task */
#define FIRING_TICK_MS  1000 /* firing_task */
#define COLD_JUNCTION_C 28.0f
#define PROBE_NOISE_C   0.1f
#define PROBE_STEP_C    0.0078125f /* MAX31856 resolution */
#define OVER_LIMIT_BY_C 10.0f
#define NOTICE_WITHIN_S (40 * 60) /* the not-rising check needs up to 30 min */

static kiln_plant_t s_plant;
static thermocouple_reading_t s_reading;
static uint32_t s_now_ms;
static char *s_json;

/* Injected faults, see kiln_sim_fault(). */
static bool s_probe_open;
static bool s_probe_reads_high;
static bool s_element_dead;
static bool s_relay_welded;

/* ── What the firmware links against ─────────────────────────────────── */

void kiln_sim_logf(char level, const char *tag, const char *fmt, ...)
{
    char line[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    kiln_host_log(level, tag, line);
}

void thermocouple_get_latest(thermocouple_reading_t *out)
{
    *out = s_reading;
}

bool ota_is_busy(void)
{
    return false;
}

void history_firing_start(const char *profile_id, const char *profile_name)
{
    kiln_host_history_start(profile_id, profile_name);
}

void history_record_temp(float temp_c)
{
    kiln_host_history_sample(temp_c);
}

void history_firing_end(history_outcome_t outcome, float peak_temp, uint32_t duration_s, int error_code)
{
    kiln_host_history_end(history_outcome_to_string(outcome), peak_temp, duration_s, error_code);
}

const char *history_outcome_to_string(history_outcome_t outcome)
{
    switch (outcome) {
    case HISTORY_OUTCOME_COMPLETE:
        return "complete";
    case HISTORY_OUTCOME_ERROR:
        return "error";
    default:
        return "aborted";
    }
}

/* ── Clock ───────────────────────────────────────────────────────────── */

/* Repeatable, so a test run is too. */
static float noise(void)
{
    static uint32_t x = 2463534242u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return ((float)(x >> 8) / 8388608.0f - 1.0f) * PROBE_NOISE_C;
}

static void read_thermocouple(void)
{
    float temp = s_plant.probe_c + noise();
    if (s_probe_reads_high) {
        temp = safety_get_max_temp() + OVER_LIMIT_BY_C;
    }
    s_reading.fault = s_probe_open ? TC_FAULT_OPEN_CIRCUIT : 0;
    s_reading.temperature_c = s_probe_open ? 0.0f : roundf(temp / PROBE_STEP_C) * PROBE_STEP_C;
    s_reading.internal_temp_c = COLD_JUNCTION_C;
    s_reading.timestamp_us = esp_timer_get_time();
}

static void step(void)
{
    bool powered = (gpio_get_level(PIN_SSR) || s_relay_welded) && !s_element_dead;
    kiln_plant_step(&s_plant, powered, STEP_MS / 1000.0f);

    uint32_t before = s_now_ms;
    s_now_ms += STEP_MS;
    host_clock_set((int64_t)s_now_ms * 1000);

    /* The SSR timer, then the tasks by priority. */
    host_timers_run();
    if (s_now_ms % SAFETY_TICK_MS == 0) {
        safety_tick();
    }
    /* 250 ms is not a multiple of the step, so go by deadlines passed. */
    if (s_now_ms / TEMP_READ_MS != before / TEMP_READ_MS) {
        read_thermocouple();
    }
    if (s_now_ms % FIRING_TICK_MS == 0) {
        firing_tick(esp_timer_get_time());
        /* notification_task's job on the device: beeps and webhooks. */
        firing_event_t event;
        while (xQueueReceive(firing_engine_get_event_queue(), &event, 0) == pdTRUE) {
        }
    }
}

void kiln_sim_advance(uint32_t seconds)
{
    for (uint32_t i = 0; i < seconds * (1000 / STEP_MS); i++) {
        step();
    }
}

double kiln_sim_uptime_ms(void)
{
    return s_now_ms;
}

void kiln_sim_init(void)
{
    kiln_plant_init(&s_plant, 20.0f);
    /* The order app_main() uses. */
    ESP_ERROR_CHECK(safety_init(PIN_SSR, APP_DEFAULT_MAX_SAFE_TEMP));
    safety_init_io(-1, PIN_VENT, PIN_LID);
    safety_init_wdt(PIN_WDT);
    ESP_ERROR_CHECK(firing_engine_init());
    safety_supervise_begin();
    /* Long enough for a first reading and the lid switch's debounce. */
    kiln_sim_advance(2);
}

/* ── Commands ────────────────────────────────────────────────────────── */

static firing_progress_t progress(void)
{
    firing_progress_t p;
    firing_engine_get_progress(&p);
    return p;
}

static kiln_settings_t settings(void)
{
    kiln_settings_t s;
    firing_engine_get_settings(&s);
    return s;
}

static void command(firing_cmd_type_t type)
{
    firing_cmd_t cmd = {.type = type};
    firing_engine_dispatch_cmd_for_test(&cmd);
}

static const char *busy_message(void)
{
    if (progress().is_active) {
        return "Firing already active";
    }
    if (firing_engine_relay_test_active()) {
        return "Relay test in progress";
    }
    return NULL;
}

/* The checks and wording of handle_firing_start() in api_handlers.c, which
   answers before the engine sees the command. */
const char *kiln_sim_start(const char *profile_json, uint32_t delay_minutes)
{
    static char err[96];
    static firing_cmd_t cmd;
    cmd = (firing_cmd_t){.type = FIRING_CMD_START};
    cmd.start.delay_minutes = delay_minutes;

    cJSON *root = cJSON_Parse(profile_json);
    bool parsed = root && profile_from_json(root, &cmd.start.profile);
    cJSON_Delete(root);
    if (!parsed) {
        return "Invalid JSON";
    }

    const char *busy = busy_message();
    if (busy) {
        return busy;
    }
    kiln_settings_t st = settings();
    if (st.lid_mode != LID_MODE_WARN && safety_get_lid_state() == LID_STATE_OPEN) {
        return "Lid is open";
    }
    if (!validate_profile(&cmd.start.profile, safety_get_max_temp(), err, sizeof(err))) {
        return err;
    }
    if (delay_minutes == 0) {
        int bad = firing_first_bad_ramp_sign(&cmd.start.profile, s_reading.temperature_c + st.tc_offset_c);
        if (bad >= 0) {
            snprintf(err, sizeof(err), "Segment %d: ramp direction contradicts its target at the current temperature",
                     bad);
            return err;
        }
    }

    firing_engine_dispatch_cmd_for_test(&cmd);
    return progress().is_active ? NULL : "Start rejected";
}

const char *kiln_sim_autotune_start(float setpoint, float hysteresis)
{
    if (!isfinite(setpoint) || setpoint <= 0.0f || !isfinite(hysteresis) || hysteresis <= 0.0f) {
        return "Invalid setpoint or hysteresis";
    }
    if (setpoint > safety_get_max_temp()) {
        return "Setpoint exceeds max safe temp";
    }
    const char *busy = busy_message();
    if (busy) {
        return busy;
    }
    firing_cmd_t cmd = {.type = FIRING_CMD_AUTOTUNE_START};
    cmd.autotune.setpoint = setpoint;
    cmd.autotune.hysteresis = hysteresis;
    firing_engine_dispatch_cmd_for_test(&cmd);
    return NULL;
}

const char *kiln_sim_relay_test(uint32_t duration_s)
{
    return firing_engine_relay_test_arm(duration_s) ? NULL : "Kiln busy: a firing or relay test is already active";
}

void kiln_sim_stop(void)
{
    command(FIRING_CMD_STOP);
}

void kiln_sim_autotune_stop(void)
{
    command(FIRING_CMD_AUTOTUNE_STOP);
}

void kiln_sim_toggle_pause(void)
{
    command(progress().status == FIRING_STATUS_PAUSED ? FIRING_CMD_RESUME : FIRING_CMD_PAUSE);
}

void kiln_sim_skip_segment(void)
{
    command(FIRING_CMD_SKIP_SEGMENT);
}

int kiln_sim_set_pid(float kp, float ki, float kd)
{
    return firing_engine_set_pid_gains(kp, ki, kd);
}

void kiln_sim_configure(float max_safe_temp, float tc_offset_c, int lid_mode)
{
    kiln_settings_t s = settings();
    s.max_safe_temp = max_safe_temp;
    s.tc_offset_c = tc_offset_c;
    s.lid_mode = (lid_mode_t)lid_mode;
    firing_engine_set_settings(&s);
}

float kiln_sim_max_safe_temp(void)
{
    return safety_get_max_temp();
}

/* ── The world ───────────────────────────────────────────────────────── */

void kiln_sim_set_lid(bool open)
{
    gpio_set_level(PIN_LID, open == APP_LID_SWITCH_OPEN_IS_LOW ? 0 : 1);
}

void kiln_sim_set_temp(float temp_c)
{
    kiln_plant_init(&s_plant, temp_c);
    read_thermocouple();
}

void kiln_sim_fault(int code)
{
    /* The engine only watches the temperature's progress during a firing. */
    bool active = progress().is_active;
    int wait_s = 0;
    switch (code) {
    case FIRING_ERR_TC_FAULT:
        s_probe_open = true;
        wait_s = NOTICE_WITHIN_S;
        break;
    case FIRING_ERR_OVER_TEMP:
        s_probe_reads_high = true;
        wait_s = NOTICE_WITHIN_S;
        break;
    case FIRING_ERR_NOT_RISING:
        s_element_dead = true;
        wait_s = active ? NOTICE_WITHIN_S : 0;
        break;
    case FIRING_ERR_RUNAWAY:
        s_relay_welded = true;
        wait_s = active ? NOTICE_WITHIN_S : 0;
        break;
    default:
        break;
    }

    for (int i = 0; i < wait_s && !safety_is_emergency() && (!active || progress().is_active); i++) {
        kiln_sim_advance(1);
    }
    if (!safety_is_emergency()) {
        safety_emergency_stop();
    }
    /* Repair before the engine's next pass, so the trip is not repeated. */
    s_probe_open = s_probe_reads_high = s_element_dead = s_relay_welded = false;
    read_thermocouple();
    kiln_sim_advance(1);
}

/* ── State ───────────────────────────────────────────────────────────── */

static const char *print(cJSON *root)
{
    free(s_json);
    s_json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return s_json;
}

const char *kiln_sim_status_json(void)
{
    firing_progress_t p = progress();
    return print(build_status_json(&p, &s_reading, settings().tc_offset_c, safety_get_ssr_duty(),
                                   safety_get_vent_state(), safety_get_lid_state()));
}

const char *kiln_sim_ws_json(void)
{
    firing_progress_t p = progress();
    float temp = s_reading.fault ? 0.0f : s_reading.temperature_c + settings().tc_offset_c;
    return print(
        build_ws_temp_update_json(&p, temp, safety_get_ssr_duty(), safety_get_vent_state(), safety_get_lid_state()));
}

const char *kiln_sim_autotune_json(void)
{
    firing_progress_t p;
    autotune_state_t state;
    float kp, ki, kd;
    firing_engine_get_autotune_snapshot(&p, &state);
    firing_engine_get_pid_gains(&kp, &ki, &kd);
    return print(build_autotune_status_json(&p, state, kp, ki, kd));
}

const char *kiln_sim_pid_json(void)
{
    float kp, ki, kd;
    firing_engine_get_pid_gains(&kp, &ki, &kd);
    return print(build_pid_json(kp, ki, kd));
}

const char *kiln_sim_thermocouple_json(void)
{
    int64_t age_ms = (esp_timer_get_time() - s_reading.timestamp_us) / 1000;
    return print(build_thermocouple_diag_json(&s_reading, age_ms, settings().tc_offset_c));
}

bool kiln_sim_is_active(void)
{
    return progress().is_active;
}

bool kiln_sim_is_emergency(void)
{
    return safety_is_emergency();
}

int kiln_sim_error_code(void)
{
    return firing_engine_get_error_code();
}

uint32_t kiln_sim_element_seconds(void)
{
    return firing_engine_get_element_hours_s();
}
