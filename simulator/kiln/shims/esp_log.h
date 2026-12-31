#pragma once

/* Routes the firmware's log lines to the simulator's host (the mock device log
 * in the browser) instead of a UART. */

#include <stdlib.h>

__attribute__((format(printf, 3, 4))) void kiln_sim_logf(char level, const char *tag, const char *fmt, ...);

#define ESP_LOGE(tag, fmt, ...) kiln_sim_logf('E', tag, fmt, ##__VA_ARGS__)
#define ESP_LOGW(tag, fmt, ...) kiln_sim_logf('W', tag, fmt, ##__VA_ARGS__)
#define ESP_LOGI(tag, fmt, ...) kiln_sim_logf('I', tag, fmt, ##__VA_ARGS__)
#define ESP_LOGD(tag, fmt, ...) ((void)(tag))
#define ESP_LOGV(tag, fmt, ...) ((void)(tag))

#define ESP_ERROR_CHECK(x)    \
    do {                      \
        if ((x) != ESP_OK) {  \
            __builtin_trap(); \
        }                     \
    } while (0)
