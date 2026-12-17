#include "display.h"
#include "sim_state.h"

#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

static std::recursive_mutex display_mtx;
static std::mutex front_mtx;

static uint16_t fb_be[ROSE_DISPLAY_FB_PIXELS];
static uint32_t rgba_front[ROSE_DISPLAY_FB_PIXELS];
static bool rgba_dirty = true;

static inline uint32_t rgb565_be_to_rgba32(uint16_t be) {
    uint16_t le = (uint16_t)((be >> 8) | (be << 8));
    uint8_t r5 = (uint8_t)((le >> 11) & 0x1F);
    uint8_t g6 = (uint8_t)((le >> 5) & 0x3F);
    uint8_t b5 = (uint8_t)(le & 0x1F);

    uint8_t r = (uint8_t)((r5 << 3) | (r5 >> 2));
    uint8_t g = (uint8_t)((g6 << 2) | (g6 >> 4));
    uint8_t b = (uint8_t)((b5 << 3) | (b5 >> 2));

    // SDL_PIXELFORMAT_RGBA32 on little-endian: byte0=R, byte1=G, byte2=B, byte3=A
    return ((uint32_t)0xFFU << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

bool sim_display_copy_rgba(uint32_t *dst_rgba) {
    std::lock_guard<std::mutex> lock(front_mtx);
    if (!rgba_dirty) {
        return false;
    }
    std::memcpy(dst_rgba, rgba_front, sizeof(rgba_front));
    rgba_dirty = false;
    return true;
}

extern "C" {

bool rose_display_init(void) {
    std::memset(fb_be, 0, sizeof(fb_be));
    std::lock_guard<std::mutex> lock(front_mtx);
    for (size_t i = 0; i < ROSE_DISPLAY_FB_PIXELS; i++) {
        rgba_front[i] = 0xFF000000U;
    }
    rgba_dirty = true;
    return true;
}

uint16_t *rose_display_get_framebuffer(void) {
    return fb_be;
}

void rose_display_lock(void) {
    display_mtx.lock();
}

void rose_display_unlock(void) {
    display_mtx.unlock();
}

void rose_display_cmd_buf_init(rose_display_cmd_buf_t *cb) {
    if (cb != NULL) {
        cb->count = 0;
    }
}

void rose_display_cmd_buf_reset(rose_display_cmd_buf_t *cb) {
    if (cb != NULL) {
        cb->count = 0;
    }
}

bool rose_display_cmd_buf_push_rect(rose_display_cmd_buf_t *cb, rose_vec2i_t pos, rose_vec2i_t size) {
    if (cb == NULL) {
        return false;
    }
    if (size.x <= 0 || size.y <= 0) {
        return true;
    }

    int x0 = (pos.x < 0) ? 0 : pos.x;
    int y0 = (pos.y < 0) ? 0 : pos.y;
    int x1 = pos.x + size.x;
    int y1 = pos.y + size.y;
    if (x1 > ROSE_DISPLAY_WIDTH) x1 = ROSE_DISPLAY_WIDTH;
    if (y1 > ROSE_DISPLAY_HEIGHT) y1 = ROSE_DISPLAY_HEIGHT;
    if (x0 >= x1 || y0 >= y1) {
        return true;
    }
    if (cb->count >= ROSE_DISPLAY_CMD_BUF_CAPACITY) {
        return false;
    }

    cb->rects[cb->count].x = (uint16_t)x0;
    cb->rects[cb->count].y = (uint16_t)y0;
    cb->rects[cb->count].w = (uint16_t)(x1 - x0);
    cb->rects[cb->count].h = (uint16_t)(y1 - y0);
    cb->count++;
    return true;
}

bool rose_display_cmd_buf_push_full(rose_display_cmd_buf_t *cb) {
    if (cb == NULL) {
        return false;
    }
    cb->rects[0].x = 0;
    cb->rects[0].y = 0;
    cb->rects[0].w = ROSE_DISPLAY_WIDTH;
    cb->rects[0].h = ROSE_DISPLAY_HEIGHT;
    cb->count = 1;
    return true;
}

void rose_display_cmd_buf_submit(const rose_display_cmd_buf_t *cb) {
    if (cb == NULL || cb->count == 0) {
        return;
    }

    rose_display_lock();
    uint64_t total_bytes = 0;
    {
        std::lock_guard<std::mutex> flock(front_mtx);
        for (size_t i = 0; i < cb->count; i++) {
            const rose_display_rect_t &r = cb->rects[i];
            total_bytes += (uint64_t)r.w * (uint64_t)r.h * 2ULL + 11ULL;
            for (uint16_t row = 0; row < r.h; row++) {
                size_t base = (size_t)(r.y + row) * ROSE_DISPLAY_WIDTH + r.x;
                for (uint16_t col = 0; col < r.w; col++) {
                    rgba_front[base + col] = rgb565_be_to_rgba32(fb_be[base + col]);
                }
            }
        }
        rgba_dirty = true;
    }
    {
        std::lock_guard<std::mutex> rlock(sim_state().rect_mtx);
        sim_state().last_rect = cb->rects[cb->count - 1];
    }
    sim_state().flush_count.fetch_add(1, std::memory_order_relaxed);

    if (sim_state().sim_spi_delay.load(std::memory_order_relaxed)) {
        uint64_t delay_us = (total_bytes * 8ULL * 1000000ULL) / ROSE_DISPLAY_SPI_CLOCK_HZ +
                            (uint64_t)cb->count * 150ULL;
        sim_state().last_flush_us.store(delay_us, std::memory_order_relaxed);

        auto target = std::chrono::steady_clock::now() + std::chrono::microseconds(delay_us);
        for (;;) {
            auto now = std::chrono::steady_clock::now();
            if (now >= target) break;
            auto rem = std::chrono::duration_cast<std::chrono::microseconds>(target - now).count();
            if (rem > 2000) {
                std::this_thread::sleep_for(std::chrono::microseconds(rem - 1500));
            } else {
                std::this_thread::yield();
            }
        }
    } else {
        sim_state().last_flush_us.store(0, std::memory_order_relaxed);
    }

    rose_display_unlock();
}

void rose_display_flush_rect(rose_vec2i_t pos, rose_vec2i_t size) {
    rose_display_cmd_buf_t cb;
    rose_display_cmd_buf_init(&cb);
    rose_display_cmd_buf_push_rect(&cb, pos, size);
    rose_display_cmd_buf_submit(&cb);
}

void rose_display_flush_full(void) {
    rose_display_cmd_buf_t cb;
    rose_display_cmd_buf_init(&cb);
    rose_display_cmd_buf_push_full(&cb);
    rose_display_cmd_buf_submit(&cb);
}

} // extern "C"
