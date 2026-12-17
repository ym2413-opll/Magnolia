#ifndef ROSE_HAL_INPUT_H
#define ROSE_HAL_INPUT_H

#include <stdbool.h>
#include <stdint.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ROSE_BTN_MEASURE = 0,
    ROSE_BTN_AUX1    = 1,
    ROSE_BTN_AUX2    = 2,
    ROSE_BTN_COUNT
} rose_button_t;

typedef enum {
    ROSE_INPUT_EVENT_PRESS   = 0,
    ROSE_INPUT_EVENT_RELEASE = 1
} rose_input_event_type_t;

typedef struct {
    rose_button_t button;
    rose_input_event_type_t type;
    uint32_t duration_ms; /* Held duration in ms on RELEASE (0 on PRESS) */
} rose_input_event_t;

typedef void (*rose_input_cb_t)(const rose_input_event_t *event, void *user_data);

/* Low-level HAL (implemented per platform) */
bool rose_input_init(void);
bool rose_input_is_pressed(rose_button_t btn);
uint8_t rose_input_get_mask(void);

/* Shared event/debounce layer (src/input.c) */
void rose_input_set_debounce_ms(uint32_t ms);
void rose_input_set_callback(rose_input_cb_t cb, void *user_data);
void rose_input_poll(void);
bool rose_input_pop_event(rose_input_event_t *out);

#ifdef __cplusplus
}
#endif

#endif // ROSE_HAL_INPUT_H
