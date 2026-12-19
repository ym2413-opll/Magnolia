#include "settings.h"

#include <stddef.h>
#include <string.h>

#include "nvs.h"
#include "nvs_flash.h"

#define ROSE_SETTINGS_NVS_NAMESPACE "rose"
#define ROSE_SETTINGS_NVS_KEY       "settings"

static const rose_settings_t DEFAULT_SETTINGS = {
    .magic             = ROSE_SETTINGS_MAGIC,
    .version           = ROSE_SETTINGS_VERSION,
    .first_boot        = true,
    .auto_sleep        = true,
    .sleep_timeout_sec = 60,
    .white_ref         = { 65535, 65535, 65535, 65535 },
    .has_white_ref     = false,
    .dark_ref          = { 0, 0, 0, 0 },
    .has_dark_ref      = false,
    .crosshair         = ROSE_CROSSHAIR_WHITE,
    .color_preview_ms  = 250,
    .color_scheme      = ROSE_COLOR_SCHEME_COMMA
};

rose_settings_t rose_settings;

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

void rose_settings_set_defaults(void) {
    rose_settings = DEFAULT_SETTINGS;
}

bool rose_settings_load(void) {
    rose_settings = DEFAULT_SETTINGS;

    if (!ensure_nvs_init()) {
        rose_settings_set_defaults();
        return false;
    }

    nvs_handle_t handle;
    esp_err_t err = nvs_open(ROSE_SETTINGS_NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        rose_settings_set_defaults();
        return false;
    }

    rose_settings_t tmp = {0};
    size_t len = sizeof(tmp);
    err = nvs_get_blob(handle, ROSE_SETTINGS_NVS_KEY, &tmp, &len);
    nvs_close(handle);

    if (err == ESP_OK &&
        len == sizeof(tmp) &&
        tmp.magic == ROSE_SETTINGS_MAGIC &&
        tmp.version == ROSE_SETTINGS_VERSION) {
        rose_settings = tmp;
        return true;
    }

    rose_settings_set_defaults();
    return false;
}

bool rose_settings_save(void) {
    if (!ensure_nvs_init()) {
        return false;
    }

    rose_settings.magic = ROSE_SETTINGS_MAGIC;
    rose_settings.version = ROSE_SETTINGS_VERSION;

    nvs_handle_t handle;
    esp_err_t err = nvs_open(ROSE_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        return false;
    }

    err = nvs_set_blob(handle, ROSE_SETTINGS_NVS_KEY, &rose_settings, sizeof(rose_settings));
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);
    return err == ESP_OK;
}

bool rose_settings_reset(void) {
    rose_settings_set_defaults();
    return rose_settings_save();
}

bool rose_settings_erase(void) {
    bool ok = false;
    if (ensure_nvs_init()) {
        nvs_handle_t handle;
        esp_err_t err = nvs_open(ROSE_SETTINGS_NVS_NAMESPACE, NVS_READWRITE, &handle);
        if (err == ESP_ERR_NVS_NOT_FOUND) {
            ok = true;
        } else if (err == ESP_OK) {
            err = nvs_erase_key(handle, ROSE_SETTINGS_NVS_KEY);
            if (err == ESP_OK) {
                err = nvs_commit(handle);
                ok = (err == ESP_OK);
            } else if (err == ESP_ERR_NVS_NOT_FOUND) {
                ok = true;
            }
            nvs_close(handle);
        }
    }

    rose_settings_set_defaults();
    return ok;
}
