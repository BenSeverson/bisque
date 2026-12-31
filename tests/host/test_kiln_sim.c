/* End-to-end: the real firing engine, PID and safety watchdog against the
 * simulated kiln that the web demo runs (simulator/kiln/).
 *
 * Unlike test_firing_scenarios.c, whose plant follows the setpoint, this one
 * only heats when the SSR pin is high — so it covers whether the default gains
 * can fire a kiln at all, and the real safety.c rather than its stub. */

#include "kiln_sim.h"

#include "api_json.h"
#include "firing_engine.h"
#include "safety.h"
#include "unity.h"

#include <stdlib.h>
#include <string.h>

static int s_starts, s_ends, s_samples, s_error;
static char s_outcome[16];
static float s_peak;

void kiln_host_log(int level, const char *tag, const char *message)
{
    if (getenv("HOST_TEST_LOG")) {
        printf("%c %.0f %s: %s\n", level, kiln_sim_uptime_ms() / 1000, tag, message);
    }
}

void kiln_host_history_start(const char *profile_id, const char *profile_name)
{
    s_starts++;
    s_samples = 0;
}

void kiln_host_history_sample(float temp_c)
{
    s_samples++;
}

void kiln_host_history_end(const char *outcome, float peak_temp, uint32_t duration_s, int error_code)
{
    s_ends++;
    strncpy(s_outcome, outcome, sizeof(s_outcome) - 1);
    s_peak = peak_temp;
    s_error = error_code;
}

static firing_progress_t progress(void)
{
    firing_progress_t p;
    firing_engine_get_progress(&p);
    return p;
}

/* One controller for the whole binary: put it back to cold and idle. */
void setUp(void)
{
    kiln_sim_stop();
    kiln_sim_autotune_stop();
    safety_clear_emergency();
    kiln_sim_configure(1400.0f, 0.0f, LID_MODE_PAUSE);
    kiln_sim_set_pid(2.0f, 0.01f, 5.0f);
    kiln_sim_set_lid(false);
    kiln_sim_set_temp(20.0f);
    kiln_sim_advance(3);
    s_starts = s_ends = s_samples = s_error = 0;
    s_outcome[0] = '\0';
}

void tearDown(void)
{
}

static const char *start_stored(const char *id)
{
    firing_profile_t profile;
    TEST_ASSERT_EQUAL(ESP_OK, firing_engine_load_profile(id, &profile));
    cJSON *root = build_profile_json(&profile);
    char *json = cJSON_PrintUnformatted(root);
    const char *err = kiln_sim_start(json, 0);
    free(json);
    cJSON_Delete(root);
    return err;
}

#define RAMP(rate, target, hold)                                                                       \
    "{\"id\":\"t\",\"name\":\"T\",\"maxTemp\":" #target ",\"segments\":[{\"id\":\"1\",\"name\":\"r\"," \
    "\"rampRate\":" #rate ",\"targetTemp\":" #target ",\"holdTime\":" #hold "}]}"

/* Every profile the controller ships with has to finish, on the gains it ships
   with, without tripping its own watchdogs. */
static void test_every_default_profile_completes(void)
{
    static char ids[FIRING_MAX_PROFILES][FIRING_ID_LEN];
    int count = firing_engine_list_profiles(ids, FIRING_MAX_PROFILES);
    TEST_ASSERT_GREATER_THAN(0, count);
    for (int i = 0; i < count; i++) {
        setUp();
        firing_profile_t profile;
        firing_engine_load_profile(ids[i], &profile);
        const char *err = start_stored(ids[i]);
        TEST_ASSERT_NULL_MESSAGE(err, err);
        for (int min = 0; min < 48 * 60 && progress().is_active; min++) {
            kiln_sim_advance(60);
        }
        TEST_ASSERT_EQUAL_MESSAGE(FIRING_STATUS_COMPLETE, progress().status, ids[i]);
        TEST_ASSERT_EQUAL_STRING("complete", s_outcome);
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(15.0f, profile.max_temp, s_peak, ids[i]);
        TEST_ASSERT_GREATER_THAN(60, s_samples);
    }
}

static void test_ramp_follows_the_program(void)
{
    TEST_ASSERT_NULL(kiln_sim_start(RAMP(100, 500, 0), 0));
    kiln_sim_advance(3600);
    TEST_ASSERT_FLOAT_WITHIN(5.0f, 120.0f, progress().current_temp);
}

static void trip(int code, const char *profile)
{
    if (profile) {
        TEST_ASSERT_NULL(kiln_sim_start(profile, 0));
        kiln_sim_advance(60);
    }
    kiln_sim_fault(code);
    TEST_ASSERT_TRUE(kiln_sim_is_emergency());
    TEST_ASSERT_FALSE(kiln_sim_is_active());
}

static void test_firmware_finds_each_fault_itself(void)
{
    const int codes[] = {FIRING_ERR_TC_FAULT, FIRING_ERR_OVER_TEMP, FIRING_ERR_NOT_RISING, FIRING_ERR_RUNAWAY,
                         FIRING_ERR_EMERGENCY_STOP};
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        setUp();
        trip(codes[i], RAMP(100, 900, 0));
        TEST_ASSERT_EQUAL(codes[i], kiln_sim_error_code());
        TEST_ASSERT_EQUAL(FIRING_STATUS_ERROR, progress().status);
        TEST_ASSERT_EQUAL_STRING("error", s_outcome);
        TEST_ASSERT_EQUAL(codes[i], s_error);
    }
}

static void test_idle_fault_latches_without_a_cause(void)
{
    /* A start clears the last cause, so begin from one that ended cleanly. */
    TEST_ASSERT_NULL(kiln_sim_start(RAMP(100, 900, 0), 0));
    kiln_sim_stop();
    s_ends = 0;
    trip(FIRING_ERR_OVER_TEMP, NULL);
    TEST_ASSERT_EQUAL(FIRING_ERR_NONE, kiln_sim_error_code());
    TEST_ASSERT_EQUAL(FIRING_STATUS_IDLE, progress().status);
    TEST_ASSERT_EQUAL(0, s_ends);
}

static void test_open_lid_pauses_and_closing_resumes(void)
{
    TEST_ASSERT_NULL(kiln_sim_start(RAMP(100, 900, 0), 0));
    kiln_sim_advance(600);
    kiln_sim_set_lid(true);
    kiln_sim_advance(2);
    TEST_ASSERT_EQUAL(FIRING_STATUS_PAUSED, progress().status);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, safety_get_ssr_duty());
    kiln_sim_set_lid(false);
    kiln_sim_advance(3);
    TEST_ASSERT_EQUAL(FIRING_STATUS_HEATING, progress().status);
}

static void test_start_refusals_use_the_api_wording(void)
{
    kiln_sim_set_lid(true);
    kiln_sim_advance(2);
    TEST_ASSERT_EQUAL_STRING("Lid is open", kiln_sim_start(RAMP(100, 900, 0), 0));
    kiln_sim_set_lid(false);
    kiln_sim_advance(2);
    TEST_ASSERT_EQUAL_STRING("Profile max_temp 1500 exceeds safe limit 1400", kiln_sim_start(RAMP(100, 1500, 0), 0));
    TEST_ASSERT_NULL(kiln_sim_start(RAMP(100, 900, 0), 0));
    TEST_ASSERT_EQUAL_STRING("Firing already active", kiln_sim_start(RAMP(100, 900, 0), 0));
}

static void test_autotune_finds_gains_that_fire(void)
{
    TEST_ASSERT_NULL(kiln_sim_autotune_start(500.0f, 5.0f));
    for (int min = 0; min < 5 * 60 && kiln_sim_is_active(); min++) {
        kiln_sim_advance(60);
    }
    firing_progress_t p;
    autotune_state_t state;
    firing_engine_get_autotune_snapshot(&p, &state);
    TEST_ASSERT_EQUAL(AUTOTUNE_COMPLETE, state);

    kiln_sim_set_temp(20.0f);
    kiln_sim_advance(1);
    TEST_ASSERT_NULL(kiln_sim_start(RAMP(150, 600, 10), 0));
    for (int min = 0; min < 12 * 60 && progress().is_active; min++) {
        kiln_sim_advance(60);
    }
    TEST_ASSERT_EQUAL(FIRING_STATUS_COMPLETE, progress().status);
    TEST_ASSERT_FLOAT_WITHIN(15.0f, 600.0f, s_peak);
}

int main(void)
{
    kiln_sim_init();
    UNITY_BEGIN();
    RUN_TEST(test_every_default_profile_completes);
    RUN_TEST(test_ramp_follows_the_program);
    RUN_TEST(test_firmware_finds_each_fault_itself);
    RUN_TEST(test_idle_fault_latches_without_a_cause);
    RUN_TEST(test_open_lid_pauses_and_closing_resumes);
    RUN_TEST(test_start_refusals_use_the_api_wording);
    RUN_TEST(test_autotune_finds_gains_that_fire);
    return UNITY_END();
}
