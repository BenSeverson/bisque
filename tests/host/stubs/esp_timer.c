#include "esp_timer.h"

#include <stdbool.h>
#include <stddef.h>

static int64_t s_now_us = 0;

int64_t esp_timer_get_time(void)
{
    return s_now_us;
}

void host_clock_set(int64_t now_us)
{
    s_now_us = now_us;
}

void host_clock_advance(int64_t delta_us)
{
    s_now_us += delta_us;
}

#define MAX_TIMERS 4

struct host_timer {
    bool used;
    esp_timer_create_args_t args;
    int64_t period_us; /* 0 = not started */
    int64_t due_us;
};

static struct host_timer s_timers[MAX_TIMERS];

esp_err_t esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *out_handle)
{
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!s_timers[i].used) {
            s_timers[i] = (struct host_timer){.used = true, .args = *args};
            *out_handle = &s_timers[i];
            return ESP_OK;
        }
    }
    return ESP_ERR_NO_MEM;
}

esp_err_t esp_timer_start_periodic(esp_timer_handle_t timer, uint64_t period_us)
{
    if (!timer || period_us == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    timer->period_us = (int64_t)period_us;
    timer->due_us = s_now_us + timer->period_us;
    return ESP_OK;
}

esp_err_t esp_timer_delete(esp_timer_handle_t timer)
{
    if (timer) {
        *timer = (struct host_timer){0};
    }
    return ESP_OK;
}

void host_timers_run(void)
{
    for (int i = 0; i < MAX_TIMERS; i++) {
        struct host_timer *t = &s_timers[i];
        while (t->used && t->period_us > 0 && s_now_us >= t->due_us) {
            t->due_us += t->period_us;
            t->args.callback(t->args.arg);
        }
    }
}
