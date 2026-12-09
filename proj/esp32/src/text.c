//
// Created by AlphaGot on 26. 12. 9.
//

#include "../include/text.h"

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "display.h"
#include "esp_attr.h"

static const uint16_t DRAM_ATTR BIT_MASK_MSB16[8] __attribute__((aligned(16))) = {
    0x0080, 0x0040, 0x0020, 0x0010,
    0x0008, 0x0004, 0x0002, 0x0001
};

static uint16_t* disp_buffer;
static display_cmd_buf_t cmdbuf;

void text_init(void)
{
    disp_buffer = display_get_framebuffer();
    display_cmd_buf_init(&cmdbuf);
}

static int finder(const font_t* font, const codepoint_t codepoint)
{
    int first = 0, last = font->glyph_count - 1;

    while (first <= last)
    {
        const int mid = (first + last) / 2;

        if (codepoint == font->glyphs[mid].codepoint) return mid;

        if (codepoint < font->glyphs[mid].codepoint) last = mid - 1;
        else first = mid + 1;
    }

    return -1;
}

static inline uint32_t expand_rgb565(uint16_t c) {
    return ((uint32_t)(c & 0x07E0U) << 16) | (c & 0xF81FU);
}

static inline uint16_t compact_rgb565(uint32_t x) {
    return (uint16_t)(((x >> 16) & 0x07E0U) | (x & 0xF81FU));
}

static void IRAM_ATTR draw_1b(const uint8_t* restrict glyph_bmp,
                              vec2i_t box,
                              vec2i_t pos,
                              uint16_t fg_rgb565) {
    const int src_stride = (box.x + 7) >> 3;
    uint16_t fg_vec[8] __attribute__((aligned(16)));
    for (int i = 0; i < 8; i++) fg_vec[i] = fg_rgb565;

    asm volatile (
        "ee.vld.128.ip  q4, %[mask], 0 \n\t"
        "ee.vld.128.ip  q5, %[fg],   0 \n\t"
        : : [mask] "r"(BIT_MASK_MSB16), [fg] "r"(fg_vec)
    );

    for (int y = 0; y < box.y; y++) {
        const uint8_t* restrict src_row = glyph_bmp + (y * src_stride);
        uint16_t * restrict dst_row = disp_buffer + ((pos.y + y) * DISPLAY_WIDTH) + pos.x;
        int x = 0;

        while (x < box.x && (((uintptr_t)(dst_row + x) & 0x0FU) != 0)) {
            if (src_row[x >> 3] & (0x80U >> (x & 7))) dst_row[x] = fg_rgb565;
            x++;
        }

        while (x + 8 <= box.x) {
            int bi = x >> 3, bo = x & 7;
            uint16_t two = ((uint16_t)src_row[bi] << 8) | (bo ? src_row[bi + 1] : 0);
            uint8_t b = (uint8_t)(two >> (8 - bo));

            if (b != 0) {
                uint64_t rep = (uint64_t)b * 0x0001000100010001ULL;
                uint64_t in_vec[2] __attribute__((aligned(16))) = { rep, rep };
                uint16_t *simd_dst = dst_row + x;

                asm volatile (
                    "ee.vld.128.ip  q0, %[in],  0  \n\t"
                    "ee.vld.128.ip  q1, %[out], 0  \n\t"
                    "ee.andq        q0, q0, q4     \n\t"
                    "ee.vcmp.eq.s16 q0, q0, q4     \n\t"
                    "ee.xorq        q2, q5, q1     \n\t"
                    "ee.andq        q2, q2, q0     \n\t"
                    "ee.xorq        q1, q1, q2     \n\t"
                    "ee.vst.128.ip  q1, %[out], 0  \n\t"
                    : : [in] "r"(in_vec), [out] "r"(simd_dst) : "memory"
                );
            }
            x += 8;
        }

        while (x < box.x) {
            if (src_row[x >> 3] & (0x80U >> (x & 7))) dst_row[x] = fg_rgb565;
            x++;
        }
    }
}

static inline uint16_t blend_4b_px(uint16_t raw_bg_be, uint32_t fg_exp, uint8_t a4) {
    uint32_t alpha = (uint32_t)a4 + (a4 >> 3);
    uint32_t bg_exp = expand_rgb565(__builtin_bswap16(raw_bg_be));
    uint32_t res_exp = (fg_exp * alpha + bg_exp * (16U - alpha)) >> 4;
    return __builtin_bswap16(compact_rgb565(res_exp));
}

static void IRAM_ATTR draw_4b(const uint8_t* restrict glyph_bmp,
                              vec2i_t box,
                              vec2i_t pos,
                              uint16_t fg_rgb565) {
    const int src_stride = (box.x + 1) >> 1;
    const uint16_t fg_le = __builtin_bswap16(fg_rgb565);
    const uint32_t fg_exp = expand_rgb565(fg_le);
    const uint16_t fg_out = fg_rgb565;

    for (int y = 0; y < box.y; y++) {
        const uint8_t* restrict src_row = glyph_bmp + (y * src_stride);
        uint16_t * restrict dst_row = disp_buffer + ((pos.y + y) * DISPLAY_WIDTH) + pos.x;

        int x = 0;
        for (; x + 1 < box.x; x += 2) {
            uint8_t packed = src_row[x >> 1];
            if (packed == 0) continue;

            uint8_t a0 = packed >> 4;
            uint8_t a1 = packed & 0x0FU;

            if (a0 == 15) {
                dst_row[x] = fg_out;
            } else if (a0 > 0) {
                dst_row[x] = blend_4b_px(dst_row[x], fg_exp, a0);
            }

            if (a1 == 15) {
                dst_row[x + 1] = fg_out;
            } else if (a1 > 0) {
                dst_row[x + 1] = blend_4b_px(dst_row[x + 1], fg_exp, a1);
            }
        }

        if (x < box.x) {
            uint8_t a0 = src_row[x >> 1] >> 4;
            if (a0 == 15) {
                dst_row[x] = fg_out;
            } else if (a0 > 0) {
                dst_row[x] = blend_4b_px(dst_row[x], fg_exp, a0);
            }
        }
    }
}

// 3바이트 넘어가면 codepoint_t(BMP) 바깥임
static int8_t utf8_len(const unsigned char c)
{
    if (c < 0x80) return 1;
    else if (c < 0b11100000) return 2;
    else if (c < 0b11110000) return 3;
    else return -1;
}

static codepoint_t utf8_to_ucs2(const char* s)
{
    if (!s) return 0;

    int8_t l = utf8_len(s[0]);
    if (l < 1) return 0;
    if (l == 1) return s[0];

    codepoint_t ret = 0;

    for (int8_t i=0; i<l; i++)
    {
        if (!i) ret |= (s[i] & (0b00111111 >> (l - 1)));
        else
        {
            ret <<= 6;
            ret |= (s[i] & 0b00111111);
        }
    }

    return ret;
}

static void push_line_rect(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > DISPLAY_WIDTH) x1 = DISPLAY_WIDTH;
    if (y1 > DISPLAY_HEIGHT) y1 = DISPLAY_HEIGHT;
    if (x1 > x0 && y1 > y0)
    {
        display_cmd_buf_push_rect(&cmdbuf, (uint16_t)x0, (uint16_t)y0,
                                  (uint16_t)(x1 - x0), (uint16_t)(y1 - y0));
    }
}

void text_draw(const char* const content, const font_t* font, vec2i_t pos, int width, uint16_t color)
{
    if (!content || !font || !width) return;

    display_cmd_buf_reset(&cmdbuf);

    vec2i_t cursor = vec2i(0, 0);
    int slen = strlen(content);
    int line_x0 = pos.x;
    int line_x1 = pos.x;
    int line_y0 = pos.y;
    int line_y1 = pos.y + font->line_height;

    for (int str_cursor = 0; str_cursor < slen; str_cursor += utf8_len(content[str_cursor]))
    {
        bool force_newline = false;
        codepoint_t cp = utf8_to_ucs2(content + str_cursor);
        if (!cp) continue;

        if (cp == 0x000A || cp == 0x000D) // CR or LF
        {
            push_line_rect(line_x0, line_y0, line_x1, line_y1);

            cursor.x = 0;
            cursor.y += font->line_height;
            line_x0 = pos.x;
            line_x1 = pos.x;
            line_y0 = pos.y + cursor.y;
            line_y1 = pos.y + cursor.y + font->line_height;

            if (cursor.y + pos.y >= 240) break;
            continue;
        }

        int gidx = finder(font, cp);
        if (gidx < 0) continue;
        glyph_t gl = font->glyphs[gidx];

        if (cursor.x + gl.advance.x >= width)
        {
            push_line_rect(line_x0, line_y0, line_x1, line_y1);

            cursor.x = 0;
            cursor.y += font->line_height;
            line_x0 = pos.x;
            line_x1 = pos.x;
            line_y0 = pos.y + cursor.y;
            line_y1 = pos.y + cursor.y + font->line_height;

            force_newline = true;

            if (cursor.y + pos.y >= 240) break;
        }

        vec2i_t cs = cursor;
        cs.x += gl.margin.x + pos.x;
        cs.y += gl.margin.y + pos.y;

        if (gl.data_len > 0) // whitespace
        {
            if (cs.x < line_x0) line_x0 = cs.x;
            if (cs.x + gl.size.x > line_x1) line_x1 = cs.x + gl.size.x;
            if (cs.y < line_y0) line_y0 = cs.y;
            if (cs.y + gl.size.y > line_y1) line_y1 = cs.y + gl.size.y;

            switch (gl.depth)
            {
            case GLY_BIT_1:
                draw_1b(gl.data, gl.size, cs, color);
                break;
            case GLY_BIT_4:
                draw_4b(gl.data, gl.size, cs, color);
                break;
            }
        }

        if (cp == 0x0020 && cursor.x == 0 && force_newline) continue; // 줄 맨 앞이 띄어쓰기고 자동 줄바꿈이면 무시

        cursor.x += gl.advance.x;
        if (pos.x + cursor.x > line_x1) line_x1 = pos.x + cursor.x;
    }

    push_line_rect(line_x0, line_y0, line_x1, line_y1);
    display_cmd_buf_submit(&cmdbuf);
}
