#ifndef ESP32_IMAGE_H
#define ESP32_IMAGE_H

#include <stdint.h>

#include "base.h"
#include "display.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const vec2i_t size;
    const uint16_t *rgb565;  /* Big-Endian RGB565, size.x * size.y elements */
    const uint8_t  *alpha4;  /* Packed 4-bit alpha, ((size.x + 1) >> 1) * size.y bytes, or NULL for opaque */
} image_t;

void image_init(void);
void image_draw_to_cmd_buf(display_cmd_buf_t *cb, const image_t *img, vec2i_t pos, uint8_t opacity);
void image_draw(const image_t *img, vec2i_t pos, uint8_t opacity);

#ifdef __cplusplus
}
#endif

#endif // ESP32_IMAGE_H
