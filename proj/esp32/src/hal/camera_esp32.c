#include "hal/hal_camera.h"

#include <stddef.h>

#include "esp_camera.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

/*
 * DFRobot FireBeetle 2 ESP32-S3 camera ribbon pinout (OV2640).
 * NOTE:
 *  - CAM_PIN_D4 (Y6) uses GPIO7, which currently conflicts with ROSE_DISPLAY_PIN_DC (GPIO7).
 *    Relocate ROSE_DISPLAY_PIN_DC before enabling both LCD and camera on real hardware.
 *  - On FireBeetle 2 ESP32-S3, onboard AXP313A camera power must be enabled before calling
 *    rose_camera_init().
 */
#define CAM_PIN_PWDN  -1
#define CAM_PIN_RESET -1
#define CAM_PIN_XCLK  45
#define CAM_PIN_SIOD  1
#define CAM_PIN_SIOC  2

#define CAM_PIN_D7    48 /* Y9 */
#define CAM_PIN_D6    46 /* Y8 */
#define CAM_PIN_D5    8  /* Y7 */
#define CAM_PIN_D4    7  /* Y6 */
#define CAM_PIN_D3    4  /* Y5 */
#define CAM_PIN_D2    41 /* Y4 */
#define CAM_PIN_D1    40 /* Y3 */
#define CAM_PIN_D0    39 /* Y2 */

#define CAM_PIN_VSYNC 6
#define CAM_PIN_HREF  42
#define CAM_PIN_PCLK  5

static const char *TAG = "rose_camera";

static SemaphoreHandle_t cam_mtx = NULL;
static camera_fb_t *active_fb = NULL;
static bool cam_initialized = false;

static void ensure_mutex(void) {
    if (cam_mtx == NULL) {
        cam_mtx = xSemaphoreCreateMutex();
    }
}

bool rose_camera_init(void) {
    ensure_mutex();
    if (cam_mtx != NULL) {
        xSemaphoreTake(cam_mtx, portMAX_DELAY);
    }

    if (cam_initialized) {
        if (cam_mtx != NULL) {
            xSemaphoreGive(cam_mtx);
        }
        return true;
    }

    bool has_psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;

    camera_config_t cfg = {
        .pin_pwdn     = CAM_PIN_PWDN,
        .pin_reset    = CAM_PIN_RESET,
        .pin_xclk     = CAM_PIN_XCLK,
        .pin_sccb_sda = CAM_PIN_SIOD,
        .pin_sccb_scl = CAM_PIN_SIOC,

        .pin_d7       = CAM_PIN_D7,
        .pin_d6       = CAM_PIN_D6,
        .pin_d5       = CAM_PIN_D5,
        .pin_d4       = CAM_PIN_D4,
        .pin_d3       = CAM_PIN_D3,
        .pin_d2       = CAM_PIN_D2,
        .pin_d1       = CAM_PIN_D1,
        .pin_d0       = CAM_PIN_D0,
        .pin_vsync    = CAM_PIN_VSYNC,
        .pin_href     = CAM_PIN_HREF,
        .pin_pclk     = CAM_PIN_PCLK,

        .xclk_freq_hz = 20000000,
        .ledc_timer   = LEDC_TIMER_0,
        .ledc_channel = LEDC_CHANNEL_0,

        .pixel_format = PIXFORMAT_RGB565,
        .frame_size   = FRAMESIZE_240X240,
        .jpeg_quality = 12,
        .fb_count     = has_psram ? 2U : 1U,
        .fb_location  = has_psram ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM,
        .grab_mode    = has_psram ? CAMERA_GRAB_LATEST : CAMERA_GRAB_WHEN_EMPTY,
        .sccb_i2c_port = 1
    };

    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_camera_init failed: 0x%x", (unsigned int)err);
        if (cam_mtx != NULL) {
            xSemaphoreGive(cam_mtx);
        }
        return false;
    }

    cam_initialized = true;
    if (cam_mtx != NULL) {
        xSemaphoreGive(cam_mtx);
    }
    return true;
}

bool rose_camera_grab(rose_camera_frame_t *out) {
    if (out == NULL) {
        return false;
    }
    out->size = rose_vec2i(0, 0);
    out->rgb565 = NULL;

    ensure_mutex();
    if (cam_mtx != NULL) {
        xSemaphoreTake(cam_mtx, portMAX_DELAY);
    }

    if (!cam_initialized) {
        if (cam_mtx != NULL) {
            xSemaphoreGive(cam_mtx);
        }
        return false;
    }

    if (active_fb != NULL) {
        esp_camera_fb_return(active_fb);
        active_fb = NULL;
    }

    camera_fb_t *fb = esp_camera_fb_get();
    if (fb == NULL) {
        if (cam_mtx != NULL) {
            xSemaphoreGive(cam_mtx);
        }
        return false;
    }

    size_t needed_bytes = (size_t)fb->width * (size_t)fb->height * sizeof(uint16_t);
    if (fb->format != PIXFORMAT_RGB565 || fb->len < needed_bytes || fb->buf == NULL) {
        esp_camera_fb_return(fb);
        if (cam_mtx != NULL) {
            xSemaphoreGive(cam_mtx);
        }
        return false;
    }

    active_fb = fb;
    out->size = rose_vec2i((int)fb->width, (int)fb->height);
    out->rgb565 = (const uint16_t *)fb->buf;

    if (cam_mtx != NULL) {
        xSemaphoreGive(cam_mtx);
    }
    return true;
}

void rose_camera_release(rose_camera_frame_t *frame) {
    ensure_mutex();
    if (cam_mtx != NULL) {
        xSemaphoreTake(cam_mtx, portMAX_DELAY);
    }

    if (active_fb != NULL) {
        esp_camera_fb_return(active_fb);
        active_fb = NULL;
    }

    if (frame != NULL) {
        frame->size = rose_vec2i(0, 0);
        frame->rgb565 = NULL;
    }

    if (cam_mtx != NULL) {
        xSemaphoreGive(cam_mtx);
    }
}
