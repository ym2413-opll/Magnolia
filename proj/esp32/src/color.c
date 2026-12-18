#include "hal/hal_color.h"
#include "hal/hal_os.h"

#include <stddef.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#if defined(ESP_PLATFORM) || defined(ROSE_SIM_WIN)
#include "esp_err.h"
#include "nvs.h"
#include "nvs_flash.h"
#endif

#define COLOR_NVS_NAMESPACE   "rose_color"
#define COLOR_NVS_KEY_WHITE   "white_ref"
#define COLOR_DEFAULT_SAMPLES 8U
#define COLOR_SAMPLE_DELAY_MS 55U

static SemaphoreHandle_t color_mtx = NULL;
static rose_color_raw_t white_ref = {0};
static bool has_white_ref = false;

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

#if defined(ESP_PLATFORM) || defined(ROSE_SIM_WIN)
static bool ensure_nvs_init(void) {
    static bool nvs_ready = false;
    if (nvs_ready) {
        return true;
    }
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        if (nvs_flash_erase() != ESP_OK) {
            return false;
        }
        err = nvs_flash_init();
    }
    if (err == ESP_OK) {
        nvs_ready = true;
        return true;
    }
    return false;
}

static bool nvs_load_white_ref(rose_color_raw_t *out) {
    if (out == NULL || !ensure_nvs_init()) {
        return false;
    }
    nvs_handle_t handle;
    esp_err_t err = nvs_open(COLOR_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        return false;
    }
    size_t size = sizeof(*out);
    err = nvs_get_blob(handle, COLOR_NVS_KEY_WHITE, out, &size);
    nvs_close(handle);
    return err == ESP_OK && size == sizeof(*out);
}

static bool nvs_save_white_ref(const rose_color_raw_t *ref) {
    if (ref == NULL || !ensure_nvs_init()) {
        return false;
    }
    nvs_handle_t handle;
    esp_err_t err = nvs_open(COLOR_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return false;
    }
    err = nvs_set_blob(handle, COLOR_NVS_KEY_WHITE, ref, sizeof(*ref));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err == ESP_OK;
}

static bool nvs_erase_white_ref(void) {
    if (!ensure_nvs_init()) {
        return false;
    }
    nvs_handle_t handle;
    esp_err_t err = nvs_open(COLOR_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return true;
    }
    if (err != ESP_OK) {
        return false;
    }
    err = nvs_erase_key(handle, COLOR_NVS_KEY_WHITE);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        err = ESP_OK;
    }
    nvs_close(handle);
    return err == ESP_OK;
}
#else
static bool nvs_load_white_ref(rose_color_raw_t *out) {
    (void)out;
    return false;
}

static bool nvs_save_white_ref(const rose_color_raw_t *ref) {
    (void)ref;
    return true;
}

static bool nvs_erase_white_ref(void) {
    return true;
}
#endif

static uint8_t convert_channel_cal(uint16_t raw_ch, uint16_t raw_c,
                                   uint16_t white_ch, uint16_t white_c) {
    uint64_t num = (uint64_t)raw_ch * (uint64_t)white_c * 255ULL;
    uint64_t den = (uint64_t)white_ch * (uint64_t)raw_c;
    uint64_t val = (num + (den / 2ULL)) / den;
    return (uint8_t)(val > 255ULL ? 255ULL : val);
}

static uint8_t convert_channel_raw(uint16_t raw_ch, uint16_t raw_c) {
    uint32_t val = ((uint32_t)raw_ch * 255U + (raw_c / 2U)) / raw_c;
    return (uint8_t)(val > 255U ? 255U : val);
}

bool rose_color_load_white_ref(void) {
    rose_color_raw_t loaded = {0};
    bool ok = nvs_load_white_ref(&loaded) && is_valid_white_ref(&loaded);

    lock_color();
    if (ok) {
        white_ref = loaded;
        has_white_ref = true;
    } else {
        white_ref = (rose_color_raw_t){0};
        has_white_ref = false;
    }
    unlock_color();
    return ok;
}

bool rose_color_set_white_ref(const rose_color_raw_t *ref) {
    if (!is_valid_white_ref(ref)) {
        return false;
    }
    lock_color();
    white_ref = *ref;
    has_white_ref = true;
    unlock_color();

    return nvs_save_white_ref(ref);
}

bool rose_color_get_white_ref(rose_color_raw_t *out) {
    if (out == NULL) {
        return false;
    }
    lock_color();
    bool ok = has_white_ref;
    if (ok) {
        *out = white_ref;
    }
    unlock_color();
    return ok;
}

bool rose_color_reset_white(void) {
    lock_color();
    has_white_ref = false;
    white_ref = (rose_color_raw_t){0};
    unlock_color();

    return nvs_erase_white_ref();
}

bool rose_color_has_white_ref(void) {
    lock_color();
    bool ok = has_white_ref;
    unlock_color();
    return ok;
}

bool rose_color_calibrate_white(uint8_t samples) {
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

    rose_color_raw_t avg = {
        .r = (uint16_t)((sum_r + (samples / 2U)) / samples),
        .g = (uint16_t)((sum_g + (samples / 2U)) / samples),
        .b = (uint16_t)((sum_b + (samples / 2U)) / samples),
        .c = (uint16_t)((sum_c + (samples / 2U)) / samples),
    };

    return rose_color_set_white_ref(&avg);
}

bool rose_color_read_rgb8(rose_color_rgb8_t *out) {
    rose_color_raw_t raw;
    if (out == NULL || !rose_color_read_raw(&raw)) {
        return false;
    }
    if (raw.c == 0) {
        out->r = 0;
        out->g = 0;
        out->b = 0;
        return true;
    }

    lock_color();
    bool calibrated = has_white_ref;
    rose_color_raw_t ref = white_ref;
    unlock_color();

    if (calibrated && is_valid_white_ref(&ref)) {
        out->r = convert_channel_cal(raw.r, raw.c, ref.r, ref.c);
        out->g = convert_channel_cal(raw.g, raw.c, ref.g, ref.c);
        out->b = convert_channel_cal(raw.b, raw.c, ref.b, ref.c);
    } else {
        out->r = convert_channel_raw(raw.r, raw.c);
        out->g = convert_channel_raw(raw.g, raw.c);
        out->b = convert_channel_raw(raw.b, raw.c);
    }
    return true;
}
