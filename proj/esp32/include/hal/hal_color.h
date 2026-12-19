#ifndef ROSE_HAL_COLOR_H
#define ROSE_HAL_COLOR_H

#include <stdbool.h>
#include <stdint.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t r;
    uint16_t g;
    uint16_t b;
    uint16_t c;
} rose_color_raw_t;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} rose_color_rgb8_t;

bool rose_color_init(void);
bool rose_color_read_raw(rose_color_raw_t *out);
bool rose_color_read_rgb8(rose_color_rgb8_t *out);

bool rose_color_calibrate_white(uint8_t samples);
bool rose_color_set_white_ref(const rose_color_raw_t *ref);
bool rose_color_get_white_ref(rose_color_raw_t *out);
bool rose_color_reset_white(void);
bool rose_color_has_white_ref(void);
bool rose_color_load_white_ref(void);

bool rose_color_calibrate_dark(uint8_t samples);
bool rose_color_set_dark_ref(const rose_color_raw_t *ref);
bool rose_color_get_dark_ref(rose_color_raw_t *out);
bool rose_color_reset_dark(void);
bool rose_color_has_dark_ref(void);

bool rose_color_reset_calibration(void);

#ifdef __cplusplus
}
#endif

#endif // ROSE_HAL_COLOR_H
