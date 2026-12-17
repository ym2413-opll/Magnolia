#include "hal/hal_input.h"
#include "hal/hal_os.h"

#include <stddef.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define INPUT_QUEUE_CAP 16

typedef struct {
    bool raw_state;
    bool stable_state;
    int64_t last_change_us;
    int64_t press_start_us;
} btn_state_t;

static SemaphoreHandle_t input_mtx = NULL;
static btn_state_t btn_states[ROSE_BTN_COUNT];
static bool state_initialized = false;
static uint32_t debounce_ms = 20;

static rose_input_cb_t event_cb = NULL;
static void *event_cb_user = NULL;

static rose_input_event_t ev_queue[INPUT_QUEUE_CAP];
static size_t ev_head = 0;
static size_t ev_tail = 0;
static size_t ev_count = 0;

static void ensure_mutex(void) {
    if (input_mtx == NULL) {
        input_mtx = xSemaphoreCreateMutex();
    }
}

static void lock_input(void) {
    ensure_mutex();
    if (input_mtx != NULL) {
        xSemaphoreTake(input_mtx, portMAX_DELAY);
    }
}

static void unlock_input(void) {
    if (input_mtx != NULL) {
        xSemaphoreGive(input_mtx);
    }
}

static void push_event_locked(const rose_input_event_t *ev) {
    if (ev_count == INPUT_QUEUE_CAP) {
        ev_head = (ev_head + 1) % INPUT_QUEUE_CAP;
        ev_count--;
    }
    ev_queue[ev_tail] = *ev;
    ev_tail = (ev_tail + 1) % INPUT_QUEUE_CAP;
    ev_count++;
}

void rose_input_set_debounce_ms(uint32_t ms) {
    lock_input();
    debounce_ms = ms;
    unlock_input();
}

void rose_input_set_callback(rose_input_cb_t cb, void *user_data) {
    lock_input();
    event_cb = cb;
    event_cb_user = user_data;
    unlock_input();
}

void rose_input_poll(void) {
    uint8_t mask = rose_input_get_mask();
    int64_t now_us = rose_time_us();

    rose_input_event_t pending[ROSE_BTN_COUNT];
    size_t pending_count = 0;
    rose_input_cb_t cb = NULL;
    void *cb_user = NULL;

    lock_input();
    cb = event_cb;
    cb_user = event_cb_user;

    if (!state_initialized) {
        for (int i = 0; i < ROSE_BTN_COUNT; i++) {
            bool raw = (mask & (1U << i)) != 0;
            btn_states[i].raw_state = raw;
            btn_states[i].stable_state = raw;
            btn_states[i].last_change_us = now_us;
            btn_states[i].press_start_us = now_us;
        }
        state_initialized = true;
        unlock_input();
        return;
    }

    int64_t debounce_us = (int64_t)debounce_ms * 1000LL;

    for (int i = 0; i < ROSE_BTN_COUNT; i++) {
        bool raw = (mask & (1U << i)) != 0;
        btn_state_t *st = &btn_states[i];

        if (raw != st->raw_state) {
            st->raw_state = raw;
            st->last_change_us = now_us;
        } else if (raw != st->stable_state && (now_us - st->last_change_us) >= debounce_us) {
            st->stable_state = raw;

            rose_input_event_t ev;
            ev.button = (rose_button_t)i;
            if (raw) {
                st->press_start_us = now_us;
                ev.type = ROSE_INPUT_EVENT_PRESS;
                ev.duration_ms = 0;
            } else {
                int64_t held_us = now_us - st->press_start_us;
                if (held_us < 0) held_us = 0;
                ev.type = ROSE_INPUT_EVENT_RELEASE;
                ev.duration_ms = (uint32_t)(held_us / 1000LL);
            }

            if (cb != NULL) {
                pending[pending_count++] = ev;
            } else {
                push_event_locked(&ev);
            }
        }
    }
    unlock_input();

    for (size_t i = 0; i < pending_count; i++) {
        cb(&pending[i], cb_user);
    }
}

bool rose_input_pop_event(rose_input_event_t *out) {
    if (out == NULL) {
        return false;
    }
    lock_input();
    if (ev_count == 0) {
        unlock_input();
        return false;
    }
    *out = ev_queue[ev_head];
    ev_head = (ev_head + 1) % INPUT_QUEUE_CAP;
    ev_count--;
    unlock_input();
    return true;
}
