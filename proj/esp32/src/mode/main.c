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
#include "settings.h"
#include "font/galmuri11_12_1b.h"
#include "font/galmuri11b.h"
#include "font/galmuri11c.h"
#include "font/galmuri9.h"
#include "image/crosshair.h"

#include "font/pretendardjp_regular_16_4b.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/hal_camera.h"

static volatile bool cam_run = false;
static volatile bool cam_running = false;
static volatile bool open_calibrate = false;

static void main_crosshair(rose_display_cmd_buf_t* cmdbuf)
{
    if (rose_settings.crosshair == ROSE_CROSSHAIR_HIDE) return;

    switch (rose_settings.crosshair) // rose_settings.crosshair
    {
    case ROSE_CROSSHAIR_WHITE:
        {
            rose_image_draw_to_cmd_buf(cmdbuf, &crosshair, rose_vec2i(120, 100), ROSE_PIVOT_CENTER, 255);
            break;
        }
    case ROSE_CROSSHAIR_NEGATIVE:
        {
            rose_display_lock();

            uint16_t* fb = rose_display_get_framebuffer();

            int x = 0;
            int y = 0;

            for ((x = 117, y = 96); x <= 122; x++)
            {
                fb[y * 240 + x] = ~fb[y * 240 + x];
            }
            for ((x = 117, y = 103); x <= 122; x++)
            {
                fb[y * 240 + x] = ~fb[y * 240 + x];
            }

            for ((x = 116, y = 97); y <= 102; y++)
            {
                fb[y * 240 + x] = ~fb[y * 240 + x];
            }
            for ((x = 123, y = 97); y <= 102; y++)
            {
                fb[y * 240 + x] = ~fb[y * 240 + x];
            }

            for (x = 119; x <= 120; x++)
            {
                for (y = 99; y <= 100; y++)
                {
                    fb[y * 240 + x] = ~fb[y * 240 + x];
                }
            }

            rose_display_unlock();

            break;
        }
    default: break;
    }
}

static void main_cam_thread(void *_) {
    static rose_camera_frame_t frame;

    rose_display_cmd_buf_t cmdbuf;

    rose_display_cmd_buf_init(&cmdbuf);

    while (cam_run) {
        if (open_calibrate) {
            open_calibrate = false;
            rose_input_set_callback(NULL, NULL);
            cam_run = false;
            cam_running = false;
            rose_mode_calibrate.enter(NULL);
            vTaskDelete(NULL);
            return;
        }

        if (rose_camera_grab(&frame)) {
            rose_image_t img = { frame.size, frame.rgb565, NULL };

            rose_image_draw_to_cmd_buf(&cmdbuf, &img, rose_vec2i(0, 0), ROSE_PIVOT_TOP_LEFT, 255);
            main_crosshair(&cmdbuf);

            rose_display_cmd_buf_submit(&cmdbuf);
            rose_display_cmd_buf_reset(&cmdbuf);

            rose_camera_release(&frame);
        }

        vTaskDelay(pdMS_TO_TICKS(83));
    }

    cam_running = false;
    vTaskDelete(NULL);
}

static void main_color_preview_format(char* buf, int len, rose_color_rgb8_t* rgb)
{
    switch (rose_settings.color_scheme)
    {
    case ROSE_COLOR_SCHEME_COMMA:
        {
            snprintf(buf, len, "%d, %d, %d", rgb->r, rgb->g, rgb->b);
            break;
        }
    case ROSE_COLOR_SCHEME_CSS:
        break;
    case ROSE_COLOR_SCHEME_HTML:
        break;
    case ROSE_COLOR_SCHEME_COMMA_HEXADECIMAL:
        break;
    case ROSE_COLOR_SCHEME_COMMA_0TO1:
        break;
    }
}

static void main_color_preview_thread(void* _)
{
    static rose_color_rgb8_t color;

    while (cam_run)
    {
        rose_color_read_rgb8(&color);
    }

    vTaskDelete(NULL);
}

static void main_button(const rose_input_event_t *ev, void *_) {
    (void)_;
    if (ev->type == ROSE_INPUT_EVENT_PRESS) return;
    if (ev->duration_ms >= 1000) return;

    if (ev->button == ROSE_BTN_AUX1) {
        open_calibrate = true;
    }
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

    memset(fb, 0, ROSE_DISPLAY_FB_BYTES);

    rose_display_unlock();

    main_info();
    rose_display_flush_full();

    open_calibrate = false;
    cam_run = true;
    cam_running = true;
    rose_input_set_callback(main_button, NULL);

    xTaskCreatePinnedToCore(main_cam_thread, "camera", 4096, NULL, 2, NULL, 0);
}

static void main_exit(void *_) {
    rose_input_set_callback(NULL, NULL);
    cam_run = false;
    while (cam_running) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

rose_mode_t rose_mode_main = { main_enter, main_exit };
