//
// Created by AlphaGot on 26. 12. 9.
//

#include "../include/text.h"

#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "display.h"
#include "esp_attr.h"

#ifdef ESP_PLATFORM
static const uint16_t DRAM_ATTR BIT_MASK_MSB16[8] __attribute__((aligned(16))) = {
    0x0080, 0x0040, 0x0020, 0x0010,
    0x0008, 0x0004, 0x0002, 0x0001
};
#endif

static uint16_t* disp_buffer;

void rose_text_init(void)
{
    disp_buffer = rose_display_get_framebuffer();
}

static int finder(const rose_font_t* font, const rose_codepoint_t codepoint)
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

static void IRAM_ATTR draw_1b(const uint8_t* restrict glyph_bmp,
                              rose_vec2i_t box,
                              rose_vec2i_t pos,
                              uint16_t fg_rgb565) {
    int x0 = (pos.x < 0) ? -pos.x : 0;
    int y0 = (pos.y < 0) ? -pos.y : 0;
    int x1 = (pos.x + box.x > ROSE_DISPLAY_WIDTH) ? (ROSE_DISPLAY_WIDTH - pos.x) : box.x;
    int y1 = (pos.y + box.y > ROSE_DISPLAY_HEIGHT) ? (ROSE_DISPLAY_HEIGHT - pos.y) : box.y;
    if (x0 >= x1 || y0 >= y1) return;

    const int src_stride = (box.x + 7) >> 3;
#ifdef ESP_PLATFORM
    uint16_t fg_vec[8] __attribute__((aligned(16)));
    for (int i = 0; i < 8; i++) fg_vec[i] = fg_rgb565;

    asm volatile (
        "ee.vld.128.ip  q4, %[mask], 0 \n\t"
        "ee.vld.128.ip  q5, %[fg],   0 \n\t"
        : : [mask] "r"(BIT_MASK_MSB16), [fg] "r"(fg_vec)
    );

    for (int y = y0; y < y1; y++) {
        const uint8_t* restrict src_row = glyph_bmp + (y * src_stride);
        uint16_t * restrict dst_row = disp_buffer + ((pos.y + y) * ROSE_DISPLAY_WIDTH) + pos.x;
        int x = x0;

        while (x < x1 && (((uintptr_t)(dst_row + x) & 0x0FU) != 0)) {
            if (src_row[x >> 3] & (0x80U >> (x & 7))) dst_row[x] = fg_rgb565;
            x++;
        }

        while (x + 8 <= x1) {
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

        while (x < x1) {
            if (src_row[x >> 3] & (0x80U >> (x & 7))) dst_row[x] = fg_rgb565;
            x++;
        }
    }
#else
    for (int y = y0; y < y1; y++) {
        const uint8_t* restrict src_row = glyph_bmp + (y * src_stride);
        uint16_t * restrict dst_row = disp_buffer + ((pos.y + y) * ROSE_DISPLAY_WIDTH) + pos.x;
        for (int x = x0; x < x1; x++) {
            if (src_row[x >> 3] & (0x80U >> (x & 7))) dst_row[x] = fg_rgb565;
        }
    }
#endif
}

static inline uint16_t blend_4b_px(uint16_t raw_bg_be, uint32_t fg_exp, uint8_t a4) {
    uint32_t alpha = (uint32_t)a4 + (a4 >> 3);
    uint32_t bg_exp = rose_display_expand_rgb565(rose_display_swap16(raw_bg_be));
    uint32_t res_exp = (fg_exp * alpha + bg_exp * (16U - alpha)) >> 4;
    return rose_display_swap16(rose_display_compact_rgb565(res_exp));
}

static void IRAM_ATTR draw_4b(const uint8_t* restrict glyph_bmp,
                              rose_vec2i_t box,
                              rose_vec2i_t pos,
                              uint16_t fg_rgb565) {
    int x0 = (pos.x < 0) ? -pos.x : 0;
    int y0 = (pos.y < 0) ? -pos.y : 0;
    int x1 = (pos.x + box.x > ROSE_DISPLAY_WIDTH) ? (ROSE_DISPLAY_WIDTH - pos.x) : box.x;
    int y1 = (pos.y + box.y > ROSE_DISPLAY_HEIGHT) ? (ROSE_DISPLAY_HEIGHT - pos.y) : box.y;
    if (x0 >= x1 || y0 >= y1) return;

    const int src_stride = (box.x + 1) >> 1;
    const uint16_t fg_le = rose_display_swap16(fg_rgb565);
    const uint32_t fg_exp = rose_display_expand_rgb565(fg_le);
    const uint16_t fg_out = fg_rgb565;

    for (int y = y0; y < y1; y++) {
        const uint8_t* restrict src_row = glyph_bmp + (y * src_stride);
        uint16_t * restrict dst_row = disp_buffer + ((pos.y + y) * ROSE_DISPLAY_WIDTH) + pos.x;

        int x = x0;
        if ((x & 1) != 0) {
            uint8_t a1 = src_row[x >> 1] & 0x0FU;
            if (a1 == 15) {
                dst_row[x] = fg_out;
            } else if (a1 > 0) {
                dst_row[x] = blend_4b_px(dst_row[x], fg_exp, a1);
            }
            x++;
        }

        for (; x + 1 < x1; x += 2) {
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

        if (x < x1) {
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

static rose_codepoint_t utf8_to_ucs2(const char* s)
{
    if (!s) return 0;

    int8_t l = utf8_len(s[0]);
    if (l < 1) return 0;
    if (l == 1) return s[0];

    rose_codepoint_t ret = 0;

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

static void push_line_rect(rose_display_cmd_buf_t *cb, rose_vec2i_t p0, rose_vec2i_t p1)
{
    if (p0.x < 0) p0.x = 0;
    if (p0.y < 0) p0.y = 0;
    if (p1.x > ROSE_DISPLAY_WIDTH) p1.x = ROSE_DISPLAY_WIDTH;
    if (p1.y > ROSE_DISPLAY_HEIGHT) p1.y = ROSE_DISPLAY_HEIGHT;
    if (p1.x > p0.x && p1.y > p0.y)
    {
        rose_display_cmd_buf_push_rect(cb, p0, rose_vec2i(p1.x - p0.x, p1.y - p0.y));
    }
}

rose_vec2i_t rose_text_measure(const char* const content, const rose_font_t* font, int width)
{
    if (!content || !font || !width) return rose_vec2i(0, 0);

    rose_vec2i_t cursor = rose_vec2i(0, 0);
    int slen = strlen(content);
    int max_x = 0;

    for (int str_cursor = 0; str_cursor < slen; str_cursor += utf8_len(content[str_cursor]))
    {
        bool force_newline = false;
        rose_codepoint_t cp = utf8_to_ucs2(content + str_cursor);
        if (!cp) continue;

        if (cp == 0x000A || cp == 0x000D)
        {
            if (cursor.x > max_x) max_x = cursor.x;
            cursor.x = 0;
            cursor.y += font->line_height;
            continue;
        }

        int gidx = finder(font, cp);
        if (gidx < 0) continue;
        rose_glyph_t gl = font->glyphs[gidx];

        if (cursor.x + gl.advance.x >= width)
        {
            if (cursor.x > max_x) max_x = cursor.x;
            cursor.x = 0;
            cursor.y += font->line_height;
            force_newline = true;
        }

        if (gl.data_len > 0)
        {
            int right = cursor.x + gl.margin.x + gl.size.x;
            if (right > max_x) max_x = right;
        }

        if (cp == 0x0020 && cursor.x == 0 && force_newline) continue;

        cursor.x += gl.advance.x;
        if (cursor.x > max_x) max_x = cursor.x;
    }

    return rose_vec2i(max_x, cursor.y + font->line_height);
}

void rose_text_draw(const char* const content, const rose_font_t* font, rose_vec2i_t pos, rose_vec2f_t pivot, int width, uint16_t color)
{
    if (!content || !font || !width) return;

    if (disp_buffer == NULL) {
        disp_buffer = rose_display_get_framebuffer();
        if (disp_buffer == NULL) return;
    }

    if (pivot.x != 0.0f || pivot.y != 0.0f) {
        rose_vec2i_t measured = rose_text_measure(content, font, width);
        pos = rose_apply_pivot(pos, measured, pivot);
    }

    rose_display_cmd_buf_t cmdbuf;
    rose_display_cmd_buf_init(&cmdbuf);

    rose_vec2i_t cursor = rose_vec2i(0, 0);
    int slen = strlen(content);
    rose_vec2i_t line_p0 = pos;
    rose_vec2i_t line_p1 = rose_vec2i(pos.x, pos.y + font->line_height);

    rose_display_lock();

    for (int str_cursor = 0; str_cursor < slen; str_cursor += utf8_len(content[str_cursor]))
    {
        bool force_newline = false;
        rose_codepoint_t cp = utf8_to_ucs2(content + str_cursor);
        if (!cp) continue;

        if (cp == 0x000A || cp == 0x000D) // CR or LF
        {
            push_line_rect(&cmdbuf, line_p0, line_p1);

            cursor.x = 0;
            cursor.y += font->line_height;
            line_p0 = rose_vec2i(pos.x, pos.y + cursor.y);
            line_p1 = rose_vec2i(pos.x, pos.y + cursor.y + font->line_height);

            if (cursor.y + pos.y >= 240) break;
            continue;
        }

        int gidx = finder(font, cp);
        if (gidx < 0) continue;
        rose_glyph_t gl = font->glyphs[gidx];

        if (cursor.x + gl.advance.x >= width)
        {
            push_line_rect(&cmdbuf, line_p0, line_p1);

            cursor.x = 0;
            cursor.y += font->line_height;
            line_p0 = rose_vec2i(pos.x, pos.y + cursor.y);
            line_p1 = rose_vec2i(pos.x, pos.y + cursor.y + font->line_height);

            force_newline = true;

            if (cursor.y + pos.y >= 240) break;
        }

        rose_vec2i_t cs = cursor;
        cs.x += gl.margin.x + pos.x;
        cs.y += gl.margin.y + pos.y;

        if (gl.data_len > 0) // whitespace
        {
            if (cs.x < line_p0.x) line_p0.x = cs.x;
            if (cs.x + gl.size.x > line_p1.x) line_p1.x = cs.x + gl.size.x;
            if (cs.y < line_p0.y) line_p0.y = cs.y;
            if (cs.y + gl.size.y > line_p1.y) line_p1.y = cs.y + gl.size.y;

            switch (gl.depth)
            {
            case ROSE_GLY_BIT_1:
                draw_1b(gl.data, gl.size, cs, color);
                break;
            case ROSE_GLY_BIT_4:
                draw_4b(gl.data, gl.size, cs, color);
                break;
            }
        }

        if (cp == 0x0020 && cursor.x == 0 && force_newline) continue; // 줄 맨 앞이 띄어쓰기고 자동 줄바꿈이면 무시

        cursor.x += gl.advance.x;
        if (pos.x + cursor.x > line_p1.x) line_p1.x = pos.x + cursor.x;
    }

    push_line_rect(&cmdbuf, line_p0, line_p1);
    rose_display_cmd_buf_submit(&cmdbuf);
    rose_display_unlock();
}
