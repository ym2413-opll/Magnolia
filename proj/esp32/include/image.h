#ifndef ROSE_IMAGE_H
#define ROSE_IMAGE_H

#include <stdint.h>

#include "base.h"
#include "display.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const rose_vec2i_t size;
    const uint16_t *rgb565;  /* Big-Endian RGB565, size.x * size.y elements */
    const uint8_t  *alpha4;  /* Packed 4-bit alpha, ((size.x + 1) >> 1) * size.y bytes, or NULL for opaque */
} rose_image_t;

void rose_image_init(void);
void rose_image_draw_to_cmd_buf(rose_display_cmd_buf_t *cb, const rose_image_t *img, rose_vec2i_t pos, rose_vec2f_t pivot, uint8_t opacity);
void rose_image_draw(const rose_image_t *img, rose_vec2i_t pos, rose_vec2f_t pivot, uint8_t opacity);

#ifdef __cplusplus
}
#endif

#endif // ROSE_IMAGE_H
