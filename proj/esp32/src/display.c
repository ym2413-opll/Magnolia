#include "display.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define DISPLAY_MAX_DMA_BYTES  (ROSE_DISPLAY_WIDTH * 60 * sizeof(uint16_t))
#define DISPLAY_BOUNCE_BYTES   (ROSE_DISPLAY_WIDTH * 32 * sizeof(uint16_t))
#define DISPLAY_SPI_QUEUE_SIZE 16

static spi_device_handle_t spi_lcd = NULL;
static SemaphoreHandle_t display_mutex = NULL;
static uint16_t *framebuffer = NULL;
static bool fb_is_dma = false;
static uint16_t *bounce_buf[2] = { NULL, NULL };

static spi_transaction_t trans_pool[DISPLAY_SPI_QUEUE_SIZE];
static size_t pool_head = 0;
static size_t in_flight = 0;
static bool bounce_busy[2] = { false, false };

IRAM_ATTR static void lcd_spi_pre_transfer_cb(spi_transaction_t *t) {
    gpio_set_level((gpio_num_t)ROSE_DISPLAY_PIN_DC, (uint32_t)(uintptr_t)t->user);
}

static void init_send_cmd(uint8_t cmd) {
    spi_transaction_t t = {0};
    t.flags = SPI_TRANS_USE_TXDATA;
    t.length = 8;
    t.tx_data[0] = cmd;
    t.user = NULL;
    ESP_ERROR_CHECK(spi_device_polling_transmit(spi_lcd, &t));
}

static void init_send_data(const uint8_t *data, size_t len) {
    if (len == 0) {
        return;
    }
    spi_transaction_t t = {0};
    t.length = len * 8;
    t.tx_buffer = data;
    t.user = (void *)1;
    ESP_ERROR_CHECK(spi_device_polling_transmit(spi_lcd, &t));
}

static void dequeue_one(void) {
    spi_transaction_t *rtrans = NULL;
    ESP_ERROR_CHECK(spi_device_get_trans_result(spi_lcd, &rtrans, portMAX_DELAY));
    in_flight--;
    if (rtrans != NULL && !(rtrans->flags & SPI_TRANS_USE_TXDATA)) {
        if (rtrans->tx_buffer == bounce_buf[0]) {
            bounce_busy[0] = false;
        } else if (rtrans->tx_buffer == bounce_buf[1]) {
            bounce_busy[1] = false;
        }
    }
}

static spi_transaction_t *acquire_trans_slot(void) {
    while (in_flight >= DISPLAY_SPI_QUEUE_SIZE) {
        dequeue_one();
    }
    spi_transaction_t *t = &trans_pool[pool_head];
    pool_head = (pool_head + 1) % DISPLAY_SPI_QUEUE_SIZE;
    memset(t, 0, sizeof(*t));
    return t;
}

static void queue_cmd(uint8_t cmd) {
    spi_transaction_t *t = acquire_trans_slot();
    t->flags = SPI_TRANS_USE_TXDATA;
    t->length = 8;
    t->tx_data[0] = cmd;
    t->user = NULL;
    ESP_ERROR_CHECK(spi_device_queue_trans(spi_lcd, t, portMAX_DELAY));
    in_flight++;
}

static void queue_data_inline(const uint8_t *data, size_t len) {
    if (len == 0 || len > 4) {
        return;
    }
    spi_transaction_t *t = acquire_trans_slot();
    t->flags = SPI_TRANS_USE_TXDATA;
    t->length = len * 8;
    memcpy(t->tx_data, data, len);
    t->user = (void *)1;
    ESP_ERROR_CHECK(spi_device_queue_trans(spi_lcd, t, portMAX_DELAY));
    in_flight++;
}

static void queue_dma_buf(const void *buf, size_t bytes, int bounce_idx) {
    if (bytes == 0) {
        return;
    }
    spi_transaction_t *t = acquire_trans_slot();
    t->length = bytes * 8;
    t->tx_buffer = buf;
    t->user = (void *)1;
    if (bounce_idx == 0 || bounce_idx == 1) {
        bounce_busy[bounce_idx] = true;
    }
    ESP_ERROR_CHECK(spi_device_queue_trans(spi_lcd, t, portMAX_DELAY));
    in_flight++;
}

static void wait_bounce_free(int idx) {
    while (bounce_busy[idx]) {
        dequeue_one();
    }
}

static void drain_all(void) {
    while (in_flight > 0) {
        dequeue_one();
    }
}

static void queue_rect_locked(const rose_display_rect_t *r) {
    uint16_t x0 = r->x;
    uint16_t x1 = (uint16_t)(r->x + r->w - 1);
    uint16_t y0 = r->y;
    uint16_t y1 = (uint16_t)(r->y + r->h - 1);

    uint8_t caset[4] = {
        (uint8_t)(x0 >> 8), (uint8_t)(x0 & 0xFF),
        (uint8_t)(x1 >> 8), (uint8_t)(x1 & 0xFF)
    };
    uint8_t raset[4] = {
        (uint8_t)(y0 >> 8), (uint8_t)(y0 & 0xFF),
        (uint8_t)(y1 >> 8), (uint8_t)(y1 & 0xFF)
    };

    queue_cmd(0x2A);
    queue_data_inline(caset, sizeof(caset));
    queue_cmd(0x2B);
    queue_data_inline(raset, sizeof(raset));
    queue_cmd(0x2C);

    if (fb_is_dma && r->x == 0 && r->w == ROSE_DISPLAY_WIDTH) {
        size_t remaining = (size_t)r->h * ROSE_DISPLAY_WIDTH * sizeof(uint16_t);
        const uint8_t *ptr = (const uint8_t *)&framebuffer[(size_t)r->y * ROSE_DISPLAY_WIDTH];
        while (remaining > 0) {
            size_t chunk = (remaining > DISPLAY_MAX_DMA_BYTES) ? DISPLAY_MAX_DMA_BYTES : remaining;
            queue_dma_buf(ptr, chunk, -1);
            ptr += chunk;
            remaining -= chunk;
        }
        return;
    }

    size_t row_bytes = (size_t)r->w * sizeof(uint16_t);
    size_t max_rows = DISPLAY_BOUNCE_BYTES / row_bytes;
    if (max_rows == 0) {
        max_rows = 1;
    }

    int buf_idx = 0;
    for (uint16_t y_off = 0; y_off < r->h;) {
        uint16_t rem = (uint16_t)(r->h - y_off);
        uint16_t rows = (rem < max_rows) ? rem : (uint16_t)max_rows;

        wait_bounce_free(buf_idx);
        uint8_t *dst = (uint8_t *)bounce_buf[buf_idx];
        for (uint16_t row = 0; row < rows; row++) {
            const uint16_t *src = &framebuffer[(size_t)(r->y + y_off + row) * ROSE_DISPLAY_WIDTH + r->x];
            memcpy(dst + (size_t)row * row_bytes, src, row_bytes);
        }

        queue_dma_buf(bounce_buf[buf_idx], (size_t)rows * row_bytes, buf_idx);
        buf_idx ^= 1;
        y_off = (uint16_t)(y_off + rows);
    }
}

bool rose_display_init(void) {
    if (spi_lcd != NULL) {
        return true;
    }

    if (display_mutex == NULL) {
        display_mutex = xSemaphoreCreateRecursiveMutex();
        if (display_mutex == NULL) {
            return false;
        }
    }

    gpio_config_t io_conf = { 0 };
    io_conf.pin_bit_mask = (1ULL << ROSE_DISPLAY_PIN_DC) | (1ULL << ROSE_DISPLAY_PIN_RST);
    io_conf.mode = GPIO_MODE_OUTPUT;
    ESP_ERROR_CHECK(gpio_config(&io_conf));

    gpio_set_drive_capability((gpio_num_t)ROSE_DISPLAY_PIN_SCK, GPIO_DRIVE_CAP_3);
    gpio_set_drive_capability((gpio_num_t)ROSE_DISPLAY_PIN_MOSI, GPIO_DRIVE_CAP_3);

    spi_bus_config_t buscfg = { 0 };
    buscfg.mosi_io_num = ROSE_DISPLAY_PIN_MOSI;
    buscfg.miso_io_num = -1;
    buscfg.sclk_io_num = ROSE_DISPLAY_PIN_SCK;
    buscfg.quadwp_io_num = -1;
    buscfg.quadhd_io_num = -1;
    buscfg.max_transfer_sz = DISPLAY_MAX_DMA_BYTES + 8;
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t devcfg = { 0 };
    devcfg.clock_speed_hz = ROSE_DISPLAY_SPI_CLOCK_HZ;
    devcfg.mode = 0;
    devcfg.spics_io_num = ROSE_DISPLAY_PIN_CS;
    devcfg.queue_size = DISPLAY_SPI_QUEUE_SIZE;
    devcfg.pre_cb = lcd_spi_pre_transfer_cb;
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &devcfg, &spi_lcd));

    framebuffer = (uint16_t *)heap_caps_malloc(
        ROSE_DISPLAY_FB_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT);
    if (framebuffer != NULL) {
        fb_is_dma = true;
    } else {
        framebuffer = (uint16_t *)heap_caps_malloc(
            ROSE_DISPLAY_FB_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        fb_is_dma = false;
    }
    if (framebuffer == NULL) {
        return false;
    }
    memset(framebuffer, 0, ROSE_DISPLAY_FB_BYTES);

    for (int i = 0; i < 2; i++) {
        bounce_buf[i] = (uint16_t *)heap_caps_malloc(
            DISPLAY_BOUNCE_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT);
        if (bounce_buf[i] == NULL) {
            return false;
        }
        bounce_busy[i] = false;
    }

    gpio_set_level((gpio_num_t)ROSE_DISPLAY_PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level((gpio_num_t)ROSE_DISPLAY_PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    init_send_cmd(0x11); // SLPOUT
    vTaskDelay(pdMS_TO_TICKS(120));

    uint8_t colmod = 0x55; // 16-bit RGB565
    init_send_cmd(0x3A);
    init_send_data(&colmod, 1);

    uint8_t madctl = 0x00;
    init_send_cmd(0x36);
    init_send_data(&madctl, 1);

    init_send_cmd(0x21); // INVON
    init_send_cmd(0x29); // DISPON

    return true;
}

uint16_t *rose_display_get_framebuffer(void) {
    return framebuffer;
}

void rose_display_lock(void) {
    if (display_mutex != NULL) {
        xSemaphoreTakeRecursive(display_mutex, portMAX_DELAY);
    }
}

void rose_display_unlock(void) {
    if (display_mutex != NULL) {
        xSemaphoreGiveRecursive(display_mutex);
    }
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
    if (x1 > ROSE_DISPLAY_WIDTH) {
        x1 = ROSE_DISPLAY_WIDTH;
    }
    if (y1 > ROSE_DISPLAY_HEIGHT) {
        y1 = ROSE_DISPLAY_HEIGHT;
    }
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
    if (spi_lcd == NULL || framebuffer == NULL || cb == NULL || cb->count == 0) {
        return;
    }

    rose_display_lock();
    ESP_ERROR_CHECK(spi_device_acquire_bus(spi_lcd, portMAX_DELAY));
    for (size_t i = 0; i < cb->count; i++) {
        queue_rect_locked(&cb->rects[i]);
    }
    drain_all();
    spi_device_release_bus(spi_lcd);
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
