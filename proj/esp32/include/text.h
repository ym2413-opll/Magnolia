//
// Created by AlphaGot on 26. 12. 9.
//

#ifndef ROSE_TEXT_H
#define ROSE_TEXT_H

#include <stdint.h>
#include <esp_attr.h>

#include "base.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    ROSE_GLY_BIT_1  =  1,
    ROSE_GLY_BIT_4  =  4
} rose_glyph_bit_depth_t;

typedef uint16_t rose_codepoint_t;

typedef struct
{
    const rose_codepoint_t codepoint;

    const rose_glyph_bit_depth_t depth;

    const rose_vec2i_t size;
    const rose_vec2i_t advance;
    const rose_vec2i_t margin;

    const int16_t data_len;
    const uint8_t *data;
} rose_glyph_t;

typedef struct
{
    const uint16_t glyph_count;
    const int8_t line_height;
    const rose_glyph_t glyphs[];
} rose_font_t;

void rose_text_init(void);
rose_vec2i_t rose_text_measure(const char* const content, const rose_font_t* font, int width);
void rose_text_draw(const char* const content, const rose_font_t* font, rose_vec2i_t pos, rose_vec2f_t pivot, int width, uint16_t color);

#ifdef __cplusplus
}
#endif

#endif // ROSE_TEXT_H
