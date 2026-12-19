#include "../mode_shared.h"

#include <stdio.h>
#include <string.h>

#include "display.h"
#include "font/galmuri11b.h"
#include "font/galmuri9.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/hal_color.h"
#include "hal/hal_input.h"
#include "text.h"

#define CAL_STEP_DARK  0
#define CAL_STEP_WHITE 1

#define CAL_ACT_NONE   0
#define CAL_ACT_LEFT   1
#define CAL_ACT_CENTER 2
#define CAL_ACT_RIGHT  3

static volatile bool cal_run = false;
static volatile bool cal_running = false;
static volatile int pending_action = CAL_ACT_NONE;

static void clear_screen(void) {
    uint16_t *fb = rose_display_get_framebuffer();
    rose_display_lock();
    memset(fb, 0, ROSE_DISPLAY_FB_BYTES);
    rose_display_unlock();
}

static void draw_status_lines(void) {
    rose_color_raw_t ref;
    char line[64];

    if (rose_color_get_dark_ref(&ref)) {
        snprintf(line, sizeof(line), "검정: %u, %u, %u", ref.r, ref.g, ref.b);
    } else {
        snprintf(line, sizeof(line), "검정: 미설정");
    }
    rose_text_draw(line, &galmuri9, rose_vec2i(120, 146), ROSE_PIVOT_TOP_CENTER, 224, 0xFFFF);

    if (rose_color_get_white_ref(&ref)) {
        snprintf(line, sizeof(line), "흰색: %u, %u, %u", ref.r, ref.g, ref.b);
    } else {
        snprintf(line, sizeof(line), "흰색: 미설정");
    }
    rose_text_draw(line, &galmuri9, rose_vec2i(120, 162), ROSE_PIVOT_TOP_CENTER, 224, 0xFFFF);
}

static void draw_step(int step, const char *status_msg) {
    clear_screen();

    if (step == CAL_STEP_DARK) {
        rose_text_draw("영점 조절 (1/2)", &galmuri11b,
                       rose_vec2i(120, 20), ROSE_PIVOT_TOP_CENTER, 224, 0xFFFF);
        rose_text_draw("센서를 검정(어두운) 면에\n대고 측정을 누르세요.", &galmuri9,
                       rose_vec2i(120, 74), ROSE_PIVOT_CENTER, 220, 0xFFFF);
    } else {
        rose_text_draw("영점 조절 (2/2)", &galmuri11b,
                       rose_vec2i(120, 20), ROSE_PIVOT_TOP_CENTER, 224, 0xFFFF);
        rose_text_draw("센서를 흰색 기준면에\n대고 측정을 누르세요.", &galmuri9,
                       rose_vec2i(120, 74), ROSE_PIVOT_CENTER, 220, 0xFFFF);
    }

    if (status_msg != NULL) {
        rose_text_draw(status_msg, &galmuri11b,
                       rose_vec2i(120, 118), ROSE_PIVOT_CENTER, 224, rose_display_rgb565_be(0, 63, 0));
    }

    draw_status_lines();

    if (step == CAL_STEP_DARK) {
        rose_text_draw("◀ 취소", &galmuri11b,
                       rose_vec2i(60, 238), ROSE_PIVOT_BOTTOM_CENTER, 120, 0xFFFF);
        rose_text_draw("| ● 측정 |", &galmuri11b,
                       rose_vec2i(120, 238), ROSE_PIVOT_BOTTOM_CENTER, 120, 0xFFFF);
        rose_text_draw("건너뛰기 ▶", &galmuri11b,
                       rose_vec2i(180, 238), ROSE_PIVOT_BOTTOM_CENTER, 120, 0xFFFF);
    } else {
        rose_text_draw("◀ 이전", &galmuri11b,
                       rose_vec2i(60, 238), ROSE_PIVOT_BOTTOM_CENTER, 120, 0xFFFF);
        rose_text_draw("| ● 측정 |", &galmuri11b,
                       rose_vec2i(120, 238), ROSE_PIVOT_BOTTOM_CENTER, 120, 0xFFFF);
        rose_text_draw("초기화 ▶", &galmuri11b,
                       rose_vec2i(180, 238), ROSE_PIVOT_BOTTOM_CENTER, 120, 0xFFFF);
    }

    rose_display_flush_full();
}

static void cal_button(const rose_input_event_t *ev, void *_) {
    (void)_;
    if (ev->type == ROSE_INPUT_EVENT_PRESS) return;
    if (ev->duration_ms >= 1000) return;
    if (pending_action != CAL_ACT_NONE) return;

    if (ev->button == ROSE_BTN_AUX1) {
        pending_action = CAL_ACT_LEFT;
    } else if (ev->button == ROSE_BTN_MEASURE) {
        pending_action = CAL_ACT_CENTER;
    } else if (ev->button == ROSE_BTN_AUX2) {
        pending_action = CAL_ACT_RIGHT;
    }
}

static void cal_task(void *_) {
    (void)_;
    int step = CAL_STEP_DARK;
    bool return_to_main = true;

    pending_action = CAL_ACT_NONE;
    draw_step(step, NULL);
    rose_input_set_callback(cal_button, NULL);

    while (cal_run) {
        int act = pending_action;
        if (act == CAL_ACT_NONE) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        pending_action = CAL_ACT_NONE;

        if (step == CAL_STEP_DARK) {
            if (act == CAL_ACT_LEFT) {
                break;
            } else if (act == CAL_ACT_CENTER) {
                draw_step(step, "측정 중...");
                if (rose_color_calibrate_dark(0)) {
                    step = CAL_STEP_WHITE;
                    draw_step(step, NULL);
                } else {
                    draw_step(step, "측정 실패!");
                }
            } else if (act == CAL_ACT_RIGHT) {
                step = CAL_STEP_WHITE;
                draw_step(step, NULL);
            }
        } else {
            if (act == CAL_ACT_LEFT) {
                step = CAL_STEP_DARK;
                draw_step(step, NULL);
            } else if (act == CAL_ACT_CENTER) {
                draw_step(step, "측정 중...");
                if (rose_color_calibrate_white(0)) {
                    draw_step(step, "영점 조절 완료!");
                    vTaskDelay(pdMS_TO_TICKS(600));
                    break;
                } else {
                    draw_step(step, "측정 실패!");
                }
            } else if (act == CAL_ACT_RIGHT) {
                rose_color_reset_calibration();
                draw_step(step, "영점 초기화 완료!");
                vTaskDelay(pdMS_TO_TICKS(600));
                break;
            }
        }
    }

    if (!cal_run) {
        return_to_main = false;
    }

    rose_input_set_callback(NULL, NULL);
    clear_screen();
    rose_display_flush_full();
    cal_running = false;

    if (return_to_main) {
        rose_mode_main.enter(NULL);
    }

    vTaskDelete(NULL);
}

static void cal_enter(void *_) {
    (void)_;
    cal_run = true;
    cal_running = true;
    xTaskCreate(cal_task, "calibrate", 4096, NULL, 2, NULL);
}

static void cal_exit(void *_) {
    (void)_;
    cal_run = false;
    while (cal_running) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

rose_mode_t rose_mode_calibrate = { cal_enter, cal_exit };
