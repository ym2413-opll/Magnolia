#ifndef ROSE_DISPLAY_H
#define ROSE_DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ROSE_DISPLAY_WIDTH            240
#define ROSE_DISPLAY_HEIGHT           240
#define ROSE_DISPLAY_FB_PIXELS        (ROSE_DISPLAY_WIDTH * ROSE_DISPLAY_HEIGHT)
#define ROSE_DISPLAY_FB_BYTES         (ROSE_DISPLAY_FB_PIXELS * sizeof(uint16_t))

#define ROSE_DISPLAY_PIN_SCK          17
#define ROSE_DISPLAY_PIN_MOSI         15
#define ROSE_DISPLAY_PIN_CS           10
#define ROSE_DISPLAY_PIN_DC           16
#define ROSE_DISPLAY_PIN_RST          18

#define ROSE_DISPLAY_SPI_CLOCK_HZ     (40 * 1000 * 1000)
#define ROSE_DISPLAY_CMD_BUF_CAPACITY 32

typedef struct {
    uint16_t x;
    uint16_t y;
    uint16_t w;
    uint16_t h;
} rose_display_rect_t;

typedef struct {
    rose_display_rect_t rects[ROSE_DISPLAY_CMD_BUF_CAPACITY];
    size_t count;
} rose_display_cmd_buf_t;

static inline uint16_t rose_display_swap16(uint16_t rgb565) {
#if defined(_MSC_VER)
    return (uint16_t)((rgb565 << 8) | (rgb565 >> 8));
#else
    return __builtin_bswap16(rgb565);
#endif
}

static inline uint16_t rose_display_rgb565_be(uint8_t r5, uint8_t g6, uint8_t b5) {
    uint16_t rgb565 = (uint16_t)(((uint16_t)(r5 & 0x1F) << 11) |
                                 ((uint16_t)(g6 & 0x3F) << 5) |
                                 (uint16_t)(b5 & 0x1F));
    return rose_display_swap16(rgb565);
}

static inline uint32_t rose_display_expand_rgb565(uint16_t rgb565_le) {
    return ((uint32_t)(rgb565_le & 0x07E0U) << 16) | (rgb565_le & 0xF81FU);
}

static inline uint16_t rose_display_compact_rgb565(uint32_t expanded) {
    return (uint16_t)(((expanded >> 16) & 0x07E0U) | (expanded & 0xF81FU));
}

static inline uint16_t rose_display_blend_rgb565_be_a5(uint16_t bg_be, uint16_t fg_be, uint32_t alpha5) {
    uint32_t bg_exp = rose_display_expand_rgb565(rose_display_swap16(bg_be));
    uint32_t fg_exp = rose_display_expand_rgb565(rose_display_swap16(fg_be));
    uint32_t res = (fg_exp * alpha5 + bg_exp * (32U - alpha5)) >> 5;
    return rose_display_swap16(rose_display_compact_rgb565(res));
}

bool rose_display_init(void);
uint16_t *rose_display_get_framebuffer(void);

void rose_display_lock(void);
void rose_display_unlock(void);

void rose_display_flush_rect(rose_vec2i_t pos, rose_vec2i_t size);
void rose_display_flush_full(void);

void rose_display_cmd_buf_init(rose_display_cmd_buf_t *cb);
void rose_display_cmd_buf_reset(rose_display_cmd_buf_t *cb);
bool rose_display_cmd_buf_push_rect(rose_display_cmd_buf_t *cb, rose_vec2i_t pos, rose_vec2i_t size);
bool rose_display_cmd_buf_push_full(rose_display_cmd_buf_t *cb);
void rose_display_cmd_buf_submit(const rose_display_cmd_buf_t *cb);

#ifdef __cplusplus
}
#endif

#endif // ROSE_DISPLAY_H
