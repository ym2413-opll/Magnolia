#include "hal/hal_input.h"

#include "driver/gpio.h"

#define ROSE_PIN_BTN_MEASURE 12
#define ROSE_PIN_BTN_AUX1    13
#define ROSE_PIN_BTN_AUX2    14

static const gpio_num_t btn_pins[ROSE_BTN_COUNT] = {
    (gpio_num_t)ROSE_PIN_BTN_MEASURE,
    (gpio_num_t)ROSE_PIN_BTN_AUX1,
    (gpio_num_t)ROSE_PIN_BTN_AUX2
};

bool rose_input_init(void) {
    gpio_config_t io_conf = {0};
    io_conf.pin_bit_mask = (1ULL << ROSE_PIN_BTN_MEASURE) |
                           (1ULL << ROSE_PIN_BTN_AUX1) |
                           (1ULL << ROSE_PIN_BTN_AUX2);
    io_conf.mode = GPIO_MODE_INPUT;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    return gpio_config(&io_conf) == ESP_OK;
}

bool rose_input_is_pressed(rose_button_t btn) {
    if (btn < 0 || btn >= ROSE_BTN_COUNT) {
        return false;
    }
    return gpio_get_level(btn_pins[btn]) == 0;
}

uint8_t rose_input_get_mask(void) {
    uint8_t mask = 0;
    for (int i = 0; i < ROSE_BTN_COUNT; i++) {
        if (gpio_get_level(btn_pins[i]) == 0) {
            mask |= (uint8_t)(1U << i);
        }
    }
    return mask;
}
