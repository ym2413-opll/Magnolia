#ifndef ROSE_SETTINGS_H
#define ROSE_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#include "hal/hal_color.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ROSE_SETTINGS_MAGIC   0x524F5345U /* 'ROSE' */
#define ROSE_SETTINGS_VERSION 2U

typedef enum
{
    ROSE_CROSSHAIR_HIDE,
    ROSE_CROSSHAIR_WHITE,
    ROSE_CROSSHAIR_NEGATIVE
} rose_crosshair_t;

typedef enum
{
    ROSE_COLOR_SCHEME_COMMA,
    ROSE_COLOR_SCHEME_COMMA_0TO1,
    ROSE_COLOR_SCHEME_CSS,
    ROSE_COLOR_SCHEME_HTML,
    ROSE_COLOR_SCHEME_COMMA_HEXADECIMAL
} rose_color_scheme_t;

typedef struct {
    uint32_t         magic;
    uint16_t         version;
    bool             first_boot;
    bool             auto_sleep;
    uint16_t         sleep_timeout_sec;
    rose_color_raw_t white_ref; // 백색 영점
    bool             has_white_ref;
    rose_color_raw_t dark_ref;  // 흑색 영점
    bool             has_dark_ref;
    rose_crosshair_t crosshair;
    int32_t          color_preview_ms;
    rose_color_scheme_t color_scheme;
} rose_settings_t;

extern rose_settings_t rose_settings;

void rose_settings_set_defaults(void);
bool rose_settings_load(void);
bool rose_settings_save(void);
bool rose_settings_reset(void);
bool rose_settings_erase(void);

#ifdef __cplusplus
}
#endif

#endif // ROSE_SETTINGS_H
