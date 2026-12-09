#include <Arduino.h>

#include "esp_timer.h"
#include "display.h"
#include "text.h"

#include "momoi.h"

#include "font/galmuri11_12_1b.h"
#include "font/galmuri11_12_bold_1b.h"
#include "font/pretendardjp_regular_16_4b.h"

extern const momoi_t momoi;

void setup() {
    Serial.begin(115200);

    if (!display_init()) {
        Serial.println("Display init failed!");
        while (true) {
            delay(1000);
        }
    }

    uint16_t* db = display_get_framebuffer();

    for (int i=0; i<momoi.height; i++)
    {
        // memcpy(db + (i * 240) + 3, momoi.pixel_data + (i * momoi.width * 2), momoi.width * 2);
    }

    display_flush_full();

    text_init();

    text_draw("The quick brown fox jumps over a lazy dog.\n\n다람쥐 헌 쳇바퀴에 타고파. 키스의 고유 조건은 입술끼리 만나야 하고 특별한 기술은 필요치 않다.", &galmuri11_12_bold_1b, vec2i(8, 8), 240 - 16, display_rgb565_be(31, 0, 0));
    text_draw("20280908이 올까요\nRepublic of Korea Army sucks", &pretendardjp_regular_16_4b, vec2i(8, 128), 240 - 16, display_rgb565_be(0, 63, 0));
}

void loop() {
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
