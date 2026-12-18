#include <Arduino.h>

#include "esp_timer.h"
#include "display.h"
#include "mode_shared.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "text.h"

#include "font/galmuri11_12_1b.h"
#include "font/galmuri11_12_bold_1b.h"
#include "font/pretendardjp_regular_16_4b.h"
#include "hal/hal_camera.h"
#include "hal/hal_color.h"
#include "hal/hal_input.h"

#include "image/kuroko.h"
#include "image/ui.h"

#include "test/camtest.h"

void cam_thread(void* arg) {
    static int frame = 0;

    uint16_t* disp = rose_display_get_framebuffer();

    const size_t frame_pixels = (size_t)camtest.size.x * (size_t)camtest.size.y;

    while (true) {
        rose_display_lock();
        memcpy(disp, camtest.frames + (frame_pixels * (size_t)frame), frame_pixels * sizeof(uint16_t));
        rose_display_flush_rect(rose_vec2i(0, 0), camtest.size);
        rose_display_unlock();

        vTaskDelay(pdMS_TO_TICKS(83));

        frame++;
        frame %= camtest.frame_count;
    }

    vTaskDelete(NULL);
}

void setup() {
    Serial.begin(115200);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();
    }

    if (!rose_display_init()) {
        Serial.println("Display init failed!");
        while (true) {
            delay(1000);
        }
    }

    rose_camera_init();
    rose_input_init();
    if (!rose_color_init()) {
        Serial.println("Color sensor init failed!");
    }
    rose_image_init();
    rose_text_init();

    // rose_image_draw(&ui    , rose_vec2i(0,  0), ROSE_PIVOT_TOP_LEFT, 255);
    // rose_image_draw(&kuroko, rose_vec2i(0, 36), ROSE_PIVOT_TOP_LEFT, 128);
    //
    // rose_text_draw("나는 농구가 좋아요", &pretendardjp_regular_16_4b, rose_vec2i(4, 4), ROSE_PIVOT_TOP_LEFT, 240 - 16, rose_display_rgb565_be(0, 63, 0));

    // xTaskCreatePinnedToCore(cam_thread, "camera", 4096, NULL, 2, NULL, 0);

    nvs_handle_t h;
    if (nvs_open("rose", NVS_READONLY, &h) == ESP_OK) {
        bool data;
        size_t len = sizeof(data); // 호출 전 버퍼 크기를 반드시 대입
        if (nvs_get_blob(h, "first", &data, &len) == ESP_OK && len == sizeof(data)) {
            if (data) {
                rose_mode_oobe.enter(nullptr);
            }
            else {
                rose_mode_main.enter(nullptr);
            }
        }
        nvs_close(h);
        goto ret;
    }

    rose_mode_oobe.enter(nullptr);

ret:
}

void loop() {
    rose_input_poll();
    delay(5);
    // static uint32_t frame_count = 0;
    // static int64_t last_time = 0;
    // static uint8_t tick = 0;
    //
    // if (last_time == 0) {
    //     last_time = esp_timer_get_time();
    // }
    //
    // uint8_t r5 = (tick >> 3) & 0x1F;
    // uint8_t g6 = (tick >> 2) & 0x3F;
    // uint8_t b5 = ((tick * 3) >> 3) & 0x1F;
    // tick++;
    //
    // uint16_t color_be = display_rgb565_be(r5, g6, b5);
    // uint32_t color32 = ((uint32_t)color_be << 16) | color_be;
    // uint32_t *fb32 = (uint32_t *)display_get_framebuffer();
    // for (size_t i = 0; i < (DISPLAY_FB_BYTES / 4); i++) {
    //     fb32[i] = color32;
    // }
    //
    // display_flush_full();
    // frame_count++;
    //
    // // 1초마다 실제 측정된 FPS를 시리얼 모니터에 출력
    // int64_t now = esp_timer_get_time();
    // if (now - last_time >= 1000000) {
    //     float fps = (float)frame_count * 1000000.0f / (float)(now - last_time);
    //     Serial.printf("Actual Render Speed: %.2f FPS\n", fps);
    //     frame_count = 0;
    //     last_time = now;
    // }
}
