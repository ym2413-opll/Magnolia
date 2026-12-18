//
// Created by Aris on 26. 12. 17.
//

#include "../mode_shared.h"

#include "display.h"
#include "hal/hal_input.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "text.h"

#include <math.h>

#include "font/galmuri11_12_1b.h"
#include "font/galmuri11b.h"
#include "font/galmuri11c.h"
#include "font/galmuri9.h"

#include "font/pretendardjp_regular_16_4b.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static volatile bool wait = true;

static inline void memset32(uint32_t *dst, uint32_t val, size_t count) {
    while (count--) {
        *dst++ = val;
    }
}

static void oobe_button(const rose_input_event_t *ev, void *_) {
    if (ev->type == ROSE_INPUT_EVENT_PRESS) return;
    if (ev->duration_ms >= 1000) return;
    if (ev->button != ROSE_BTN_MEASURE) return;

    nvs_handle_t h;
    if (nvs_open("rose", NVS_READWRITE, &h) == ESP_OK) {
        bool data = false;
        nvs_set_blob(h, "first", &data, sizeof(data)); // 구조체/배열용

        nvs_commit(h); // 플래시에 실제 반영 (필수)
        nvs_close(h);  // 핸들 닫기
    }

    wait = false;
    rose_input_set_callback(NULL, NULL);
    rose_mode_oobe.exit(NULL);
}

static void oobe_info(void *_) {
    rose_text_draw(
        "본 기기는 현실 사물의 색상을 대략적으로 집는 도구로, "
        "사용 환경이나 색상 프로필 등에 따라 실제 색과 집은 색, "
        "또는 기기에서 확인한 색과 컴퓨터에서 확인한 색은 서로 다를 수 있습니다.",
        &pretendardjp_regular_16_4b,
        rose_vec2i(120, 100), ROSE_PIVOT_CENTER, 200,
        0
    );

    rose_text_draw(
        "이 안내는 첫 기동 시에만 표시됩니다.\n"
        "계속하려면 가운데 버튼을 누르십시오.",
        &galmuri11b,
        rose_vec2i(120, 228), ROSE_PIVOT_BOTTOM_CENTER, 224,
        0
    );

    wait = true;
    rose_input_set_callback(oobe_button, NULL);

    while (wait) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }

    vTaskDelete(NULL);
}

static void oobe_enter(void *_) {
    uint16_t *fb = rose_display_get_framebuffer();

    rose_display_lock();

    for (int a = 3; a < 32; a += 4) {
        for (int i = 0; i < 240; i++) {
            uint16_t color = rose_display_blend_rgb565_be_a5(
                0, rose_display_rgb565_be(28 + (int) roundf(sinf(i / 30.0f * 3.141593f) * 3), 63, 31), a);
            uint32_t clr = ((uint32_t) color << 16) | color;

            memset32((uint32_t *) fb + (i * 120), clr, 120);

            // rose_display_flush_rect(rose_vec2i(0, i), rose_vec2i(240, 1));
        }

        rose_display_flush_full();

        // vTaskDelay(pdMS_TO_TICKS(10));
    }

    rose_display_unlock();

    xTaskCreate(oobe_info, "oobe-info", 4096, NULL, 2, NULL);
}

static void oobe_exit(void *_) {
    uint16_t *fb = rose_display_get_framebuffer();

    rose_display_lock();

    for (int a = 28; a >= 0; a -= 4) {
        for (int i = 0; i < 240; i++) {
            uint16_t color = rose_display_blend_rgb565_be_a5(
                0, rose_display_rgb565_be(28 + (int) roundf(sinf(i / 30.0f * 3.141593f) * 3), 63, 31), a);
            uint32_t clr = ((uint32_t) color << 16) | color;

            memset32((uint32_t *) fb + (i * 120), clr, 120);
        }

        rose_display_flush_full();
    }

    rose_display_unlock();

    rose_mode_main.enter(NULL);
}

rose_mode_t rose_mode_oobe = { oobe_enter, oobe_exit };
