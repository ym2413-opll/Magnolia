#include "image.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_attr.h"

static uint16_t *disp_buffer = NULL;

void rose_image_init(void) {
    disp_buffer = rose_display_get_framebuffer();
}

static void IRAM_ATTR blit_opaque(uint16_t * restrict fb,
                                  const rose_image_t *img,
                                  rose_vec2i_t dst,
                                  rose_vec2i_t p0,
                                  rose_vec2i_t p1) {
    const size_t copy_bytes = (size_t)(p1.x - p0.x) * sizeof(uint16_t);
    const uint16_t *src_base = img->rgb565;
    const int w = img->size.x;

    for (int y = p0.y; y < p1.y; y++) {
        const uint16_t *src_row = src_base + (size_t)y * (size_t)w;
        uint16_t *dst_row = fb + (size_t)(dst.y + y) * ROSE_DISPLAY_WIDTH + dst.x;
        memcpy(dst_row + p0.x, src_row + p0.x, copy_bytes);
    }
}

static void IRAM_ATTR blit_opacity(uint16_t * restrict fb,
                                   const rose_image_t *img,
                                   rose_vec2i_t dst,
                                   rose_vec2i_t p0,
                                   rose_vec2i_t p1,
                                   uint32_t a5) {
    const uint16_t *src_base = img->rgb565;
    const int w = img->size.x;

    for (int y = p0.y; y < p1.y; y++) {
        const uint16_t *src_row = src_base + (size_t)y * (size_t)w;
        uint16_t *dst_row = fb + (size_t)(dst.y + y) * ROSE_DISPLAY_WIDTH + dst.x;
        for (int x = p0.x; x < p1.x; x++) {
            dst_row[x] = rose_display_blend_rgb565_be_a5(dst_row[x], src_row[x], a5);
        }
    }
}

static inline void apply_a4_pixel(uint16_t *dst, uint16_t fg_be, uint8_t a5) {
    if (a5 == 32) {
        *dst = fg_be;
    } else if (a5 > 0) {
        *dst = rose_display_blend_rgb565_be_a5(*dst, fg_be, a5);
    }
}

static void IRAM_ATTR blit_a4(uint16_t * restrict fb,
                              const rose_image_t *img,
                              rose_vec2i_t dst,
                              rose_vec2i_t p0,
                              rose_vec2i_t p1,
                              const uint8_t a5_lut[16]) {
    const int w = img->size.x;
    const size_t alpha_stride = ((size_t)w + 1U) >> 1;
    const uint16_t *src_base = img->rgb565;
    const uint8_t *alpha_base = img->alpha4;

    for (int y = p0.y; y < p1.y; y++) {
        const uint16_t * restrict src_row = src_base + (size_t)y * (size_t)w;
        const uint8_t * restrict src_alpha = alpha_base + (size_t)y * alpha_stride;
        uint16_t * restrict dst_row = fb + (size_t)(dst.y + y) * ROSE_DISPLAY_WIDTH + dst.x;

        int x = p0.x;
        if ((x & 1) != 0) {
            uint8_t a4 = src_alpha[x >> 1] & 0x0FU;
            apply_a4_pixel(&dst_row[x], src_row[x], a5_lut[a4]);
            x++;
        }

        for (; x + 1 < p1.x; x += 2) {
            uint8_t packed = src_alpha[x >> 1];
            if (packed == 0) {
                continue;
            }
            apply_a4_pixel(&dst_row[x], src_row[x], a5_lut[packed >> 4]);
            apply_a4_pixel(&dst_row[x + 1], src_row[x + 1], a5_lut[packed & 0x0FU]);
        }

        if (x < p1.x) {
            uint8_t a4 = src_alpha[x >> 1] >> 4;
            apply_a4_pixel(&dst_row[x], src_row[x], a5_lut[a4]);
        }
    }
}

void rose_image_draw_to_cmd_buf(rose_display_cmd_buf_t *cb, const rose_image_t *img, rose_vec2i_t pos, rose_vec2f_t pivot, uint8_t opacity) {
    if (!img || !img->rgb565 || img->size.x <= 0 || img->size.y <= 0 || opacity == 0) {
        return;
    }

    if (disp_buffer == NULL) {
        disp_buffer = rose_display_get_framebuffer();
        if (disp_buffer == NULL) {
            return;
        }
    }

    pos = rose_apply_pivot(pos, img->size, pivot);

    rose_vec2i_t p0 = rose_vec2i((pos.x < 0) ? -pos.x : 0, (pos.y < 0) ? -pos.y : 0);
    rose_vec2i_t p1 = rose_vec2i(
        (pos.x + img->size.x > ROSE_DISPLAY_WIDTH) ? (ROSE_DISPLAY_WIDTH - pos.x) : img->size.x,
        (pos.y + img->size.y > ROSE_DISPLAY_HEIGHT) ? (ROSE_DISPLAY_HEIGHT - pos.y) : img->size.y
    );
    if (p0.x >= p1.x || p0.y >= p1.y) {
        return;
    }

    if (img->alpha4 == NULL) {
        if (opacity == 255) {
            rose_display_lock();
            blit_opaque(disp_buffer, img, pos, p0, p1);
        } else {
            uint32_t a5 = ((uint32_t)opacity + 4U) >> 3;
            if (a5 == 0) {
                return;
            }
            rose_display_lock();
            if (a5 >= 32) {
                blit_opaque(disp_buffer, img, pos, p0, p1);
            } else {
                blit_opacity(disp_buffer, img, pos, p0, p1, a5);
            }
        }
    } else {
        uint8_t a5_lut[16];
        a5_lut[0] = 0;
        for (int i = 1; i < 16; i++) {
            a5_lut[i] = (uint8_t)(((uint32_t)i * (uint32_t)opacity * 32U + 1912U) / 3825U);
        }
        if (a5_lut[15] == 0) {
            return;
        }
        rose_display_lock();
        blit_a4(disp_buffer, img, pos, p0, p1, a5_lut);
    }

    if (cb != NULL) {
        rose_display_cmd_buf_push_rect(cb,
                                       rose_vec2i(pos.x + p0.x, pos.y + p0.y),
                                       rose_vec2i(p1.x - p0.x, p1.y - p0.y));
    }
    rose_display_unlock();
}

void rose_image_draw(const rose_image_t *img, rose_vec2i_t pos, rose_vec2f_t pivot, uint8_t opacity) {
    rose_display_cmd_buf_t cb;
    rose_display_cmd_buf_init(&cb);
    rose_display_lock();
    rose_image_draw_to_cmd_buf(&cb, img, pos, pivot, opacity);
    if (cb.count > 0) {
        rose_display_cmd_buf_submit(&cb);
    }
    rose_display_unlock();
}
