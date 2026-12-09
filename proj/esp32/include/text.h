//
// Created by AlphaGot on 26. 12. 9.
//

#ifndef ESP32_TEXT_H
#define ESP32_TEXT_H

#include <esp_attr.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    GLY_BIT_1  =  1,
    GLY_BIT_4  =  4
} glyph_bit_depth_t;

typedef uint16_t codepoint_t;

typedef struct
{
    const codepoint_t codepoint;

    const glyph_bit_depth_t depth;

    const vec2i_t size;
    const vec2i_t advance;
    const vec2i_t margin;

    const int16_t data_len;
    const uint8_t *data;
} glyph_t;

typedef struct
{
    const uint16_t glyph_count;
    const int8_t line_height;
    const glyph_t glyphs[];
} font_t;

void text_init(void);
void text_draw(const char* const content, const font_t* font, vec2i_t pos, int width, uint16_t color);

#ifdef __cplusplus
}
#endif

#endif //ESP32_TEXT_H
