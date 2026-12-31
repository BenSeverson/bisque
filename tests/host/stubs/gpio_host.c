#include "driver/gpio.h"

#define MAX_PINS 64

static uint8_t s_level[MAX_PINS];

esp_err_t gpio_config(const gpio_config_t *config)
{
    return config ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level)
{
    if (pin < 0 || pin >= MAX_PINS) {
        return ESP_ERR_INVALID_ARG;
    }
    s_level[pin] = level ? 1 : 0;
    return ESP_OK;
}

int gpio_get_level(gpio_num_t pin)
{
    return (pin >= 0 && pin < MAX_PINS) ? s_level[pin] : 0;
}
