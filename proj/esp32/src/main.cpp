#include <Arduino.h>
#include <cstdarg>
#include <cstdio>

#include "esp_system.h"
#include "esp_timer.h"
#ifdef ESP_PLATFORM
#include "driver/gpio.h"
#include "esp_sleep.h"
#endif
#include "display.h"
#include "image.h"
#include "mode_shared.h"
#include "nvs_flash.h"
#include "settings.h"
#include "text.h"

#include "font/galmuri11_12_1b.h"
#include "font/galmuri11_12_bold_1b.h"
#include "font/galmuri9.h"
#include "font/pretendardjp_regular_16_4b.h"
#include "hal/hal_camera.h"
#include "hal/hal_color.h"
#include "hal/hal_input.h"

#include "test/camtest.h"

static inline void memset32(uint32_t *dst, uint32_t val, size_t count) {
    while (count--) {
        *dst++ = val;
    }
}

static inline void IRAM_ATTR memset16(uint16_t *dst, uint16_t val, size_t count) {
#ifdef ESP_PLATFORM
    // 1. 16바이트 정렬 맞추기
    while (count > 0 && (((uintptr_t)dst & 0x0FU) != 0)) {
        *dst++ = val;
        count--;
    }

    // 2. 128-bit (8픽셀) 단위 고속 채우기
    if (count >= 8) {
        uint32_t v32 = ((uint32_t)val << 16) | val;
        uint32_t vec[4] __attribute__((aligned(16))) = { v32, v32, v32, v32 };
        size_t blocks = count >> 3;

        asm volatile (
            "ee.vld.128.ip  q0, %[v], 0    \n\t"
            "loopnez        %[n], 1f       \n\t"
            "ee.vst.128.ip  q0, %[dst], 16 \n\t"
            "1:                            \n\t"
            : [dst] "+r"(dst)
            : [v] "r"(vec), "m"(vec), [n] "r"(blocks)
            : "memory"
        );
        count &= 7;
    }

    // 3. 남은 0~7개 처리
    while (count-- > 0) {
        *dst++ = val;
    }
#else
    if (count > 0 && (((uintptr_t)dst & 2U) != 0)) {
        *dst++ = val;
        count--;
    }

    uint32_t v32 = ((uint32_t)val << 16) | val;
    uint32_t *dst32 = (uint32_t *)dst;
    size_t pairs = count >> 1;
    while (pairs-- > 0) {
        *dst32++ = v32;
    }

    if (count & 1U) {
        *(uint16_t *)dst32 = val;
    }
#endif
}

static void panic(const char* const content, ...)
{
    static char buf[1024] = "";

    va_list v;
    va_start(v, content);

    vsnprintf(buf, 1024, content, v);
    va_end(v);

    Serial.println(buf);

    uint16_t* fb = rose_display_get_framebuffer();
    uint16_t blue = rose_display_rgb565_be(0, 0, 31);

    rose_display_lock();

    memset16(fb, blue, ROSE_DISPLAY_FB_PIXELS);
    rose_text_draw(buf, &galmuri9, rose_vec2i(8, 8), ROSE_PIVOT_TOP_LEFT, 224, 0xFFFF);
    rose_display_flush_full();

#ifdef ESP_PLATFORM
    Serial.flush();
    gpio_hold_en((gpio_num_t)ROSE_DISPLAY_PIN_RST);
#endif

    const int band_h = galmuri9.line_height + 4;
    const int band_y = ROSE_DISPLAY_HEIGHT - 8 - band_h;
    char count_buf[32];

    for (int sec = 15; sec > 0; sec--)
    {
        memset16(fb + (size_t)band_y * ROSE_DISPLAY_WIDTH, blue, (size_t)band_h * ROSE_DISPLAY_WIDTH);
        snprintf(count_buf, sizeof(count_buf), "Rebooting in %ds...", sec);
        rose_text_draw(count_buf, &galmuri9, rose_vec2i(8, ROSE_DISPLAY_HEIGHT - 8), ROSE_PIVOT_BOTTOM_LEFT, 224, 0xFFFF);
        rose_display_flush_rect(rose_vec2i(0, band_y), rose_vec2i(ROSE_DISPLAY_WIDTH, band_h));

#ifdef ESP_PLATFORM
        esp_sleep_enable_timer_wakeup(1000000ULL);
        if (esp_light_sleep_start() != ESP_OK)
        {
            delay(1000);
        }
#else
        delay(1000);
#endif
    }

    memset16(fb + (size_t)band_y * ROSE_DISPLAY_WIDTH, blue, (size_t)band_h * ROSE_DISPLAY_WIDTH);
    rose_text_draw("Rebooting...", &galmuri9, rose_vec2i(8, ROSE_DISPLAY_HEIGHT - 8), ROSE_PIVOT_BOTTOM_LEFT, 224, 0xFFFF);
    rose_display_flush_rect(rose_vec2i(0, band_y), rose_vec2i(ROSE_DISPLAY_WIDTH, band_h));

    Serial.println("Rebooting...");
#ifdef ESP_PLATFORM
    Serial.flush();
    gpio_hold_dis((gpio_num_t)ROSE_DISPLAY_PIN_RST);
#endif
    esp_restart();
}

void setup() {
    Serial.begin(115200);

    if (!rose_display_init()) {
        Serial.println("Display init failed!");
        while (true) {
            delay(1000);
        }
    }
    rose_image_init();
    rose_text_init();

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        err = nvs_flash_init();

        if (err) panic("ESP: NVS init. failed.");
    }

    rose_settings_load();

    if (!rose_camera_init()) panic("ESP: Camera init. failed.");
    if (!rose_input_init())  panic("ESP: Input device init. failed.");
    if (!rose_color_init())  panic("ESP: Color sensor init. failed.");

    if (rose_settings.first_boot) {
        rose_mode_oobe.enter(nullptr);
    } else {
        rose_mode_main.enter(nullptr);
    }
}

void loop() {
    rose_input_poll();
    delay(5);
}
