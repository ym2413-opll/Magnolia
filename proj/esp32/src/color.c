#include "hal/hal_color.h"
#include "hal/hal_os.h"
#include "settings.h"

#include <stddef.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define COLOR_DEFAULT_SAMPLES 8U
#define COLOR_SAMPLE_DELAY_MS 55U

static SemaphoreHandle_t color_mtx = NULL;

static void ensure_mutex(void) {
    if (color_mtx == NULL) {
        color_mtx = xSemaphoreCreateMutex();
    }
}

static void lock_color(void) {
    ensure_mutex();
    if (color_mtx != NULL) {
        xSemaphoreTake(color_mtx, portMAX_DELAY);
    }
}

static void unlock_color(void) {
    if (color_mtx != NULL) {
        xSemaphoreGive(color_mtx);
    }
}

static bool is_valid_white_ref(const rose_color_raw_t *ref) {
    return ref != NULL && ref->r > 0 && ref->g > 0 && ref->b > 0 && ref->c > 0;
}

static uint8_t convert_channel_2pt(uint16_t raw_ch, uint16_t dark_ch, uint16_t white_ch) {
    if (raw_ch <= dark_ch) {
        return 0;
    }
    uint32_t den = (uint32_t)(white_ch - dark_ch);
    uint32_t val = ((uint32_t)(raw_ch - dark_ch) * 255U + (den / 2U)) / den;
    return (uint8_t)(val > 255U ? 255U : val);
}

static uint8_t convert_channel_raw(uint16_t raw_ch, uint16_t raw_c) {
    if (raw_c == 0) {
        return 0;
    }
    uint32_t val = ((uint32_t)raw_ch * 255U + (raw_c / 2U)) / raw_c;
    return (uint8_t)(val > 255U ? 255U : val);
}

static bool sample_average(uint8_t samples, rose_color_raw_t *out) {
    if (out == NULL) {
        return false;
    }
    if (samples == 0) {
        samples = COLOR_DEFAULT_SAMPLES;
    }

    uint32_t sum_r = 0;
    uint32_t sum_g = 0;
    uint32_t sum_b = 0;
    uint32_t sum_c = 0;

    for (uint8_t i = 0; i < samples; i++) {
        rose_color_raw_t sample = {0};
        if (!rose_color_read_raw(&sample)) {
            return false;
        }
        sum_r += sample.r;
        sum_g += sample.g;
        sum_b += sample.b;
        sum_c += sample.c;
        if ((uint8_t)(i + 1U) < samples) {
            rose_delay_ms(COLOR_SAMPLE_DELAY_MS);
        }
    }

    out->r = (uint16_t)((sum_r + (samples / 2U)) / samples);
    out->g = (uint16_t)((sum_g + (samples / 2U)) / samples);
    out->b = (uint16_t)((sum_b + (samples / 2U)) / samples);
    out->c = (uint16_t)((sum_c + (samples / 2U)) / samples);
    return true;
}

bool rose_color_load_white_ref(void) {
    lock_color();
    if (rose_settings.has_white_ref && !is_valid_white_ref(&rose_settings.white_ref)) {
        rose_settings.has_white_ref = false;
        rose_settings.white_ref = (rose_color_raw_t){ 65535, 65535, 65535, 65535 };
    }
    bool ok = rose_settings.has_white_ref;
    unlock_color();
    return ok;
}

bool rose_color_set_white_ref(const rose_color_raw_t *ref) {
    if (!is_valid_white_ref(ref)) {
        return false;
    }
    lock_color();
    rose_settings.white_ref = *ref;
    rose_settings.has_white_ref = true;
    unlock_color();

    return rose_settings_save();
}

bool rose_color_get_white_ref(rose_color_raw_t *out) {
    if (out == NULL) {
        return false;
    }
    lock_color();
    bool ok = rose_settings.has_white_ref;
    if (ok) {
        *out = rose_settings.white_ref;
    }
    unlock_color();
    return ok;
}

bool rose_color_reset_white(void) {
    lock_color();
    rose_settings.has_white_ref = false;
    rose_settings.white_ref = (rose_color_raw_t){ 65535, 65535, 65535, 65535 };
    unlock_color();

    return rose_settings_save();
}

bool rose_color_has_white_ref(void) {
    lock_color();
    bool ok = rose_settings.has_white_ref;
    unlock_color();
    return ok;
}

bool rose_color_calibrate_white(uint8_t samples) {
    rose_color_raw_t avg = {0};
    if (!sample_average(samples, &avg)) {
        return false;
    }
    return rose_color_set_white_ref(&avg);
}

bool rose_color_set_dark_ref(const rose_color_raw_t *ref) {
    if (ref == NULL) {
        return false;
    }
    lock_color();
    rose_settings.dark_ref = *ref;
    rose_settings.has_dark_ref = true;
    unlock_color();

    return rose_settings_save();
}

bool rose_color_get_dark_ref(rose_color_raw_t *out) {
    if (out == NULL) {
        return false;
    }
    lock_color();
    bool ok = rose_settings.has_dark_ref;
    if (ok) {
        *out = rose_settings.dark_ref;
    }
    unlock_color();
    return ok;
}

bool rose_color_reset_dark(void) {
    lock_color();
    rose_settings.has_dark_ref = false;
    rose_settings.dark_ref = (rose_color_raw_t){ 0, 0, 0, 0 };
    unlock_color();

    return rose_settings_save();
}

bool rose_color_has_dark_ref(void) {
    lock_color();
    bool ok = rose_settings.has_dark_ref;
    unlock_color();
    return ok;
}

bool rose_color_calibrate_dark(uint8_t samples) {
    rose_color_raw_t avg = {0};
    if (!sample_average(samples, &avg)) {
        return false;
    }
    return rose_color_set_dark_ref(&avg);
}

bool rose_color_reset_calibration(void) {
    lock_color();
    rose_settings.has_white_ref = false;
    rose_settings.white_ref = (rose_color_raw_t){ 65535, 65535, 65535, 65535 };
    rose_settings.has_dark_ref = false;
    rose_settings.dark_ref = (rose_color_raw_t){ 0, 0, 0, 0 };
    unlock_color();

    return rose_settings_save();
}

bool rose_color_read_rgb8(rose_color_rgb8_t *out) {
    rose_color_raw_t raw;
    if (out == NULL || !rose_color_read_raw(&raw)) {
        return false;
    }

    lock_color();
    bool has_white = rose_settings.has_white_ref;
    rose_color_raw_t wref = rose_settings.white_ref;
    bool has_dark = rose_settings.has_dark_ref;
    rose_color_raw_t dref = rose_settings.dark_ref;
    unlock_color();

    if (has_white && is_valid_white_ref(&wref)) {
        uint16_t dr = has_dark ? dref.r : 0;
        uint16_t dg = has_dark ? dref.g : 0;
        uint16_t db = has_dark ? dref.b : 0;

        out->r = (wref.r > dr) ? convert_channel_2pt(raw.r, dr, wref.r) : convert_channel_raw(raw.r, raw.c);
        out->g = (wref.g > dg) ? convert_channel_2pt(raw.g, dg, wref.g) : convert_channel_raw(raw.g, raw.c);
        out->b = (wref.b > db) ? convert_channel_2pt(raw.b, db, wref.b) : convert_channel_raw(raw.b, raw.c);
        return true;
    }

    if (has_dark) {
        uint16_t r_adj = (raw.r > dref.r) ? (uint16_t)(raw.r - dref.r) : 0;
        uint16_t g_adj = (raw.g > dref.g) ? (uint16_t)(raw.g - dref.g) : 0;
        uint16_t b_adj = (raw.b > dref.b) ? (uint16_t)(raw.b - dref.b) : 0;
        uint16_t c_adj = (raw.c > dref.c) ? (uint16_t)(raw.c - dref.c) : 0;
        if (c_adj == 0) {
            out->r = 0;
            out->g = 0;
            out->b = 0;
            return true;
        }
        out->r = convert_channel_raw(r_adj, c_adj);
        out->g = convert_channel_raw(g_adj, c_adj);
        out->b = convert_channel_raw(b_adj, c_adj);
        return true;
    }

    if (raw.c == 0) {
        out->r = 0;
        out->g = 0;
        out->b = 0;
        return true;
    }

    out->r = convert_channel_raw(raw.r, raw.c);
    out->g = convert_channel_raw(raw.g, raw.c);
    out->b = convert_channel_raw(raw.b, raw.c);
    return true;
}
