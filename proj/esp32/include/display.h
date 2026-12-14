#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DISPLAY_WIDTH            240
#define DISPLAY_HEIGHT           240
#define DISPLAY_FB_PIXELS        (DISPLAY_WIDTH * DISPLAY_HEIGHT)
#define DISPLAY_FB_BYTES         (DISPLAY_FB_PIXELS * sizeof(uint16_t))

#define DISPLAY_PIN_SCK          17
#define DISPLAY_PIN_MOSI         15
#define DISPLAY_PIN_CS           10
#define DISPLAY_PIN_DC           7
#define DISPLAY_PIN_RST          18

#define DISPLAY_SPI_CLOCK_HZ     (40 * 1000 * 1000)
#define DISPLAY_CMD_BUF_CAPACITY 32

typedef struct {
    uint16_t x;
    uint16_t y;
    uint16_t w;
    uint16_t h;
} display_rect_t;

typedef struct {
    display_rect_t rects[DISPLAY_CMD_BUF_CAPACITY];
    size_t count;
} display_cmd_buf_t;

static inline uint16_t display_swap16(uint16_t rgb565) {
    return __builtin_bswap16(rgb565);
}

static inline uint16_t display_rgb565_be(uint8_t r5, uint8_t g6, uint8_t b5) {
    uint16_t rgb565 = (uint16_t)(((uint16_t)(r5 & 0x1F) << 11) |
                                 ((uint16_t)(g6 & 0x3F) << 5) |
                                 (uint16_t)(b5 & 0x1F));
    return __builtin_bswap16(rgb565);
}

static inline uint32_t display_expand_rgb565(uint16_t rgb565_le) {
    return ((uint32_t)(rgb565_le & 0x07E0U) << 16) | (rgb565_le & 0xF81FU);
}

static inline uint16_t display_compact_rgb565(uint32_t expanded) {
    return (uint16_t)(((expanded >> 16) & 0x07E0U) | (expanded & 0xF81FU));
}

static inline uint16_t display_blend_rgb565_be_a5(uint16_t bg_be, uint16_t fg_be, uint32_t alpha5) {
    uint32_t bg_exp = display_expand_rgb565(__builtin_bswap16(bg_be));
    uint32_t fg_exp = display_expand_rgb565(__builtin_bswap16(fg_be));
    uint32_t res = (fg_exp * alpha5 + bg_exp * (32U - alpha5)) >> 5;
    return __builtin_bswap16(display_compact_rgb565(res));
}

bool display_init(void);
uint16_t *display_get_framebuffer(void);

void display_lock(void);
void display_unlock(void);

void display_flush_rect(vec2i_t pos, vec2i_t size);
void display_flush_full(void);

void display_cmd_buf_init(display_cmd_buf_t *cb);
void display_cmd_buf_reset(display_cmd_buf_t *cb);
bool display_cmd_buf_push_rect(display_cmd_buf_t *cb, vec2i_t pos, vec2i_t size);
bool display_cmd_buf_push_full(display_cmd_buf_t *cb);
void display_cmd_buf_submit(const display_cmd_buf_t *cb);

#ifdef __cplusplus
}
#endif

#endif // DISPLAY_H
