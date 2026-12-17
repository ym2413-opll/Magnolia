//
// Created by Aris on 26. 12. 17.
//

#include "../mode_shared.h"

#include "display.h"
#include "hal/hal_input.h"
#include "text.h"

#include <math.h>
#include <string.h>

#include "image.h"
#include "font/galmuri11_12_1b.h"
#include "font/galmuri11b.h"
#include "font/galmuri11c.h"
#include "font/galmuri9.h"

#include "font/pretendardjp_regular_16_4b.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/hal_camera.h"

static bool cam_run = true;

static void main_cam_thread(void *_) {
    static rose_camera_frame_t frame;

    while (cam_run) {
        if (rose_camera_grab(&frame)) {
            // 방법 A: rose_image_draw로 바로 그리기 (권장 — 클리핑/락 자동 처리)
            rose_image_t img = {frame.size, frame.rgb565, NULL};
            rose_image_draw(&img, rose_vec2i(0, 0), ROSE_PIVOT_TOP_LEFT, 255);

            // 반드시 반환해야 다음 프레임을 받을 수 있음 (ESP32 버퍼 누수 방지)
            rose_camera_release(&frame);
        }

        vTaskDelay(pdMS_TO_TICKS(83));
    }

    vTaskDelete(NULL);
}

static void main_info(void) {
    rose_text_draw(
        "◀ 영점",
        &galmuri11b,
        rose_vec2i(60, 238), ROSE_PIVOT_BOTTOM_CENTER, 200,
        65535
    );
    rose_text_draw(
        "| ● 측정 |",
        &galmuri11b,
        rose_vec2i(120, 238), ROSE_PIVOT_BOTTOM_CENTER, 200,
        65535
    );
    rose_text_draw(
        "설정 ▶",
        &galmuri11b,
        rose_vec2i(180, 238), ROSE_PIVOT_BOTTOM_CENTER, 200,
        65535
    );
}

static void main_enter(void *_) {
    uint16_t *fb = rose_display_get_framebuffer();

    rose_display_lock();

    memset(fb, 0, 240 * 240);

    rose_display_unlock();

    main_info();

    xTaskCreatePinnedToCore(main_cam_thread, "camera", 4096, NULL, 2, NULL, 0);
}

static void main_exit(void *_) {
}

rose_mode_t rose_mode_main = { main_enter, main_exit };
